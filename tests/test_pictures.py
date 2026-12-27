#!/usr/bin/env python3
"""Pictures of the chat: how many are asked, and how much memory they take.

Run with: python3 tests/test_pictures.py
"""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STUBS = {
    "switch.h": "#pragma once\n#include <chrono>\n#include <cstdint>\n#include <thread>\n"
                "inline uint64_t armGetSystemTick() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }\n"
                "inline uint64_t armTicksToNs(uint64_t t) { return t; }\n"
                "inline void svcSleepThread(int64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns / 20)); }\n",
    "common/logger.hpp": "#pragma once\nnamespace Logger { inline void write(const char *, ...) {} }\n",
    "common/loop_thread.hpp": r'''#pragma once
#include <atomic>
#include <functional>
#include <thread>
template <typename A> class LoopThread {
  A _arg; std::function<void(A)> _run; std::atomic<bool> _on{false}; std::thread _thread;
 public:
  LoopThread(A arg, std::function<void(A)> run, size_t, bool, int) : _arg(arg), _run(std::move(run)) {}
  ~LoopThread() { _on = false; if (_thread.joinable()) _thread.join(); }
  void start() { _on = true; _thread = std::thread([this] { while (_on) _run(_arg); }); }
};
''',
    "swiscord/discord_session.hpp": r'''#pragma once
#include <atomic>
#include <string>
#include <vector>
namespace SleepyDiscord { enum RequestMethod { Get }; struct HeaderPair { std::string name, value; }; constexpr int GENERAL_ERROR = 0; struct Response { int statusCode = 0; std::string text; }; }
struct DiscordSession { std::string url, range; size_t most = 0; const std::atomic<bool> *stop = nullptr; void setStop(const std::atomic<bool> *s) { stop = s; } void setHeader(const std::vector<SleepyDiscord::HeaderPair> &h) { for (const auto &x : h) if (x.name == "Range") range = x.value; } void setUrl(const std::string &u) { url = u; } void setPicture(size_t m) { most = m; } SleepyDiscord::Response request(SleepyDiscord::RequestMethod); };
''',
}
CHECKS = r'''
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <new>
#include <set>
#define private public
#include <pictures.hpp>
#include <gif.hpp>
#undef private
#include <swiscord/discord_session.hpp>
#include <switch.h>
using namespace Discord;

std::mutex mutex; std::vector<std::string> urls; std::atomic<int> now_open{0}, most_open{0}, delay{3}, status{200}; std::atomic<bool> no_memory{false}; std::atomic<int> rare{0};
SleepyDiscord::Response DiscordSession::request(SleepyDiscord::RequestMethod) {
  most_open = std::max<int>(most_open, ++now_open);
  std::this_thread::sleep_for(std::chrono::milliseconds(delay));
  std::scoped_lock lock(mutex); urls.push_back(url); --now_open; assert(stop && most && most <= 512 * 1024);
  if (url.find("klipy") != std::string::npos) { assert(range == "bytes=0-24575"); return {status == 200 ? 206 : int(status), url}; } assert(range.empty());
  return {status, url};
}
Pictures *watched = nullptr;
// The file is its own address: as large as it was asked.
bool Discord::decode_jpeg(const std::string &data, int w, int h, Photograph &out) {
  if (no_memory) throw std::bad_alloc();
  if (data == "small copy") { assert(w >= 320 && h >= 180); out.width = 320; out.height = 180; out.pixels.resize(320 * 180); return true; }
  const size_t at = data.find("format=jpeg&width="); if (at == std::string::npos) return false;
  assert(sscanf(data.c_str() + at, "format=jpeg&width=%d&height=%d", &out.width, &out.height) == 2 && w >= out.width + 8 && h >= out.height + 8 && w <= out.width + 10 && h - h % 2 <= out.height + 10);
  if (out.width == rare) return false;
  if (watched) { std::scoped_lock lock(watched->_mutex); assert(watched->_bytes + size_t(out.width) * out.height * 2 <= watched->_max_bytes); }  // there is a place for it already
  out.pixels.resize(size_t(out.width) * out.height); return true;
}
bool Discord::decode_gif(const std::string &data, int w, int h, Photograph &out) { if (no_memory) throw std::bad_alloc(); assert(w == 480 && h == 480 && data.find("klipy") != std::string::npos); out.width = 220; out.height = 124; out.pixels.resize(220 * 124); return true; }
Photograph Discord::shrink(Photograph source, int width, int height) { source.width = width; source.height = height; source.pixels.resize(size_t(width) * height); return source; }
std::string Discord::jpeg_kind(const std::string &) { return "SOF2"; }
Pixels Discord::decode_png(const std::string &) { Pixels p; p.size = 64; p.rgba.resize(64 * 64 * 4); return p; }
Pixels Discord::resize(const Pixels &, int size) { Pixels p; p.size = size; p.rgba.resize(size_t(size) * size * 4); return p; }

struct Shelf {
  std::map<std::string, std::string> items; std::atomic<int> asked{0};
  PictureShelf make() {
    return {[this](const std::string &key, std::string &data) { std::scoped_lock lock(mutex); const auto it = items.find(key); if (it == items.end()) return false; data = it->second; return true; },
            [this](const std::string &key, const std::string &data) { assert(key.size() < 96); std::scoped_lock lock(mutex); items[key] = data; },
            [this](int64_t message, int index) { ++asked; return message == 666 ? std::string() : "https://media.discordapp.net/" + std::to_string(message) + "/" + std::to_string(index) + (message % 3 == 0 ? "" : message % 3 == 1 ? "?ex=1&" : "?ex=1"); }};
  }
};
size_t downloads() { std::scoped_lock lock(mutex); return urls.size(); }
void wait(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
constexpr size_t limit = 480 * 1024;
// What is on screen adds up, and never more than allowed.
void check(Pictures &p) {
  std::scoped_lock lock(p._mutex); size_t all = 0; for (const auto &e : p._entries) all += e.second.bytes();
  assert(all == p._bytes && p._bytes <= p._max_bytes);
}
Photo photo(int64_t message) { return {message, 0, 260, 146}; }

int main() {
  Shelf shelf;
  {
    Pictures p(1, 64, 52, limit, shelf.make()); watched = &p;
    const auto screen = [&](int64_t first, int count = 3) { p.frame(); int here = 0; for (int i = 0; i < count; ++i) here += p.get(photo(first + i)) != nullptr; check(p); return here; };
    const auto settle = [&](int64_t first, int count = 3) { for (int i = 0; i < 400; ++i) { if (screen(first, count) == count) return true; wait(2); } return false; };
    // A slow walk through a long chat: all are seen, few are kept.
    for (int64_t m = 1; m <= 60; m += 2) assert(settle(m));
    assert(p._bytes > 300 * 1024 && downloads() == 61 && most_open == 1);
    { std::set<std::string> once(urls.begin(), urls.end()); assert(once.size() == urls.size()); }
    assert(urls[0].find("format=jpeg&width=260&height=146") != std::string::npos);
    for (const auto &u : urls) { assert(u.find("??") == std::string::npos && u.find("&&") == std::string::npos && u.find("?&") == std::string::npos); assert(u.find("1?ex=1format") == std::string::npos && u.find("0format") == std::string::npos); }
    // Back up: from the memory of the module, without the network.
    const int asked = shelf.asked; for (int64_t m = 57; m > 0; m -= 4) assert(settle(m));
    assert(downloads() == 61 && shelf.asked == asked);
    // A quick one: what only passes by is not downloaded.
    delay = 150; for (int64_t m = 1000; m < 1100; ++m) { screen(m); wait(1); }
    assert(settle(1100)); const size_t quick = downloads() - 61; printf("%zu of 103 downloaded in a quick scroll\n", quick); fflush(stdout); assert(quick < 40); delay = 3;
    // Icons share the same memory, and go first.
    for (int i = 1; i <= 60; ++i) { p.frame(); p.get(Picture{Picture::Kind::User, i, "abc"}); for (int k = 0; k < 3; ++k) p.get(photo(2000 + k)); check(p); wait(5); }
    assert(settle(2000));
    // No memory left in the program: nothing new begins, the rest goes away.
    wait(20); const size_t before = downloads(); for (int i = 0; i < 80; ++i) { p.frame(false); p.get(photo(2000)); p.get(photo(3000)); wait(1); }
    assert(downloads() == before && p.get(photo(2000)) && !p.get(photo(3000))); { std::scoped_lock lock(p._mutex); assert(p._bytes < 200 * 1024 + 60 * 52 * 52 * 4); }
    assert(settle(3000, 1));
    // More on screen than there is room for: it does not go round in circles.
    // The icons of a moment ago keep their place for two seconds, then leave it.
    const size_t start = downloads(); for (int i = 0; i < 60; ++i) { screen(4000, 9); wait(5); }
    for (int i = 0; i < 600 && screen(4000, 9) < int(limit / (260 * 146 * 2)); ++i) wait(5);
    // Those without a place are not even asked.
    assert(screen(4000, 9) == int(limit / (260 * 146 * 2)) && downloads() - start == limit / (260 * 146 * 2));
    // Refused or unknown: tried again later, not at every frame.
    status = 404; const size_t bad = downloads(); for (int i = 0; i < 60; ++i) { p.frame(); p.get(photo(5000)); p.get(photo(666)); wait(2); } assert(downloads() == bad + 1); status = 200;
    // Memory ends while one is opened: nothing breaks, and it comes later.
    no_memory = true; for (int i = 0; i < 60; ++i) { p.frame(); p.get(photo(5500)); wait(2); }
    { std::scoped_lock lock(p._mutex); const auto &e = p._entries.at("chat/5500/0/260x146"); assert(!e.queued && !e.failures && e.tight && e.retry_at && p._bytes < limit / 2); p._entries.at("chat/5500/0/260x146").retry_at = 0; }
    no_memory = false; assert(settle(5500, 1));
    // One as large as the screen, next to the small one.
    { const Photo large{5500, 0, 400, 450}; for (int i = 0; i < 500 && !p.get(large); ++i) { p.frame(); p.get(photo(5500)); check(p); wait(10); } assert(p.get(large) && p.get(photo(5500))); }
    // Opened from a chat that takes all the place there is: at the next look, not seconds later.
    { for (int i = 0; i < 600 && screen(4000, 6) < 6; ++i) wait(5); assert(screen(4000, 6) == 6); const Photo large{4001, 0, 400, 450}; const auto start = std::chrono::steady_clock::now();
      while (!p.get(large)) { p.frame(); p.get(large); check(p); wait(5); } assert(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(900)); }
    // As large as it was sent, and of a kind that we do not open: a little smaller.
    { rare = 260; const size_t first = downloads(); assert(settle(6000, 1)); assert(downloads() == first + 2 && p.get(photo(6000))->width == 258); rare = 0; }
    // Two sizes of the same picture are two pictures.
    p.frame(); p.get(Photo{1, 0, 100, 50}); wait(60); p.frame(); { const auto small = p.get(Photo{1, 0, 100, 50}); assert(small && small->width == 100); }
    assert(!p.get(Photo{}) && !p.get(Photo{5, 0, 0, 9})); puts(p.report().c_str()); assert(p.report().find("Chat pictures: ") == 0);
    // The screenshots of the console: their small copies, never the network, and nothing is kept twice.
    { const std::string name(50, '7'); shelf.items["album/" + name] = "small copy"; const size_t kept = shelf.items.size(), before = downloads(); const Photo one{4052244, 0, 204, 114, name}, none{4052246, 0, 204, 114, std::string(50, '8')};
      for (int i = 0; i < 500 && !p.get(one); ++i) { p.frame(); check(p); wait(2); } const auto here = p.get(one); assert(here && here->width == 204 && here->pixels.size() == 204 * 114);
      for (int i = 0; i < 60; ++i) { p.frame(); p.get(one); assert(!p.get(none)); wait(1); } assert(downloads() == before && shelf.items.size() == kept); { std::scoped_lock lock(p._mutex); assert(p._entries.at("album/" + none.screenshot + "/204x114").failures == 1); } }
    // The GIFs of a search: only their beginning, one at a time from the top, and nothing is kept in the module.
    { const auto one = [](int i, int w = 206) { return Photo{i * 7 + 1, 0, w, 116, "", "https://static.klipy.com/ii/" + std::to_string(i) + ".gif"}; }; const size_t kept = shelf.items.size(), before = downloads();
      const auto all = [&] { p.frame(); int here = 0; for (int i = 0; i < 6; ++i) here += p.get(one(i)) != nullptr; check(p); return here; }; for (int i = 0; i < 500 && all() < 6; ++i) wait(2); assert(all() == 6 && p.get(one(3))->width == 206 && p.get(one(3))->pixels.size() == 206 * 116);
      assert(downloads() == before + 6 && shelf.items.size() == kept && most_open == 1); for (int i = 1; i < 6; ++i) assert(urls[before + i].find("/" + std::to_string(i) + ".gif") != std::string::npos);
      status = 404; for (int i = 0; i < 60; ++i) { p.frame(); p.get(one(50)); wait(1); } assert(downloads() == before + 7); status = 200;
      no_memory = true; for (int i = 0; i < 60; ++i) { p.frame(); p.get(one(51)); wait(1); } no_memory = false; { std::scoped_lock lock(p._mutex); for (auto &e : p._entries) e.second.retry_at = 0; } for (int i = 0; i < 500 && !p.get(one(51)); ++i) { p.frame(); wait(2); } assert(p.get(one(51))); }
    // Closed while one is arriving. What the screen still holds stays good.
    delay = 50; p.frame(); p.get(photo(7000)); wait(10); watched = nullptr;
  }
  // Many threads, as in the app, while the screen runs.
  delay = 1; { Pictures p(3, 128, 128, 4 * limit, shelf.make()); for (int i = 0; i < 400; ++i) { p.frame(i % 50 != 0); for (int k = 0; k < 8; ++k) p.get(photo(8000 + i / 4 + k)); p.get(Picture{Picture::Kind::Server, i % 90 + 1, "x"}); check(p); wait(1); } }
  puts("Pictures: memory, order and network tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-pictures-") as temp:
    temp = Path(temp)
    for name, text in STUBS.items():
        (temp / name).parent.mkdir(parents=True, exist_ok=True)
        (temp / name).write_text(text)
    (temp / "main.cpp").write_text(CHECKS)
    subprocess.run(["g++", "-std=gnu++20", "-O1", "-Wall", "-fsanitize=address,undefined", "-I" + str(temp), "-I" + str(ROOT / "ui/src"),
                    "-I" + str(ROOT / "include"), str(temp / "main.cpp"), str(ROOT / "ui/src/pictures.cpp"), "-pthread", "-o", str(temp / "pictures")], check=True)
    subprocess.run([str(temp / "pictures")], check=True)
