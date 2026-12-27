#pragma once

#include <dirent.h>

#include <algorithm>
#include <atomic>
#include <common/ipc_structures.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "alerts.hpp"
#include "chat_feed.hpp"

// How many times we were called in each channel, as in Discord's red numbers.
class MentionCounts {
 public:
  static constexpr size_t most = 64;
  struct Item {
    int64_t server = 0;  // 0 = not known yet, -1 = private chat
    uint32_t count = 0;
    int64_t ask_at = 0;
  };

  // What Discord says when we connect: it replaces everything.
  void reset(const std::vector<std::pair<int64_t, int>> &unread) {
    std::map<int64_t, Item> old;
    old.swap(_items);
    for (const auto &entry : unread) {
      if (entry.first <= 0 || entry.second <= 0 || _items.size() >= most ||
          _gone.count(entry.first))
        continue;
      Item item;
      item.count = static_cast<uint32_t>(entry.second);
      const auto known = old.find(entry.first);
      if (known != old.end()) item.server = known->second.server;
      _items[entry.first] = item;
    }
  }
  // The channel does not exist any more: Discord may still count it.
  void gone(int64_t channel) {
    clear(channel);
    if (_gone.size() < most) _gone.insert(channel);
  }
  void add(int64_t server, int64_t channel) {
    if (channel <= 0 || (!_items.count(channel) && _items.size() >= most))
      return;
    Item &item = _items[channel];
    item.server = server;
    ++item.count;
  }
  bool clear(int64_t channel) { return _items.erase(channel) > 0; }
  void set(int64_t channel, int count) {
    const auto it = _items.find(channel);
    if (count <= 0)
      clear(channel);
    else if (it != _items.end())
      it->second.count = static_cast<uint32_t>(count);
  }
  bool has(int64_t channel) const { return _items.count(channel) > 0; }

  // A channel whose server must be asked, 0 = none.
  int64_t unknown(int64_t now) {
    for (auto &item : _items)
      if (!item.second.server && now >= item.second.ask_at) {
        item.second.ask_at = now + 60000;
        return item.first;
      }
    return 0;
  }
  void resolve(int64_t channel, int64_t server) {
    const auto it = _items.find(channel);
    if (it != _items.end()) it->second.server = server;
  }
  void forget() {
    _items.clear();
    _gone.clear();
  }

  void fill(IPCStruct::Badges &out, bool servers = true) const {
    out.size = 0;
    for (const auto &item : _items)
      if (out.size < std::size(out.items) &&
          (servers || item.second.server == IPCStruct::direct_messages))
        out.items[out.size++] = {item.second.server, item.first,
                                 item.second.count};
  }

 private:
  std::map<int64_t, Item> _items;
  std::set<int64_t> _gone;
};

// The slow part of notices: pictures, files for Ultrahand, and telling Discord
// what has been read. step() runs in the thread of the chat, never in the one
// that keeps voice alive.
class NoticeService {
 public:
  using Fetch = ChatService::Fetch;
  using Clock = ChatService::Clock;
  // 50x50 RGBA, empty when there is no picture.
  using Face =
      std::function<std::string(int64_t user, const std::string &avatar)>;
  // shown: the notice is on its way to the screen.
  using Ring = std::function<void(Sound sound, bool shown)>;
  // Puts the time in a title. false: Ultrahand has to write it.
  using Timed = std::function<bool(std::string &title)>;

  // folder: where Ultrahand looks for notices. icons: for their pictures.
  NoticeService(Fetch fetch, Clock clock, Face face, ChatService &chat,
                std::string folder, std::string icons,
                std::function<uint64_t()> tick,
                Timed timed = nullptr)
      : _fetch(std::move(fetch)),
        _clock(std::move(clock)),
        _face(std::move(face)),
        _chat(chat),
        _folder(std::move(folder)),
        _icons(std::move(icons)),
        _tick(std::move(tick)),
        _timed(std::move(timed)) {
    // Left behind if the console was turned off at that moment.
    sweep(_folder, false);
    sweep(_icons, true);
  }

  // The sound of a notice waits for its picture, to come together with it.
  void onShown(Ring ring) { _ring = std::move(ring); }

