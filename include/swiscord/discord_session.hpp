#pragma once

#include <sleepy_discord/sleepy_discord.h>

#include <atomic>
#include <functional>
#include <swiscord/memory_limits.hpp>

#include "mbedtls_wrapper.hpp"

class DiscordSession : public SleepyDiscord::GenericSession {
 private:
  std::string _url;
  const std::string *_body = nullptr;
  size_t _file_size = 0;
  std::function<size_t(unsigned char *out, size_t size)> _file;
  const std::vector<SleepyDiscord::HeaderPair> *_headers = nullptr;
  size_t _most = SwiscordLimits::http_wire_bytes;
  bool _quiet = false;
  const std::atomic<bool> *_stop = nullptr;

  bool stopped() const { return _stop && *_stop; }
  bool contains_header(const std::string &key) const;
  std::unique_ptr<MBedTLSWrapper> request(SleepyDiscord::RequestMethod method,
                                          SleepyDiscord::Response *response,
                                          bool keep);
  std::unique_ptr<MBedTLSWrapper> receive(
      std::unique_ptr<MBedTLSWrapper> connection, const std::string &host,
      SleepyDiscord::Response *response, bool keep, bool *answered);

 public:
  void setUrl(const std::string &url) override;
  // For a picture: nothing larger, and its address stays out of the log.
  void setPicture(size_t most) {
    _most = most;
    _quiet = true;
  }

  // When it becomes true nobody waits for the answer any more.
  void setStop(const std::atomic<bool> *stop) { _stop = stop; }

  void setBody(const std::string *body) override;
  // A body that does not have to be in memory: read gives the next piece, and 0
  // when there is nothing left.
  void setFile(size_t size,
               std::function<size_t(unsigned char *out, size_t size)> read) {
    _file_size = size;
    _file = std::move(read);
  }

  void setHeader(const std::vector<SleepyDiscord::HeaderPair> &header) override;

  void setMultipart(
      const std::initializer_list<SleepyDiscord::Part> &parts) override {
  }  // TODO: Implement
  void setResponseCallback(const ResponseCallback &callback) override {
  }  // Not used anywhere
  SleepyDiscord::Response request(SleepyDiscord::RequestMethod method) override;

  // For what goes on after the answer, such as a websocket. nullptr when there
  // is no connection: the response tells why.
  std::unique_ptr<MBedTLSWrapper> request(SleepyDiscord::RequestMethod method,
                                          SleepyDiscord::Response *response);

  // The network changed: connections kept for the next request are dead.
  static void closeIdle();
};
