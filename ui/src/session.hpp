#pragma once

#include <common/ipc_client.hpp>
#include <common/loop_thread.hpp>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "backend.hpp"

namespace Discord {

// Talks to the background module from a thread of its own: the module may be
// busy with the network, the interface must keep moving.
class Session : public Backend {
 public:
  explicit Session(std::shared_ptr<IPCClient> module);
  ~Session() override;

  // Copies the model when it changed since the last call, and says so.
  bool refresh(Model &model);

  void selectServer(int64_t server) override;
  void join(int64_t server, int64_t channel) override;
  void callChat(int64_t channel) override;
  void declineCall(int64_t channel) override;
  void leave() override;
  void openChat(int64_t server, int64_t channel) override;
  void olderChat() override;
  void sendChat(int64_t channel, const std::string &text,
                const std::string &screenshot) override;
  void openAlbum(bool open) override;
  void olderScreenshots() override;
  void searchGifs(const std::string &words) override;
  void closeGifs() override;
  void setVoiceMode(bool muted, bool deafened) override;
  void setLive(bool enabled) override;
  void setUserVolume(int64_t user, float volume) override;
  void setMicrophoneGain(float gain) override;
  void setOutputVolume(float volume) override;
  void setMicrophoneThreshold(float threshold) override;
  void setOptions(const IPCStruct::Options &options) override;
  void signIn(const std::string &email, const std::string &password) override;
  void sendCode(const std::string &code) override;
  void cancelCode() override;
  void connect() override;
  void signOut() override;
  std::string keyboard(const std::string &title, const std::string &initial,
                       bool secret) override;
  bool write(const std::string &title, std::string &text) override;

 private:
  using Command = std::function<void(IPCClient &)>;

  std::shared_ptr<IPCClient> _module;

  std::mutex _mutex;  // everything up to _version
  Model _model;
  // A slider sends many values: with the same name only the last one stays.
  std::vector<std::pair<std::string, Command>> _commands;
  uint32_t _version = 1;

  uint32_t _seen = 0;  // by refresh()
  uint32_t _gif_serial = 0;  // of the last search

  // Used by the thread only
  bool _connected = false, _auto_connect = true;
  int _failures = 0;
  int64_t _shown_server = 0;
  uint64_t _next_poll = 0, _next_servers = 0, _next_channels = 0;

  int64_t _chat_server = 0, _chat_channel = 0;  // asked to the module
  uint32_t _chat_version = 0;
  int _chat_misses = 0;
  std::unique_ptr<IPCStruct::ChatPage> _page;  // large: only when needed

  LoopThread<Session *> _thread;

  void send(const std::string &name, Command command);
  void change(const std::function<void(Model &)> &edit);
  void signInResult(const IPCStruct::LoginResult &result,
                    const std::string &fallback);
  void work();
  void poll(uint64_t now);
  void pollChat(int64_t channel);
  void pollGifs(uint32_t serial);
  void pollPhone();
  void readAlbum(IPCClient &module);
};

}  // namespace Discord
