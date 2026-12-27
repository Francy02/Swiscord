#pragma once

// Sets the options of rapidjson for the whole program: always through it.
#include <sleepy_discord/json_wrapper.h>

#include <algorithm>
#include <atomic>
#include <common/ipc_structures.hpp>
#include <common/language.hpp>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "discord_list_parser.hpp"

// The text chat on screen: one channel at a time, only while somebody looks.
// No platform dependencies: tests/test_chat.py builds it on the host.

// How many pictures were read, and why some stayed a line of text. For the log:
// only numbers, nothing of what they are.
struct PicturesSeen {
  std::atomic<uint32_t> shown{0}, too_many{0}, hidden{0}, no_size{0},
      elsewhere{0};
};

// The messages of a channel, from Discord's JSON to what the screen shows.
class ChatFeed {
 public:
  using Message = IPCStruct::ChatMessage;
  using Value = rapidjson::Value;
  static constexpr size_t max_messages = 100;
  static inline PicturesSeen seen_pictures;

  void clear() {
    _messages.clear();
    _links.clear();
  }
  const std::vector<Message> &messages() const { return _messages; }
  // Where a picture of a message is, empty when we do not have it.
  std::string picture(int64_t message, size_t index) const {
    const auto it = _links.find(message);
    return it == _links.end() || index >= it->second.size() ? std::string()
                                                            : it->second[index];
  }

  // The answer of GET /messages, newest first. Returns how many there were, or
  // -1 when it is not a list.
  // latest: the messages are a whole stretch, those missing were deleted.
  int load(const std::string &json, int64_t self, bool latest = false) {
    rapidjson::Document document;
    document.Parse(json.data(), json.size());
    if (document.HasParseError() || !document.IsArray()) return -1;
    std::vector<Message> fresh;
    std::vector<Links> links;
    for (const auto &item : document.GetArray()) {
      Message message{};
      Links found;
      if (!read(item, self, message, &found)) continue;
      fresh.push_back(message);
      links.push_back(std::move(found));
    }
    // Nothing in common and all newer: what is in between was never seen.
    if (!fresh.empty() && !_messages.empty()) {
      const auto older = [](const Message &a, const Message &b) {
        return a.id < b.id;
      };
      const auto range = std::minmax_element(fresh.begin(), fresh.end(), older);
      if (range.first->id > _messages.back().id &&
          document.Size() >= requested)
        _messages.clear();
      const int64_t first = range.first->id, last = range.second->id;
      if (latest)
        _messages.erase(std::remove_if(_messages.begin(), _messages.end(),
                                       [=](const Message &message) {
                                         return message.id >= first &&
                                                message.id <= last;
                                       }),
                        _messages.end());
    }
    for (size_t i = 0; i < fresh.size(); ++i) put(fresh[i], std::move(links[i]));
    for (auto it = _links.begin(); it != _links.end();)
      it = has(it->first) ? std::next(it) : _links.erase(it);
    return static_cast<int>(document.Size());
  }
  static constexpr size_t requested = 30;

  bool add(const Value &data, int64_t self) {
    Message message{};
    Links links;
    if (!read(data, self, message, &links)) return false;
    put(message, std::move(links));
    return true;
  }
  // Only the messages we have: an old one must not appear at the bottom.
  bool edit(const Value &data, int64_t self) {
    Message message{};
    Links links;
    if (!read(data, self, message, &links) || !has(message.id)) return false;
    put(message, std::move(links));
    return true;
  }
  bool remove(int64_t id) {
    const auto it = find(id);
    if (it == _messages.end() || it->id != id) return false;
    _messages.erase(it);
    _links.erase(id);
    return true;
  }

  static const Value *member(const Value &object, const char *name) {
    if (!object.IsObject()) return nullptr;
    const auto it = object.FindMember(name);
    return it == object.MemberEnd() || it->value.IsNull() ? nullptr
                                                          : &it->value;
  }
  static std::string text(const Value &object, const char *name) {
    const Value *value = member(object, name);
    return value && value->IsString()
               ? std::string(value->GetString(), value->GetStringLength())
               : std::string();
  }
  static int64_t id(const Value &object, const char *name) {
    const Value *value = member(object, name);
    return value && value->IsString()
               ? DiscordLists::snowflake(value->GetString(),
                                         value->GetStringLength())
               : 0;
  }
  // Only words: a picture is a line that says so.
  static bool parse(const Value &data, int64_t self, Message &out) {
    return read(data, self, out, nullptr);
  }
  static int number(const Value &object, const char *name) {
    const Value *value = member(object, name);
    return value && value->IsInt() ? value->GetInt() : 0;
  }
  static std::string name(const Value &user) {
    const std::string global = text(user, "global_name");
    return global.empty() ? text(user, "username") : global;
  }

 private:
  using Links = std::vector<std::string>;  // of the pictures of a message
  std::vector<Message> _messages;  // oldest first
  std::map<int64_t, Links> _links;

  std::vector<Message>::iterator find(int64_t id) {
    return std::lower_bound(
        _messages.begin(), _messages.end(), id,
        [](const Message &message, int64_t value) { return message.id < value; });
  }

  bool has(int64_t id) {
    const auto it = find(id);
    return it != _messages.end() && it->id == id;
  }

  void put(const Message &message, Links links) {
    place(message);
    if (links.empty() || !has(message.id))
      _links.erase(message.id);
    else
      _links[message.id] = std::move(links);
  }
  void place(const Message &message) {
    const auto it = find(message.id);
    if (it != _messages.end() && it->id == message.id) {
      *it = message;
      return;
    }
    if (_messages.size() >= max_messages) {
      if (it == _messages.begin()) return;
      const auto index = it - _messages.begin() - 1;
      _links.erase(_messages.front().id);
      _messages.erase(_messages.begin());
      _messages.insert(_messages.begin() + index, message);
    } else {
      _messages.insert(it, message);
    }
  }

