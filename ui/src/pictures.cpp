#include "pictures.hpp"

#include <switch.h>

#include <algorithm>
#include <common/careful.hpp>
#include <common/logger.hpp>
#include <cstdio>
#include <swiscord/discord_session.hpp>
#include <vector>

#include "gif.hpp"

namespace Discord {
namespace {
// Discord makes them of 5-20 KB, and of a few hundreds when they fill the
// screen: anything else is not what we asked for.
constexpr size_t most_icon = 512 * 1024;
size_t most_photo(const Photo &photo) {
  return 64 * 1024 + static_cast<size_t>(photo.width) * photo.height;
}

uint64_t now_us() { return armTicksToNs(armGetSystemTick()) / 1000; }
uint64_t now_ms() { return now_us() / 1000; }
}  // namespace

Pictures::Pictures(int threads, int downloaded, int kept, size_t max_bytes,
                   PictureShelf shelf)
    : _downloaded(downloaded),
      _kept(kept),
      _max_bytes(max_bytes),
      _shelf(std::move(shelf)) {
  for (int i = 0; i < threads; ++i) {
    _threads.push_back(std::make_unique<LoopThread<Pictures *>>(
        this,
        [](Pictures *self) { careful("Pictures", [self] { self->work(); }); },
        0x20000, true, 0x30));
    _threads.back()->start();
  }
}

Pictures::~Pictures() {
  _closing = true;
  _threads.clear();
}

void Pictures::frame(bool room) {
  std::scoped_lock lock(_mutex);
  ++_frame;
  _room = room;
  if (!room) forget_one();
}

// A photo is asked again at every frame. The icons are not, the canvas has its
// own copy: they can go at any time.
bool Pictures::visible(const Entry &entry) const {
  return entry.photo.message ? entry.frame + 1 >= _frame
                             : now_ms() - entry.last_used < 2000;
}

// The one that was drawn least recently, if there is one to spare.
bool Pictures::forget_one() {
  auto oldest = _entries.end();
  for (auto it = _entries.begin(); it != _entries.end(); ++it)
    if (!it->second.queued && !visible(it->second) &&
        (oldest == _entries.end() ||
         it->second.last_used < oldest->second.last_used))
      oldest = it;
  if (oldest == _entries.end()) return false;
  _bytes -= oldest->second.bytes();
  _entries.erase(oldest);
  return true;
}

Pictures::Entry &Pictures::use(const std::string &key) {
  if (_entries.size() > 400 && _entries.find(key) == _entries.end())
    forget_one();
  Entry &entry = _entries[key];
  const uint64_t now = now_ms();
  entry.last_used = now;
  entry.frame = _frame;
  if (!entry.bytes() && !entry.queued && entry.failures < 4 &&
      now >= entry.retry_at) {
    entry.queued = true;
    _queue.push_back(key);
  }
  return entry;
}

std::shared_ptr<const Pixels> Pictures::get(const Picture &picture) {
  if (picture.id <= 0 || picture.hash.empty()) return nullptr;
  const std::string key = std::to_string(picture.id) + "/" + picture.hash;
  std::scoped_lock lock(_mutex);
  Entry &entry = use(key);
  if (entry.url.empty())
    entry.url =
        std::string("https://cdn.discordapp.com/") +
        (picture.kind == Picture::Kind::Server  ? "icons/"
         : picture.kind == Picture::Kind::Group ? "channel-icons/"
                                                : "avatars/") +
        key + ".png?size=" + std::to_string(_downloaded);
  return entry.pixels;
}

std::shared_ptr<const Photograph> Pictures::get(const Photo &photo) {
  if (photo.message <= 0 || photo.width <= 0 || photo.height <= 0)
    return nullptr;
  char key[256];
  if (!photo.gif.empty())
    std::snprintf(key, sizeof(key), "gif/%.180s/%dx%d", photo.gif.c_str(),
                  photo.width, photo.height);
  else if (photo.screenshot.empty())
    std::snprintf(key, sizeof(key), "chat/%lld/%d/%dx%d",
                  static_cast<long long>(photo.message), photo.index,
                  photo.width, photo.height);
  else
    std::snprintf(key, sizeof(key), "album/%.60s/%dx%d",
                  photo.screenshot.c_str(), photo.width, photo.height);
  std::scoped_lock lock(_mutex);
  Entry &entry = use(key);
  entry.photo = photo;
  return entry.photograph;
}

void Pictures::work() {
  std::string key;
  Entry asked;
  if (!_closing) {
    std::scoped_lock lock(_mutex);
    // Passed by while scrolling: nobody wants them any more.
    _queue.erase(std::remove_if(_queue.begin(), _queue.end(),
                                [this](const std::string &item) {
                                  const auto it = _entries.find(item);
                                  if (!it->second.photo.message ||
                                      visible(it->second))
                                    return false;
                                  _entries.erase(it);
                                  return true;
                                }),
                 _queue.end());
    // Icons weigh nothing and say who is talking: they go first. Messages are
    // read from the last one, GIFs from the top.
    auto next = _queue.end();
    for (auto it = _queue.begin(); _room && it != _queue.end(); ++it)
      if (next == _queue.end() || !_entries[*it].photo.message ||
          (_entries[*next].photo.message && _entries[*it].photo.gif.empty()))
        next = it;
    if (next != _queue.end()) {
      const std::string first = *next;
      _queue.erase(next);
      Entry &entry = _entries[first];
      // Its place is made before it comes: next to those out of sight there may
      // be no memory left to open it.
      const size_t bytes = expected(entry);
      while (_bytes + bytes > _max_bytes && forget_one())
        ;
      if (_bytes + bytes > _max_bytes) {  // all on screen: when something leaves
        entry.queued = false;
        entry.retry_at = now_ms() + 250;  // looking again costs nothing
        return;
      }
      key = first;
      asked = entry;
    }
  }
  if (key.empty()) {
    svcSleepThread(50000000);
    return;
  }
  Entry found;
  const bool fits =
      careful("Picture", [&] { found = fetch(key, std::move(asked)); });
  std::scoped_lock lock(_mutex);
  const size_t bytes = found.bytes();
  // Those out of sight make room. This one is still in the queue: it stays.
  while (bytes && _bytes + bytes > _max_bytes && forget_one())
    ;
  Entry &entry = _entries[key];
  entry.queued = false;
  if (!fits) {  // memory has ended: only what is on screen stays
    entry.retry_at = now_ms() + (entry.tight ? 3000 : 300);
    entry.tight = true;
    while (forget_one())
      ;
    return;
  }
  entry.tight = false;
  if (!bytes) {
    ++entry.failures;
    entry.retry_at = now_ms() + 5000 * entry.failures;
    if (entry.photo.message) ++_totals.failed;
    return;
  }
  if (_bytes + bytes > _max_bytes) {  // all on screen: when something leaves
    entry.retry_at = now_ms() + 2000;
    return;
  }
  _bytes += bytes;
  entry.pixels = std::move(found.pixels);
  entry.photograph = std::move(found.photograph);
  if (entry.photo.message) {
    ++_totals.shown;
    _totals.most_bytes = std::max(_totals.most_bytes, _bytes);
  }
  ++_arrived;
}

Pictures::Entry Pictures::fetch(const std::string &key, Entry entry) {
  if (!entry.photo.gif.empty())
    fetch_gif(entry);
  else if (!entry.photo.screenshot.empty())
    fetch_screenshot(entry);
  else if (entry.photo.message)
    fetch_photo(key, entry);
  else
    fetch_icon(key, entry);
  return entry;
}

void Pictures::fetch_icon(const std::string &key, Entry &entry) {
  const std::string place = key + "/" + std::to_string(_downloaded);
  std::string data;
  bool saved = _shelf.load && _shelf.load(place, data);
  Pixels image = saved ? decode_png(data) : Pixels{};
  if (image.rgba.empty()) {
    saved = false;
    data = download(entry.url, most_icon);
    if (data.empty()) return;
    image = decode_png(data);
  }
  if (image.rgba.empty()) return;
  if (!saved && _shelf.save) _shelf.save(place, data);
  if (image.size > _kept) image = resize(image, _kept);
  entry.pixels = std::make_shared<const Pixels>(std::move(image));
}

void Pictures::fetch_photo(const std::string &key, Entry &entry) {
  const Photo &photo = entry.photo;
  auto result = std::make_shared<Photograph>();
  const auto decode = [&](const std::string &data) {
    const uint64_t start = now_us();
    // Discord may round the size in another way.
    const bool good =
        decode_jpeg(data, photo.width + 8, photo.height + 8, *result);
    std::scoped_lock lock(_mutex);
    _totals.decode_us += now_us() - start;
    return good;
  };
  std::string data;
  if (_shelf.load && _shelf.load(key, data) && decode(data)) {
    entry.photograph = std::move(result);
    return;
  }
  std::string url = _shelf.address ? _shelf.address(photo.message, photo.index)
                                   : std::string();
  if (url.empty()) return;
  if (url.find('?') == std::string::npos)
    url += '?';
  else if (url.back() != '&' && url.back() != '?')
    url += '&';
  // The size it already has may come as it was sent, of any kind. A little less,
  // and Discord has to make it again.
  for (int less = 0;; less = 2) {
    const uint64_t start = now_ms();
    data = download(url + "format=jpeg&width=" +
                        std::to_string(photo.width - less) +
                        "&height=" + std::to_string(photo.height - less),
                    most_photo(photo));
    if (data.empty()) return;
    {
      std::scoped_lock lock(_mutex);
      ++_totals.downloaded;
      _totals.download_ms += now_ms() - start;
      _totals.download_bytes += data.size();
    }
    if (decode(data)) break;
    Logger::write("Picture of another kind: %zu bytes, %s, asked %dx%d\n",
                  data.size(), jpeg_kind(data).c_str(), photo.width - less,
                  photo.height - less);
    if (less || std::min(photo.width, photo.height) < 16) return;
  }
  if (_shelf.save) _shelf.save(key, data);
  entry.photograph = std::move(result);
}

// The console already has a small copy of each: nothing goes on the network.
void Pictures::fetch_screenshot(Entry &entry) {
  const Photo &photo = entry.photo;
  std::string data;
  Photograph image;
  if (!_shelf.load || !_shelf.load("album/" + photo.screenshot, data) ||
      !decode_jpeg(data, 640, 640, image)) {
    Logger::write("Screenshot without a small copy: %zu bytes, %s\n",
                  data.size(), jpeg_kind(data).c_str());
    return;
  }
  entry.photograph = std::make_shared<const Photograph>(
      shrink(std::move(image), photo.width, photo.height));
}

// Hundreds of KB, but the first 24 show it whole.
void Pictures::fetch_gif(Entry &entry) {
  const Photo &photo = entry.photo;
  const uint64_t start = now_ms();
  const std::string data = download(photo.gif, 24 * 1024, true);
  if (data.empty()) return;
  const uint64_t downloaded = now_ms(), opened = now_us();
  Photograph image;
  const bool good = decode_gif(data, 480, 480, image);
  if (good)
    entry.photograph = std::make_shared<const Photograph>(
        shrink(std::move(image), photo.width, photo.height));
  else
    Logger::write("GIF not shown: %zu bytes\n", data.size());
  std::scoped_lock lock(_mutex);
  ++_totals.downloaded;
  _totals.download_ms += downloaded - start;
  _totals.download_bytes += data.size();
  _totals.decode_us += now_us() - opened;
}

std::string Pictures::download(const std::string &url, size_t most,
                               bool beginning) const {
  const std::string range = "bytes=0-" + std::to_string(most - 1);
  const std::vector<SleepyDiscord::HeaderPair> header = {
      {"Range", range}, {"Accept-Encoding", "identity"}};
  DiscordSession session;
  session.setUrl(url);
  session.setPicture(most);
  session.setStop(&_closing);
  if (beginning) session.setHeader(header);
  SleepyDiscord::Response response = session.request(SleepyDiscord::Get);
  if (response.statusCode != 200 && !(beginning && response.statusCode == 206)) {
    // For our own errors the text says which step failed.
    Logger::write("Picture not available (HTTP %d) %.120s\n",
                  response.statusCode,
                  response.statusCode == SleepyDiscord::GENERAL_ERROR
                      ? response.text.c_str()
                      : "");
    return "";
  }
  return std::move(response.text);
}

std::string Pictures::report() {
  std::scoped_lock lock(_mutex);
  if (!_totals.shown && !_totals.failed) return "";
  const int downloads = std::max(_totals.downloaded, 1);
  char text[200];
  std::snprintf(
      text, sizeof(text),
      "Chat pictures: %d shown, %d downloaded (%zu KB and %d ms each), "
      "%.1f ms to open one, %d failed, at most %zu KB with the icons",
      _totals.shown, _totals.downloaded,
      _totals.download_bytes / 1024 / downloads,
      static_cast<int>(_totals.download_ms / downloads),
      _totals.decode_us / 1000.0 / std::max(_totals.shown, 1), _totals.failed,
      _totals.most_bytes / 1024);
  return text;
}

}  // namespace Discord
