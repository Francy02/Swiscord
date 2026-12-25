#pragma once

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sleepy_discord/sleepy_discord.h>
#include <switch.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <common/loop_thread.hpp>
#include <cstring>
#include <mutex>

class DiscordUDPClient : public SleepyDiscord::GenericUDPClient {
 private:
  int _fd = -1;
  sockaddr_in _servaddr{};
  bool _batching = true;

  LoopThread<DiscordUDPClient *> _receive_thread;

  std::mutex _receiver_func_mutex;

  friend void receive_thread(DiscordUDPClient *udp_client);


 public:
  // Datagrams given up because the send buffer stayed full.
  static inline std::atomic<uint32_t> dropped{0};
  // How many times it was full.
  static inline std::atomic<uint32_t> waits{0};

  DiscordUDPClient();

  ~DiscordUDPClient() override;
  void disconnect() override;

  bool connect(const std::string &to, uint16_t port) override;

  void send(const uint8_t *buffer, size_t bufferLength,
            SendHandler handler) override;

  void sendBatch(const uint8_t *data, const size_t *sizes,
                 size_t count) override;

  inline void setReceiveHandler(ReceiveHandler handler) override {
    std::scoped_lock lock(_receiver_func_mutex);
    GenericUDPClient::setReceiveHandler(std::move(handler));
  }

  inline void unsetReceiveHandler() override {
    std::scoped_lock lock(_receiver_func_mutex);
    GenericUDPClient::unsetReceiveHandler();
  }
};