  static bool flag(const Value &object, const char *name) {
    const Value *value = member(object, name);
    return value && value->IsBool() && value->GetBool();
  }
  static size_t count(const Value &object, const char *name) {
    const Value *value = member(object, name);
    return value && value->IsArray() ? value->Size() : 0;
  }

  // <@1> becomes a name, <:smile:2> becomes :smile:, and the signs that only
  // change the style of the text are removed.
  static std::string readable(const std::string &raw, const Value &message) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size();) {
      if (raw[i] == '<') {
        const size_t end = raw.find('>', i);
        std::string known;
        if (end != std::string::npos && end - i < 80 &&
            code(raw.substr(i + 1, end - i - 1), message, known)) {
          out += known;
          i = end + 1;
          continue;
        }
      }
      if (raw.compare(i, 2, "||") == 0) {
        const size_t end = raw.find("||", i + 2);
        if (end != std::string::npos) {
          out += "[spoiler]";
          i = end + 2;
          continue;
        }
      }
      if (raw.compare(i, 3, "```") == 0) {
        i += 3;
        continue;
      }
      if (raw.compare(i, 2, "**") == 0 || raw.compare(i, 2, "~~") == 0) {
        i += 2;
        continue;
      }
      if (raw[i] == '\r') {
        ++i;
        continue;
      }
      out += raw[i] == '\t' ? ' ' : raw[i];
      ++i;
    }
    return out;
  }

  static bool code(const std::string &inside, const Value &message,
                   std::string &out) {
    if (inside.size() < 2) return false;
    const auto digits = [](const std::string &value) {
      return !value.empty() &&
             value.find_first_not_of("0123456789") == std::string::npos;
    };
    if (inside[0] == '@') {
      if (inside[1] == '&' && digits(inside.substr(2))) {
        out = tr("@role");
        return true;
      }
      const std::string user = inside.substr(inside[1] == '!' ? 2 : 1);
      if (!digits(user)) return false;
      out = tr("@user");
      const Value *mentions = member(message, "mentions");
      if (mentions && mentions->IsArray())
        for (const auto &item : mentions->GetArray())
          if (text(item, "id") == user) out = "@" + name(item);
      return true;
    }
    if (inside[0] == '#' && digits(inside.substr(1))) {
      out = tr("#channel");
      return true;
    }
    const size_t start = inside[0] == ':' ? 1 : inside.compare(0, 2, "a:") == 0 ? 2 : 0;
    const size_t end = start ? inside.find(':', start) : std::string::npos;
    if (end != std::string::npos && end > start && digits(inside.substr(end + 1))) {
      out = ":" + inside.substr(start, end - start) + ":";
      return true;
    }
    return false;
  }

  // The console has no letters for these.
  static std::string emoji(const std::string &text) {
    static constexpr struct { uint32_t code; const char *name; } known[] = {
        {0x1F602, "joy"}, {0x1F923, "rofl"}, {0x1F600, "grinning"},
        {0x1F603, "smiley"}, {0x1F604, "smile"}, {0x1F601, "grin"},
        {0x1F606, "laughing"}, {0x1F605, "sweat_smile"}, {0x1F609, "wink"},
        {0x1F60A, "blush"}, {0x1F642, "slight_smile"}, {0x1F643, "upside_down"},
        {0x1F60D, "heart_eyes"}, {0x1F970, "smiling_face_with_3_hearts"},
        {0x1F618, "kissing_heart"}, {0x1F60E, "sunglasses"},
        {0x1F62D, "sob"}, {0x1F622, "cry"}, {0x1F614, "pensive"},
        {0x1F621, "rage"}, {0x1F620, "angry"}, {0x1F631, "scream"},
        {0x1F633, "flushed"}, {0x1F914, "thinking"}, {0x1F644, "rolling_eyes"},
        {0x1F610, "neutral_face"}, {0x1F634, "sleeping"}, {0x1F61C, "stuck_out_tongue_winking_eye"},
        {0x1F61B, "stuck_out_tongue"}, {0x1F97A, "pleading_face"}, {0x1F973, "partying_face"},
        {0x1F92F, "exploding_head"}, {0x1F480, "skull"}, {0x1F4A9, "poop"},
        {0x1F44D, "thumbsup"}, {0x1F44E, "thumbsdown"}, {0x1F44C, "ok_hand"},
        {0x1F44F, "clap"}, {0x1F64F, "pray"}, {0x1F4AA, "muscle"},
        {0x1F44B, "wave"}, {0x1F525, "fire"}, {0x1F4AF, "100"},
        {0x1F389, "tada"}, {0x1F440, "eyes"}, {0x1F494, "broken_heart"},
        {0x1F495, "two_hearts"}, {0x1F499, "blue_heart"}, {0x1F3AE, "video_game"},
        {0x1F680, "rocket"}, {0x2764, "heart"}, {0x2705, "white_check_mark"},
        {0x274C, "x"}, {0x1F3C6, "trophy"}, {0x1F381, "gift"},
        {0x1F384, "christmas_tree"}, {0x1F385, "santa"}};
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
      const auto lead = static_cast<unsigned char>(text[i]);
      const size_t bytes = lead < 0xE0 ? (lead < 0x80 ? 1 : 2) : lead < 0xF0 ? 3 : 4;
      if (bytes < 3 || i + bytes > text.size()) {
        out += text[i++];
        continue;
      }
      uint32_t letter = lead & (bytes == 3 ? 0x0F : 0x07);
      for (size_t k = 1; k < bytes; ++k)
        letter = letter << 6 | (static_cast<unsigned char>(text[i + k]) & 0x3F);
      const char *name = nullptr;
      for (const auto &item : known)
        if (item.code == letter) name = item.name;
      if (name) {
        out += ":" + std::string(name) + ":";
      } else if (letter == 0xFE0F || letter == 0x200D || letter == 0x200B ||
                 (letter >= 0x1F3FB && letter <= 0x1F3FF) || letter >= 0xE0000) {
        // They only change the one before.
      } else if (letter >= 0x1F1E6 && letter <= 0x1F1FF) {
        out += static_cast<char>('A' + letter - 0x1F1E6);  // flags
      } else if (letter >= 0x1F000 && letter < 0x20000) {
        out += ":emoji:";
      } else {
        out.append(text, i, bytes);
      }
      i += bytes;
    }
    return out;
  }

  static void line(std::string &out, const std::string &text) {
    if (text.empty()) return;
    if (!out.empty()) out += "\n";
    out += text;
  }

  // What can be shown as it is, instead of a line of text.
  struct Pictures {
    std::vector<IPCStruct::ChatPicture> items;
    Links links;
  };

  // Only what is on Discord's servers, which make it as small as we need: the
  // console never contacts anybody else because of a message.
  static bool hosted(const std::string &link) {
    constexpr size_t start = 8;
    if (link.compare(0, start, "https://") != 0 ||
        link.size() >= sizeof(IPCStruct::ChatPictureLink::url) ||
        std::any_of(link.begin(), link.end(),
                    [](char c) { return c <= ' ' || c > '~'; }))
      return false;
    const std::string host = link.substr(start, link.find('/', start) - start);
    const std::string end = ".discordapp.net";
    return host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.") ==
               std::string::npos &&
           host.size() > end.size() &&
           host.compare(host.size() - end.size(), end.size(), end) == 0;
  }

  // most: the longest side, 0 = as it is.
  static bool keep(const Value &media, IPCStruct::PictureKind kind, int most,
                   Pictures *shown) {
    if (!shown) return false;
    if (shown->items.size() >= IPCStruct::max_chat_pictures) {
      ++seen_pictures.too_many;
      return false;
    }
    int w = number(media, "width"), h = number(media, "height");
    const std::string link = text(media, "proxy_url");
    if (w <= 0 || h <= 0 || !hosted(link)) {
      ++(w <= 0 || h <= 0 ? seen_pictures.no_size : seen_pictures.elsewhere);
      return false;
    }
    ++seen_pictures.shown;
    const int side = std::max(w, h);
    const int64_t limit = most ? std::min(most, side) : std::min(side, 16384);
    w = std::max<int>(1, static_cast<int>(w * limit / side));
    h = std::max<int>(1, static_cast<int>(h * limit / side));
    shown->items.push_back(
        {static_cast<uint16_t>(w), static_cast<uint16_t>(h), kind});
    shown->links.push_back(link);
    return true;
  }

  static bool attachment(const Value &item, const std::string &type,
                         Pictures *shown) {
    using Kind = IPCStruct::PictureKind;
    constexpr int spoiler = 8;
    const bool video = type.compare(0, 6, "video/") == 0;
    if (!video && type.compare(0, 6, "image/") != 0) return false;
    if ((number(item, "flags") & spoiler) ||
        text(item, "filename").compare(0, 8, "SPOILER_") == 0) {
      ++seen_pictures.hidden;
      return false;
    }
    return keep(item,
                video                 ? Kind::Video
                : type == "image/gif" ? Kind::Moving
                                      : Kind::Still,
                0, shown) &&
           !video;  // it does not play here: its line stays
  }

  // The preview of an address.
  static bool preview(const Value &item, const std::string &type,
                      Pictures *shown) {
    using Kind = IPCStruct::PictureKind;
    if (const Value *image = member(item, "image"))
      return keep(*image, Kind::Still, 0, shown);
    const Value *small = member(item, "thumbnail");
    if (!small) return false;
    const bool large = type == "image" || type == "gifv" || type == "video" ||
                       type == "article";
    return keep(*small,
                type == "gifv"    ? Kind::Moving
                : type == "video" ? Kind::Video
                                  : Kind::Still,
                large ? 0 : 80, shown);
  }

  // Everything that is not text, and is not shown, gets a line of its own.
  static std::string body(const Value &message, Pictures *shown = nullptr) {
    const std::string content = text(message, "content");
    std::string words = readable(content, message), out;
    if (const Value *list = member(message, "attachments"))
      if (list->IsArray())
        for (const auto &item : list->GetArray()) {
          const std::string type = text(item, "content_type");
          if (attachment(item, type, shown)) continue;
          const char *kind = type.compare(0, 6, "image/") == 0   ? tr("Picture")
                             : type.compare(0, 6, "video/") == 0 ? tr("Video")
                             : type.compare(0, 6, "audio/") == 0 ? tr("Audio")
                                                                 : tr("File");
          line(out, "[" + std::string(kind) + "] " + text(item, "filename"));
        }
    if (const Value *list = member(message, "sticker_items"))
      if (list->IsArray())
        for (const auto &item : list->GetArray())
          line(out, "[" + std::string(tr("Sticker")) + "] " + text(item, "name"));
    if (const Value *list = member(message, "embeds"))
      if (list->IsArray())
        for (const auto &item : list->GetArray()) {
          const std::string type = text(item, "type");
          if (preview(item, type, shown) &&
              (type == "image" || type == "gifv")) {
            // The address alone says nothing more than the picture.
            if (content == text(item, "url")) words.clear();
            continue;
          }
          std::string title = text(item, "title");
          if (title.empty()) title = text(item, "description");
          if (title.size() > 300) {
            size_t end = 300;  // not in the middle of a letter
            while (end && (static_cast<unsigned char>(title[end]) & 0xC0) == 0x80) --end;
            title.resize(end);
          }
          if (!title.empty()) line(out, "[" + std::string(tr("Link")) + "] " + readable(title, message));
        }
    if (const Value *poll = member(message, "poll"))
      if (const Value *question = member(*poll, "question"))
        line(out, "[" + std::string(tr("Poll")) + "] " + text(*question, "text"));
    if (const Value *list = member(message, "message_snapshots"))
      if (list->IsArray())
        for (const auto &item : list->GetArray())
          if (const Value *inner = member(item, "message"))
            line(out, "[" + std::string(tr("Forwarded")) + "] " +
                          body(*inner, shown));
    line(words, out);
    return words;
  }

  static const char *event(int type) {
    switch (type) {
      case 0: case 19: case 20: case 23: return nullptr;  // written by someone
      case 3: return tr("started a call.");
      case 4: return tr("changed the name of the group.");
      case 6: return tr("pinned a message.");
      case 7: return tr("joined the server.");
      case 8: case 9: case 10: case 11: return tr("boosted the server!");
      case 18: return tr("started a thread.");
      case 46: return tr("closed a poll.");
      default: return tr("did something that this app does not show.");
    }
  }

  // links: null when pictures cannot be shown.
  static bool read(const Value &data, int64_t self, Message &out,
                   Links *links) {
    const int64_t message_id = id(data, "id");
    const Value *author = member(data, "author");
    if (message_id <= 0 || !author) return false;
    uint32_t flags = 0;
    std::string words;
    Pictures shown;
    const char *what = event(number(data, "type"));
    if (what) {
      flags |= IPCStruct::ChatFlag::System;
      words = what;
    } else {
      words = emoji(body(data, links ? &shown : nullptr));
      if (words.empty() && shown.items.empty())
        words = "[" + std::string(tr("Content not visible here")) + "]";
    }
    if (member(data, "edited_timestamp")) flags |= IPCStruct::ChatFlag::Edited;
    if (flag(data, "mention_everyone")) flags |= IPCStruct::ChatFlag::Mention;
    if (const Value *mentions = member(data, "mentions"))
      if (mentions->IsArray())
        for (const auto &item : mentions->GetArray())
          if (id(item, "id") == self) flags |= IPCStruct::ChatFlag::Mention;
    std::string reply;
    if (number(data, "type") == 19) {
      const Value *original = member(data, "referenced_message");
      const Value *writer = original ? member(*original, "author") : nullptr;
      if (writer) {
        reply = body(*original);
        std::replace(reply.begin(), reply.end(), '\n', ' ');
        reply = name(*writer) + ": " + emoji(reply);
      } else {
        reply = tr("The original message was deleted");
      }
    }
    out = IPCStruct::create_chat_message(
        message_id,
        IPCStruct::create_discord_user(id(*author, "id"), name(*author),
                                       text(*author, "avatar")),
        words, reply, flags);
    out.picture_count = static_cast<uint32_t>(shown.items.size());
    std::copy(shown.items.begin(), shown.items.end(), out.pictures);
    if (links) *links = std::move(shown.links);
    return true;
  }
};

