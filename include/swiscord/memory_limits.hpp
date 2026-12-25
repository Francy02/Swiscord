#pragma once

#include <cstddef>
#include <string>

// Resource budgets are independent of the number of guilds/events in an account.
namespace SwiscordLimits {
constexpr size_t http_wire_bytes = 1024 * 1024;
constexpr size_t http_body_bytes = 2 * 1024 * 1024;
constexpr size_t cached_guilds = 4;
constexpr size_t channels_per_guild = 500;
constexpr size_t voice_members = 2000;  // in every server, about 200 KB
constexpr size_t saved_volumes = 500;

inline bool append(std::string &target, const char *data, size_t size,
                   size_t limit) {
  if (target.size() > limit || size > limit - target.size()) return false;
  target.append(data, size);
  return true;
}

// Keep the active voice guild/channel when evicting unused cache entries.
template <typename Map, typename Key>
bool make_room(Map &cache, const Key &key, const Key &active, size_t limit) {
  if (cache.find(key) != cache.end()) return true;
  while (cache.size() >= limit) {
    auto victim = cache.begin();
    while (victim != cache.end() && victim->first == active) ++victim;
    if (victim == cache.end()) return false;
    cache.erase(victim);
  }
  return true;
}
}  // namespace SwiscordLimits
