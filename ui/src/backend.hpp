#pragma once

#include <common/ipc_structures.hpp>
#include <memory>
#include <string>
#include <vector>

namespace Discord {

struct ChatLine {
  int64_t id = 0;
  IPCStruct::DiscordUser author{};
  uint32_t flags = 0;
  std::string reply, text;
  std::vector<IPCStruct::ChatPicture> pictures;
};

// The text channel that is open.
struct Chat {
  int64_t channel = 0;
  bool answered = false;  // the module knows about it
  bool loaded = false, at_start = false, loading_older = false;
  bool sending = false;
  uint32_t sent = 0, failed = 0;
  std::string error;
  std::shared_ptr<const std::vector<ChatLine>> lines;  // oldest first
};

// The screenshots of the console, while somebody chooses one.
struct Album {
  bool loaded = false;  // the first ones are here, or there is nothing
  bool readable = true;
  bool more = false;
  std::shared_ptr<const std::vector<IPCStruct::Screenshot>> shots;  // last first
};

// The answer to a search, while somebody chooses one.
struct Gifs {
  uint32_t serial = 0;  // of the search, 0 = none
  bool loaded = false;
  std::string error;
  std::shared_ptr<const std::vector<IPCStruct::Gif>> found;
};

// What the interface knows. A copy, refreshed in the background.
struct Model {
  bool loaded = false;        // the first answer arrived
  bool module_ready = false;  // the background module answers
  IPCStruct::Snapshot now{};

  std::vector<IPCStruct::DiscordServer> servers;
  bool servers_loaded = false;

  int64_t server = 0;  // whose channels are these
  std::vector<IPCStruct::DiscordChannel> channels;
  bool channels_loaded = false;

  Chat chat;
  Album album;
  Gifs gifs;

  bool signing_in = false;
  bool needs_code = false;
  std::string sign_in_error;
  IPCStruct::PhoneSignIn phone{};  // the code to read with the phone
};

// Requests never wait: the answer shows up in a later model.
class Backend {
 public:
  virtual ~Backend() = default;

  virtual void selectServer(int64_t server) = 0;
  virtual void join(int64_t server, int64_t channel) = 0;
  // A private chat: enters and makes the others' phones ring.
  virtual void callChat(int64_t channel) = 0;
  virtual void declineCall(int64_t channel) = 0;
  virtual void leave() = 0;
  // channel 0 = close.
  virtual void openChat(int64_t server, int64_t channel) = 0;
  virtual void olderChat() = 0;
  // With a screenshot, or only one of the two.
  virtual void sendChat(int64_t channel, const std::string &text,
                        const std::string &screenshot) = 0;
  virtual void openAlbum(bool open) = 0;
  virtual void olderScreenshots() = 0;
  // Without words, the popular ones.
  virtual void searchGifs(const std::string &words) = 0;
  virtual void closeGifs() = 0;
  virtual void setVoiceMode(bool muted, bool deafened) = 0;
  virtual void setLive(bool enabled) = 0;
  virtual void setUserVolume(int64_t user, float volume) = 0;
  virtual void setMicrophoneGain(float gain) = 0;
  virtual void setOutputVolume(float volume) = 0;
  virtual void setMicrophoneThreshold(float threshold) = 0;
  virtual void setOptions(const IPCStruct::Options &options) = 0;
  virtual void signIn(const std::string &email, const std::string &password) = 0;
  virtual void sendCode(const std::string &code) = 0;
  virtual void cancelCode() = 0;
  virtual void connect() = 0;
  virtual void signOut() = 0;

  // The only one that waits: the system keyboard covers the screen.
  virtual std::string keyboard(const std::string &title,
                               const std::string &initial, bool secret) = 0;
  // The same for a message. False when it was cancelled.
  virtual bool write(const std::string &title, std::string &text) = 0;
};

}  // namespace Discord