// Decides what to ask Discord and when. step() runs in a thread of its own:
// the network never holds back voice, the stream or the interface.
class ChatService {
 public:
  struct Reply {
    int status = 0;
    std::string text;
    int retry_ms = 0;  // when Discord asks to slow down
  };
  using Fetch = std::function<Reply(const std::string &authorization,
                                    const char *method, const std::string &path,
                                    const std::string &body)>;
  using Clock = std::function<int64_t()>;  // milliseconds
  // The screenshots of the console, for who wants to send one.
  struct Screenshots {
    std::function<size_t(const std::string &id)> size;  // 0 = not there any more
    std::function<std::string(const std::string &id)> name;
    std::function<Reply(const std::string &address, const std::string &id)>
        upload;
  };

  ChatService(Fetch fetch, Clock clock, Screenshots screenshots = {})
      : _fetch(std::move(fetch)),
        _clock(std::move(clock)),
        _screenshots(std::move(screenshots)) {}

  // A message did not leave, and nobody has that chat on screen to see it.
  void onLost(std::function<void(const std::string &reason)> lost) {
    _lost = std::move(lost);
  }

  // channel 0 = closed.
  void open(const std::string &authorization, int64_t self, int64_t channel) {
    std::scoped_lock lock(_mutex);
    if (!authorization.empty()) _authorization = authorization;
    if (self) _self = self;
    _asked_at = _clock();
    if (channel != _channel) {
      _channel = channel;
      _feed.clear();
      _error.clear();
      _loaded = _at_start = _want_older = false;
      ++_version;
    }
    _refresh = true;
    _next_try = 0;
    _active = channel != 0;
  }
  // What was already written still leaves.
  void close() { open("", 0, 0); }
  // Another account from now on.
  void forget() {
    close();
    std::scoped_lock lock(_mutex);
    _outgoing.clear();
    _authorization.clear();
    _self = 0;
  }

