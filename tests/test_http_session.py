"""Requests to Discord's API over kept connections, against a local server.

The secure layer is replaced by a plain socket: what is tested is when a
connection is used again, and that nothing is ever written twice.
"""
import gzip
import socket
import subprocess
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STUBS = {
    "switch.h": "#pragma once\n",
    "common/logger.hpp": "#pragma once\n#include <string>\n#include <cstdio>\n#include <cstdarg>\nnamespace Logger { extern std::string text; inline void write(const char *f, ...) "
                         "{ char b[600]; va_list a; va_start(a, f); vsnprintf(b, 600, f, a); va_end(a); text += b; } }\n",
    "common/utils.hpp": "#pragma once\n#include <ctime>\nnamespace Utils { extern time_t now; inline time_t current_time_millis() { return now; } }\n",
    "sleepy_discord/sleepy_discord.h": "#pragma once\n#include <memory>\n#include <vector>\n#include <string>\n#include <functional>\n"
                                       "#include <sleepy_discord/http.h>\n#include <sleepy_discord/custom_session.h>\n",
    "swiscord/mbedtls_wrapper.hpp": r'''#pragma once
#include <sys/socket.h>
#include <unistd.h>
#include <string>
#define MBEDTLS_ERR_SSL_WANT_READ -0x6900
#define MBEDTLS_ERR_SSL_WANT_WRITE -0x6880
#define MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY -0x7880
class MBedTLSWrapper {
  int _fd = -1; std::string _left;
 public:
  static inline int opened = 0, alive = 0;
  explicit MBedTLSWrapper(const std::string &) { ++alive; }
  ~MBedTLSWrapper() { if (_fd != -1) close(_fd); --alive; }
  bool usable() const { return true; } std::string getError() const { return "error"; }
  void setFd(int fd) { _fd = fd; } int getFd() const { return _fd; } bool startSSL() { ++opened; return true; }
  int write(const unsigned char *d, size_t n) { return send(_fd, d, n < 700 ? n : 700, MSG_NOSIGNAL); }
  int read(unsigned char *d, size_t n) { return recv(_fd, d, n, 0); }
  void unread(const unsigned char *d, size_t n) { _left.assign((const char *)d, n); } std::string left() const { return _left; }
  bool hasPendingData() const { return !_left.empty(); }
};
''',
}
CHECKS = r'''
#undef NDEBUG
#include <cassert>
#include <csignal>
#include <chrono>
#include <thread>
#include <common/logger.hpp>
#include <common/utils.hpp>
#include <swiscord/discord_session.hpp>
#include <swiscord/memory_limits.hpp>
std::string Logger::text; time_t Utils::now = 1000000;
using namespace SleepyDiscord;
std::string base;
Response ask(RequestMethod m, const std::string &path, const std::string &body = "", bool other = false) {
  DiscordSession s; s.setUrl((other ? "https://localhost" + base.substr(base.rfind(':')) : base) + path); if (!body.empty()) s.setBody(&body);
  std::vector<HeaderPair> h{{"Authorization", "secret"}}; s.setHeader(h); return s.request(m);
}
int opened() { const int n = MBedTLSWrapper::opened; MBedTLSWrapper::opened = 0; return n; }
void settle() { std::this_thread::sleep_for(std::chrono::milliseconds(60)); }
int count(const std::string &path) { DiscordSession::closeIdle(); const int n = atoi(ask(Get, "/count" + path).text.c_str()); DiscordSession::closeIdle(); MBedTLSWrapper::opened = 0; return n; }
int main(int, char **argv) {
  signal(SIGPIPE, SIG_IGN); base = std::string("https://127.0.0.1:") + argv[1];
  // One after the other on the same connection, however the answer is made.
  for (const char *path : {"/ok", "/gzip", "/chunk", "/ok", "/missing", "/empty", "/ok"}) { const auto r = ask(Get, path); assert(r.statusCode == (!strcmp(path, "/missing") ? 404 : !strcmp(path, "/empty") ? 204 : 200)); assert(r.statusCode != 200 || r.text == "{\"a\":1}"); }
  assert(opened() == 1 && MBedTLSWrapper::alive == 1);
  auto r = ask(Post, "/echo", std::string(5000, 'b')); assert(r.statusCode == 200 && r.text == std::string(5000, 'b') && opened() == 0);
  assert(r.header.find("x-ratelimit-remaining")->second == "4" && r.header.find("set-cookie")->second == "a=1; b=2");
  assert(Logger::text.find("secret") == std::string::npos && std::count(Logger::text.begin(), Logger::text.end(), '\n') <= 1);
  // Waited too long: not for asking, then not at all. Writing trusts it less.
  Utils::now += 19000; ask(Get, "/ok"); assert(opened() == 0); Utils::now += 21000; ask(Get, "/ok"); assert(opened() == 1);
  Utils::now += 3500; ask(Post, "/echo", "x"); assert(opened() == 1); Utils::now += 2500; ask(Post, "/echo", "x"); assert(opened() == 0);
  // The server says no, or simply goes away.
  DiscordSession::closeIdle(); assert(ask(Get, "/close").statusCode == 200 && opened() == 1); ask(Get, "/ok"); assert(opened() == 1); assert(ask(Get, "/leave").statusCode == 200); settle(); assert(ask(Get, "/ok").statusCode == 200 && opened() == 1);
  assert(ask(Get, "/leave").statusCode == 200); settle(); assert(ask(Post, "/echo", "x").text == "x" && opened() == 1);
  // It goes away exactly while we use it again. Asked again; never written again.
  DiscordSession::closeIdle(); ask(Get, "/ok"); assert(ask(Get, "/drop-reused").statusCode == 200 && opened() == 2);
  DiscordSession::closeIdle(); ask(Get, "/ok"); r = ask(Post, "/drop-reused", "x"); assert(r.statusCode >= 400 && opened() == 1); assert(count("/drop-reused") == 3);
  // Half an answer is no answer, and it is not asked again.
  DiscordSession::closeIdle(); ask(Get, "/ok"); r = ask(Get, "/half"); assert(r.statusCode >= 400 && opened() == 1 && count("/half") == 1);
  r = ask(Get, "/huge"); assert(r.statusCode >= 400); r = ask(Get, "/bomb"); assert(r.statusCode >= 400); assert(ask(Get, "/ok").statusCode == 200);
  // At most two wait, and the network going away closes them.
  ask(Get, "/ok"); ask(Get, "/ok", "", true); { std::vector<std::thread> t; for (int i = 0; i < 6; ++i) t.emplace_back([] { for (int j = 0; j < 40; ++j) assert(ask(Get, "/ok").text == "{\"a\":1}"); }); for (auto &x : t) x.join(); }
  assert(MBedTLSWrapper::alive <= 2); DiscordSession::closeIdle(); assert(MBedTLSWrapper::alive == 0);
  // A websocket keeps its connection for itself, with what came early.
  { DiscordSession s; s.setUrl(base + "/socket"); std::vector<HeaderPair> h{{"Connection", "Upgrade"}, {"Upgrade", "websocket"}}; s.setHeader(h); Response a; const auto c = s.request(Get, &a); assert(c && a.statusCode == 101 && c->left() == "hello"); }
  assert(MBedTLSWrapper::alive == 0); assert(ask(Get, "/ok").statusCode == 200);
  base = "https://127.0.0.1:1"; DiscordSession::closeIdle(); assert(ask(Get, "/ok").statusCode >= 400); base = "nothing"; assert(ask(Get, "").statusCode >= 400);
  puts("HTTP: kept connections, retries and limits tests passed");
}
'''
counts, lock = {}, threading.Lock()


