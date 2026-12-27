#pragma once

#include <algorithm>
#include <common/ipc_structures.hpp>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The screenshots of the console. They are read where they are, a day at a time
// and a piece at a time: an album may have thousands, and nothing of it stays
// in memory. No platform dependencies: tests/test_album.py builds it on the
// host.

struct AlbumFile {
  virtual ~AlbumFile() = default;
  virtual uint64_t size() const = 0;
  // Less than size only at the end, or when the microSD was taken away.
  virtual size_t read(uint64_t from, void *out, size_t size) = 0;
};

// The album in the memory of the console, or the one of the microSD.
struct AlbumPlace {
  using Each =
      std::function<void(const char *name, bool folder, uint64_t size)>;
  virtual ~AlbumPlace() = default;
  virtual bool list(const std::string &folder, const Each &each) = 0;
  virtual std::unique_ptr<AlbumFile> open(const std::string &path) = 0;
};

// One screenshot without the notes of the console: when it was taken, in which
// game and a signature. Whoever receives it only gets the picture.
class AlbumPicture {
 public:
  explicit AlbumPicture(std::unique_ptr<AlbumFile> file)
      : _file(std::move(file)) {
    if (_file) look();
  }

  // 0 = not a picture that we can read.
  size_t size() const {
    return _good ? static_cast<size_t>(_file->size()) - _notes_size : 0;
  }
  // The next piece, 0 at the end.
  size_t read(uint8_t *out, size_t size) {
    if (!_good) return 0;
    if (_next == _notes) _next += _notes_size;
    if (_next < _notes)
      size = static_cast<size_t>(std::min<uint64_t>(size, _notes - _next));
    const size_t got = _file->read(_next, out, size);
    _next += got;
    return got;
  }
  // The small copy that the console keeps among the notes: 320x180.
  size_t small(uint8_t *out, size_t space) {
    if (!_small_size || _small_size > space ||
        _file->read(_small, out, _small_size) != _small_size)
      return 0;
    return _small_size;
  }

 private:
  std::unique_ptr<AlbumFile> _file;
  bool _good = false, _backwards = false;  // the order of the bytes of a number
  uint64_t _next = 0;
  uint64_t _notes = UINT64_MAX;  // where they begin
  uint32_t _notes_size = 0;
  uint64_t _small = 0;
  uint32_t _small_size = 0;

  template <size_t size>
  bool get(uint64_t from, uint8_t (&out)[size]) {
    return _file->read(from, out, size) == size;
  }
  uint32_t number(const uint8_t *bytes, int count) const {
    uint32_t value = 0;
    for (int i = 0; i < count; ++i)
      value = value << 8 | bytes[_backwards ? count - 1 - i : i];
    return value;
  }

  void look() {
    uint8_t start[2], head[10];
    if (!get(0, start) || start[0] != 0xFF || start[1] != 0xD8) return;
    _good = true;
    // The notes come before the picture itself.
    uint64_t at = 2;
    for (int i = 0; i < 8 && get(at, head) && head[0] == 0xFF &&
                    head[1] >= 0xE0 && head[1] <= 0xEF;
         ++i) {
      const uint32_t size = 2u + (head[2] << 8 | head[3]);
      if (at + size >= _file->size()) return;
      if (head[1] == 0xE1 && !std::memcmp(head + 4, "Exif\0", 6)) {
        _notes = at;
        _notes_size = size;
        findSmall(at + sizeof(head), at + size);
        return;
      }
      at += size;
    }
  }

  // The second list of the notes says where it is.
  void findSmall(uint64_t base, uint64_t end) {
    uint8_t head[8], count[2], next[4], entry[12];
    if (!get(base, head)) return;
    _backwards = head[0] == 'I';
    uint64_t list = base + number(head + 4, 4);
    if (list >= end || !get(list, count)) return;
    if (!get(list + 2 + 12 * number(count, 2), next)) return;
    const uint32_t second = number(next, 4);
    list = base + second;
    if (!second || list >= end || !get(list, count)) return;
    uint32_t from = 0, size = 0;
    for (uint32_t i = 0; i < std::min(number(count, 2), 32u); ++i) {
      if (!get(list + 2 + 12 * i, entry)) return;
      const uint32_t value = number(entry + 8, number(entry + 2, 2) == 3 ? 2 : 4);
      if (number(entry, 2) == 0x0201) from = value;
      if (number(entry, 2) == 0x0202) size = value;
    }
    if (!from || !size || base + from >= end || size > end - (base + from))
      return;
    _small = base + from;
    _small_size = size;
  }
};

class Album {
 public:
  using Open = std::function<std::shared_ptr<AlbumPlace>(int place)>;
  static constexpr int places = 2;  // the console and the microSD