  void older() {
    std::scoped_lock lock(_mutex);
    if (_loaded && !_at_start && !_want_older) {
      _want_older = true;
      ++_version;
    }
  }

  // Words, a screenshot of the console, or both.
  void send(int64_t channel, const std::string &text,
            const std::string &screenshot = "") {
    std::scoped_lock lock(_mutex);
    if (channel != _channel || !channel ||
        (text.empty() && screenshot.empty()) || _outgoing.size() >= 5)
      return;
    Outgoing message;
    message.channel = channel;
    message.number = ++_written;
    message.text = text;
    message.screenshot = screenshot;
    _outgoing.push_back(std::move(message));
    _error.clear();
    ++_version;
  }

  // The connection was interrupted: something may have been missed.
  void refresh() {
    std::scoped_lock lock(_mutex);
    _refresh = true;
    _next_try = 0;
  }

  // That channel is in front of the user right now.
  bool showing(int64_t channel) const {
    std::scoped_lock lock(_mutex);
    return _active && channel && channel == _channel;
  }

  // The last message on screen, when there is one.
  bool seen(int64_t &channel, int64_t &message) const {
    std::scoped_lock lock(_mutex);
    if (!_active || !_channel || !_loaded || _feed.messages().empty())
      return false;
    channel = _channel;
    message = _feed.messages().back().id;
    return true;
  }