def serve(client):
    client.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    data, first = b"", True
    with client:
        while True:
            while b"\r\n\r\n" not in data:
                more = client.recv(4096)
                if not more:
                    return
                data += more
            head, data = data.split(b"\r\n\r\n", 1)
            path = head.split(b" ")[1].decode()
            length = next((int(h.split(b":")[1]) for h in head.split(b"\r\n") if h.lower().startswith(b"content-length")), 0)
            while len(data) < length:
                data += client.recv(4096)
            body, data = data[:length], data[length:]
            with lock:
                counts[path] = counts.get(path, 0) + 1

            def answer(content=b'{"a":1}', extra=b"", status=b"200 OK"):
                client.sendall(b"HTTP/1.1 " + status + b"\r\nContent-Length: %d\r\n" % len(content) + extra + b"\r\n" + content)
            if path == "/gzip":
                answer(gzip.compress(b'{"a":1}'), b"Content-Encoding: gzip\r\n")
            elif path == "/chunk":
                client.sendall(b'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\n{"a\r\n')
                time.sleep(0.02)
                client.sendall(b'4\r\n":1}\r\n0\r\n\r\n')
            elif path == "/missing":
                answer(b"{}", status=b"404 Not Found")
            elif path == "/empty":
                client.sendall(b"HTTP/1.1 204 No Content\r\n\r\n")
            elif path == "/echo":
                answer(body, b"X-RateLimit-Remaining: 4\r\nSet-Cookie: a=1; Path=/\r\nSet-Cookie: b=2\r\n")
            elif path == "/close":
                return answer(extra=b"Connection: close\r\n")
            elif path == "/leave":
                return answer()
            elif path == "/drop-reused" and not first:
                return
            elif path == "/half":
                return client.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nabc")
            elif path == "/huge":
                try:
                    return answer(b"x" * 40_000_000)
                except OSError:
                    return
            elif path == "/bomb":
                answer(gzip.compress(b"x" * 40_000_000), b"Content-Encoding: gzip\r\n")
            elif path == "/socket":
                client.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\nhello")
            elif path.startswith("/count"):
                answer(str(counts.get(path[6:], 0)).encode())
            else:
                answer()
            first = False


