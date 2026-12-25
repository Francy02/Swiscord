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
#include "pixels.hpp"

namespace Discord {

// Implemented by the program: the app has SDL, the panel cannot afford it.
// Straight RGBA, cut to a square. Empty when it is not a usable PNG.
Pixels decode_png(const std::string &data);

// Where pictures wait for the next time: the memory of the background module.
struct PictureShelf {
  std::function<bool(const std::string &key, std::string &data)> load;
  std::function<void(const std::string &key, const std::string &data)> save;
};

// Downloads icons and avatars in the background. They stay in memory only:
// nothing is written to the microSD.
class Pictures {
 public:
  // downloaded must be a size known to Discord: 64, 128...
  Pictures(int threads, int downloaded, int kept, size_t max_pictures,
           PictureShelf shelf = {});
  ~Pictures();

  // nullptr until it is here. Call it again at every frame.
  std::shared_ptr<const Pixels> get(const Picture &picture);
  // Grows when a new picture arrives.
  uint32_t arrived() const { return _arrived; }

 private:
  struct Entry {
    std::shared_ptr<const Pixels> pixels;
    std::string url;
    bool queued = false;
    int failures = 0;
    uint64_t retry_at = 0;
    uint64_t last_used = 0;
  };

  const int _downloaded, _kept;
  const size_t _max_pictures;
  const PictureShelf _shelf;
  std::atomic<uint32_t> _arrived{0};
  std::mutex _mutex;
  std::map<std::string, Entry> _entries;
  std::vector<std::string> _queue;  // the last one asked goes first
  std::atomic<bool> _closing{false};
  std::vector<std::unique_ptr<LoopThread<Pictures *>>> _threads;

  void work();
  std::shared_ptr<const Pixels> fetch(const std::string &key,
                                      const std::string &url) const;
  std::string download(const std::string &url) const;
};

}  // namespace Discord
