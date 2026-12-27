#include <http_parser.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <strings.h>
#include <switch.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <common/logger.hpp>
#include <common/utils.hpp>
#include <mutex>
#include <swiscord/discord_session.hpp>
#include <swiscord/zlib_wrapper.hpp>
#include <swiscord/memory_limits.hpp>
#include <sstream>

#define NEW_LINE "\r\n"
constexpr const char *METHOD_NAMES[] = {"POST", "PATCH", "DELETE", "GET",
                                        "PUT"};

namespace {
// Everything else in the module waits for this call: a network that is going
// away must not hold it for the system timeout, which is over a minute.
bool connect_within(int fd, const sockaddr *address, socklen_t length,
                    int timeout_ms) {
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) return false;
  int ret;
  while ((ret = connect(fd, address, length)) == -1 && errno == EINTR)
    ;
  if (ret == -1) {
    if (errno != EINPROGRESS) return false;
    pollfd item{};
    item.fd = fd;
    item.events = POLLOUT;
    if (poll(&item, 1, timeout_ms) != 1) {
      errno = ETIMEDOUT;
      return false;
    }
    int error = 0;
    socklen_t size = sizeof(error);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0) return false;
    if (error != 0) {
      errno = error;
      return false;
    }
  }
  if (fcntl(fd, F_SETFL, flags) == -1) return false;
  timeval limit{};
  limit.tv_sec = 10;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
  return true;
}

// A secure connection takes most of a second to open: it is kept for a moment,
// in case something else is asked to the same server.
class IdleConnections {
 public:
  // most: one that waited longer than this many ms is not trusted.
  std::unique_ptr<MBedTLSWrapper> take(const std::string &host, time_t most) {
    std::scoped_lock lock(_mutex);
    const time_t now = Utils::current_time_millis();
    std::unique_ptr<MBedTLSWrapper> found;
    for (auto it = _items.begin(); it != _items.end();) {
      const time_t age = now - it->since;
      if (!found && it->host == host && age <= most && quiet(*it->connection))
        found = std::move(it->connection);
      it = !it->connection || age > longest ? _items.erase(it) : it + 1;
    }
    return found;
  }
  void keep(const std::string &host, std::unique_ptr<MBedTLSWrapper> connection) {
    std::scoped_lock lock(_mutex);
    if (_items.size() >= 2) _items.erase(_items.begin());
    _items.push_back(
        {host, std::move(connection), Utils::current_time_millis()});
  }
  void clear() {
    std::scoped_lock lock(_mutex);
    _items.clear();
  }

  static constexpr time_t longest = 20000;

 private:
  struct Item {
    std::string host;
    std::unique_ptr<MBedTLSWrapper> connection;
    time_t since;
  };
  std::mutex _mutex;
  std::vector<Item> _items;

  // Nothing should arrive now: if something did, the server is leaving.
  static bool quiet(const MBedTLSWrapper &connection) {
    pollfd item{};
    item.fd = connection.getFd();
    item.events = POLLIN;
    return !connection.hasPendingData() && poll(&item, 1, 0) == 0;
  }
};

IdleConnections idle;

SleepyDiscord::Response failure(const std::string &message, int code = 0) {
  SleepyDiscord::Response response;
  response.statusCode = SleepyDiscord::GENERAL_ERROR;
  response.text = "{\"code\":" + std::to_string(code) + ",\"message\":\"" +
                  message + "\"}";
  return response;
}

// The first address that answers, or -1 with the reason.
int open_socket(const addrinfo *list, int &reason) {
  int tries = 0;
  for (const addrinfo *item = list; item && tries < 2; item = item->ai_next) {
    const int fd = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
    if (fd == -1) {
      reason = errno;
      continue;
    }
    ++tries;
    if (connect_within(fd, item->ai_addr, item->ai_addrlen, 4000)) return fd;
    reason = errno;
    close(fd);
  }
  return -1;
}