  // Somebody has the chat on screen. Read without waiting by the Gateway.
  bool active() const { return _active; }
  static bool wants(const std::string &event) {
    return event == "MESSAGE_CREATE" || event == "MESSAGE_UPDATE" ||
           event == "MESSAGE_DELETE" || event == "MESSAGE_DELETE_BULK";
  }

  // A raw Gateway event. True when it was one of ours: nobody else needs it.
  bool gateway(const std::string &raw) {
    const auto is = [&raw](const char *event) {
      return raw.find("\"t\":\"" + std::string(event) + "\"") !=
             std::string::npos;
    };
    // Quotes inside a text are escaped: this is really the event.
    if (raw.find("\"MESSAGE_") == std::string::npos ||
        !(is("MESSAGE_CREATE") || is("MESSAGE_UPDATE") ||
          is("MESSAGE_DELETE") || is("MESSAGE_DELETE_BULK")))
      return false;
    std::scoped_lock lock(_mutex);
    if (raw.find("\"" + std::to_string(_channel) + "\"") ==
                        std::string::npos)
      return true;
    rapidjson::Document document;
    document.Parse(raw.data(), raw.size());
    if (document.HasParseError()) return true;
    const std::string event = ChatFeed::text(document, "t");
    if (!wants(event)) return false;
    const auto *data = ChatFeed::member(document, "d");
    if (!_channel || !_loaded || !data ||
        ChatFeed::id(*data, "channel_id") != _channel)
      return true;
    bool changed = false;
    if (event == "MESSAGE_CREATE") {
      changed = _feed.add(*data, _self);
    } else if (event == "MESSAGE_UPDATE") {
      changed = _feed.edit(*data, _self);
    } else if (event == "MESSAGE_DELETE") {
      changed = _feed.remove(ChatFeed::id(*data, "id"));
    } else if (const auto *ids = ChatFeed::member(*data, "ids")) {
      if (ids->IsArray())
        for (const auto &item : ids->GetArray())
          if (item.IsString())
            changed |= _feed.remove(DiscordLists::snowflake(
                item.GetString(), item.GetStringLength()));
    }
    if (changed) ++_version;
    return true;
  }

  void fill(const IPCStruct::ChatQuery &query, IPCStruct::ChatPage &page) {
    std::scoped_lock lock(_mutex);
    _asked_at = _clock();
    // Nobody was looking for a while: events were not listened to.
    if (!_active && _channel) _refresh = true;
    _active = _channel != 0;
    page.valid = true;
    page.channelId = _channel;
    page.version = _version;
    page.loaded = _loaded;
    page.at_start = _at_start || _feed.messages().size() >= ChatFeed::max_messages;
    page.loading_older = _want_older;
    page.sending = false;
    for (const auto &item : _outgoing)
      page.sending = page.sending || item.channel == _channel;
    page.sent = _sent;
    page.failed = _failed;
    IPCStruct::copy_text(page.error, sizeof(page.error), _error);
    page.total = static_cast<uint32_t>(_feed.messages().size());
    page.size = 0;
    if (query.version == _version && query.offset == 0) return;  // seen
    for (size_t i = query.offset;
         i < _feed.messages().size() && page.size < std::size(page.items); ++i)
      page.items[page.size++] = _feed.messages()[i];
  }

  // The address of a picture that is on screen.
  std::string picture(int64_t message, size_t index) const {
    std::scoped_lock lock(_mutex);
    return _feed.picture(message, index);
  }

  // One request at most. Returns false when there was nothing to do.
  bool step() {
    std::string reason;
    const bool busy = stepScreenshot(reason) || stepMessages(reason);
    if (!reason.empty() && _lost) _lost(reason);  // with nothing locked
    return busy;
  }

