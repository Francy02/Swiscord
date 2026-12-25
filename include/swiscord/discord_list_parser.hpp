#pragma once

#include <common/ipc_structures.hpp>
#include <sleepy_discord/json_wrapper.h>
#include <limits>
#include <algorithm>
#include <type_traits>
#include <vector>

#include "memory_limits.hpp"

// REST list responses contain large permission/role/member objects. Retain only
// IDs, names and channel types, without constructing a DOM or Sleepy models.
namespace DiscordLists {
inline int64_t snowflake(const char *value, size_t length) {
  int64_t result = 0;
  for (size_t i = 0; i < length; ++i) {
    if (value[i] < '0' || value[i] > '9' ||
        result > (std::numeric_limits<int64_t>::max() - (value[i] - '0')) / 10)
      return 0;
    result = result * 10 + value[i] - '0';
  }
  return result;
}

// Voice channels, categories and the text channels that can be read here.
inline bool listed(int type) {
  using Type = IPCStruct::DiscordChannelType;
  return type == static_cast<int>(Type::SERVER_VOICE) ||
         type == static_cast<int>(Type::SERVER_CATEGORY) ||
         type == static_cast<int>(Type::SERVER_TEXT) ||
         type == static_cast<int>(Type::GUILD_NEWS);
}

template <typename Item>
struct Handler : rapidjson::BaseReaderHandler<rapidjson::UTF8<>, Handler<Item>> {
  std::vector<Item> &items;
  int64_t server_id;
  size_t limit;
  unsigned depth = 0;
  bool array_root = false;
  std::string key, name, icon;
  int64_t id = 0, parent = 0;
  int type = -1, position = 0;

  Handler(std::vector<Item> &out, int64_t guild, size_t max)
      : items(out), server_id(guild), limit(max) {}

  bool StartArray() {
    if (depth == 0) array_root = true;
    ++depth;
    return true;
  }
  bool EndArray(size_t) { --depth; return true; }
  bool StartObject() {
    ++depth;
    if (depth == 2) {
      id = parent = 0;
      name.clear();
      icon.clear();
      type = -1;
      position = 0;
    }
    return true;
  }
  bool EndObject(size_t) {
    if (depth == 2 && id != 0 && items.size() < limit) {
      if constexpr (std::is_same_v<Item, IPCStruct::DiscordServer>) {
        items.push_back(IPCStruct::create_discord_server(name, id, icon));
      } else if (listed(type)) {
        items.push_back(IPCStruct::create_discord_channel(
            name, server_id, id, static_cast<IPCStruct::DiscordChannelType>(type),
            position, parent));
      }
    }
    --depth;
    return true;
  }
  bool Key(const char *value, size_t length, bool) {
    if (depth == 2) key.assign(value, std::min<size_t>(length, 64));
    return true;
  }
  bool String(const char *value, size_t length, bool) {
    if (depth == 2) {
      if (key == "id") id = snowflake(value, length);
      else if (key == "name") name.assign(value, std::min<size_t>(length, 512));
      else if (key == "icon") icon.assign(value, std::min<size_t>(length, 64));
      else if (key == "parent_id") parent = snowflake(value, length);
    }
    return true;
  }
  bool Int(int value) {
    if (depth == 2 && key == "type") type = value;
    if (depth == 2 && key == "position") position = value;
    return true;
  }
  bool Uint(unsigned value) {
    return Int(value > 100000 ? -1 : static_cast<int>(value));
  }
};

template <typename Item>
bool parse(const std::string &json, std::vector<Item> &items, size_t limit,
           int64_t server_id = 0) {
  items.clear();
  Handler<Item> handler(items, server_id, limit);
  rapidjson::MemoryStream stream(json.data(), json.size());
  rapidjson::Reader reader;
  if (!reader.Parse(stream, handler) || !handler.array_root) {
    items.clear();
    return false;
  }
  return true;
}

// As the user has arranged them. Those that are not in the list are new: Discord
// puts them at the top.
inline void sort_servers(std::vector<IPCStruct::DiscordServer> &servers,
                         const std::vector<int64_t> &order) {
  const auto place = [&order](const IPCStruct::DiscordServer &server) {
    const auto it = std::find(order.begin(), order.end(), server.id);
    return it == order.end() ? -1 : it - order.begin();
  };
  if (!order.empty())
    std::stable_sort(servers.begin(), servers.end(),
                     [&place](const auto &a, const auto &b) {
                       return place(a) < place(b);
                     });
}

// As Discord shows them: channels without a category first, then each category
// followed by its channels.
inline void sort_channels(std::vector<IPCStruct::DiscordChannel> &channels) {
  using Channel = IPCStruct::DiscordChannel;
  constexpr auto category = IPCStruct::DiscordChannelType::SERVER_CATEGORY;
  const auto before = [](const Channel &a, const Channel &b) {
    // Text channels come before voice, whatever their number says.
    const bool x = a.type == IPCStruct::DiscordChannelType::SERVER_VOICE;
    const bool y = b.type == IPCStruct::DiscordChannelType::SERVER_VOICE;
    if (x != y) return y;
    return a.position != b.position ? a.position < b.position : a.id < b.id;
  };
  std::vector<Channel> groups, sorted;
  for (const auto &item : channels)
    if (item.type == category) groups.push_back(item);
  std::sort(groups.begin(), groups.end(), before);
  std::sort(channels.begin(), channels.end(), before);
  const auto known = [&groups](int64_t id) {
    return std::any_of(groups.begin(), groups.end(),
                       [id](const Channel &group) { return group.id == id; });
  };
  sorted.reserve(channels.size());
  for (const auto &item : channels)
    if (item.type != category && !known(item.parentId)) sorted.push_back(item);
  for (const auto &group : groups) {
    sorted.push_back(group);
    for (const auto &item : channels)
      if (item.type != category && item.parentId == group.id) sorted.push_back(item);
  }
  channels = std::move(sorted);
}
}  // namespace DiscordLists
