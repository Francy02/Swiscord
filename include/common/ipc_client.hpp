#pragma once

#include <switch.h>

#include <atomic>

#include <common/ipc_structures.hpp>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Asks things to the background module. Calls wait for the answer. Without the
// module they fail at once, and work again as soon as it is there.
class IPCClient {
 public:
  IPCClient() = default;
  IPCClient(const IPCClient &) = delete;
  IPCClient &operator=(const IPCClient &) = delete;

  IPCStruct::LoginResult attemptLogin(const IPCStruct::Login &login);
  IPCStruct::LoginResult submit2faTicket(const std::string &code);
  // The code lives as long as somebody asks for it.
  IPCStruct::PhoneSignIn getPhoneSignIn();
  void startConnection() { call(Command::StartConnection); }
  void logout() { call(Command::Logout); }

  // Members are the ones in the voice channels of serverId.
  IPCStruct::Snapshot getSnapshot(int64_t serverId);
  std::vector<IPCStruct::DiscordServer> getServers();
  std::vector<IPCStruct::DiscordChannel> getChannels(int64_t serverId);

  void joinVoiceChannel(int64_t serverId, int64_t channelId);
  void disconnectVoiceChannel() { call(Command::DisconnectVoiceChannel); }
  void setSelfVoiceMode(const IPCStruct::SelfVoiceMode &mode) {
    send(Command::SetSelfVoiceMode, mode);
  }
  void setGoLive(bool enabled) { send(Command::SetGoLive, enabled); }
  void setVoiceUserMultiplier(int64_t userId, float multiplier) {
    send(Command::SetVoiceUserMultiplier,
         IPCStruct::DiscordVoiceUserMultiplier{userId, multiplier});
  }
  void setMicrophoneAmplifier(float gain) {
    send(Command::SetMicrophoneAmplifier, gain);
  }
  void setMicrophoneThreshold(float threshold) {
    send(Command::SetMicrophoneThreshold, threshold);
  }
  void setGlobalAudioVolume(float volume) {
    send(Command::SetGlobalAudioVolume, volume);
  }
  void setOptions(const IPCStruct::Options &options) {
    send(Command::SetOptions, options);
  }

  // One text chat at a time. It closes by itself when nobody asks for it.
  void openChat(int64_t serverId, int64_t channelId) {
    send(Command::OpenChat, IPCStruct::ChatTarget{serverId, channelId});
  }
  void loadOlderChat() { call(Command::LoadOlderChat); }
  void sendChat(int64_t channelId, const std::string &text);
  void getChat(const IPCStruct::ChatQuery &query, IPCStruct::ChatPage &page);

  // Pictures kept by the module until the console is turned off.
  bool loadPicture(const std::string &key, std::string &data);
  void savePicture(const std::string &key, const std::string &data);

 private:
  // Several threads ask together: it closes when the last one has finished.
  struct Link {
    Service service{};
    ~Link() { serviceClose(&service); }
  };
  std::mutex _mutex;
  std::shared_ptr<Link> _link;
  std::atomic<Result> _last_error{0};

  std::shared_ptr<Link> link();

  bool call(Command command, const void *in = nullptr, size_t in_size = 0,
            void *out = nullptr, size_t out_size = 0);
  template <typename In>
  void send(Command command, const In &in) {
    call(command, &in, sizeof(in));
  }
};
