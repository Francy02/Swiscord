#pragma once

#include <common/ipc_structures.hpp>
#include <common/logger.hpp>
#include <atomic>
#include <mutex>
#include <queue>

#include "discord_client.hpp"
#include "network_watch.hpp"
#include "swiscord_game_video.hpp"
#include "swiscord_stream_audio.hpp"
#include "notice_service.hpp"
#include "swiscord_settings.hpp"
#include "recorder_loan.hpp"
#include "voice_directory.hpp"
#include "voice_recovery.hpp"

class AudioReceiver;
class SwiscordAudioPlayer;
class AudioSender;
class VoiceEventHandler;
class GoLiveEventHandler;

class SwiscordClient : public DiscordClient {
 private:
  struct LocalVoiceContext {
    SleepyDiscord::Snowflake<SleepyDiscord::Server> serverID;
    SleepyDiscord::Snowflake<SleepyDiscord::Channel> channelID;
    std::string sessionID;
    std::string endpoint;
    std::string token;

    LocalVoiceContext() = default;

    explicit LocalVoiceContext(const SleepyDiscord::VoiceContext &context)
        : serverID(context.getServerID()),
          channelID(context.getChannelID()),
          sessionID(context.sessionID),
          endpoint(context.endpoint),
          token(context.token) {}
  };

  bool _ready = false;
  std::unique_ptr<SwiscordSettings> _settings;

  LocalVoiceContext _current_voice_context;
  SleepyDiscord::VoiceConnection *_current_voice_connection = nullptr;
  float _previous_mic_volume = 0;

  // Go Live is a second voice connection. It never touches the voice session:
  // failures are recorded here and cleaned up by tickGoLive().
  SleepyDiscord::VoiceContext *_go_live_context = nullptr;
  SleepyDiscord::VoiceConnection *_go_live_connection = nullptr;
  time_t _go_live_logged = 0;
  ProcessorLoad _load;
  u64 _load_at = 0, _load_video = 0, _load_audio = 0, _load_loop = 0;
  bool _go_live_game = false;  // hardware video attached
  RecorderLoan _recorder{SwiscordGameVideo::rival()};
  IPCStruct::GoLiveStatus _go_live_status{};
  time_t _go_live_started = 0;
  bool _go_live_stop_pending = false;

  void setGoLiveStatus(IPCStruct::GoLiveState state, const char *detail);
  enum class Retry { Never, Alone, WithVoice };
  void failGoLive(const char *detail, Retry retry = Retry::Never);
  void openGoLive();
  void startGoLiveVideo(SleepyDiscord::VoiceConnection &connection);
  void stopGoLiveVideo();
  void logGoLiveStats();
  void stopGoLive();
  void tickGoLive();
  void onStreamUpdate(SleepyDiscord::VoiceContext &stream,
                      const std::string &event,
                      const std::string &reason) override;
  void onVoiceTeardown() override;

  // Restores the voice session and Go Live after a network drop or standby.
  NetworkWatch _network;
  bool _start_waiting = false;  // signed in, not connected since we started
  int64_t _start_by = -1;
  void tickStart();
  VoiceRecovery _recovery;
  bool _join_interrupted = false;  // Gateway lost while waiting for the server
  bool _voice_kicked = false, _voice_moved = false;
  int64_t _voice_closed_at = -1, _voice_server_changed_at = -1;

  int64_t _voice_server = 0;  // of the last channel joined

  void openVoice(int64_t serverId, int64_t channelId);
  void closeVoice();
  void showReconnecting(const IPCStruct::DiscordChannel &channel);
  void giveUpVoice(const char *reason);
  void setVoiceDetail(const char *text) {
    IPCStruct::copy_text(_voice_status.detail, sizeof(_voice_status.detail),
                         text);
  }
  void tickRecovery();
  void onEditVoiceServer(SleepyDiscord::VoiceServerUpdate &update) override;

