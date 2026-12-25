#include <poll.h>
#include <switch.h>

#include <common/logger.hpp>
#include <common/utils.hpp>
#include <swiscord/discord_udp_client.hpp>

SleepyDiscord::CustomInitUDPClient SleepyDiscord::CustomUDPClient::init =
    []() -> SleepyDiscord::GenericUDPClient * { return new DiscordUDPClient; };

void receive_thread(DiscordUDPClient *udp_client) {
  uint8_t buf[1920];
  bool first_read = true;

  while (udp_client->_receive_thread.isActive()) {
    socklen_t len = sizeof(sockaddr_in);
    sockaddr_in peer{};
    int read =
        recvfrom(udp_client->_fd, buf, sizeof(buf), MSG_WAITALL,
                 reinterpret_cast<sockaddr *>(&peer), &len);
    if (read > 0) {
      if (peer.sin_addr.s_addr != udp_client->_servaddr.sin_addr.s_addr ||
          peer.sin_port != udp_client->_servaddr.sin_port) continue;
      if (first_read) {
        Logger::write("UDP first read %d\n", read);
        first_read = false;
      }
      SleepyDiscord::GenericUDPClient::ReceiveHandler handler;
      {
        std::scoped_lock lock(udp_client->_receiver_func_mutex);
        handler = udp_client->receive_handler;
      }
      std::vector<uint8_t> ret(buf, buf + read);
      if (handler) {
        handler(ret);
      }
    } else if (errno != EAGAIN && errno != EWOULDBLOCK &&
               udp_client->_receive_thread.isActive()) {
      svcSleepThread(1e+9);
    }
  }
}

DiscordUDPClient::DiscordUDPClient()
    // Opus frame scratch plus sodium and DAVE/OpenSSL exceed the old 16 KiB.
    // Voices are decoded here: before anything of the stream that can wait.
    : _receive_thread(this, receive_thread, 0x20000, false, 0x2A) {}

DiscordUDPClient::~DiscordUDPClient() { disconnect(); }

bool DiscordUDPClient::connect(const std::string &to, const uint16_t port) {
  disconnect();

  if ((_fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) {
    Logger::write("UDP Socket creation failed");
    return false;
  }

  timeval timeout{};
  timeout.tv_sec = 1;
  timeout.tv_usec = 0;

  setsockopt(_fd, SOL_SOCKET, SO_RCVTIMEO, (char *)&timeout, sizeof(timeout));

  // Room for a whole key frame: the system sends it while we do something else.
  int room = 0x20000;
  const bool more = !setsockopt(_fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
  socklen_t length = sizeof(room);
  if (getsockopt(_fd, SOL_SOCKET, SO_SNDBUF, &room, &length)) room = 0;
  Logger::write("UDP: send buffer %d KB%s\n", room / 1024, more ? "" : " (fixed)");

  Logger::write("UDP Connecting to %s:%d %d\n", to.c_str(), port, _fd);

  memset(&_servaddr, 0, sizeof(_servaddr));
  _servaddr.sin_family = AF_INET;
  _servaddr.sin_port = htons(port);
  _servaddr.sin_addr.s_addr = inet_addr(to.c_str());

  _receive_thread.start();

  return true;
}

void DiscordUDPClient::disconnect() {
  if (_fd >= 0) {
    int fd = _fd;
    _receive_thread.stop([fd]() {
      Logger::write("UDP Closing connection to %d\n", fd);
      shutdown(fd, SHUT_RDWR);
      close(fd);
    });
    _fd = -1;
  }
}

void DiscordUDPClient::send(const uint8_t *buffer, size_t buffer_length,
                            SendHandler handler) {
  if (_fd >= 0) {
    bool delivered = false;
    // A 720p key frame is a burst of about 100 packets: give Wi-Fi some time.
    for (int attempt = 0; attempt < 12; ++attempt) {
      ssize_t sent = sendto(_fd, reinterpret_cast<const char *>(buffer),
                            buffer_length, MSG_DONTWAIT,
                            reinterpret_cast<const sockaddr *>(&_servaddr),
                            sizeof(_servaddr));
      if (sent >= 0) {
        delivered = true;
        break;
      }
      if (errno != EAGAIN && errno != EWOULDBLOCK) break;
      svcSleepThread(500000);
    }
    if (!delivered) ++dropped;
  }
  handler();
}

// One system call for a group of datagrams: every call has to win one of the few
// network sessions, which costs more than the data at 600 packets a second.
void DiscordUDPClient::sendBatch(const uint8_t *data, const size_t *sizes,
                                 size_t count) {
  constexpr size_t kMax = 12;
  int tries = 0;
  while (_fd >= 0 && count) {
    if (!_batching) {
      send(data, *sizes, []() {});
      data += *sizes++;
      --count;
      continue;
    }
    const size_t group = count < kMax ? count : kMax;
    mmsghdr messages[kMax]{};
    iovec parts[kMax];
    const uint8_t *cursor = data;
    for (size_t i = 0; i < group; cursor += sizes[i++]) {
      parts[i].iov_base = const_cast<uint8_t *>(cursor);
      parts[i].iov_len = sizes[i];
      messages[i].msg_hdr.msg_name = &_servaddr;
      messages[i].msg_hdr.msg_namelen = sizeof(_servaddr);
      messages[i].msg_hdr.msg_iov = &parts[i];
      messages[i].msg_hdr.msg_iovlen = 1;
    }
    const int sent = sendmmsg(_fd, messages, group, MSG_DONTWAIT);
    if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
      Logger::write("UDP: grouped sending not available (%d)\n", errno);
      _batching = false;
      continue;
    }
    for (int i = 0; i < sent && count; ++i, --count) data += *sizes++;
    if (sent >= static_cast<int>(group)) continue;
    // The buffer is full: Wi-Fi needs time, not other calls.
    ++waits;
    if (++tries > 10) {
      dropped += count;
      return;
    }
    svcSleepThread(3000000);
  }
}