  // Returns false when there are too many already.
  bool push(const std::string &title, const std::string &text, int duration_ms,
            int64_t user, const std::string &avatar, Sound sound) {
    std::scoped_lock lock(_mutex);
    if (_waiting.size() >= 6) return false;
    _waiting.push_back({title, text, duration_ms, user, avatar, sound});
    return true;
  }

  // The notice of a call (Sound::Ring) is repeated while it rings: each one takes
  // the place of the one before, and nothing is left when it ends.
  void callOver() {
    std::scoped_lock lock(_mutex);
    _waiting.erase(std::remove_if(_waiting.begin(), _waiting.end(),
                                  [](const Waiting &item) {
                                    return item.sound == Sound::Ring;
                                  }),
                   _waiting.end());
    _call_over = true;
  }

  // Secret: only for the requests.
  void account(const std::string &authorization) {
    std::scoped_lock lock(_mutex);
    _authorization = authorization;
  }
  void forget() {
    std::scoped_lock lock(_mutex);
    _authorization.clear();
    _waiting.clear();
    _call_over = true;
    _counts.forget();
  }

  void unread(const std::vector<std::pair<int64_t, int>> &list) {
    std::scoped_lock lock(_mutex);
    _counts.reset(list);
  }
  void called(int64_t server, int64_t channel) {
    std::scoped_lock lock(_mutex);
    _counts.add(server, channel);
  }
  // Read on another device, or marked as unread there.
  void read(int64_t channel, int left) {
    std::scoped_lock lock(_mutex);
    _counts.set(channel, left);
  }
  // false while the text channels of servers are hidden: their numbers wait
  // here, unseen. Those of private chats are always there.
  void showServers(bool visible) { _servers = visible; }
  void fill(IPCStruct::Badges &out) const {
    std::scoped_lock lock(_mutex);
    _counts.fill(out, _servers);
  }

  // One thing at most. Returns false when there was nothing to do.
  bool step() {
    const int64_t now = _clock();
    if (now >= _next_tidy) {
      _next_tidy = now + 2000;
      tidy(now);
    }
    Waiting notice;
    bool found = false, over = false;
    {
      std::scoped_lock lock(_mutex);
      std::swap(over, _call_over);
      if (!_waiting.empty()) {
        notice = std::move(_waiting.front());
        _waiting.pop_front();
        found = true;
      }
    }
    if (over) removeCall();
    if (found) {
      const bool shown = show(notice);
      // A call rings by itself, for as long as it takes.
      if (_ring && notice.sound != Sound::Ring) _ring(notice.sound, shown);
      return true;
    }
    return acknowledge() || resolve(now);
  }

 private:
  struct Waiting {
    std::string title, text;
    int duration_ms = 0;
    int64_t user = 0;
    std::string avatar;
    Sound sound = Sound::Mention;
  };
  struct Shown {
    std::string notice, icon;
    int64_t until;
  };

  const Fetch _fetch;
  const Clock _clock;
  const Face _face;
  ChatService &_chat;
  const std::string _folder, _icons;
  const std::function<uint64_t()> _tick;
  const Timed _timed;
  Ring _ring;

  std::atomic<bool> _servers{true};
  mutable std::mutex _mutex;  // never held during a request
  std::string _authorization;
  std::deque<Waiting> _waiting;
  bool _call_over = false;
  MentionCounts _counts;

  static constexpr char prefix[] = "swiscord";

  // Only used by step().
  std::vector<Shown> _shown;
  std::string _call_notice;  // its file
  int64_t _next_tidy = 0, _next_resolve = 0;

  void removeCall() {
    if (!_call_notice.empty()) remove(_call_notice.c_str());
    _call_notice.clear();
  }