  explicit Album(Open open) : _open(std::move(open)) {}

  // The most recent ones, or those that come after the one we have.
  void list(const std::string &after, IPCStruct::ScreenshotPage &page) const {
    page = {};
    if (!after.empty() && !valid(after)) return;
    constexpr size_t most = std::size(page.items);
    std::vector<Shot> found;
    for (int which = 0; which < places; ++which) {
      const auto place = _open(which);
      if (place && collect(*place, which, after, most, found))
        page.readable = true;
    }
    std::sort(found.begin(), found.end(), newer);
    page.more = found.size() > most;
    page.size = static_cast<uint32_t>(std::min(found.size(), most));
    std::copy_n(found.begin(), page.size, page.items);
  }

  size_t small(const std::string &id, uint8_t *out, size_t space) const {
    AlbumPicture picture = open(id);
    return picture.small(out, space);
  }

  AlbumPicture open(const std::string &id) const {
    if (!valid(id)) return AlbumPicture(nullptr);
    const auto place = _open(id[0] - '0');
    if (!place) return AlbumPicture(nullptr);
    const std::string day = "/" + id.substr(1, 4) + "/" + id.substr(5, 2) +
                            "/" + id.substr(7, 2);
    return AlbumPicture(place->open(day + "/" + id.substr(1) + ".jpg"));
  }

  // What the others see: when, and not in which game.
  static std::string file_name(const std::string &id) {
    return valid(id) ? "screenshot-" + id.substr(1, 8) + "-" + id.substr(9, 6) +
                           ".jpg"
                     : "";
  }

  // The album it is in, when it was taken, and the game: letters and numbers
  // only, because a path is made of it.
  static bool valid(const std::string &id) {
    return id.size() == 50 && id[0] >= '0' && id[0] < '0' + places &&
           name(id.substr(1));
  }

 private:
  using Shot = IPCStruct::Screenshot;
  const Open _open;

  static bool digits(const std::string &text, size_t from, size_t count) {
    return text.size() >= from + count &&
           std::all_of(text.begin() + from, text.begin() + from + count,
                       [](char c) { return c >= '0' && c <= '9'; });
  }
  // 2026122713580400-0585E865DFB68B5298F19360A730EDB3
  static bool name(const std::string &text) {
    return text.size() == 49 && digits(text, 0, 16) && text[16] == '-' &&
           std::all_of(text.begin() + 17, text.end(), [](char c) {
             return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
                    (c >= 'a' && c <= 'f');
           });
  }
  // By time. Two of the same moment still have an order.
  static bool newer(const Shot &a, const Shot &b) {
    const int order = std::strcmp(a.id + 1, b.id + 1);
    return order ? order > 0 : a.id[0] > b.id[0];
  }

  // Folders of so many digits, from the last, without those of after.
  static bool folders(AlbumPlace &place, const std::string &folder,
                      size_t length, std::vector<std::string> &out) {
    out.clear();
    const bool good = place.list(
        folder, [&](const char *item, bool is_folder, uint64_t) {
          if (is_folder && std::strlen(item) == length &&
              digits(item, 0, length))
            out.emplace_back(item);
        });
    std::sort(out.rbegin(), out.rend());
    return good;
  }

  // One more than asked, to know whether there are others.
  static bool collect(AlbumPlace &place, int which, const std::string &after,
                      size_t most, std::vector<Shot> &found) {
    Shot limit{};
    IPCStruct::copy_text(limit.id, sizeof(limit.id), after);
    const auto passed = [&after](const std::string &date) {
      return !after.empty() && after.compare(1, date.size(), date) < 0;
    };
    const size_t before = found.size();
    std::vector<std::string> years, months, days;
    if (!folders(place, "/", 4, years)) return false;
    for (const auto &year : years) {
      if (passed(year)) continue;
      folders(place, "/" + year, 2, months);
      for (const auto &month : months) {
        if (passed(year + month)) continue;
        folders(place, "/" + year + "/" + month, 2, days);
        for (const auto &day : days) {
          const std::string date = year + month + day;
          if (passed(date)) continue;
          place.list(
              "/" + year + "/" + month + "/" + day,
              [&](const char *item, bool folder, uint64_t size) {
                const std::string text = item;
                if (folder || text.size() != 53 || !size ||
                    text.compare(49, 4, ".jpg") || !name(text.substr(0, 49)) ||
                    text.compare(0, 8, date))
                  return;
                Shot shot{};
                IPCStruct::copy_text(
                    shot.id, sizeof(shot.id),
                    static_cast<char>('0' + which) + text.substr(0, 49));
                if (after.empty() || newer(limit, shot)) found.push_back(shot);
              });
          if (found.size() - before > most) return true;
        }
      }
    }
    return true;
  }
};