// Opens a new one. nullptr, with the reason, when it cannot.
std::unique_ptr<MBedTLSWrapper> open_connection(
    const std::string &hostname, const std::string &port,
    SleepyDiscord::Response *response) {
  auto connection = std::make_unique<MBedTLSWrapper>(hostname);
  if (!connection->usable()) {
    *response = failure(connection->getError());
    return nullptr;
  }
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo *list;
  const int found = getaddrinfo(hostname.c_str(), port.c_str(), &hints, &list);
  if (found != 0) {
    *response = failure(std::string("getaddrinfo: ") + gai_strerror(found));
    return nullptr;
  }
  int reason = 0, fd = open_socket(list, reason);
  // All the connections of a program share the memory it gave to the network.
  // When it is over, those kept for later leave theirs: the console gives it
  // back a moment after they are closed.
  for (int i = 0; fd == -1 && reason == ENOBUFS && i < 8; ++i) {
    idle.clear();
    usleep(100000);
    fd = open_socket(list, reason);
  }
  freeaddrinfo(list);
  if (fd == -1) {
    *response = failure(
        "Could not connect to the host: " + std::to_string(reason), 431);
    return nullptr;
  }
  connection->setFd(fd);
  if (!connection->startSSL()) {
    *response = failure(connection->getError(), 431);
    return nullptr;
  }
  return connection;
}

bool write_all(MBedTLSWrapper &connection, const unsigned char *data,
               size_t size) {
  for (size_t written = 0; written < size;) {
    const int result = connection.write(data + written, size - written);
    if (result == MBEDTLS_ERR_SSL_WANT_READ ||
        result == MBEDTLS_ERR_SSL_WANT_WRITE)
      continue;
    if (result <= 0) return false;
    written += static_cast<size_t>(result);
  }
  return true;
}
bool write_all(MBedTLSWrapper &connection, const std::string &text) {
  return write_all(connection,
                   reinterpret_cast<const unsigned char *>(text.data()),
                   text.size());
}

// A piece at a time: a file never is in memory as a whole.
template <typename Read>
bool write_file(MBedTLSWrapper &connection, size_t left, const Read &read) {
  std::vector<unsigned char> piece(std::min<size_t>(left, 16 * 1024));
  while (left) {
    const size_t size = read(piece.data(), std::min(left, piece.size()));
    if (!size || size > left || !write_all(connection, piece.data(), size))
      return false;
    left -= size;
  }
  return true;
}
}  // namespace

void DiscordSession::closeIdle() { idle.clear(); }

SleepyDiscord::CustomInit SleepyDiscord::Session::init =
    []() -> SleepyDiscord::GenericSession * { return new DiscordSession; };

void DiscordSession::setUrl(const std::string &url) { _url = url; }

void DiscordSession::setBody(const std::string *body) { _body = body; }

void DiscordSession::setHeader(
    const std::vector<SleepyDiscord::HeaderPair> &header) {
  _headers = &header;
}

bool DiscordSession::contains_header(const std::string &key) const {
  if (!_headers) {
    return false;
  }
  for (const SleepyDiscord::HeaderPair &pair : *_headers) {
    if (strcasecmp(pair.name, key.c_str()) == 0) {
      return true;
    }
  }
  return false;
}

std::unique_ptr<MBedTLSWrapper> DiscordSession::request(
    const SleepyDiscord::RequestMethod method,
    SleepyDiscord::Response *response) {
  return request(method, response, false);
}