  IPCStruct::VoiceStatus _voice_status{};
  time_t _voice_started = 0;
  VoiceDirectory _voice_members;
  UserVolumes _user_volumes;
  int64_t _volumes_changed_at = -1, _volumes_synced_at = 0;
  std::atomic<bool> _self_muted{false}, _self_deafened{false};

  // Notices over the game and short sounds.
  struct Roles {
    std::vector<int64_t> list;
    int64_t until = -1;
  };
  std::map<int64_t, Roles> _roles;  // ours, by server
  Alerts::CallCues _call_cues;
  Alerts::Limiter _alert_limiter;
  int64_t _seen_at = -1;  // the last time the app or the panel asked for news
  // Outside a call nobody else has the audio output.
  std::shared_ptr<SwiscordAudioPlayer> _sound_player;
  int64_t _sound_until = 0;

  // The calls of the private chats.
  PrivateCalls *_calls = nullptr;  // lives longer than the client
  People _people;                  // who is in those chats
  int64_t _direct_asked = -1;
  int64_t _dialing = 0;  // where the phones will ring as soon as we are in
  bool _dial_waiting = false;  // Discord has not said yet if it can ring
  bool _call_answered = false;
  IPCStruct::IncomingCall _incoming{};
  int64_t _call_asked_until = -1;  // is the call we were in still there?
  static constexpr int ring_every = 2400;  // the sound lasts 1.9 s
  int64_t _ring_until = -1, _ring_next = -1, _calling_next = -1;
  int64_t _tell_next = -1;
  int64_t _calling_until = -1;  // their phones, if Discord never lists them
  // "started a call": told only if the phone does not ring.
  struct LateNotice {
    int64_t at = -1;
    Alerts::Mention mention;
  } _late;

  static SleepyDiscord::Snowflake<SleepyDiscord::Server> serverOf(int64_t id);
  static bool isDirect(int64_t serverId) {
    return serverId == IPCStruct::direct_messages;
  }
  void onCallEvent(const std::string &message) override;
  void endCall(int64_t channel);
  int64_t ownVoice() const;
  void updateIncoming();
  void tellCall();
  void hushCall();
  void knowPeople();
  IPCStruct::DiscordUser person(int64_t user) const;
  IPCStruct::DiscordChannel directChannel(int64_t channel) const;
  void tickCalls();
  void showMention(const Alerts::Mention &mention);

  void onMessageEvent(const std::string &message) override;
  bool haveRole(int64_t serverId, const std::vector<int64_t> &wanted);
  void announce(int64_t serverId, int64_t userId, int64_t old_channel,
                uint32_t old_flags);
  // From any thread.
  void cue(Sound sound, int delay_ms = 0);
  // The app or the panel is open: whatever happens can already be seen there.
  bool onScreen() const;
  // With its sound, also when it cannot be shown.
  void notice(Sound sound, const std::string &title, const std::string &text,
              int duration_ms, int64_t user, const std::string &avatar);
  void onUnread(const std::vector<std::pair<std::string, int>> &list) override;
  void onServerOrder(const std::vector<std::string> &order) override;
  NoticeService *_notices = nullptr;  // lives longer than the client
  void tickAlerts();

  void onMemberChunk(SleepyDiscord::Snowflake<SleepyDiscord::Server> serverId,
                     std::vector<SleepyDiscord::ServerMember> members) override;
  void tickVolumes();
  void applyUserVolumes();

  std::vector<IPCStruct::DiscordServer> _servers;
  std::vector<int64_t> _server_order;  // empty when Discord does not tell
  std::map<int64_t, std::vector<IPCStruct::DiscordChannel>> _channels;

  // Only what the account can see, as in Discord's own app.
  std::map<int64_t, uint64_t> _permissions;
  void hideChannels(int64_t serverId, const std::string &json,
                    std::vector<IPCStruct::DiscordChannel> &channels);
  std::vector<IPCStruct::DiscordChannel> _direct;
  int64_t _direct_until = -1;  // when to ask again
  const std::vector<IPCStruct::DiscordChannel> &getDirectChannels();

