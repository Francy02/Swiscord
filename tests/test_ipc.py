"""The link between app and background module, end to end on the host.

libnx's own client code talks to our service through a small imitation of the
kernel: messages are copied from one thread to the other, buffers are shared.
Needs libnx's headers (DEVKITPRO).
"""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIBNX = next(p for p in (Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")) / "libnx/include/switch",
                         Path("C:/devkitPro/libnx/include/switch")) if p.is_dir())

STUBS = {
    "switch/arm/tls.h": "#pragma once\n#include \"../types.h\"\nextern thread_local unsigned char fake_tls[0x200];\n"
                        "static inline void *armGetTls(void) { return fake_tls; }\n",
    "switch/kernel/svc.h": r'''#pragma once
#include "../types.h"
#include "../result.h"
Result svcSendSyncRequest(Handle);
Result svcCloseHandle(Handle);
Result svcWaitSynchronization(s32 *, const Handle *, s32, u64);
Result svcAcceptSession(Handle *, Handle);
Result svcReplyAndReceive(s32 *, const Handle *, s32, Handle, u64);
#define CUR_THREAD_HANDLE 0xFFFF8000
''',
    "switch.h": r'''#pragma once
#include <functional>
#include <cstring>
#include <memory>
#include <thread>
#include "switch/types.h"
#include "switch/result.h"
#include "switch/arm/tls.h"
#include "switch/kernel/svc.h"
#include "switch/sf/hipc.h"
#include "switch/sf/cmif.h"
#include "switch/sf/service.h"
typedef struct { char name[8]; } SmServiceName;
inline SmServiceName smEncodeName(const char *n) { SmServiceName s{}; strncpy(s.name, n, 8); return s; }
Result smRegisterService(Handle *, SmServiceName, bool, s32);
Result smUnregisterService(SmServiceName);
Result smGetService(Service *, const char *);
Result ask_sm(int command, SmServiceName name, u8 *there);
#define smGetServiceSessionTipc() nullptr
#define tipcDispatchInOut(session, command, in, out) ask_sm(command, in, &(out))
struct FakeThread { std::thread t; void (*f)(void *); void *a; };
typedef std::shared_ptr<FakeThread> Thread;
inline Result threadCreate(Thread *t, void (*f)(void *), void *a, void *, size_t, int, int) { *t = std::make_shared<FakeThread>(); (*t)->f = f; (*t)->a = a; return 0; }
inline Result threadStart(Thread *t) { auto *p = t->get(); p->t = std::thread([p] { p->f(p->a); }); return 0; }
inline Result threadWaitForExit(Thread *t) { (*t)->t.join(); return 0; }
inline Result threadClose(Thread *) { return 0; }
''',
    "common/logger.hpp": "#pragma once\n#include <atomic>\nnamespace Logger { extern std::atomic<int> lines; inline void write(const char *, ...) { ++lines; } }\n",
    "malloc.h": "#pragma once\nstruct mallinfo { long uordblks; }; extern long fake_used; static inline struct mallinfo fake_mallinfo() { return {fake_used}; }\n"
                "#define mallinfo() fake_mallinfo()\n",
    "swiscord/phone_sign_in.hpp": '''#pragma once
#include <common/ipc_structures.hpp>
#include <atomic>
struct PhoneSignIn { std::atomic<int> asked{0}; void ask(IPCStruct::PhoneSignIn &out) { ++asked; out = {}; out.step = IPCStruct::PhoneStep::Scanned; IPCStruct::copy_text(out.link, sizeof(out.link), "https://discord.com/ra/x"); IPCStruct::copy_text(out.name, sizeof(out.name), "marco"); } };
''',
    "swiscord/swiscord_client.hpp": r'''#pragma once
#include <common/ipc_structures.hpp>
#include <common/logger.hpp>
#include <atomic>
#include <string>
#include <vector>
struct SwiscordClient {
  std::string log; std::atomic<int> inside{0}; int slow_ms = 0;
  std::vector<IPCStruct::DiscordServer> servers; std::vector<IPCStruct::DiscordChannel> channels;
  struct Settings { std::string *log;
    void setMicrophoneGain(float v) { *log += "gain" + std::to_string(int(v * 10)) + ";"; }
    void setMicrophoneThreshold(float v) { *log += "threshold" + std::to_string(int(v * 100)) + ";"; }
    void setOutputVolume(float v) { *log += "volume" + std::to_string(int(v * 10)) + ";"; } } settings{&log};
  Settings &getSettings() { return settings; }
  bool setLoginCredentials(const std::string &e, const std::string &p, bool *two, std::string *error) { log += "login " + e + "/" + p + ";"; *two = p == "due"; *error = std::string(500, 'e'); return p == "ok"; }
  bool submit2faTicket(const std::string &c, std::string *error) { *error = "no"; return c == "123456"; }
  void startConnection() { log += "start;"; } void logout() { log += "logout;"; }
  void fillSnapshot(int64_t server, IPCStruct::Snapshot &s);
  const std::vector<IPCStruct::DiscordServer> &getCachedServers() { return servers; }
  const std::vector<IPCStruct::DiscordChannel> &getCachedChannels(int64_t s) { static std::vector<IPCStruct::DiscordChannel> none; return s == 50 ? channels : none; }
  void joinVoiceChannel(int64_t s, int64_t c) { log += "join " + std::to_string(s) + "/" + std::to_string(c) + ";"; } void disconnectVoiceChannel() { log += "leave;"; }
  void callPrivateChat(int64_t c) { log += "call " + std::to_string(c) + ";"; } void declineCall(int64_t c) { log += "decline " + std::to_string(c) + ";"; } void lookForCall(int64_t c) { log += "look " + std::to_string(c) + ";"; }
  void setSelfVoiceMode(const IPCStruct::SelfVoiceMode &m) { log += std::string("mode") + (m.muted ? "1" : "0") + (m.deafened ? "1" : "0") + ";"; }
  void setGoLive(bool on) { log += on ? "live1;" : "live0;"; } void setVoiceUserMultiplier(int64_t u, float m) { log += "user" + std::to_string(u) + "=" + std::to_string(int(m * 10)) + ";"; }
  void setOptions(const IPCStruct::Options &o) { log += std::string("options") + (o.notices ? "1" : "0") + (o.sounds ? "1" : "0") + (o.chats ? "1" : "0") + ";"; }
  std::string authorization() const { return "key"; } struct Id { int64_t number() const { return 77; } }; Id getID() const { return {}; }
};
''',
}