std::unique_ptr<MBedTLSWrapper> DiscordSession::request(
    const SleepyDiscord::RequestMethod method,
    SleepyDiscord::Response *response, bool keep) {
  // It is read only once: never on a connection that may be closed already.
  const auto file = std::move(_file);
  _file = nullptr;
  if (file) keep = false;
  std::string hostname, path, port = "443";
  const size_t offset = _url.find("://") + 3;
  if (offset < 3 || offset >= _url.size()) {
    *response = failure("Invalid url");
    return nullptr;
  }
  const size_t slash = _url.find('/', offset);
  hostname = _url.substr(offset, slash == std::string::npos ? slash
                                                            : slash - offset);
  path = slash == std::string::npos ? "/" : _url.substr(slash);
  const size_t colon = hostname.rfind(':');
  if (colon != std::string::npos) {
    const std::string own = hostname.substr(colon + 1);
    hostname.resize(colon);
    if (!own.empty() && own != "80" &&
        own.find_first_not_of("0123456789") == std::string::npos)
      port = own;
  }
  const std::string host = port == "443" ? hostname : hostname + ":" + port;

  std::string text = METHOD_NAMES[method];
  text.append(" ").append(path).append(" HTTP/1.1" NEW_LINE);
  const auto add = [&](const char *name, const std::string &value) {
    if (!contains_header(name))
      text.append(name).append(": ").append(value).append(NEW_LINE);
  };
  add("Host", host);
  add("Accept", "*/*");
  add("User-Agent",
      "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, "
      "like Gecko) Chrome/124.0.0.0 Safari/537.36");
  add("Connection", keep ? "keep-alive" : "close");
  add("Accept-Encoding", "gzip");
  if (_headers)
    for (const auto &pair : *_headers)
      text.append(pair.name).append(": ").append(pair.value).append(NEW_LINE);
  if (file)
    add("Content-Length", std::to_string(_file_size));
  else if (_body)
    add("Content-Length", std::to_string(_body->size()));
  else if (method == SleepyDiscord::Post || method == SleepyDiscord::Put ||
           method == SleepyDiscord::Patch)
    add("Content-Length", "0");
  text.append(NEW_LINE);
  if (_body && !file) text.append(*_body);
  _body = nullptr;
  _headers = nullptr;

  // Asking twice does no harm, writing twice does: a connection that may have
  // been closed in the meantime is only used to ask.
  const bool asks = method == SleepyDiscord::Get;
  auto connection =
      keep ? idle.take(host, asks ? IdleConnections::longest : 3000) : nullptr;
  if (connection) {
    bool answered = false;
    if (write_all(*connection, text)) {
      connection =
          receive(std::move(connection), host, response, keep, &answered);
      if (answered || !asks) return connection;
    }
    *response = {};
  }
  if (stopped()) {
    *response = failure("Not needed any more");
    return nullptr;
  }
  connection = open_connection(hostname, port, response);
  if (!connection) {
    if (!_quiet)
      Logger::write("%s %s: %s\n", METHOD_NAMES[method], _url.c_str(),
                    response->text.c_str());
    return nullptr;
  }
  if (!write_all(*connection, text) ||
      (file && !write_file(*connection, _file_size, file))) {
    *response = failure("Write error", 431);
    return nullptr;
  }
  bool answered = false;
  connection = receive(std::move(connection), host, response, keep, &answered);
  if (!_quiet)
    Logger::write("%s %s: %d\n", METHOD_NAMES[method], _url.c_str(),
                  response->statusCode);
  return connection;
}

