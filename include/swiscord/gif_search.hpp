#pragma once

#include <swiscord/chat_feed.hpp>

// The GIFs that one can send: the popular ones, or those that answer to some
// words. Discord asks Klipy for them, as in its own app, and to send one is to
// write its address. One request for each search, never while somebody types.
class GifSearch {
 public:
  GifSearch(ChatService::Fetch fetch, ChatService::Clock clock)
      : _fetch(std::move(fetch)), _clock(std::move(clock)) {}

  // The last one who asks is the one who gets the answer.
  void ask(const std::string &authorization, const IPCStruct::GifQuery &query) {
    std::scoped_lock lock(_mutex);
    _serial = query.serial;
    _waiting = query.open;
    _loaded = false;
    _failures = 0;
    _next_try = 0;
    _error.clear();
    _found = {};
    _words.assign(query.words, strnlen(query.words, sizeof(query.words)));
    // The search is open to everybody, but not to the token of a bot.
    _authorization = !query.open || authorization.compare(0, 4, "Bot ") == 0
                         ? ""
                         : authorization;
  }

  void fill(IPCStruct::GifPage &page) const {
    std::scoped_lock lock(_mutex);
    page.serial = _serial;
    page.loaded = _loaded;
    page.size = static_cast<uint32_t>(_found.size());
    IPCStruct::copy_text(page.error, sizeof(page.error), _error);
    std::copy(_found.begin(), _found.end(), page.items);
  }

  // One request at most. Returns false when there was nothing to do.
  bool step() {
    std::string authorization, path;
    uint32_t serial;
    {
      std::scoped_lock lock(_mutex);
      if (!_waiting || _clock() < _next_try) return false;
      authorization = _authorization;
      serial = _serial;
      // The smallest kind that fills a column.
      path = std::string("gifs/") + (_words.empty() ? "trending-gifs" : "search") +
             "?provider=klipy&media_format=tinygif&locale=" + locale();
      if (!_words.empty()) path += "&q=" + escaped(_words);
    }
    const ChatService::Reply reply = _fetch(authorization, "GET", path, "");
    std::vector<IPCStruct::Gif> found;
    const bool good = reply.status >= 200 && reply.status < 300 &&
                      read(reply.text, found);

    std::scoped_lock lock(_mutex);
    if (serial != _serial || !_waiting) return true;  // something else meanwhile
    if (reply.status == 429 && _failures++ < 3) {
      _next_try = _clock() + std::clamp(reply.retry_ms, 1000, 10000);
      return true;
    }
    if (!good && (reply.status < 400 || reply.status >= 500) && !_failures++) {
      _next_try = _clock() + 1000;
      return true;
    }
    if (!good) _error = tr("GIFs not loaded: check the connection.");
    _found = std::move(found);
    _loaded = true;
    _waiting = false;
    _authorization.clear();
    return true;
  }

  // Both addresses come from outside: only the servers we expect.
  static bool trusted(const std::string &address, bool picture) {
    constexpr char start[] = "https://";
    constexpr size_t length = sizeof(start) - 1;
    if (address.compare(0, length, start) != 0 ||
        address.size() >= sizeof(IPCStruct::Gif::link))
      return false;
    for (const char letter : address)
      if (letter <= ' ' || letter > '~' || std::strchr("\"\\<>@#", letter))
        return false;
    const size_t end = address.find('/', length);
    if (end == std::string::npos) return false;
    const std::string host = "." + address.substr(length, end - length);
    if (picture) {
      const size_t query = address.find('?');
      const std::string path = address.substr(0, query);
      if (path.size() < 4 || path.compare(path.size() - 4, 4, ".gif") != 0)
        return false;
    }
    for (const std::string known : {".klipy.com", ".tenor.com"})
      if (host.size() >= known.size() &&
          host.compare(host.size() - known.size(), known.size(), known) == 0)
        return true;
    return false;
  }

 private:
  const ChatService::Fetch _fetch;
  const ChatService::Clock _clock;
  mutable std::mutex _mutex;  // never held during a request
  std::string _authorization, _words, _error;
  std::vector<IPCStruct::Gif> _found;
  uint32_t _serial = 0;
  bool _waiting = false, _loaded = false;
  int _failures = 0;
  int64_t _next_try = 0;

  static bool read(const std::string &json, std::vector<IPCStruct::Gif> &out) {
    rapidjson::Document document;
    document.Parse(json.data(), json.size());
    if (document.HasParseError() || !document.IsArray()) return false;
    for (const auto &item : document.GetArray()) {
      if (out.size() >= IPCStruct::max_gifs) break;
      const std::string link = ChatFeed::text(item, "url"),
                        picture = ChatFeed::text(item, "src");
      const int64_t w = side(item, "width"), h = side(item, "height");
      if (!w || !h || !trusted(link, false) || !trusted(picture, true)) continue;
      IPCStruct::Gif gif{};
      IPCStruct::copy_text(gif.link, sizeof(gif.link), link);
      IPCStruct::copy_text(gif.picture, sizeof(gif.picture), picture);
      gif.width = static_cast<uint16_t>(w);
      gif.height = static_cast<uint16_t>(h);
      out.push_back(gif);
    }
    return true;
  }

  static int64_t side(const rapidjson::Value &item, const char *name) {
    const auto *value = ChatFeed::member(item, name);
    if (!value || !value->IsInt()) return 0;
    return value->GetInt() > 0 && value->GetInt() <= 1000 ? value->GetInt() : 0;
  }

  static std::string escaped(const std::string &text) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const char letter : text) {
      const auto byte = static_cast<unsigned char>(letter);
      if ((byte >= '0' && byte <= '9') || ((byte | 32) >= 'a' && (byte | 32) <= 'z')) {
        out += letter;
      } else {
        out += '%';
        out += digits[byte >> 4];
        out += digits[byte & 15];
      }
    }
    return out;
  }

  // As Discord calls our languages.
  static std::string locale() {
    const std::string language = Language::current();
    return language == "en"        ? "en-US"
           : language == "es"      ? "es-ES"
           : language == "pt"      ? "pt-BR"
           : language == "zh-Hans" ? "zh-CN"
           : language == "zh-Hant" ? "zh-TW"
                                   : language;
  }
};
