#pragma once

#include <algorithm>
#include <common/ipc_structures.hpp>
#include <common/language.hpp>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "chat_feed.hpp"
#include "sound_board.hpp"

// What is worth a notice over the game, and how Ultrahand wants it written.
// No platform dependencies: tests/test_alerts.py builds it on the host.
namespace Alerts {

struct Mention {
  int64_t server = 0, channel = 0;  // server -1 = private chat
  int64_t user = 0;
  std::string author, avatar, text;
  bool direct = false;         // the person, or everyone
  bool call = false;           // "started a call", in a private chat
  std::vector<int64_t> roles;  // otherwise only if we have one of these
};

inline bool is_message(const std::string &raw) {
  return raw.find("\"t\":\"MESSAGE_") != std::string::npos;
}

// A raw Gateway event. Most messages are discarded without being parsed.
// servers: false = only private chats count.
inline bool read_mention(const std::string &raw, int64_t self, Mention &out,
                         bool servers = true) {
  const auto has = [&raw](const std::string &text) {
    return raw.find(text) != std::string::npos;
  };
  // A server may also be named inside a private message, by a forwarded one.
  if (self <= 0 || !has("\"t\":\"MESSAGE_CREATE\"") ||
      (has("\"guild_id\":\"") && !has("\"message_reference\":{") &&
       (!servers || (!has("\"" + std::to_string(self) + "\"") &&
                     !has("\"mention_everyone\":true") &&
                     !has("\"mention_roles\":[\"")))))
    return false;
  rapidjson::Document document;
  document.Parse(raw.data(), raw.size());
  if (document.HasParseError()) return false;
  const auto *data = ChatFeed::member(document, "d");
  if (!data || ChatFeed::text(document, "t") != "MESSAGE_CREATE") return false;
  out = {};
  out.server = ChatFeed::id(*data, "guild_id");
  out.channel = ChatFeed::id(*data, "channel_id");
  IPCStruct::ChatMessage message{};
  const bool direct = out.server <= 0;  // everything there is for us
  const bool call = direct && ChatFeed::number(*data, "type") == 3;
  if ((!direct && !servers) || out.channel <= 0 ||
      !ChatFeed::parse(*data, self, message) ||
      message.author.id == self ||
      ((message.flags & IPCStruct::ChatFlag::System) && !call))
    return false;
  if (direct) out.server = IPCStruct::direct_messages;
  out.call = call;
  out.user = message.author.id;
  out.author = message.author.name;
  out.avatar = message.author.avatar;
  out.text = message.text;
  out.direct = direct || (message.flags & IPCStruct::ChatFlag::Mention);
  if (const auto *roles = ChatFeed::member(*data, "mention_roles"))
    if (roles->IsArray())
      for (const auto &role : roles->GetArray())
        if (role.IsString())
          out.roles.push_back(DiscordLists::snowflake(role.GetString(),
                                                      role.GetStringLength()));
  return out.direct || !out.roles.empty();
}

// The channel was read somewhere else. left: what is still unread there.
inline bool read_ack(const std::string &raw, int64_t &channel, int &left) {
  if (raw.find("\"t\":\"MESSAGE_ACK\"") == std::string::npos) return false;
  rapidjson::Document document;
  document.Parse(raw.data(), raw.size());
  if (document.HasParseError()) return false;
  const auto *data = ChatFeed::member(document, "d");
  if (!data) return false;
  channel = ChatFeed::id(*data, "channel_id");
  left = ChatFeed::number(*data, "mention_count");
  return channel > 0;
}

// How many ordinary letters are as wide as this one: 2 for those of the far
// east, 0 for the bytes after the first one of a letter.
inline size_t columns(unsigned char first) {
  return (first & 0xC0) == 0x80 ? 0 : first >= 0xE3 ? 2 : 1;
}
inline size_t width(const std::string &text) {
  size_t total = 0;
  for (const char c : text) total += columns(static_cast<unsigned char>(c));
  return total;
}

// One paragraph, cut between two letters.
inline std::string shorten(const std::string &text, size_t most) {
  std::string out;
  bool space = true;
  for (const char c : text) {
    const bool blank = c == ' ' || c == '\n' || c == '\r' || c == '\t';
    if (blank && space) continue;
    if (!blank && static_cast<unsigned char>(c) < 0x20) continue;
    out += blank ? ' ' : c;
    space = blank;
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  if (width(out) <= most) return out;
  size_t end = 0, used = 0;
  for (; end < out.size(); ++end) {
    used += columns(static_cast<unsigned char>(out[end]));
    if (used > most) break;
  }
  out.resize(end);
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out + "...";
}

// Who and where, on one line of Ultrahand's notice, with the time.
inline std::string title(const std::string &author, const std::string &place) {
  constexpr size_t line = 34;
  const auto cut = [](const std::string &text, size_t most) {
    const std::string whole = shorten(text, text.size());
    return width(whole) <= most ? whole : shorten(whole, most - 3);
  };
  if (place.empty()) return cut(author, line);
  const std::string who = cut(author, line / 2);
  return Language::fill(tr("%1 in %2"),
                        {who, cut(place, line - 4 - width(who))});
}

// The content of a .notify file. The sound is ours: Ultrahand stays silent. It
// writes the time as "4:42 PM": timed when the title already has ours.
inline std::string file(const std::string &title, const std::string &text,
                        int duration_ms, bool timed = false) {
  rapidjson::StringBuffer buffer;
  rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
  writer.StartObject();
  writer.Key("title");
  writer.String(title.c_str(), title.size());
  if (timed) {
    writer.Key("show_time");
    writer.String("false");  // Ultrahand reads it as text
  }
  writer.Key("text");
  writer.String(text.c_str(), text.size());
  writer.Key("font_size");
  writer.Int(22);
  writer.Key("duration");
  writer.Int(duration_ms);
  writer.Key("silent");
  writer.Bool(true);
  writer.EndObject();
  return std::string(buffer.GetString(), buffer.GetSize());
}

// A crowd coming in must not cover the game.
class Limiter {
 public:
  static constexpr size_t most = 4;
  static constexpr int64_t window_ms = 10000;

  bool allow(int64_t now) {
    while (!_times.empty() && now - _times.front() >= window_ms)
      _times.pop_front();
    if (_times.size() >= most) return false;
    _times.push_back(now);
    return true;
  }

 private:
  std::deque<int64_t> _times;
};

// Our own call and stream seen from the outside: which sound a change makes.
// The encryption is negotiated again every time someone comes in: while it is
// "Connecting" nothing happened yet.
class CallCues {
 public:
  template <typename Play>
  void update(const IPCStruct::VoiceStatus &voice,
              const IPCStruct::GoLiveStatus &live, Play play) {
    using State = IPCStruct::VoiceConnectionState;
    if (voice.state == State::Connected) {
      if (!_in_call) play(Sound::Join);
      _in_call = true;
    } else if (voice.state != State::Connecting) {
      if (_in_call) play(Sound::Leave);
      _in_call = false;
    }
    const bool streaming = live.state == IPCStruct::GoLiveState::Live;
    if (streaming != _streaming && _in_call)
      play(streaming ? Sound::StreamOn : Sound::StreamOff);
    _streaming = streaming;
  }

 private:
  bool _in_call = false, _streaming = false;
};

}  // namespace Alerts