 private:
  bool stepMessages(std::string &lost) {
    enum class Job { None, Send, Older, Latest, Newer } job = Job::None;
    std::string authorization, path, body;
    int64_t channel, now = _clock();
    uint32_t number = 0;
    {
      std::scoped_lock lock(_mutex);
      if (_active && now - _asked_at > idle_ms) _active = false;
      if (now < _next_try || _authorization.empty()) return false;
      if (_outgoing.empty() && !_channel) return false;
      channel = _outgoing.empty() ? _channel : _outgoing.front().channel;
      authorization = _authorization;
      path = "channels/" + std::to_string(channel) + "/messages";
      const std::string limit =
          "?limit=" + std::to_string(ChatFeed::requested);
      if (!_outgoing.empty()) {
        job = Job::Send;
        const Outgoing &message = _outgoing.front();
        number = message.number;
        body = json([&](auto &writer) {
          writer.Key("content");
          writer.String(message.text.c_str(), message.text.size());
          if (message.uploaded.empty()) return;
          writer.Key("attachments");
          writer.StartArray();
          writer.StartObject();
          writer.Key("id");
          writer.String("0");
          writer.Key("filename");
          writer.String(_screenshots.name(message.screenshot).c_str());
          writer.Key("uploaded_filename");
          writer.String(message.uploaded.c_str());
          writer.EndObject();
          writer.EndArray();
        });
      } else if (!_active) {
        return false;
      } else if (_refresh || !_loaded) {
        if (!_error.empty() && !_retry_error) return false;
        job = Job::Latest;
        path += limit;
      } else if (_want_older && !_feed.messages().empty()) {
        job = Job::Older;
        path += limit + "&before=" + std::to_string(_feed.messages().front().id);
      } else if (now - _synced_at > _safety) {
        // Live messages come from the Gateway. In very large servers it may
        // not send them all.
        job = Job::Newer;
        path += limit + "&after=" +
                std::to_string(_feed.messages().empty()
                                   ? 0
                                   : _feed.messages().back().id);
      } else {
        return false;
      }
      if (job == Job::Latest) _refresh = false;
    }

    const Reply reply = _fetch(authorization, job == Job::Send ? "POST" : "GET",
                               path, body);

    std::scoped_lock lock(_mutex);
    now = _clock();
    const bool shown = channel == _channel;  // or another chat meanwhile
    if (!shown && job != Job::Send) return true;
    const bool good = reply.status >= 200 && reply.status < 300;
    if (reply.status == 429) {
      // Asking again later is part of the rules, for sending too.
      _next_try = now + std::clamp(reply.retry_ms, 1000, 60000);
      if (job == Job::Latest) _refresh = true;
      return true;
    }
    if (job == Job::Send) {
      // Signed out in the meantime: the one that waits now is another.
      if (_outgoing.empty() || _outgoing.front().number != number) return true;
      if (!good) {
        const bool picture = !_outgoing.front().screenshot.empty();
        lost = fail(channel, explain(reply, picture ? What::Picture : What::Words));
        return true;
      }
      _outgoing.pop_front();
      if (!shown) return true;
      ++_version;
      ++_sent;
      rapidjson::Document document;
      document.Parse(reply.text.data(), reply.text.size());
      if (!document.HasParseError()) _feed.add(document, _self);
      return true;
    }
    if (!good) {
      if (job == Job::Older) _want_older = false;
      if (job == Job::Latest || !_loaded) {
        // Without permission it is useless to insist.
        _retry_error = reply.status < 400 || reply.status >= 500;
        _error = explain(reply, What::Reading);
        _refresh = true;
      }
      _synced_at = now;
      _next_try = now + 5000;
      ++_version;
      return true;
    }
    const size_t before = _feed.messages().size();
    const int received = _feed.load(reply.text, _self, job == Job::Latest);
    _synced_at = now;
    // Messages that the Gateway did not send: ask more often here.
    if (job == Job::Newer) _safety = received > 0 ? often_ms : safety_ms;
    if (job == Job::Older) {
      _want_older = false;
      if (received < static_cast<int>(ChatFeed::requested) ||
          _feed.messages().size() == before)
        _at_start = true;
    }
    if (job == Job::Latest) {
      if (!_loaded && received >= 0 &&
          received < static_cast<int>(ChatFeed::requested))
        _at_start = true;
      _loaded = received >= 0;
      _retry_error = true;
      _error = received >= 0 ? "" : tr("The answer of Discord is not valid.");
      if (received < 0) _next_try = now + 5000;
    }
    if (job != Job::Newer || received > 0) ++_version;
    return true;
  }

  static constexpr int64_t idle_ms = 15000, safety_ms = 20000,
                           often_ms = 5000;

  // On its way to Discord. A screenshot first goes to the place that Discord
  // says, and then a message tells what it is called there.
  struct Outgoing {
    int64_t channel = 0;
    uint32_t number = 0;
    std::string text, screenshot;
    std::string address, name;  // where it goes, until it is there
    std::string uploaded;       // the name, when it is
    int failures = 0;
  };
  enum class What { Reading, Words, Picture };

  const Fetch _fetch;
  const Clock _clock;
  const Screenshots _screenshots;
  std::function<void(const std::string &reason)> _lost;
  std::atomic<bool> _active{false};
  mutable std::mutex _mutex;  // never held during a request

  std::string _authorization;  // secret: never in a log
  int64_t _self = 0, _channel = 0;
  ChatFeed _feed;
  std::deque<Outgoing> _outgoing;
  uint32_t _written = 0;
  std::string _error;
  bool _loaded = false, _at_start = false, _want_older = false;
  bool _refresh = false, _retry_error = true;
  int64_t _asked_at = 0, _synced_at = 0, _next_try = 0;
  int64_t _safety = safety_ms;
  uint32_t _version = 1, _sent = 0, _failed = 0;

  template <typename Fill>
  static std::string json(const Fill &fill) {
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
    writer.StartObject();
    fill(writer);
    writer.EndObject();
    return {buffer.GetString(), buffer.GetSize()};
  }

  // The first one did not leave, and those after it stay here too: the order
  // would be lost. Returns the reason when nobody is there to read it.
  std::string fail(int64_t channel, const std::string &reason) {
    _outgoing.clear();
    ++_version;
    ++_failed;
    if (channel == _channel) _error = reason;
    // The screen asks four times per second.
    return _channel && _clock() - _asked_at < 2000 ? "" : reason;
  }