// Reads the answer. The connection comes back only when it is not a plain
// request: otherwise it is closed, or kept for the next one.
std::unique_ptr<MBedTLSWrapper> DiscordSession::receive(
    std::unique_ptr<MBedTLSWrapper> connection, const std::string &host,
    SleepyDiscord::Response *response, bool keep, bool *answered) {
  constexpr int buf_size = 1024;
  unsigned char buf[buf_size];
  int read_len = 0;

  struct ParserData {
    std::string current_field;
    std::string current_value;
    bool last_was_value = false;
    bool message_complete = false;
    bool too_large = false;
    size_t most = 0;
    SleepyDiscord::Response *response = nullptr;

    void flush_header() {
      if (!last_was_value) {
        return;
      }
      std::transform(current_field.begin(), current_field.end(),
                     current_field.begin(),
                     [](unsigned char c) { return std::tolower(c); });
      if (current_field == "set-cookie") {
        std::string cookie_pair = current_value;
        size_t semi = cookie_pair.find(';');
        if (semi != std::string::npos) {
          cookie_pair = cookie_pair.substr(0, semi);
        }
        if (!cookie_pair.empty()) {
          auto &existing = response->header["set-cookie"];
          if (!existing.empty()) {
            existing += "; ";
          }
          existing += cookie_pair;
        }
      } else {
        response->header[current_field] = std::move(current_value);
      }
      current_field.clear();
      current_value.clear();
      last_was_value = false;
    }
  } parser_data;
  parser_data.response = response;
  parser_data.most = _most;

  http_parser parser;
  http_parser_settings parser_settings;
  http_parser_init(&parser, HTTP_RESPONSE);
  http_parser_settings_init(&parser_settings);
  parser.data = &parser_data;

  parser_settings.on_header_field = [](http_parser *p, const char *at,
                                       size_t length) -> int {
    auto *d = reinterpret_cast<ParserData *>(p->data);
    d->flush_header();
    d->current_field.append(at, length);
    return 0;
  };

  parser_settings.on_header_value = [](http_parser *p, const char *at,
                                       size_t length) -> int {
    auto *d = reinterpret_cast<ParserData *>(p->data);
    d->current_value.append(at, length);
    d->last_was_value = true;
    return 0;
  };

  parser_settings.on_headers_complete = [](http_parser *p) -> int {
    auto *d = reinterpret_cast<ParserData *>(p->data);
    d->flush_header();
    d->response->statusCode = p->status_code;
    // Known before the first byte: it does not even begin.
    const bool known = p->content_length != ULLONG_MAX;
    d->too_large = known && p->content_length > d->most;
    if (d->too_large) return -1;
    // All its memory at once: growing takes twice as much, and leaves holes.
    if (known) d->response->text.reserve(p->content_length);
    return 0;
  };

  parser_settings.on_body = [](http_parser *p, const char *at,
                               size_t length) -> int {
    auto *d = reinterpret_cast<ParserData *>(p->data);
    if (!SwiscordLimits::append(d->response->text, at, length, d->most)) {
      d->too_large = true;
      return -1;
    }
    return 0;
  };

  parser_settings.on_message_complete = [](http_parser *p) -> int {
    auto *d = reinterpret_cast<ParserData *>(p->data);
    d->message_complete = true;
    return 0;
  };

  while (!parser_data.message_complete) {
    if (stopped()) {
      read_len = -1;
      break;
    }
    read_len = connection->read(buf, buf_size);
    if (read_len == MBEDTLS_ERR_SSL_WANT_READ ||
        read_len == MBEDTLS_ERR_SSL_WANT_WRITE) {
      continue;
    }
    if (read_len <= 0) {
      break;
    }
    *answered = true;
    size_t nparsed = http_parser_execute(
        &parser, &parser_settings, reinterpret_cast<const char *>(buf),
        static_cast<size_t>(read_len));
    if (parser.upgrade) {
      if (nparsed < static_cast<size_t>(read_len)) {
        connection->unread(buf + nparsed,
                           static_cast<size_t>(read_len) - nparsed);
      }
      break;
    }
    if (nparsed < static_cast<size_t>(read_len)) keep = false;
    if (HTTP_PARSER_ERRNO(&parser) != HPE_OK) {
      Logger::write("HTTP parser error: %s\n",
                    http_errno_description(HTTP_PARSER_ERRNO(&parser)));
      break;
    }
  }
  if ((read_len == 0 || read_len == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) &&
      !parser.upgrade && !parser_data.message_complete) {
    http_parser_execute(&parser, &parser_settings, nullptr, 0);
  }

  if (!parser.upgrade && (!parser_data.message_complete || parser_data.too_large)) {
    *response = failure("Incomplete or oversized HTTP response");
    return nullptr;
  }
  const bool again =
      keep && !parser.upgrade && http_should_keep_alive(&parser) != 0;

  if (!parser.upgrade) {
    auto it = response->header.find("content-encoding");
    if (it != response->header.end() && it->second == "gzip") {
      std::stringstream ss;
      ss << response->text;
      response->text.clear();
      response->text.shrink_to_fit();

      std::string decompressed;
      ZlibWrapper zlib_wrapper;
      zlib_wrapper.set_stream(&ss);
      while ((read_len = zlib_wrapper.read(reinterpret_cast<char *>(buf),
                                           sizeof(buf))) > 0) {
        if (!SwiscordLimits::append(decompressed, reinterpret_cast<char *>(buf),
                                   read_len, SwiscordLimits::http_body_bytes)) {
          parser_data.too_large = true;
          break;
        }
      }

      response->text = std::move(decompressed);
      if (parser_data.too_large || read_len < 0) {
        *response = failure("Invalid or oversized compressed response");
      }
    }
    response->text.shrink_to_fit();
  }

  if (again) {
    idle.keep(host, std::move(connection));
    return nullptr;
  }
  return connection;
}

SleepyDiscord::Response DiscordSession::request(
    SleepyDiscord::RequestMethod method) {
  SleepyDiscord::Response response;
  request(method, &response, true);
  return response;
}
