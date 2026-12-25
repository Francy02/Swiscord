#pragma once

#include <common/ipc_structures.hpp>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

// Icons and avatars already downloaded, as Discord sent them. They live in the
// memory of the module, so they last from one opening of the panel to the next
// and disappear when the console is turned off. Never on the microSD.
class PictureStore {
 public:
  explicit PictureStore(size_t max_bytes) : _max_bytes(max_bytes) {}

  // Empty when it is not here.
  size_t load(const std::string &key, uint8_t *out, size_t space) {
    std::scoped_lock lock(_mutex);
    const auto it = _items.find(key);
    if (it == _items.end() || it->second.data.size() > space) return 0;
    it->second.used = ++_clock;
    std::copy(it->second.data.begin(), it->second.data.end(), out);
    return it->second.data.size();
  }

  void save(const std::string &key, const uint8_t *data, size_t size) {
    if (key.empty() || size == 0 || size > IPCStruct::max_picture_bytes ||
        size > _max_bytes)
      return;
    std::scoped_lock lock(_mutex);
    const auto known = _items.find(key);
    if (known != _items.end()) {
      _bytes -= known->second.data.size();
      _items.erase(known);
    }
    while (_bytes + size > _max_bytes) {
      auto oldest = _items.begin();
      for (auto it = _items.begin(); it != _items.end(); ++it)
        if (it->second.used < oldest->second.used) oldest = it;
      _bytes -= oldest->second.data.size();
      _items.erase(oldest);
    }
    Item item;
    item.data.assign(data, data + size);
    item.used = ++_clock;
    _bytes += size;
    _items.emplace(key, std::move(item));
  }

  size_t bytes() const { return _bytes; }
  size_t count() const { return _items.size(); }

 private:
  struct Item {
    std::vector<uint8_t> data;
    uint64_t used = 0;
  };
  const size_t _max_bytes;
  std::mutex _mutex;
  std::map<std::string, Item> _items;
  size_t _bytes = 0;
  uint64_t _clock = 0;
};