KERNEL = r'''
#include <switch.h>
#undef NDEBUG
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <common/ipc_client.hpp>
#include "ipc_server.hpp"
#include "module_memory.hpp"
thread_local unsigned char fake_tls[0x200];
std::atomic<int> Logger::lines{0}; long fake_used = 0; size_t ModuleMemory::limit() { return most; }
// ---- the kernel
struct Session { bool asked = false, answered = false, client = true, server = true; unsigned char message[0x100]; Handle client_handle, server_handle; };
std::mutex kernel; std::condition_variable news; std::map<Handle, std::shared_ptr<Session>> ends; std::vector<std::shared_ptr<Session>> door; Handle next_handle = 100, port = 0; std::string port_name; int refused = 0;
Result svcSendSyncRequest(Handle h) {
  std::unique_lock lock(kernel); auto s = ends.at(h); assert(s->client_handle == h);
  if (!s->server) return KERNELRESULT(ConnectionClosed);
  memcpy(s->message, fake_tls, 0x100); s->asked = true; s->answered = false; news.notify_all();
  news.wait(lock, [&] { return s->answered || !s->server; });
  if (!s->answered) return KERNELRESULT(ConnectionClosed);
  memcpy(fake_tls, s->message, 0x100); return 0;
}
Result svcCloseHandle(Handle h) { std::scoped_lock lock(kernel); if (h == port) { port = 0; return 0; } auto s = ends.at(h); (h == s->client_handle ? s->client : s->server) = false; ends.erase(h); news.notify_all(); return 0; }
static bool ready(Handle h) { if (h == port) return !door.empty(); auto &s = ends.at(h); assert(h == s->server_handle); return s->asked || !s->client; }
Result svcWaitSynchronization(s32 *index, const Handle *handles, s32 count, u64 timeout) {
  std::unique_lock lock(kernel); const auto find = [&] { for (s32 i = 0; i < count; ++i) if (ready(handles[i])) { *index = i; return true; } return false; };
  return news.wait_for(lock, std::chrono::nanoseconds(std::min<u64>(timeout, 20000000)), find) ? 0 : KERNELRESULT(TimedOut);
}
Result svcAcceptSession(Handle *out, Handle p) { std::scoped_lock lock(kernel); assert(p == port && !door.empty()); auto s = door.front(); door.erase(door.begin()); *out = s->server_handle = next_handle++; ends[*out] = s; return 0; }
Result svcReplyAndReceive(s32 *index, const Handle *handles, s32 count, Handle reply, u64 timeout) {
  std::unique_lock lock(kernel);
  if (reply) { auto s = ends.at(reply); if (!s->client) return KERNELRESULT(ConnectionClosed); memcpy(s->message, fake_tls, 0x100); s->answered = true; s->asked = false; news.notify_all(); }
  if (!count) { assert(timeout == 0); return KERNELRESULT(TimedOut); }
  assert(count == 1); assert(*(u64 *)fake_tls == 0); auto s = ends.at(handles[0]); news.wait(lock, [&] { return s->asked || !s->client; });
  *index = 0; if (!s->asked) return KERNELRESULT(ConnectionClosed); memcpy(fake_tls, s->message, 0x100); return 0;
}
bool atmosphere = true;
Result ask_sm(int command, SmServiceName, u8 *there) { assert(command == 65100); std::scoped_lock lock(kernel); if (!atmosphere) return MAKERESULT(10, 221); *there = port != 0; return 0; }
Result smRegisterService(Handle *out, SmServiceName name, bool light, s32 most) { if (port) return MAKERESULT(21, 4); assert(!light && most == (atmosphere ? 8 : 1)); *out = port = 1; port_name.assign(name.name, strnlen(name.name, 8));  /* 8 letters: no end mark */ return 0; }
Result smUnregisterService(SmServiceName) { port_name.clear(); return 0; }
Result smGetService(Service *out, const char *name) {
  auto s = std::make_shared<Session>(); Handle h; { std::scoped_lock lock(kernel); assert(port_name == name); h = s->client_handle = next_handle++; ends[h] = s; door.push_back(s); news.notify_all(); }
  serviceCreate(out, h); return 0;  // asks the size of the pointer buffer
}
void SwiscordClient::fillSnapshot(int64_t server, IPCStruct::Snapshot &s) {
  if (server == 666) throw std::runtime_error("never seen");
  assert(++inside == 1); if (slow_ms) std::this_thread::sleep_for(std::chrono::milliseconds(slow_ms));
  const auto *bytes = reinterpret_cast<const unsigned char *>(&s); for (size_t i = 0; i < sizeof(s); ++i) assert(!bytes[i]);
  s.valid = true; s.members.size = 3; s.voice.channel.id = server; s.output_volume = 1.5f; s.options = {true, false, true}; --inside;
  memset(fake_tls, 0xEE, sizeof(fake_tls));  // requests of its own
}
int main() {
  SwiscordClient client; std::mutex client_mutex; std::vector<std::string> asked;
  ChatService chat([&](const std::string &, const char *m, const std::string &p, const std::string &) { asked.push_back(std::string(m) + " " + p); return ChatService::Reply{200, asked.size() == 1 ? R"([{"id":"9","type":0,"content":"","author":{"id":"5","username":"m"},"attachments":[{"content_type":"image/png","width":8,"height":8,"proxy_url":"https://media.discordapp.net/a.png?x=1"}]}])" : "[]"}; }, [] { return int64_t(1000); });
  PictureStore pictures(1536 * 1024);
  struct Shots : AlbumPlace {
    bool list(const std::string &folder, const Each &each) override { if (folder == "/") each("2026", true, 0); else if (folder == "/2026") each("12", true, 0); else if (folder == "/2026/12") each("27", true, 0);
      else for (int i = 0; i < 60; ++i) { char name[64]; snprintf(name, sizeof(name), "20261227101010%02d-0585E865DFB68B5298F19360A730EDB3.jpg", i); each(name, false, 9); } return true; }
    std::unique_ptr<AlbumFile> open(const std::string &) override { return nullptr; }
  };
  Album album([](int place) -> std::shared_ptr<AlbumPlace> { return place ? nullptr : std::make_shared<Shots>(); });
  std::string gif_path, gif_key; GifSearch gifs([&](const std::string &key, const char *, const std::string &path, const std::string &) { gif_key = key; gif_path = path;
    return ChatService::Reply{200, R"([{"url":"https://klipy.com/gifs/a","src":"https://static.klipy.com/a.gif","width":220,"height":100}])"}; }, [] { return int64_t(5000); });
  for (int i = 0; i < 30; ++i) client.servers.push_back(IPCStruct::create_discord_server("Server " + std::to_string(i), 1000 + i));
  for (int i = 0; i < 230; ++i) client.channels.push_back(IPCStruct::create_discord_channel("Canale " + std::to_string(i), 50, i + 1, IPCStruct::DiscordChannelType::SERVER_VOICE));
  {
    PhoneSignIn phone;
    std::atomic<int> given{0}, launched{0}; std::atomic<bool> running{true}; std::atomic<u64> time{1000};
    IPCServer server(client, client_mutex, chat, pictures, album, gifs, phone, {[&] { ++given; }, [&] { return running.load(); }, [&] { ++launched; }, [&] { return time.load(); }});
    const auto moment = [] { std::this_thread::sleep_for(std::chrono::milliseconds(80)); };
    auto app = std::make_unique<IPCClient>();
    auto r = app->attemptLogin(IPCStruct::create_login("a@b.it", "ok")); assert(r.success && !r.has2fa && strnlen(r.error_message, sizeof(r.error_message)) < sizeof(r.error_message));
    r = app->attemptLogin(IPCStruct::create_login("a", "due")); assert(!r.success && r.has2fa); assert(app->submit2faTicket("123456").success); r = app->submit2faTicket("1"); assert(!r.success && r.has2fa && !strcmp(r.error_message, "no"));
    assert(client.log == "login a@b.it/ok;login a/due;"); client.log.clear();
    app->startConnection(); app->joinVoiceChannel(50, 7); app->setSelfVoiceMode({true, false}); app->setGoLive(true); app->setGoLive(false); app->setVoiceUserMultiplier(5, 1.5f);
    app->setMicrophoneAmplifier(2); app->setMicrophoneThreshold(0.5f); app->setGlobalAudioVolume(0.5f); app->setOptions({true, false, true}); app->disconnectVoiceChannel(); app->callPrivateChat(501); app->declineCall(502); app->logout();
    assert(client.log == "start;join 50/7;mode10;live1;live0;user5=15;gain20;threshold50;volume5;options101;leave;call 501;decline 502;logout;");
    const auto s = app->getSnapshot(50); assert(s.valid && s.members.size == 3 && s.voice.channel.id == 50 && s.output_volume == 1.5f && s.options.chats && !s.options.sounds);
    const auto servers = app->getServers(); assert(servers.size() == std::min<size_t>(30, std::size(IPCStruct::DiscordServers{}.items)) && servers[29].id == 1029 && !strcmp(servers[0].name, "Server 0"));
    const auto channels = app->getChannels(50); assert(channels.size() == 230 && channels[229].id == 230 && channels[100].id == 101 && app->getChannels(51).empty());
    // Chat and pictures.
    app->openChat(50, 7); assert(chat.active()); while (chat.step()) {} assert(asked.size() == 1 && asked[0].find("channels/7/messages") != std::string::npos);
    auto page = std::make_unique<IPCStruct::ChatPage>(); app->getChat({0, 0}, *page); assert(page->valid && page->channelId == 7 && page->loaded && page->items[0].picture_count == 1);
    assert(app->getChatPicture(9, 0) == "https://media.discordapp.net/a.png?x=1" && app->getChatPicture(9, 1).empty() && app->getChatPicture(8, 0).empty());
    assert(client.log.find("look") == std::string::npos); app->openChat(IPCStruct::direct_messages, 7); while (chat.step()) {} assert(client.log.find("look 7;") != std::string::npos);
    app->sendChat(7, "ciao"); while (chat.step()) {} assert(asked.back() == "POST channels/7/messages"); app->loadOlderChat(); app->openChat(0, 0); assert(!chat.active());
    // The album: a page, the next one, and a screenshot in the chat. It has a name of its own among the pictures.
    { auto shots = std::make_unique<IPCStruct::ScreenshotPage>(); app->getScreenshots("", *shots); assert(shots->readable && shots->more && shots->size == 48 && !strncmp(shots->items[0].id, "02026122710101059-", 18));
      app->getScreenshots(shots->items[47].id, *shots); assert(shots->size == 12 && !shots->more && !strncmp(shots->items[11].id, "02026122710101000-", 18)); app->getScreenshots("../x", *shots); assert(!shots->size && !shots->readable);
      std::string none; assert(!app->loadPicture(std::string("album/") + "x", none));
      app->openChat(50, 7); while (chat.step()) {} app->sendChat(7, "", "0x"); const size_t before = asked.size(); while (chat.step()) {} auto after = std::make_unique<IPCStruct::ChatPage>(); app->getChat({0, 0}, *after); assert(after->failed == 1 && after->error[0] && asked.size() == before); app->openChat(0, 0); }
    // The GIFs: the words arrive whole, the answer says whose it is.
    { auto found = std::make_unique<IPCStruct::GifPage>(); app->searchGifs(7, true, std::string(300, 'b')); app->getGifs(*found); assert(found->serial == 7 && !found->loaded); assert(gifs.step() && gif_key == "key" && gif_path.find("&q=" + std::string(100, 'b')) == gif_path.size() - 103);
      app->getGifs(*found); assert(found->serial == 7 && found->loaded && found->size == 1 && !strcmp(found->items[0].link, "https://klipy.com/gifs/a") && found->items[0].width == 220); app->searchGifs(0, false, ""); assert(!gifs.step()); app->getGifs(*found); assert(!found->loaded && !found->size); }
    std::string data; assert(!app->loadPicture("a/64", data)); std::string big(IPCStruct::max_picture_bytes, 'x'); big[5] = 0; app->savePicture("a/64", big); assert(app->loadPicture("a/64", data) && data == big);
    app->savePicture("b/64", big + "x"); assert(!app->loadPicture("b/64", data)); fake_used = 0xB80000; app->savePicture("c/64", "y"); assert(!app->loadPicture("c/64", data)); fake_used = 0;
    // A program of another version: refused, and nothing else breaks.
    { Service raw; assert(!smGetService(&raw, SERVICE_NAME)); char small[2] = {}; const int before = Logger::lines;
      assert(serviceDispatch(&raw, 999)); assert(serviceDispatch(&raw, (u32)Command::GetSnapshot));
      assert(serviceDispatch(&raw, (u32)Command::SetVoiceUserMultiplier, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In}, .buffers = {{small, 2}}));
      assert(serviceDispatch(&raw, (u32)Command::GetServers, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out}, .buffers = {{small, 2}}));
      assert(Logger::lines > before); assert(!serviceDispatch(&raw, (u32)Command::StartConnection)); serviceClose(&raw); }
    // App and panel together while the network keeps the client busy: the chat does not wait.
    client.slow_ms = 300; { std::vector<std::thread> all; std::atomic<int> good{0};
      std::thread busy([&] { IPCClient one; good += one.getSnapshot(1).valid; }); std::this_thread::sleep_for(std::chrono::milliseconds(50)); busy.join(); client.slow_ms = 0;
      for (int t = 0; t < 6; ++t) all.emplace_back([&, t] { IPCClient one; for (int i = 0; i < 200; ++i) { const auto x = one.getSnapshot(t * 1000 + i); good += x.valid && x.voice.channel.id == t * 1000 + i; std::string d; good += one.loadPicture("a/64", d) && d == big; } });
      for (auto &t : all) { t.join(); } assert(good == 1 + 6 * 400); }
    // All the places are taken, seven leave at once and seven more arrive.
    { std::vector<std::unique_ptr<IPCClient>> seven; const auto fill = [&] { while (seven.size() < 7) seven.push_back(std::make_unique<IPCClient>()); };
      fill(); for (auto &one : seven) { assert(one->getSnapshot(1).valid); }
      client.slow_ms = 200; std::thread busy([&] { app->getSnapshot(1); }); std::this_thread::sleep_for(std::chrono::milliseconds(60)); seven.clear(); fill(); busy.join(); client.slow_ms = 0;
      for (auto &one : seven) { assert(one->getSnapshot(5).valid); } }
    // The panel closes well: nothing to do. It disappears: the buttons go back to
    // the game at once, and Ultrahand starts again when its program is gone.
    { auto panel = std::make_unique<IPCClient>(); panel->holdButtons(true); { IPCClient other; assert(other.getSnapshot(1).valid); } panel->holdButtons(false); panel.reset(); moment(); assert(!given && !launched);
      panel = std::make_unique<IPCClient>(); panel->holdButtons(true); assert(panel->getSnapshot(1).valid && app->getSnapshot(1).valid); moment(); assert(!given); panel.reset(); moment(); assert(given == 1 && !launched);
      time = 3000; moment(); assert(!launched); running = false; time = 3200; moment(); assert(!launched); time = 4000; moment(); assert(launched == 1 && given == 1); time = 90000; moment(); assert(launched == 1);
      // Only the panel broke, not the loader: after a while it is left alone.
      running = true; panel = std::make_unique<IPCClient>(); panel->holdButtons(true); panel.reset(); moment(); assert(given == 2); time = 200000; moment(); running = false; time = 300000; moment(); assert(launched == 1); }
    // They come and go, more than eight times.
    for (int i = 0; i < 50; ++i) { IPCClient one; assert(one.getSnapshot(i).valid); }
    assert(app->getSnapshot(3).valid);
  }
  assert(port_name.empty() && port == 0);
  // Without the module nobody waits, whatever the system can answer. When it
  // starts, or starts again, the same program goes on.
  { IPCClient early; for (const bool modern : {true, false}) { atmosphere = modern;
      const int before = Logger::lines; for (int i = 0; i < 5; ++i) { assert(!early.getSnapshot(1).valid && early.getServers().empty()); } assert(Logger::lines == before + 1 && port == 0);
      for (int again = 0; again < 2; ++again) { atmosphere = true; PhoneSignIn phone; IPCServer server(client, client_mutex, chat, pictures, album, gifs, phone, {}); atmosphere = modern;
        if (again) assert(!early.getSnapshot(4).valid);  // it learns now that the other one is gone
        assert(early.getSnapshot(4).valid && early.getServers().size() == 30);
        assert(!early.getSnapshot(666).valid && early.getSnapshot(5).valid); }
      assert(!early.getSnapshot(1).valid && port == 0); } }
  puts("IPC: every command, wrong sizes and many programs at once passed"); return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-ipc-") as temp:
    temp = Path(temp)
    for name, text in STUBS.items():
        (temp / name).parent.mkdir(parents=True, exist_ok=True)
        (temp / name).write_text(text)
    (temp / "switch/sf").mkdir(parents=True, exist_ok=True)
    for name in ("types.h", "result.h", "sf/hipc.h", "sf/cmif.h", "sf/service.h"):
        text = (LIBNX / name).read_text(encoding="utf-8")
        if name == "types.h":  # the host has these already
            text = text.replace("typedef unsigned __int128 u128;", "typedef unsigned __int128 u128;")
        (temp / "switch" / name).write_text(text, encoding="utf-8")
    (temp / "ipc.cpp").write_text(KERNEL, encoding="utf-8")
    binary = temp / "ipc"
    subprocess.run(["g++", "-std=gnu++20", "-O1", "-Wall", "-Wno-missing-field-initializers", "-fsanitize=address,undefined",
                    "-D_GNU_SOURCE", "-I" + str(temp), "-I" + str(ROOT / "include"), "-I" + str(ROOT / "sysmodule/src"),
                    "-I" + str(ROOT / "third_party/sleepy-discord/include"), str(temp / "ipc.cpp"),
                    str(ROOT / "sysmodule/src/ipc_server.cpp"), str(ROOT / "common/src/ipc_client.cpp"),
                    str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-pthread", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=60)
