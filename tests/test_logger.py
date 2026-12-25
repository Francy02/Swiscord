#!/usr/bin/env python3
"""The log: lines wait in memory, none is lost, the file does not grow forever.

Run with: python3 tests/test_logger.py
"""
from pathlib import Path
import json
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "common/src/logger.cpp").read_text()
header = (ROOT / "include/common/logger.hpp").read_text()

checks = r'''
#include <cassert>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>
std::string_view Logger::log_name = "test";
int folders = 0;
namespace Utils { bool create_directories(const char *) { ++folders; return true; } }
std::string load(const char *name) { std::ifstream f(std::string(LOG_PATH "/") + name, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
size_t count(const std::string &text, const std::string &what) { size_t n = 0; for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; at += what.size()) ++n; return n; }
int main() {
  Logger::write("first %d\n", 1);
  assert(count(load("test.txt"), ": first 1\n") == 1 && load("test.txt").size() == 21 + 8);
  Logger::later = true;
  Logger::write("second\n"); Logger::quiet = true; Logger::write("nobody\n"); Logger::quiet = false;
  assert(!count(load("test.txt"), "second"));
  Logger::flush(); Logger::flush();
  assert(count(load("test.txt"), "second\n") == 1 && !count(load("test.txt"), "nobody"));
  // Too long: cut, and the next one still starts on its own line.
  Logger::write("%s\n", std::string(5000, 'x').c_str()); Logger::write("after\n"); Logger::flush();
  { const auto text = load("test.txt"); assert(count(text, "x\n") == 1 && count(text, ": after\n") == 1 && count(text, "x") < 1024); }
  // Many threads and more than there is room for: nothing is lost or mixed.
  std::vector<std::thread> threads;
  for (int t = 0; t < 6; ++t) threads.emplace_back([t] { for (int i = 0; i < 1500; ++i) Logger::write("thread %d line %d end\n", t, i); });
  threads.emplace_back([] { for (int i = 0; i < 50; ++i) { Logger::flush(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } });
  for (auto &thread : threads) thread.join();
  Logger::flush();
  { const auto text = load("test.txt"); assert(count(text, " end\n") == 9000); int next[6] = {};
    for (size_t at = 0; (at = text.find("thread ", at)) != std::string::npos; ++at) { int t, i; assert(sscanf(text.c_str() + at, "thread %d line %d end\n", &t, &i) == 2 && next[t]++ == i); } }
  // One megabyte, then a new one; the one before is replaced.
  for (int i = 0; i < 30000; ++i) Logger::write("%s\n", std::string(80, 'y').c_str());
  Logger::flush();
  assert(load("test.txt").size() < 1100 * 1024 && load("test.old.txt").size() >= 1000 * 1024 && load("test.old.txt").size() < 1100 * 1024);
  assert(folders == 1);
  puts("Log: tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-log-") as temp:
    temp = Path(temp)
    folder = json.dumps(str(temp).replace("\\", "/"))
    text = header.replace('"/config/swiscord"', folder).replace("#pragma once", "") + source.replace("#include <common/logger.hpp>\n", "").replace(
        "#include <common/utils.hpp>\n", "namespace Utils { bool create_directories(const char *); }\n") + checks
    (temp / "log.cpp").write_text(text)
    subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-pthread", "-fsanitize=address,undefined",
                    str(temp / "log.cpp"), "-o", str(temp / "log")], check=True)
    subprocess.run([str(temp / "log")], check=True)