  void onReady() override;

  void onDisconnect() override;

  void onResumed() override;

  void onServer(SleepyDiscord::Server server) override;

  void onEditServer(SleepyDiscord::Server editServer) override;

  void onDeleteServer(
      SleepyDiscord::UnavailableServer unavailableServer) override;

  void addServer(const SleepyDiscord::Server &server);

  void onChannel(SleepyDiscord::Channel channel) override;

  void onEditChannel(SleepyDiscord::Channel channel) override;

  void onDeleteChannel(SleepyDiscord::Channel channel) override;

  bool fillChannels(
      const SleepyDiscord::Snowflake<SleepyDiscord::Server> &channel);

  inline std::vector<IPCStruct::DiscordChannel> *getChannelsPtr(
      const SleepyDiscord::Snowflake<SleepyDiscord::Server> &serverId) {
    auto it = _channels.find(serverId.number());
    return it == _channels.end() ? nullptr : &it->second;
  }

  inline std::vector<IPCStruct::DiscordChannel> *getChannelsPtr(
      const SleepyDiscord::Channel &channel) {
    return getChannelsPtr(channel.serverID);
  }

  void onEditVoiceState(const SleepyDiscord::VoiceState &state) override;

  inline void onHeartbeat() override { Logger::write("Heartbeat sent\n"); }

  inline void onHeartbeatAck() override {
    Logger::write("Heartbeat acknowledged\n");
  }

  friend AudioReceiver;
  friend AudioSender;
  friend VoiceEventHandler;
  friend GoLiveEventHandler;

 public:
  ~SwiscordClient() override;

  void loadSettings(std::unique_ptr<SwiscordSettings> settings);

  void startConnection() override;
  void tick();
  // The game is on its way to who is watching.
  bool streaming() const { return _go_live_game; }

  inline bool isConnected() const { return _ready && connection != nullptr; }

  inline bool isConnecting() const { return !isConnected() && !isQuiting(); }

  inline void logout() {
    quit();
    _start_waiting = false;
    _token = "";
    _direct.clear();
    _people.clear();
    _direct_until = _direct_asked = -1;
    if (_incoming.channel.id) hushCall();
    _incoming = {};
    _late = {};
    if (_calls) _calls->forget();
    if (_chat) _chat->forget();
    if (_notices) _notices->forget();
    if (_settings) {
      _settings->setToken("");
    }
  }

  inline const std::vector<IPCStruct::DiscordServer> &getCachedServers() const {
    return _servers;
  }

  const std::vector<IPCStruct::DiscordChannel> &getCachedChannels(
      int64_t serverId);

  void joinVoiceChannel(int64_t serverId, int64_t channelId);

  // Enters and makes the others' phones ring, unless they are already there.
  void callPrivateChat(int64_t channelId);
  void declineCall(int64_t channelId);
  // That chat is in front of the user: is there a call from before we connected?
  void lookForCall(int64_t channelId);
  void setCalls(PrivateCalls *calls) { _calls = calls; }

  inline bool isConnectedVoiceChannel() const {
    return _current_voice_connection != nullptr;
  }

  void disconnectVoiceChannel();

  void fillSnapshot(int64_t serverId, IPCStruct::Snapshot &snapshot);

  void setSelfVoiceMode(const IPCStruct::SelfVoiceMode &mode);
  void setNotices(NoticeService *notices);
  // A message of ours did not leave, and its chat is closed.
  void messageLost(const std::string &reason);
  void setOptions(const IPCStruct::Options &options);

  inline SwiscordSettings &getSettings() { return *_settings; }

  void setVoiceUserMultiplier(int64_t user_id, float multiplier);

  void setGoLive(bool enabled);
};