  // One request for the screenshot that is waiting: the first asks where it
  // goes, the second takes it there. False when there is none, or it is there.
  bool stepScreenshot(std::string &lost) {
    Outgoing message;
    std::string authorization;
    {
      std::scoped_lock lock(_mutex);
      if (_clock() < _next_try || _authorization.empty() ||
          _outgoing.empty() || _outgoing.front().screenshot.empty() ||
          !_outgoing.front().uploaded.empty())
        return false;
      message = _outgoing.front();
      authorization = _authorization;
    }
    const bool asking = message.address.empty();
    const size_t size =
        _screenshots.size ? _screenshots.size(message.screenshot) : 0;
    Reply reply;
    if (size && asking) {
      const std::string body = json([&](auto &writer) {
        writer.Key("files");
        writer.StartArray();
        writer.StartObject();
        writer.Key("id");
        writer.String("0");
        writer.Key("filename");
        writer.String(_screenshots.name(message.screenshot).c_str());
        writer.Key("file_size");
        writer.Uint64(size);
        writer.EndObject();
        writer.EndArray();
      });
      reply = _fetch(
          authorization, "POST",
          "channels/" + std::to_string(message.channel) + "/attachments", body);
    } else if (size) {
      reply = _screenshots.upload(message.address, message.screenshot);
    }

    std::scoped_lock lock(_mutex);
    // Signed out in the meantime.
    if (_outgoing.empty() || _outgoing.front().number != message.number)
      return true;
    Outgoing &item = _outgoing.front();
    const bool good = reply.status >= 200 && reply.status < 300;
    if (good && !asking) {
      item.uploaded = item.name;
      return true;
    }
    if (good && place(reply.text, item)) return true;
    if (size && reply.status == 429) {
      _next_try = _clock() + std::clamp(reply.retry_ms, 1000, 60000);
      return true;
    }
    // The network was interrupted: once more, from the beginning.
    if (size && !asking && !item.failures++) {
      item.address.clear();
      _next_try = _clock() + 1000;
      return true;
    }
    lost = fail(item.channel,
                !size ? tr("This screenshot is not there any more.")
                : asking && !good
                    ? explain(reply, What::Picture)
                    : tr("Screenshot not sent: check the connection."));
    return true;
  }

  // Where Discord wants the file. The address is worth as a key: never in a log.
  static bool place(const std::string &json, Outgoing &message) {
    rapidjson::Document document;
    document.Parse(json.data(), json.size());
    if (document.HasParseError()) return false;
    const auto *list = ChatFeed::member(document, "attachments");
    if (!list || !list->IsArray() || list->Empty()) return false;
    message.address = ChatFeed::text((*list)[0], "upload_url");
    message.name = ChatFeed::text((*list)[0], "upload_filename");
    if (!message.name.empty() && message.address.compare(0, 8, "https://") == 0)
      return true;
    message.address.clear();
    return false;
  }

  static std::string explain(const Reply &reply, What what) {
    const bool sending = what != What::Reading;
    const bool picture = what == What::Picture;
    if (sending && reply.text.find("captcha") != std::string::npos)
      return tr("Discord asks for a check: send this message from your phone.");
    if (reply.status == 401) return tr("Your sign-in expired: sign in again.");
    if (reply.status == 403)
      return picture   ? tr("You are not allowed to send pictures here.")
             : sending ? tr("You are not allowed to write here.")
                       : tr("You are not allowed to read this channel.");
    if (reply.status == 404) return tr("This channel does not exist any more.");
    if (reply.status == 400 || reply.status == 413)
      return tr("Discord does not accept this message.");
    return picture   ? tr("Screenshot not sent: check the connection.")
           : sending ? tr("Message not sent: check the connection.")
                     : tr("Messages not loaded: trying again soon.");
  }
};

// Which channels of a server can be seen. Discord sends them all, also the ones
// that its own app hides.
class ChannelAccess {
 public:
  static constexpr uint64_t administrator = 0x8, view_channel = 0x400;

  // The list of channels as Discord sent it, our roles, and what we can do in
  // the server as a whole. Returns the hidden ones.
  static std::vector<int64_t> hidden(const std::string &channels,
                                     int64_t server, int64_t self,
                                     const std::vector<int64_t> &roles,
                                     uint64_t permissions) {
    std::vector<int64_t> result;
    if (permissions & administrator) return result;
    each(channels, [&](int64_t id, const std::vector<Rule> &rules) {
      uint64_t view = permissions & view_channel;
      uint64_t deny = 0, allow = 0, own_deny = 0, own_allow = 0;
      for (const auto &rule : rules) {
        if (rule.who == server) {
          view = (view & ~rule.deny) | (rule.allow & view_channel);
        } else if (rule.who == self) {
          own_deny |= rule.deny;
          own_allow |= rule.allow;
        } else if (std::find(roles.begin(), roles.end(), rule.who) !=
                   roles.end()) {
          deny |= rule.deny;
          allow |= rule.allow;
        }
      }
      view = (view & ~deny) | (allow & view_channel);
      view = (view & ~own_deny) | (own_allow & view_channel);
      if (!view) result.push_back(id);
    });
    return result;
  }

  // Whether the roles matter at all: asking for them costs a request.
  static bool restricted(const std::string &channels) {
    bool found = false;
    each(channels, [&](int64_t, const std::vector<Rule> &rules) {
      for (const auto &rule : rules)
        if (rule.deny & view_channel) found = true;
    });
    return found;
  }

  static bool roles(const std::string &json, std::vector<int64_t> &out) {
    rapidjson::Document document;
    document.Parse(json.data(), json.size());
    if (document.HasParseError()) return false;
    const auto *list = ChatFeed::member(document, "roles");
    if (!list || !list->IsArray()) return false;
    out.clear();
    for (const auto &item : list->GetArray())
      if (item.IsString())
        out.push_back(DiscordLists::snowflake(item.GetString(),
                                              item.GetStringLength()));
    return true;
  }

