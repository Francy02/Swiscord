#pragma once

#include <cstring>
#include <cstdint>
#include <string>

#define SERVICE_NAME "swiscord"

// What the app and the panel ask to the background module. Every command has
// at most one structure going in and one coming out.
enum class Command : uint32_t {
  AttemptLogin,
  Submit2faCode,
  StartConnection,
  Logout,
  GetSnapshot,
  GetServers,
  GetChannels,
  JoinVoiceChannel,
  DisconnectVoiceChannel,
  SetSelfVoiceMode,
  SetGoLive,
  SetVoiceUserMultiplier,
  SetMicrophoneAmplifier,
  SetMicrophoneThreshold,
  SetGlobalAudioVolume,
  SetOptions,
  OpenChat,
  GetChat,
  LoadOlderChat,
  SendChat,
  LoadPicture,
  SavePicture,
  GetPhoneSignIn,
};

namespace IPCStruct {
struct Login {
  char email[0x100];
  char password[0x100];
};

struct LoginResult {
  bool success;
  bool has2fa;
  char error_message[0x100];
};

struct MfaCode {
  char code[0x20];
};

enum class PhoneStep : uint32_t {
  Preparing,
  Ready,     // the phone can read the code
  Scanned,   // it asks for a confirmation
  Finishing
};

// Signing in with a code to read with the phone.
struct PhoneSignIn {
  PhoneStep step;
  char link[84];   // inside the code, when it is ready
  char name[64];   // who is signing in, when the phone tells
  char error[0x100];  // of the last attempt
};

// Image hash as sent by Discord, "a_" plus 32 digits when animated.
constexpr size_t image_hash_size = 40;

struct DiscordServer {
  char name[0x20];
  int64_t id;
  char icon[image_hash_size];
};

enum class DiscordChannelType {
  CHANNEL_TYPE_NONE = -1,
  SERVER_TEXT = 0,
  DM = 1,
  SERVER_VOICE = 2,
  GROUP_DM = 3,
  SERVER_CATEGORY = 4,
  GUILD_NEWS = 5,
  GUILD_STORE = 6
};

struct DiscordChannel {
  char name[0x20];
  int64_t serverId;
  int64_t id;
  DiscordChannelType type;
  int32_t position;
  int64_t parentId;  // category, 0 = none
  // Only for private chats: whose picture is this.
  int64_t userId;
  char icon[image_hash_size];
};

// Instead of a server: the private chats.
constexpr int64_t direct_messages = -1;

// Reconnecting: the network dropped and the session will be restored by itself.
enum class VoiceConnectionState : uint32_t { Disconnected, Connecting, Connected, Failed, Reconnecting };
struct VoiceStatus {
  VoiceConnectionState state = VoiceConnectionState::Disconnected;
  DiscordChannel channel{};
  int32_t close_code = 0;
  char detail[160]{};
};

// Accepted: Discord opened the stream connection, but media encryption is not
// negotiated yet. Live: we are sending video.
enum class GoLiveState : uint32_t { Off, Starting, Accepted, Live, Failed, Reconnecting };
struct GoLiveStatus {
  GoLiveState state = GoLiveState::Off;
  int32_t close_code = 0;
  char detail[160]{};
};

struct DiscordChannelsRequest {
  size_t offset;
  int64_t serverId;
};

struct DiscordUser {
  int64_t id;
  char name[32];
  char avatar[image_hash_size];
};

namespace MemberFlag {
constexpr uint32_t Muted = 1;      // by itself or by the server
constexpr uint32_t Deafened = 2;
constexpr uint32_t Streaming = 4;
constexpr uint32_t Speaking = 8;   // only in the channel we are in
}  // namespace MemberFlag

// Someone in a voice channel.
struct DiscordMember {
  DiscordUser user;
  int64_t channelId;
  uint32_t flags;
  float volume;  // chosen on this console, 1 = 100%
};

struct SelfVoiceMode {
  bool muted;
  bool deafened;
};

struct DiscordVoiceUserMultiplier {
  int64_t user_id;
  float multiplier;
};

template <typename A, size_t max>
struct Array {
  size_t size;
  A items[max];
};

constexpr size_t max_servers = 200;
typedef Array<DiscordServer, max_servers> DiscordServers;

typedef Array<DiscordChannel, 100>
    DiscordChannels;  // 500 is the limit of channels, pass them as chunks,
// otherwise it will get too big

typedef Array<DiscordMember, 160> DiscordMembers;

// Unread messages that call us, in red like in Discord's app.
struct Badge {
  int64_t serverId;  // -1 = private chat, 0 = not known yet
  int64_t channelId;
  uint32_t count;
};
typedef Array<Badge, 64> Badges;

struct Options {
  bool notices;  // over the game
  bool sounds;
  bool chats;  // without them no text channels, private chats or mentions
};

// The last one. The first ID is 0: nothing happened yet.
struct Notice {
  uint32_t id;
  char text[200];
};

// Everything the app redraws, in one request: polling must stay light while
// the module is streaming.
struct Snapshot {
  bool valid;
  bool connected;
  bool connecting;
  bool token_available;
  SelfVoiceMode mode;
  float microphone_volume;
  DiscordUser self;
  VoiceStatus voice;
  GoLiveStatus live;
  Options options;
  float microphone_gain, microphone_threshold, output_volume;
  Notice notice;
  Badges badges;
  DiscordMembers members;  // of the requested server
};

namespace ChatFlag {
constexpr uint32_t Edited = 1;
constexpr uint32_t System = 2;   // "Marco joined the server"
constexpr uint32_t Mention = 4;  // of the account in use
}  // namespace ChatFlag

struct ChatMessage {
  int64_t id;
  DiscordUser author;
  uint32_t flags;
  char reply[112];  // the message it answers to, empty = none
  char text[1200];
};

// The time is part of the ID, in seconds since 1970.
constexpr int64_t chat_time(int64_t id) {
  return ((id >> 22) + 1420070400000ll) / 1000;
}

struct ChatTarget {
  int64_t serverId;
  int64_t channelId;  // 0 = close
};

struct ChatQuery {
  uint32_t version;  // the one we have: when it is the same nothing is copied
  uint32_t offset;
};

struct ChatPage {
  bool valid;
  bool loaded;
  bool at_start;  // no older messages
  bool loading_older;
  bool sending;
  int64_t channelId;
  uint32_t version;
  uint32_t sent, failed;  // how many since the module started
  uint32_t total;
  uint32_t size;
  char error[96];
  ChatMessage items[20];
};

constexpr size_t max_chat_bytes = 2000;
struct ChatSend {
  int64_t channelId;
  char text[max_chat_bytes + 1];
};

constexpr size_t max_picture_bytes = 48 * 1024;
struct PictureKey {
  char value[96];
};
struct PictureData {
  uint32_t size;
  uint8_t bytes[max_picture_bytes];
};
struct PictureSave {
  PictureKey key;
  PictureData data;
};

// Cuts long texts without breaking a letter.
void copy_text(char *out, size_t size, const std::string &text);

ChatMessage create_chat_message(int64_t id, const DiscordUser &author,
                                const std::string &text,
                                const std::string &reply, uint32_t flags);

Login create_login(const std::string &email, const std::string &password);
DiscordServer create_discord_server(const std::string &name, int64_t id,
                                    const std::string &icon = "");
DiscordChannel create_discord_channel(const std::string &name, int64_t serverId,
                                      int64_t id,
                                      IPCStruct::DiscordChannelType type,
                                      int32_t position = 0,
                                      int64_t parentId = 0);
DiscordUser create_discord_user(int64_t id, const std::string &name,
                                const std::string &avatar);

}  // namespace IPCStruct