def quiet(client):
    try:
        serve(client)
    except OSError:
        pass


def listen(server):
    while True:
        try:
            client, _ = server.accept()
        except OSError:
            return
        threading.Thread(target=quiet, args=(client,), daemon=True).start()


with tempfile.TemporaryDirectory(prefix="swiscord-http-") as temp:
    temp = Path(temp)
    for name, text in STUBS.items():
        (temp / name).parent.mkdir(parents=True, exist_ok=True)
        (temp / name).write_text(text)
    # Next to its header it would find the real secure layer first.
    (temp / "swiscord/discord_session.hpp").write_text((ROOT / "include/swiscord/discord_session.hpp").read_text(encoding="utf-8"), encoding="utf-8")
    (temp / "test.cpp").write_text("#include <algorithm>\n#include <cstring>\n" + CHECKS, encoding="utf-8")
    binary, parser = temp / "http", ROOT / "third_party/http-parser"
    parser_h = ROOT / "third_party/http-parser"
    subprocess.run(["gcc", "-O1", "-I" + str(parser_h), "-c", str(parser / "http_parser.c"), "-o", str(temp / "parser.o")], check=True)
    subprocess.run(["g++", "-std=gnu++20", "-O1", "-Wall", "-D_GNU_SOURCE", "-fsanitize=address,undefined", "-I" + str(temp), "-I" + str(ROOT / "include"),
                    "-I" + str(ROOT / "third_party/sleepy-discord/include"), "-I" + str(parser_h), str(temp / "test.cpp"),
                    str(ROOT / "core/src/discord_session.cpp"), str(ROOT / "core/src/zlib_wrapper.cpp"), str(temp / "parser.o"),
                    "-lz", "-pthread", "-o", str(binary)], check=True)
    server = socket.create_server(("127.0.0.1", 0))
    threading.Thread(target=listen, args=(server,), daemon=True).start()
    subprocess.run([str(binary), str(server.getsockname()[1])], check=True, timeout=60)
    server.close()
