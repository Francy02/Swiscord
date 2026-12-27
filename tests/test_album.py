#!/usr/bin/env python3
"""The screenshots of the console: finding them, their small copy, and what is sent.

Run with: python3 tests/test_album.py
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

source = r'''
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <swiscord/album.hpp>

using Bytes = std::string;
struct Disk { std::map<std::string, Bytes> files; int listed = 0, opened = 0; size_t read = 0; };
struct File : AlbumFile {
  Disk &disk; const Bytes &data;
  File(Disk &d, const Bytes &b) : disk(d), data(b) { ++disk.opened; }
  uint64_t size() const override { return data.size(); }
  size_t read(uint64_t from, void *out, size_t size) override {
    if (from >= data.size()) return 0;
    size = std::min<size_t>(size, data.size() - from); memcpy(out, data.data() + from, size); disk.read += size; return size;
  }
};
struct Place : AlbumPlace {
  Disk &disk; explicit Place(Disk &d) : disk(d) {}
  bool list(const std::string &folder, const Each &each) override {
    ++disk.listed; const std::string start = folder == "/" ? folder : folder + "/"; std::set<std::string> folders; bool found = folder == "/";
    for (const auto &file : disk.files) if (!file.first.compare(0, start.size(), start)) {
      found = true; const std::string rest = file.first.substr(start.size()); const size_t slash = rest.find('/');
      if (slash == std::string::npos) each(rest.c_str(), false, file.second.size()); else if (folders.insert(rest.substr(0, slash)).second) each(rest.substr(0, slash).c_str(), true, 0);
    }
    return found;
  }
  std::unique_ptr<AlbumFile> open(const std::string &path) override { const auto it = disk.files.find(path); return it == disk.files.end() ? nullptr : std::make_unique<File>(disk, it->second); }
};

const std::string game = "0585E865DFB68B5298F19360A730EDB3";
std::string id(int place, const std::string &when) { return std::to_string(place) + when + "-" + game; }
std::string path(const std::string &when, const char *end = ".jpg") { return "/" + when.substr(0, 4) + "/" + when.substr(4, 2) + "/" + when.substr(6, 2) + "/" + when + "-" + game + end; }
Bytes number(uint32_t value, int count, bool backwards) { Bytes out; for (int i = 0; i < count; ++i) out += static_cast<char>(value >> 8 * (backwards ? i : count - 1 - i)); return out; }

// As the console writes them: the notes, with the small picture inside, first.
Bytes picture(const Bytes &small, bool backwards = false, const Bytes &before = "") {
  const auto n = [&](uint32_t v, int c) { return number(v, c, backwards); };
  const Bytes maker(200, 'S');
  Bytes tiff = (backwards ? Bytes("II") : Bytes("MM")) + n(42, 2) + n(8, 4) + n(1, 2) + n(0x927C, 2) + n(7, 2) + n(200, 4) + n(26, 4) + n(226, 4) + maker;
  assert(tiff.size() == 226); const uint32_t at = 226 + 2 + 3 * 12 + 4;
  tiff += n(3, 2) + n(0x0103, 2) + n(3, 2) + n(1, 4) + n(6, 2) + n(0, 2) + n(0x0201, 2) + n(4, 2) + n(1, 4) + n(at, 4) + n(0x0202, 2) + n(4, 2) + n(1, 4) + n(small.size(), 4) + n(0, 4) + small;
  const Bytes notes = Bytes("Exif\0\0", 6) + tiff;
  return "\xFF\xD8" + before + "\xFF\xE1" + number(notes.size() + 2, 2, false) + notes + "\xFF\xDB" + Bytes(5000, 'p') + "\xFF\xD9";
}
Bytes sent(const Album &album, const std::string &name, size_t piece) {
  AlbumPicture picture = album.open(name); const size_t size = picture.size(); Bytes out; std::vector<uint8_t> part(piece);
  while (const size_t got = picture.read(part.data(), piece)) out.append(part.begin(), part.begin() + got);
  assert(out.size() == size); return out;
}

int main() {
  Disk disks[2]; bool there[2] = {true, true};
  const Album album([&](int which) -> std::shared_ptr<AlbumPlace> { return there[which] ? std::make_shared<Place>(disks[which]) : nullptr; });
  auto page = std::make_unique<IPCStruct::ScreenshotPage>();
  album.list("", *page); assert(page->readable && !page->size && !page->more);

  // What is not a screenshot stays out.
  const Bytes plain = "\xFF\xD8\xFF\xDBpppp\xFF\xD9";
  disks[0].files[path("2026122713580400")] = plain;
  for (const char *other : {"/2026/12/27/2026122713580500-0585E865DFB68B5298F19360A730EDB3.mp4", "/2026/12/27/note.jpg", "/2026/12/27/2026122613580400-0585E865DFB68B5298F19360A730EDB3.jpg",
       "/Extra/0585E865DFB68B5298F19360A730EDB3/2026/12/27/2026122713580600-0585E865DFB68B5298F19360A730EDB3.jpg", "/2026/12/tmp/x.jpg", "/readme.txt", "/2026/12/27/2026122713580700-0585E865DFB68B5298F19360A730EDXX.jpg"})
    disks[0].files[other] = plain;
  disks[0].files[path("2026122713580800")] = "";  // the console was turned off while it was writing
  album.list("", *page); assert(page->size == 1 && !page->more && page->items[0].id == id(0, "2026122713580400"));

  // Two albums, years of pictures: always the last ones, once each, in order.
  std::set<std::string> all{id(0, "2026122713580400")};
  for (int i = 0; i < 700; ++i) {
    char when[24]; snprintf(when, sizeof(when), "%04d%02d%02d%02d%02d%02d%02d", 2019 + i % 8, 1 + i * 7 % 12, 1 + i * 5 % 28, i % 24, i % 60, i * 3 % 60, i % 3);
    const int which = i % 2; disks[which].files[path(when)] = plain; all.insert(id(which, when));
    if (i % 50 == 0) { disks[1 - which].files[path(when)] = plain; all.insert(id(1 - which, when)); }  // copied from one to the other
  }
  std::string last; std::set<std::string> seen; int pages = 0;
  do { disks[0].listed = disks[1].listed = 0; album.list(last, *page); assert(page->readable && page->size && ++pages < 30);
    for (uint32_t i = 0; i < page->size; ++i) { const std::string now = page->items[i].id; assert(all.count(now) && seen.insert(now).second);
      assert(last.empty() || now.substr(1) < last.substr(1) || (now.substr(1) == last.substr(1) && now[0] < last[0])); last = now; }
    assert(page->size == std::size(page->items) || !page->more); assert(disks[0].opened + disks[1].opened == 0);
    assert(disks[0].listed + disks[1].listed < 150);  // only the days that are needed
  } while (page->more);
  assert(seen == all);
  album.list(last, *page); assert(page->readable && !page->size && !page->more);

  // The microSD was taken away, or nothing can be read.
  there[1] = false; album.list("", *page); assert(page->readable && page->size && page->items[0].id[0] == '0'); assert(!album.open(id(1, "2026010101010100")).size());
  there[0] = false; album.list("", *page); assert(!page->readable && !page->size); there[0] = there[1] = true;

  // A name is never a way to reach something else.
  for (const std::string &bad : {std::string(), std::string("x"), id(2, "2026122713580400"), "0../../../../../x-" + game, id(0, "2026122713580400") + "x", id(0, "20261227135804/."), "0" + std::string(49, '.')}) {
    assert(!Album::valid(bad) && !album.open(bad).size() && Album::file_name(bad).empty()); if (!bad.empty()) { album.list(bad, *page); assert(!page->size); } }
  assert(Album::file_name(id(1, "2026122713580400")) == "screenshot-20261227-135804.jpg");

  // The small copy, and what leaves: the picture without the notes.
  const Bytes small = "\xFF\xD8" + Bytes(9000, 's') + "\xFF\xD9", whole = "\xFF\xD8\xFF\xDB" + Bytes(5000, 'p') + "\xFF\xD9";
  std::vector<uint8_t> out(IPCStruct::max_picture_bytes);
  for (const bool backwards : {false, true}) for (const Bytes &before : {Bytes(), Bytes("\xFF\xE0\x00\x07JFIF\0", 9)}) {
    Bytes &file = disks[1].files[path("2027010101010100")]; file = picture(small, backwards, before); const std::string name = id(1, "2027010101010100");
    disks[1].read = 0; assert(album.small(name, out.data(), out.size()) == small.size() && !memcmp(out.data(), small.data(), small.size()));
    assert(disks[1].read < small.size() + 200);  // not the whole file
    assert(!album.small(name, out.data(), 100));
    for (const size_t piece : {1, 7, 4096, 100000}) { const Bytes result = sent(album, name, piece); assert(result == "\xFF\xD8" + before + whole.substr(2) && result.find("SSS") == Bytes::npos && result.find("Exif") == Bytes::npos); }
    // Cut or broken anywhere: no small copy, or the right one, and never out of the file.
    const Bytes good = file;
    for (size_t length = 0; length < good.size(); length += length < 400 ? 1 : 97) { file = good.substr(0, length); album.small(name, out.data(), out.size()); AlbumPicture cut = album.open(name); assert(cut.size() <= length); Bytes all_of_it = sent(album, name, 512); }
    for (size_t i = 0; i < 300 + before.size(); ++i) for (const char value : {'\0', '\x7F', '\xFF'}) { file = good; file[i] = value; assert(album.small(name, out.data(), out.size()) <= out.size()); if (album.open(name).size()) sent(album, name, 1000); }
    file = good;
  }
  assert(sent(album, id(0, "2026122713580400"), 3) == plain && !album.small(id(0, "2026122713580400"), out.data(), out.size()));
  assert(!album.open(id(0, "2001010101010100")).size());
  disks[0].files[path("2028010101010100")] = Bytes(300, 'n'); assert(!album.open(id(0, "2028010101010100")).size());
  puts("Album: order, pages, small copies and what is sent passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-album-") as temp:
    temp = Path(temp)
    cpp, binary = temp / "album.cpp", temp / "album"
    cpp.write_text(source, encoding="utf-8")
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
