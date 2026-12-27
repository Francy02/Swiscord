#pragma once

#include <atomic>
#include <common/loop_thread.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "canvas.hpp"
#include "jpeg.hpp"
#include "pixels.hpp"

namespace Discord {

// Implemented by the program: the app has SDL, the panel cannot afford it.
// Straight RGBA, cut to a square. Empty when it is not a usable PNG.
Pixels decode_png(const std::string &data);

// What the background module does for pictures.
struct PictureShelf {
  // They wait in its memory for the next time.
  std::function<bool(const std::string &key, std::string &data)> load;
  std::function<void(const std::string &key, const std::string &data)> save;
  // Where a picture of a message is.
  std::function<std::string(int64_t message, int index)> address;
};

// Downloads pictures in the background: icons, avatars, and those of the
// messages, which Discord makes as small as they are drawn. Only what is on
// screen, one after the other, and what goes out of sight leaves its place.
// They stay in memory only: nothing is written to the microSD.
class Pictures {
 public:
  // downloaded, for icons, must be a size known to Discord: 64, 128...
  Pictures(int threads, int downloaded, int kept, size_t max_bytes,
           PictureShelf shelf = {});
  ~Pictures();

  // Before drawing the screen. room: there is memory for new ones.
  void frame(bool room = true);
  // nullptr until it is here. Call them again at every frame.
  std::shared_ptr<const Pixels> get(const Picture &picture);
  std::shared_ptr<const Photograph> get(const Photo &photo);
  // Grows when a new picture arrives.
  uint32_t arrived() const { return _arrived; }
  // For the log: how much the pictures of the messages cost.
  std::string report();

 private:
  struct Entry {
    std::shared_ptr<const Pixels> pixels;
    std::shared_ptr<const Photograph> photograph;
    std::string url;  // of an icon
    Photo photo;      // or of a message
    bool queued = false;
    bool tight = false;  // there was no memory for it the last time
    int failures = 0;
    uint64_t retry_at = 0;
    uint64_t last_used = 0;
    uint32_t frame = 0;
    size_t bytes() const {
      return pixels       ? pixels->rgba.size()
             : photograph ? photograph->bytes()
                          : 0;
    }
  };
  // How large it will be in memory, more or less.
  size_t expected(const Entry &entry) const {
    return entry.photo.message
               ? size_t(entry.photo.width) * entry.photo.height * 2
               : size_t(_kept) * _kept * 4;
  }
  using Entries = std::map<std::string, Entry>;
  struct Totals {
    int shown = 0, downloaded = 0, failed = 0;
    uint64_t download_ms = 0, decode_us = 0;
    size_t download_bytes = 0, most_bytes = 0;
  };

  const int _downloaded, _kept;
  const size_t _max_bytes;
  const PictureShelf _shelf;
  std::atomic<uint32_t> _arrived{0};
  std::mutex _mutex;  // never held during a request
  Entries _entries;
  size_t _bytes = 0;
  uint32_t _frame = 0;
  bool _room = true;
  Totals _totals;
  std::vector<std::string> _queue;  // the last one asked goes first
  std::atomic<bool> _closing{false};
  std::vector<std::unique_ptr<LoopThread<Pictures *>>> _threads;

  Entry &use(const std::string &key);
  bool visible(const Entry &entry) const;
  bool forget_one();
  void work();
  Entry fetch(const std::string &key, Entry asked);
  void fetch_icon(const std::string &key, Entry &entry);
  void fetch_photo(const std::string &key, Entry &entry);
  void fetch_screenshot(Entry &entry);
  void fetch_gif(Entry &entry);
  // beginning: only that much of it, however large it is.
  std::string download(const std::string &url, size_t most,
                       bool beginning = false) const;
};

}  // namespace Discord
