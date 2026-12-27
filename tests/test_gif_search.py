#!/usr/bin/env python3
"""The search of the GIFs in the background module: requests, answers, errors.

Run with: python3 tests/test_gif_search.py
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

source = r'''
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>
#include <swiscord/gif_search.hpp>

struct Asked { std::string authorization, method, path, body; };
std::vector<Asked> asked;
ChatService::Reply answer{200, "[]"};
std::function<void()> meanwhile;
int64_t now_ms = 1000000;

std::string gif(const std::string &link, const std::string &picture, const std::string &size = R"("width":220,"height":124)") {
  return R"({"id":"1","title":"","url":")" + link + R"(","src":")" + picture + R"(","gif_src":"x","preview":"y",)" + size + "}";
}
std::string list(int count) {
  std::string out = "[";
  for (int i = 0; i < count; ++i) out += (i ? "," : "") + gif("https://klipy.com/gifs/ciao-" + std::to_string(i), "https://static.klipy.com/ii/a/" + std::to_string(i) + ".gif");
  return out + "]";
}
IPCStruct::GifQuery query(uint32_t serial, const char *words, bool open = true) {
  IPCStruct::GifQuery q{}; q.serial = serial; q.open = open; IPCStruct::copy_text(q.words, sizeof(q.words), words); return q;
}

int main() {
  Language::use("it");
  GifSearch search([](const std::string &a, const char *m, const std::string &p, const std::string &b) { asked.push_back({a, m, p, b}); if (meanwhile) { auto run = std::move(meanwhile); meanwhile = nullptr; run(); } return answer; }, [] { return now_ms; });
  const auto page = [&] { static auto p = std::make_unique<IPCStruct::GifPage>(); *p = {}; search.fill(*p); return p.get(); };
  assert(!search.step() && !page()->loaded && !page()->serial);
  // The popular ones, then some words: one request each.
  answer = {200, list(50)};
  search.ask("key", query(5, "")); assert(!page()->loaded && page()->serial == 5 && search.step() && !search.step() && asked.size() == 1);
  assert(asked[0].authorization == "key" && asked[0].method == "GET" && asked[0].body.empty() && asked[0].path == "gifs/trending-gifs?provider=klipy&media_format=tinygif&locale=it");
  assert(page()->loaded && page()->size == IPCStruct::max_gifs && !page()->error[0] && !strcmp(page()->items[47].link, "https://klipy.com/gifs/ciao-47") && !strcmp(page()->items[0].picture, "https://static.klipy.com/ii/a/0.gif") && page()->items[0].width == 220 && page()->items[0].height == 124);
  answer = {200, "[]"}; search.ask("key", query(6, "sì & no?#=%/")); assert(!page()->loaded && !page()->size && search.step());
  assert(asked.back().path == "gifs/search?provider=klipy&media_format=tinygif&locale=it&q=s%C3%AC%20%26%20no%3F%23%3D%25%2F"); assert(page()->loaded && page()->serial == 6 && !page()->size && !page()->error[0]);
  { const std::string many(200, 'a'); search.ask("key", query(7, many.c_str())); search.step(); assert(asked.back().path.size() == strlen("gifs/search?provider=klipy&media_format=tinygif&locale=it&q=") + 100); }
  for (const auto &pair : std::vector<std::pair<const char *, const char *>>{{"en", "en-US"}, {"es", "es-ES"}, {"pt", "pt-BR"}, {"zh-Hans", "zh-CN"}, {"zh-Hant", "zh-TW"}, {"de", "de"}, {"ja", "ja"}}) {
    Language::use(pair.first); search.ask("key", query(8, "a")); search.step(); assert(asked.back().path.find(std::string("locale=") + pair.second + "&") != std::string::npos); }
  Language::use("it");
  // The token of a bot is not for this.
  search.ask("Bot abc", query(9, "a")); search.step(); assert(asked.back().authorization.empty());
  // Closed: nothing is asked. Closed or changed during a request: its answer is not for the new one.
  size_t before = asked.size(); search.ask("key", query(10, "a")); search.ask("key", query(0, "", false)); assert(!search.step() && asked.size() == before && !page()->loaded);
  answer = {200, list(3)}; search.ask("key", query(11, "a")); meanwhile = [&] { search.ask("key", query(12, "b")); }; assert(search.step() && !page()->loaded && page()->serial == 12 && !page()->size); assert(search.step() && page()->loaded && page()->size == 3 && asked.back().path.find("&q=b") != std::string::npos);
  search.ask("key", query(13, "a")); meanwhile = [&] { search.ask("key", query(0, "", false)); }; assert(search.step() && !page()->loaded && !page()->size && !search.step());
  // Too many requests: later, a few times. The wait that Discord asks for, within reason.
  before = asked.size(); answer = {429, ""}; answer.retry_ms = 2500; search.ask("key", query(14, "a")); assert(search.step() && !search.step()); now_ms += 2400; assert(!search.step()); now_ms += 100; assert(search.step() && !page()->loaded);
  answer = {200, list(1)}; now_ms += 2500; assert(search.step() && page()->loaded && page()->size == 1 && asked.size() == before + 3);
  answer = {429, ""}; answer.retry_ms = 900000; search.ask("key", query(15, "a")); before = asked.size(); for (int i = 0; i < 100; ++i) { search.step(); now_ms += 1000; } assert(asked.size() == before + 4 && page()->loaded && page()->error[0]);
  // The network, an answer that is not one, a refusal.
  answer = {0, ""}; search.ask("key", query(16, "a")); before = asked.size(); assert(search.step() && !page()->loaded && !search.step()); now_ms += 1000; assert(search.step() && page()->loaded && !strcmp(page()->error, "GIF non caricate: controlla la connessione.") && asked.size() == before + 2 && !search.step());
  for (const char *text : {"", "ciao", "{}", "[{\"url\":"}) { answer = {200, text}; search.ask("key", query(17, "a")); search.step(); now_ms += 1000; search.step(); assert(page()->loaded && page()->error[0] && !page()->size); }
  answer = {403, "{}"}; search.ask("key", query(18, "a")); before = asked.size(); search.step(); assert(page()->loaded && page()->error[0] && asked.size() == before + 1);
  answer = {200, list(2)}; search.ask("key", query(19, "a")); search.step(); assert(!page()->error[0] && page()->size == 2);
  // What does not come from where it should is left out, the rest stays.
  const std::string good = "https://klipy.com/gifs/a", small = "https://static.klipy.com/a.gif";
  answer = {200, "[" + gif("http://klipy.com/gifs/a", small) + "," + gif("https://klipy.com.evil.it/a", small) + "," + gif("https://evilklipy.com/a", small) + "," + gif("https://evil.it/klipy.com/", small) + "," + gif("https://a@klipy.com/", small) + "," + gif(good, "https://evil.it/a.gif") + "," + gif(good, "https://static.klipy.com/a.webp") + "," + gif(good + " @everyone", small) + "," + gif(good + std::string(200, 'a'), small) + "," + gif(good + "è", small) + "," + gif("https://klipy.com", small) + "," + gif(good, small, R"("width":0,"height":5)") + "," + gif(good, small, R"("width":70000,"height":5)") + "," + gif(good, small, R"("width":"a","height":5)") + "," + gif(good, small, R"("width":-3,"height":5)") + ",7,null,[],{}," + gif("https://tenor.com/view/a-1", "https://media.tenor.com/x/a.gif?c=1") + "]"};
  search.ask("key", query(20, "a")); search.step(); assert(page()->loaded && page()->size == 1 && !strcmp(page()->items[0].link, "https://tenor.com/view/a-1"));
  puts("GIF search: requests, limits, errors and addresses tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-gifs-") as temp:
    temp = Path(temp)
    cpp, binary = temp / "gifs_test.cpp", temp / "gifs_test"
    cpp.write_text(source, encoding="utf-8")
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