  // Ultrahand looks for the extension: with the final name the file is already
  // complete. The picture has the name of the file up to the dash.
  bool show(const Waiting &notice) {
    std::string name = prefix, icon;
    const std::string pixels =
        notice.user > 0 && !notice.avatar.empty() && _face
            ? _face(notice.user, notice.avatar)
            : "";
    if (!pixels.empty()) {
      const std::string own = name + std::to_string(notice.user);
      icon = _icons + own + ".rgba";
      if (write(icon, pixels)) {
        name = own;
      } else {
        remove(icon.c_str());
        icon.clear();
      }
    }
    const std::string path =
        _folder + name + "-" + std::to_string(_tick());
    if (notice.sound == Sound::Ring) {
      removeCall();
      _call_notice = path + ".notify";
    }
    std::string title = notice.title;
    const bool timed = _timed && _timed(title);
    if (!write(path + ".tmp",
               Alerts::file(title, notice.text, notice.duration_ms, timed)) ||
        rename((path + ".tmp").c_str(), (path + ".notify").c_str()) != 0) {
      remove((path + ".tmp").c_str());  // no Ultrahand
      if (!icon.empty()) remove(icon.c_str());
      return false;
    }
    if (!icon.empty())
      _shown.push_back({path + ".notify", icon, _clock() + 60000});
    return true;
  }

  // Ultrahand deletes the notice when it goes away: then its picture is not
  // needed either.
  void tidy(int64_t now) {
    for (auto it = _shown.begin(); it != _shown.end();) {
      FILE *file = fopen(it->notice.c_str(), "rb");
      if (file) fclose(file);
      if (file && now < it->until) {
        ++it;
        continue;
      }
      if (file) remove(it->notice.c_str());
      const std::string icon = it->icon;
      it = _shown.erase(it);
      if (std::none_of(_shown.begin(), _shown.end(),
                       [&](const Shown &other) { return other.icon == icon; }))
        remove(icon.c_str());
    }
  }

  // The chat in front of the user has been read.
  bool acknowledge() {
    int64_t channel = 0, message = 0;
    if (!_chat.seen(channel, message)) return false;
    std::string authorization;
    {
      std::scoped_lock lock(_mutex);
      if (!_counts.clear(channel)) return false;
      authorization = _authorization;
    }
    // Bots have no list of what they read.
    if (!authorization.empty() && authorization.compare(0, 4, "Bot "))
      _fetch(authorization, "POST",
             "channels/" + std::to_string(channel) + "/messages/" +
                 std::to_string(message) + "/ack",
             "{\"token\":null}");
    return true;
  }

  bool resolve(int64_t now) {
    if (now < _next_resolve) return false;
    std::string authorization;
    int64_t channel = 0;
    {
      std::scoped_lock lock(_mutex);
      if (_authorization.empty()) return false;
      authorization = _authorization;
      channel = _counts.unknown(now);
    }
    if (!channel) return false;
    const auto reply = _fetch(authorization, "GET",
                              "channels/" + std::to_string(channel), "");
    _next_resolve =
        now + (reply.status == 429 ? std::clamp(reply.retry_ms, 1000, 60000)
                                   : 500);
    std::scoped_lock lock(_mutex);
    if (reply.status == 403 || reply.status == 404) {
      _counts.gone(channel);  // not ours any more
    } else if (reply.status == 200) {
      rapidjson::Document document;
      document.Parse(reply.text.data(), reply.text.size());
      if (!document.HasParseError() && document.IsObject()) {
        const int64_t server = ChatFeed::id(document, "guild_id");
        _counts.resolve(channel,
                        server > 0 ? server : IPCStruct::direct_messages);
      }
    }
    return true;
  }

  static bool write(const std::string &path, const std::string &content) {
    FILE *file = fopen(path.c_str(), "wb");
    if (!file) return false;
    const bool good =
        fwrite(content.data(), 1, content.size(), file) == content.size();
    return fclose(file) == 0 && good;
  }

  // Our own files only. The icon without a number stays: it is installed.
  static void sweep(const std::string &path, bool icons) {
    DIR *folder = opendir(path.c_str());
    if (!folder) return;
    std::vector<std::string> old;
    while (const dirent *item = readdir(folder)) {
      const char *name = item->d_name;
      if (std::strncmp(name, prefix, sizeof(prefix) - 1)) continue;
      const char next = name[sizeof(prefix) - 1];
      const bool person = next >= '0' && next <= '9';
      if (person || (!icons && next == '-')) old.push_back(name);
    }
    closedir(folder);
    for (const auto &name : old) remove((path + name).c_str());
  }
};
