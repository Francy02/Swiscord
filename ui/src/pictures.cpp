#include "pictures.hpp"

#include <switch.h>

#include <algorithm>
#include <common/logger.hpp>
#include <swiscord/discord_session.hpp>

namespace Discord {
namespace {
uint64_t now_ms() { return armTicksToNs(armGetSystemTick()) / 1000000; }
}  // namespace

Pictures::Pictures(int threads, int downloaded, int kept, size_t max_pictures,
                   PictureShelf shelf)
    : _downloaded(downloaded),
      _kept(kept),
      _max_pictures(max_pictures),
      _shelf(std::move(shelf)) {
  for (int i = 0; i < threads; ++i) {
    _threads.push_back(std::make_unique<LoopThread<Pictures *>>(
        this, [](Pictures *self) { self->work(); }, 0x20000, true, 0x30));
    _threads.back()->start();
  }
}

Pictures::~Pictures() {
  _closing = true;
  _threads.clear();
}

std::shared_ptr<const Pixels> Pictures::get(const Picture &picture) {
  if (picture.id <= 0 || picture.hash.empty()) return nullptr;
  const std::string key = std::to_string(picture.id) + "/" + picture.hash;
  const uint64_t now = now_ms();
  std::scoped_lock lock(_mutex);
  auto it = _entries.find(key);
  if (it == _entries.end()) {
    if (_entries.size() >= _max_pictures) {
      auto oldest = _entries.end();
      for (auto e = _entries.begin(); e != _entries.end(); ++e)
        if (!e->second.queued && (oldest == _entries.end() ||
                                  e->second.last_used < oldest->second.last_used))
          oldest = e;
      if (oldest == _entries.end() || now - oldest->second.last_used < 2000)
        return nullptr;
      _entries.erase(oldest);
    }
    Entry entry;
    entry.url =
        std::string("https://cdn.discordapp.com/") +
        (picture.kind == Picture::Kind::Server  ? "icons/"
         : picture.kind == Picture::Kind::Group ? "channel-icons/"
                                                : "avatars/") +
        key +
        ".png?size=" + std::to_string(_downloaded);
    it = _entries.emplace(key, std::move(entry)).first;
  }
  Entry &entry = it->second;
  entry.last_used = now;
  if (!entry.pixels && !entry.queued && entry.failures < 4 &&
      now >= entry.retry_at) {
    entry.queued = true;
    _queue.push_back(key);
  }
  return entry.pixels;
}

void Pictures::work() {
  std::string key, url;
  if (!_closing) {
    std::scoped_lock lock(_mutex);
    if (!_queue.empty()) {
      key = _queue.back();
      _queue.pop_back();
      url = _entries[key].url;
    }
  }
  if (key.empty()) {
    svcSleepThread(50000000);
    return;
  }
  auto pixels = fetch(key, url);
  std::scoped_lock lock(_mutex);
  Entry &entry = _entries[key];
  entry.queued = false;
  if (pixels) {
    entry.pixels = std::move(pixels);
    ++_arrived;
  } else {
    ++entry.failures;
    entry.retry_at = now_ms() + 5000 * entry.failures;
  }
}

std::shared_ptr<const Pixels> Pictures::fetch(const std::string &key,
                                              const std::string &url) const {
  const std::string place = key + "/" + std::to_string(_downloaded);
  std::string data;
  bool saved = _shelf.load && _shelf.load(place, data);
  Pixels image = saved ? decode_png(data) : Pixels{};
  if (image.rgba.empty()) {
    saved = false;
    data = download(url);
    if (data.empty()) return nullptr;
    image = decode_png(data);
  }
  if (image.rgba.empty()) return nullptr;
  if (!saved && _shelf.save) _shelf.save(place, data);
  if (image.size > _kept) image = resize(image, _kept);
  return std::make_shared<const Pixels>(std::move(image));
}

std::string Pictures::download(const std::string &url) const {
  Logger::quiet = true;
  DiscordSession session;
  session.setUrl(url);
  const SleepyDiscord::Response response = session.request(SleepyDiscord::Get);
  Logger::quiet = false;
  if (response.statusCode != 200) {
    // For our own errors the text says which step failed.
    Logger::write("Picture not available (HTTP %d) %.120s\n",
                  response.statusCode,
                  response.statusCode == SleepyDiscord::GENERAL_ERROR
                      ? response.text.c_str()
                      : "");
    return "";
  }
  return response.text;
}

}  // namespace Discord