  // From GET /users/@me/guilds.
  static std::map<int64_t, uint64_t> permissions(const std::string &json) {
    std::map<int64_t, uint64_t> result;
    rapidjson::Document document;
    document.Parse(json.data(), json.size());
    if (document.HasParseError() || !document.IsArray()) return result;
    for (const auto &item : document.GetArray()) {
      const auto *owner = ChatFeed::member(item, "owner");
      const uint64_t all = bits(item, "permissions");
      if (owner && owner->IsBool() && owner->GetBool())
        result[ChatFeed::id(item, "id")] = administrator;
      else if (all)
        result[ChatFeed::id(item, "id")] = all;
    }
    return result;
  }

 private:
  static uint64_t bits(const rapidjson::Value &object, const char *name) {
    return std::strtoull(ChatFeed::text(object, name).c_str(), nullptr, 10);
  }

  struct Rule {
    int64_t who = 0;  // the server for everyone, a role or a person
    uint64_t allow = 0, deny = 0;
  };

  // Up to 2 MB: read as it comes, without keeping it.
  template <typename Use>
  struct Reader : rapidjson::BaseReaderHandler<rapidjson::UTF8<>, Reader<Use>> {
    Use &use;
    std::vector<Rule> rules;
    int64_t id = 0;
    unsigned depth = 0;
    bool in_rules = false;
    std::string key;

    explicit Reader(Use &callback) : use(callback) {}
    bool StartArray() {
      if (++depth == 3) in_rules = key == "permission_overwrites";
      return true;
    }
    bool EndArray(size_t) {
      if (depth-- == 3) in_rules = false;
      return true;
    }
    bool StartObject() {
      if (++depth == 2) {
        id = 0;
        rules.clear();
      } else if (depth == 4 && in_rules) {
        rules.emplace_back();
      }
      return true;
    }
    bool EndObject(size_t) {
      if (depth-- == 2) use(id, rules);
      return true;
    }
    bool Key(const char *value, size_t length, bool) {
      key.assign(value, std::min<size_t>(length, 64));
      return true;
    }
    bool String(const char *value, size_t length, bool) {
      if (depth == 2 && key == "id") id = DiscordLists::snowflake(value, length);
      if (depth != 4 || !in_rules || rules.empty()) return true;
      const auto number = DiscordLists::snowflake(value, length);
      if (key == "id") rules.back().who = number;
      if (key == "allow") rules.back().allow = static_cast<uint64_t>(number);
      if (key == "deny") rules.back().deny = static_cast<uint64_t>(number);
      return true;
    }
  };

  template <typename Use>
  static void each(const std::string &channels, Use use) {
    Reader<Use> handler(use);
    rapidjson::MemoryStream stream(channels.data(), channels.size());
    rapidjson::Reader reader;
    reader.Parse(stream, handler);
  }
};

// Private chats, the most recent first. From GET /users/@me/channels.
// people: who is in them. Private calls only tell the number of a person.
using People = std::map<int64_t, IPCStruct::DiscordUser>;
constexpr size_t most_people = 400;

inline bool parse_direct_messages(const std::string &json,
                                  std::vector<IPCStruct::DiscordChannel> &out,
                                  size_t limit, People *known = nullptr) {
  using Type = IPCStruct::DiscordChannelType;
  if (json.size() > 700 * 1024) return false;  // too much for our memory
  rapidjson::Document document;
  document.Parse(json.data(), json.size());
  if (document.HasParseError() || !document.IsArray()) return false;
  std::vector<std::pair<int64_t, IPCStruct::DiscordChannel>> found;
  for (const auto &item : document.GetArray()) {
    const int64_t id = ChatFeed::id(item, "id");
    const auto *type = ChatFeed::member(item, "type");
    if (id <= 0 || !type || !type->IsInt()) continue;
    const auto kind = static_cast<Type>(type->GetInt());
    if (kind != Type::DM && kind != Type::GROUP_DM) continue;
    std::string name = ChatFeed::text(item, "name");
    std::string icon = ChatFeed::text(item, "icon");
    int64_t user = 0;
    const auto *people = ChatFeed::member(item, "recipients");
    if (people && people->IsArray())
      for (const auto &person : people->GetArray()) {
        const int64_t who = ChatFeed::id(person, "id");
        if (known && who > 0 && (known->count(who) || known->size() < most_people))
          (*known)[who] = IPCStruct::create_discord_user(
              who, ChatFeed::name(person), ChatFeed::text(person, "avatar"));
        if (kind == Type::DM) {
          user = ChatFeed::id(person, "id");
          icon = ChatFeed::text(person, "avatar");
          name = ChatFeed::name(person);
        } else if (ChatFeed::text(item, "name").empty()) {
          name += (name.empty() ? "" : ", ") + ChatFeed::name(person);
        }
      }
    if (name.empty()) name = tr("Group without a name");
    auto channel = IPCStruct::create_discord_channel(
        name, IPCStruct::direct_messages, id, kind);
    channel.userId = user;
    // Checked like every other hash that ends up in an address.
    std::memcpy(channel.icon, IPCStruct::create_discord_user(id, "", icon).avatar,
                sizeof(channel.icon));
    const int64_t last = ChatFeed::id(item, "last_message_id");
    found.emplace_back(std::max(last, id), channel);
  }
  std::sort(found.begin(), found.end(),
            [](const auto &a, const auto &b) { return a.first > b.first; });
  out.clear();
  for (const auto &entry : found) {
    if (out.size() >= limit) break;
    out.push_back(entry.second);
    out.back().position = static_cast<int32_t>(out.size());
  }
  return true;
}
