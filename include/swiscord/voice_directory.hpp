#pragma once

#include <algorithm>
#include <cmath>
#include <common/ipc_structures.hpp>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "memory_limits.hpp"

// Who is in which voice channel, for every server of the account. The calls of
// the private chats are a server of their own: IPCStruct::direct_messages.
// No platform dependencies: tests/test_voice_directory.py builds it on the host.
class VoiceDirectory {
 public:
  struct Entry {
    IPCStruct::DiscordUser user{};
    int64_t server = 0;
    int64_t channel = 0;
    uint32_t flags = 0;
    bool known = false;  // The name is the real one.
    int64_t asked = -1;  // When we last requested it.
  };

  void clear() { _entries.clear(); }

  // channel 0 = left. An empty name keeps the one we already had.
  void update(int64_t server, int64_t channel, int64_t user,
              const std::string &name, const std::string &avatar,
              uint32_t flags) {
    if ((server <= 0 && server != IPCStruct::direct_messages) || user <= 0)
      return;
    auto it = find(server, user);
    if (channel <= 0) {
      if (it != _entries.end()) _entries.erase(it);
      return;
    }
    if (it == _entries.end()) {
      if (_entries.size() >= SwiscordLimits::voice_members) return;
      Entry entry;
      entry.server = server;
      entry.user = IPCStruct::create_discord_user(user, placeholder(user), "");
      it = _entries.insert(_entries.end(), entry);
    }
    it->channel = channel;
    it->flags = flags;
    rename(*it, name, avatar);
  }

  void resolve(int64_t server, int64_t user, const std::string &name,
               const std::string &avatar) {
    const auto it = find(server, user);
    if (it != _entries.end()) rename(*it, name, avatar);
  }

  void removeServer(int64_t server) {
    _entries.erase(std::remove_if(_entries.begin(), _entries.end(),
                                  [server](const Entry &entry) {
                                    return entry.server == server;
                                  }),
                   _entries.end());
  }

  // A private call that ended, or whose list arrives again.
  void removeChannel(int64_t channel) {
    _entries.erase(std::remove_if(_entries.begin(), _entries.end(),
                                  [channel](const Entry &entry) {
                                    return entry.channel == channel;
                                  }),
                   _entries.end());
  }
  // How many people are in, without us.
  size_t others(int64_t channel, int64_t self) const {
    return static_cast<size_t>(
        std::count_if(_entries.begin(), _entries.end(),
                      [channel, self](const Entry &entry) {
                        return entry.channel == channel && entry.user.id != self;
                      }));
  }

  // Voice states of the first connection come without names. Returns the users
  // to ask Discord about; the same user again only after a minute.
  std::vector<int64_t> unknown(int64_t server, int64_t now_ms,
                               size_t limit = 100) {
    std::vector<int64_t> users;
    for (auto &entry : _entries) {
      if (users.size() >= limit) break;
      if (entry.server != server || entry.known ||
          (entry.asked >= 0 && now_ms - entry.asked < 60000)) {
        continue;
      }
      entry.asked = now_ms;
      users.push_back(entry.user.id);
    }
    return users;
  }

  const Entry *get(int64_t server, int64_t user) const {
    for (const auto &entry : _entries)
      if (entry.server == server && entry.user.id == user) return &entry;
    return nullptr;
  }

  const std::vector<Entry> &entries() const { return _entries; }

 private:
  std::vector<Entry> _entries;

  std::vector<Entry>::iterator find(int64_t server, int64_t user) {
    return std::find_if(_entries.begin(), _entries.end(),
                        [server, user](const Entry &entry) {
                          return entry.server == server && entry.user.id == user;
                        });
  }

  static void rename(Entry &entry, const std::string &name,
                     const std::string &avatar) {
    if (name.empty()) return;
    entry.user = IPCStruct::create_discord_user(entry.user.id, name, avatar);
    entry.known = true;
  }

  static std::string placeholder(int64_t user) {
    const std::string digits = std::to_string(user);
    return "Utente " +
           digits.substr(digits.size() > 4 ? digits.size() - 4 : 0);
  }
};

// Volume of each person, kept across calls and restarts.
class UserVolumes {
 public:
  static constexpr float max_volume = 2.0f;

  float get(int64_t user) const {
    const auto it = _volumes.find(user);
    return it == _volumes.end() ? 1.0f : it->second;
  }

  bool set(int64_t user, float volume) {
    if (user <= 0 || !std::isfinite(volume)) return false;
    volume = std::clamp(volume, 0.0f, max_volume);
    if (std::fabs(volume - get(user)) < 0.001f) return false;
    if (std::fabs(volume - 1.0f) < 0.001f) {
      _volumes.erase(user);
    } else {
      if (_volumes.size() >= SwiscordLimits::saved_volumes &&
          !_volumes.count(user)) {
        return false;
      }
      _volumes[user] = volume;
    }
    return true;
  }

  std::string serialize() const {
    std::string text;
    char line[64];
    for (const auto &item : _volumes) {
      std::snprintf(line, sizeof(line), "%lld %d\n",
                    static_cast<long long>(item.first),
                    static_cast<int>(std::lround(item.second * 100)));
      text += line;
    }
    return text;
  }

  void parse(const std::string &text) {
    _volumes.clear();
    size_t start = 0;
    while (start < text.size()) {
      size_t end = text.find('\n', start);
      if (end == std::string::npos) end = text.size();
      const std::string line = text.substr(start, end - start);
      long long user = 0;
      int percent = 0;
      if (std::sscanf(line.c_str(), "%lld %d", &user, &percent) == 2)
        set(user, static_cast<float>(std::clamp(percent, 0, 200)) / 100);
      start = end + 1;
    }
  }

 private:
  std::map<int64_t, float> _volumes;
};
