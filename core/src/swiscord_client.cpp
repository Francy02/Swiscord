#include <algorithm>
#include <cstdio>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <common/utils.hpp>
#include <swiscord/discord_udp_client.hpp>
#include <swiscord/discord_websocket.hpp>
#include <swiscord/swiscord_audio_capture.hpp>
#include <swiscord/swiscord_audio_player.hpp>
#include <swiscord/discord_session.hpp>
#include <swiscord/swiscord_client.hpp>
#include <swiscord/discord_list_parser.hpp>

#define VOLUMES_PATH CONFIG_PATH "/volumes.txt"
#define SOUNDS_PATH CONFIG_PATH "/sounds/"

class AudioReceiver : public SleepyDiscord::BaseAudioOutput {
 private:
  SwiscordClient &_client;
  SwiscordAudioPlayer _player;

  friend SwiscordClient;

 public:
  explicit AudioReceiver(SwiscordClient &client) : _client(client) {}

  void write(std::vector<SleepyDiscord::AudioSample> &audio,
             SleepyDiscord::AudioTransmissionDetails &details) override {
    if (_client._self_deafened) return;
    const float global_audio_volume = _client.getSettings().outputVolume();
    if (global_audio_volume != 1.f) for (auto &sample : audio) {
      float scaled = static_cast<float>(sample) * global_audio_volume;
      if (scaled > static_cast<float>(Utils::audio_sample_max)) {
        sample = Utils::audio_sample_max;
      } else if (scaled < static_cast<float>(Utils::audio_sample_min)) {
        sample = Utils::audio_sample_min;
      } else {
        sample = static_cast<SleepyDiscord::AudioSample>(scaled);
      }
    }
    _player.queue(audio, details);
  }
};

class AudioSender : public SleepyDiscord::AudioVectorSource {
 private:
  SwiscordClient &_client;
  SwiscordAudioCapture _audio_capture;
  std::vector<SleepyDiscord::AudioSample> _capture;

 public:
  explicit AudioSender(SwiscordClient &client) : _client(client) {}

  ~AudioSender() override { _client._previous_mic_volume = 0; }

  bool frameAvailable() override {
    _capture = _audio_capture.poll();
    if (_client._self_muted) _capture.clear();
    float average_volume = 0;
    const float multiplier = _client.getSettings().microphoneGain();
    if (!_capture.empty()) {
      for (auto &sample : _capture) {
        float scaled = static_cast<float>(sample) * multiplier;
        if (scaled > static_cast<float>(Utils::audio_sample_max)) {
          sample = Utils::audio_sample_max;
        } else if (scaled < static_cast<float>(Utils::audio_sample_min)) {
          sample = Utils::audio_sample_min;
        } else {
          sample = static_cast<SleepyDiscord::AudioSample>(scaled);
        }
        average_volume += static_cast<float>(std::abs(sample)) /
                          static_cast<float>(Utils::audio_sample_max);
      }
      average_volume /= static_cast<float>(_capture.size());
    }
    _client._previous_mic_volume = average_volume;

    return average_volume >
           std::max(_client.getSettings().microphoneThreshold(), 0.00001f);
  }

  void read(SleepyDiscord::AudioTransmissionDetails &details,
            SleepyDiscord::AudioVectorSource::Container &target) override {
    if (!_capture.empty()) {
      std::memcpy(target.data(), _capture.data(),
                  _capture.size() * sizeof(SleepyDiscord::AudioSample));
    }
  }
};

class VoiceEventHandler : public SleepyDiscord::BaseVoiceEventHandler {
 private:
  SwiscordClient &_client;

 public:
  explicit VoiceEventHandler(SwiscordClient &client) : _client(client) {}

  void onReady(SleepyDiscord::VoiceConnection &connection) override {
    Logger::write("SwiscordClient: VoiceEventHandler: onReady\n");

    _client._current_voice_connection = &connection;
    _client._current_voice_context =
        SwiscordClient::LocalVoiceContext(connection.getContext());
    _client._recovery.voiceConnected(NetworkWatch::clock());
    _client._voice_kicked = _client._voice_moved = false;
    _client._voice_server_changed_at = -1;
    _client._voice_status.close_code = 0;
    _client._voice_status.state = IPCStruct::VoiceConnectionState::Connected;
    _client.setVoiceDetail(tr("You are in voice. You can go back to the game."));
    _client._sound_player.reset();  // one owner of the audio output
    SleepyDiscord::BaseAudioOutput *audio_receiver = new AudioReceiver(_client);
    connection.setAudioOutput(audio_receiver);
    connection.startSpeaking<AudioSender>(_client);
    connection.startListening();
  }

  void onClosed(SleepyDiscord::VoiceConnection &, int code) override {
    const int64_t now = NetworkWatch::clock();
    const bool back =
        _client._recovery.voiceLost(VoiceRecovery::retryable(code), now);
    _client._voice_kicked = code == 4014 && _client.isConnected();
    _client._voice_closed_at = now;
    _client.failGoLive(tr("The call ended, and the stream with it."),
                       back ? SwiscordClient::Retry::WithVoice
                            : SwiscordClient::Retry::Never);
    _client._current_voice_connection = nullptr;
    _client._current_voice_context = SwiscordClient::LocalVoiceContext();
    _client._voice_status.state = IPCStruct::VoiceConnectionState::Failed;
    _client._voice_status.close_code = code;
    _client.setVoiceDetail(
        _client._recovery.tooLong()
            ? tr("The break was too long: join again when you want.")
        : code == 4017
            ? tr("Discord asks for an encryption version we do not support.")
        : code == -2 || code == 4016 ? tr("Encryption failed. Try again.")
        : code == 1006 ? tr("The connection to the voice server dropped.")
        : code == 4014 ? tr("Discord disconnected you from voice.")
        : code == 4022 ? tr("The call has ended.")
        : code >= 4000 && code < 4100
            ? tr("The voice session expired. Join again.")
            : tr("Voice disconnected. Check the network and your permissions."));
    Logger::write("Voice connection closed: %d%s\n", code, back ? ", will rejoin" : "");
    if (back) {
      const auto channel = _client._voice_status.channel;
      _client.showReconnecting(channel);
    }
  }

  void onCryptoState(SleepyDiscord::VoiceConnection &, unsigned int opcode, bool ready) override {
    if (opcode) Logger::write("Voice crypto: opcode=%u ready=%d\n", opcode, ready);
    else Logger::write("Voice: nobody else is in, waiting for them\n");
    if (!ready && _client._voice_status.state == IPCStruct::VoiceConnectionState::Connected)
      _client._voice_started = Utils::current_time_millis();
    _client._voice_status.state = ready ? IPCStruct::VoiceConnectionState::Connected :
                                       IPCStruct::VoiceConnectionState::Connecting;
    _client.setVoiceDetail(
        ready ? tr("You are in voice. You can go back to the game.")
              : tr("Agreeing on the encryption..."));
  }

  inline void onHeartbeat(SleepyDiscord::VoiceConnection &) override {
    Logger::write("Voice heartbeat sent\n");
  }

  inline void onHeartbeatAck(SleepyDiscord::VoiceConnection &,
                             const time_t ping) override {
    Logger::write("Voice heartbeat acknowledged ping %lums\n", ping);
  }
};

class GoLiveEventHandler : public SleepyDiscord::BaseVoiceEventHandler {
 private:
  SwiscordClient &_client;

 public:
  explicit GoLiveEventHandler(SwiscordClient &client) : _client(client) {}

  void onReady(SleepyDiscord::VoiceConnection &connection) override {
    Logger::write("Go Live: encryption ready\n");
    _client.startGoLiveVideo(connection);
  }

  void onClosed(SleepyDiscord::VoiceConnection &, int code) override {
    Logger::write("Go Live: connection closed %d\n", code);
    _client._go_live_status.close_code = code;
    _client.failGoLive(
        code == 4004 || code == 4006
            ? tr("The stream session expired. Leave voice and join again.")
        : code == 4014 ? tr("Discord ended the stream.")
        : code == 4017
            ? tr("Discord asks for an encryption version we do not support.")
        : code == -2 || code == 4016 ? tr("Encryption failed. Try again.")
        : code == 1006 ? tr("The connection to the stream server dropped.")
                       : tr("Stream disconnected."),
        VoiceRecovery::retryable(code) && code != 4014
            ? SwiscordClient::Retry::Alone
            : SwiscordClient::Retry::Never);
    // Except for local crypto failures, the caller destroys the context next.
    if (code != -2) _client._go_live_context = nullptr;
  }

  void onCryptoState(SleepyDiscord::VoiceConnection &, unsigned int opcode,
                     bool ready) override {
    Logger::write("Go Live crypto: opcode=%u ready=%d\n", opcode, ready);
    // Opcode 4 is the session description: Discord accepted the stream.
    if (opcode == 4 &&
        _client._go_live_status.state == IPCStruct::GoLiveState::Starting) {
      _client.setGoLiveStatus(
          IPCStruct::GoLiveState::Accepted,
          tr("Agreeing on the encryption..."));
    }
  }

  void onStreamSignal(SleepyDiscord::VoiceConnection &, unsigned int opcode,
                      const std::string &detail) override {
    if (opcode == 3 || opcode == 6) return;  // heartbeats
    Logger::write("Go Live signal: op=%u %s\n", opcode,
                  detail.substr(0, 400).c_str());
  }

  void onHeartbeatAck(SleepyDiscord::VoiceConnection &,
                      const time_t ping) override {
    Logger::write("Go Live heartbeat ping %lums\n", ping);
  }
};

void SwiscordClient::setGoLiveStatus(IPCStruct::GoLiveState state,
                                   const char *detail) {
  _go_live_status.state = state;
  std::memset(_go_live_status.detail, 0, sizeof(_go_live_status.detail));
  IPCStruct::copy_text(_go_live_status.detail, sizeof(_go_live_status.detail),
                       detail);
}

void SwiscordClient::logGoLiveStats() {
  if (!_go_live_connection) return;
  const auto &s = _go_live_connection->getMediaStats();
  Logger::write("Go Live media: frames=%u unencrypted=%u packets=%u rr=%u nack=%u key=%u twcc=%u other=%u dropped=%u waits=%u encrypt=%ums send=%ums lost=%u requested=%u resent=%u unreadable=%u missing=%u silence=%ums\n",
                s.frames.load(), s.notEncrypted.load(), s.packets.load(),
                s.receiverReports.load(), s.nacks.load(),
                s.keyframeRequests.load(), s.transportFeedback.load(),
                s.otherPackets.load(), DiscordUDPClient::dropped.load(),
                DiscordUDPClient::waits.load(),
                s.encryptUs.load() / 1000, s.sendUs.load() / 1000,
                s.lost.load(), s.requested.load(), s.resent.load(), s.unreadable.load(),
                s.missing.load(), s.silenceMs.exchange(0));
  if (_go_live_game) {
    SwiscordGameVideo::instance().logStats();
    SwiscordStreamAudio::instance().logStats();
    const u64 now = armGetSystemTick(), whole = now - _load_at;
    const u64 video = SwiscordGameVideo::instance().ticks();
    const u64 audio = SwiscordStreamAudio::instance().ticks();
    const u64 loop = ProcessorLoad::mine();
    Logger::write("Processor: busy %d%%, video %d%%, game audio %d%%, client %d%%\n",
                  _load.busy(), ProcessorLoad::part(video - _load_video, whole),
                  ProcessorLoad::part(audio - _load_audio, whole),
                  ProcessorLoad::part(loop - _load_loop, whole));
    _load_at = now;
    _load_video = video;
    _load_audio = audio;
    _load_loop = loop;
  }
}

void SwiscordClient::stopGoLiveVideo() {
  if (_go_live_game) {
    SwiscordStreamAudio::instance().stop();
    SwiscordGameVideo::instance().stop();
    _go_live_game = false;
  }
  logGoLiveStats();
  _go_live_connection = nullptr;
}

// Safe from connection callbacks: the context is only released by the next tick.
void SwiscordClient::failGoLive(const char *detail, Retry retry) {
  if (!_go_live_context || _go_live_stop_pending) return;
  stopGoLiveVideo();
  const bool back =
      retry == Retry::Alone ? _recovery.liveLost(NetworkWatch::clock()) :
      retry == Retry::WithVoice && _recovery.liveWanted();
  Logger::write("Go Live failed%s: %s\n", back ? ", will resume" : "", detail);
  if (back) {
    _go_live_status.close_code = 0;
    setGoLiveStatus(IPCStruct::GoLiveState::Reconnecting,
                      tr("Stream interrupted: it resumes by itself. A to stop it."));
  } else {
    _recovery.userLive(false);
    setGoLiveStatus(IPCStruct::GoLiveState::Failed, detail);
  }
  _go_live_stop_pending = true;
}

void SwiscordClient::stopGoLive() {
  // The capture thread uses the connection: join it first.
  stopGoLiveVideo();
  _go_live_stop_pending = false;
  _go_live_status = {};
  if (_go_live_context) {
    SleepyDiscord::VoiceContext &stream = *_go_live_context;
    _go_live_context = nullptr;
    stopStream(stream);
    Logger::write("Go Live: stopped\n");
  }
}

void SwiscordClient::onVoiceTeardown() {
  _recovery.clear();
  _join_interrupted = false;
  stopGoLive();
  _current_voice_connection = nullptr;
  _current_voice_context = {};
  _voice_status = {};
}

void SwiscordClient::onStreamUpdate(SleepyDiscord::VoiceContext &stream,
                                  const std::string &event,
                                  const std::string &reason) {
  Logger::write("Go Live: %s %.40s\n", event.c_str(), reason.c_str());
  if (&stream != _go_live_context || event != "STREAM_DELETE") return;
  failGoLive(reason == "unauthorized" ?
                 tr("You need the \"Video\" permission in this voice channel.") :
             reason == "stream_full" ? tr("Discord: too many people are streaming.") :
                                       tr("Discord ended the stream."),
             // Without a reason it is a server that went away, not a refusal.
             reason.empty() ? Retry::Alone : Retry::Never);
}

void SwiscordClient::startGoLiveVideo(SleepyDiscord::VoiceConnection &connection) {
  if (_go_live_stop_pending || _go_live_game) return;
  _go_live_connection = &connection;
  _go_live_logged = Utils::current_time_millis();
  connection.watchMediaFeedback();
  SleepyDiscord::VoiceConnection *conn = &connection;
  // Announce the video before its first packet.
  connection.setVideoEnabled(true, SwiscordGameVideo::kWidth,
                             SwiscordGameVideo::kHeight,
                             SwiscordGameVideo::kFramerate);
  _go_live_game = _recorder.take() && SwiscordGameVideo::instance().start(
      [conn](const uint8_t *frame, size_t size, size_t sps, size_t pps,
             uint32_t ts90k) {
        // No hurry, unless other frames are already waiting: viewers are half a
        // second behind.
        conn->setVideoPause(
            SwiscordGameVideo::instance().waiting() > 0x18000 ? 1 : 3);
        conn->sendVideoFrame(frame, size, sps, pps, ts90k);
      });
  if (!_go_live_game) {
    failGoLive(
        tr("The recorder of the console is busy with another program."));
    return;
  }
  _recovery.liveStarted(NetworkWatch::clock());
  // Without audio the stream goes on: the log tells why.
  SwiscordStreamAudio::instance().start(
      [conn](const uint8_t *opus, size_t size, uint32_t ts48k, uint64_t us) {
        conn->sendStreamAudio(opus, size, ts48k, us);
      });
  setGoLiveStatus(IPCStruct::GoLiveState::Live,
                  tr("Stream ready: open a game to send it."));
}

void SwiscordClient::setGoLive(bool enabled) {
  if (!enabled) {
    _recovery.userLive(false);
    stopGoLive();
    return;
  }
  if (_go_live_context && !_go_live_stop_pending) return;
  _recovery.userLive(true);
  openGoLive();
  if (_go_live_status.state == IPCStruct::GoLiveState::Failed)
    _recovery.userLive(false);
}

void SwiscordClient::openGoLive() {
  stopGoLive();

  if (!isConnected() || !isConnectedVoiceChannel()) {
    setGoLiveStatus(IPCStruct::GoLiveState::Failed,
                    tr("Join a voice channel first"));
    return;
  }
  if (isBot()) {
    setGoLiveStatus(IPCStruct::GoLiveState::Failed,
                    tr("Bots cannot stream: it takes the account of a person."));
    return;
  }
  _go_live_context = startStream(_current_voice_context.serverID,
                                 _current_voice_context.channelID,
                                 _current_voice_context.sessionID,
                                 new GoLiveEventHandler(*this));
  if (!_go_live_context) {
    setGoLiveStatus(IPCStruct::GoLiveState::Failed,
                    tr("The stream could not start. Join voice again and retry."));
    return;
  }
  _go_live_started = Utils::current_time_millis();
  setGoLiveStatus(IPCStruct::GoLiveState::Starting,
                  tr("Request sent. Waiting for the stream server..."));
  Logger::write("Go Live: requested\n");
}

void SwiscordClient::tickGoLive() {
  if (_go_live_game) {
    auto &game = SwiscordGameVideo::instance();
    game.tick();
    if (_go_live_status.state == IPCStruct::GoLiveState::Live) {
      const char *detail =
          !game.hasVideo() ? tr("Stream ready: open a game to send it.") :
          game.isPaused() ? tr("Stream paused: go back to the game.") :
          SwiscordStreamAudio::instance().hasAudio() ?
                            tr("You are live: game in 720p with sound.") :
                            tr("You are live: game in 720p, no sound.");
      if (std::strcmp(_go_live_status.detail, detail) != 0)
        setGoLiveStatus(IPCStruct::GoLiveState::Live, detail);
    }
  }
  if (_go_live_connection &&
      Utils::current_time_millis() - _go_live_logged >= 10000) {
    _go_live_logged = Utils::current_time_millis();
    logGoLiveStats();
  }
  if (_go_live_status.state == IPCStruct::GoLiveState::Starting &&
      Utils::current_time_millis() - _go_live_started >= 30000) {
    failGoLive(tr("Discord has not answered for 30 seconds."), Retry::Alone);
  }
  if (_go_live_stop_pending) {
    const auto failed = _go_live_status;
    stopGoLive();
    _go_live_status = failed;
  }
  if (_recorder.taken() && !_go_live_context && !_recovery.liveWanted())
    Logger::write("SysDVR: %s\n",
                  _recorder.giveBack() ? "back on" : "it did not start again");
}

SwiscordClient::~SwiscordClient() {
  stopGoLive();
  _recorder.giveBack();
}

void SwiscordClient::onReady() {
  Logger::write("SwiscordClient: onReady\n");
  using State = IPCStruct::VoiceConnectionState;
  const int64_t now = NetworkWatch::clock();
  auto previous = _voice_status;
  // A new Gateway session leaves the voice session of the old one behind.
  if (_current_voice_connection) _recovery.voiceLost(true, now);
  else _recovery.attemptInterrupted(now);
  _join_interrupted = false;
  _voice_kicked = false;
  closeVoice();
  _ready = true;
  _servers.clear();
  _servers.shrink_to_fit();
  _channels.clear();
  _direct_until = -1;
  if (_chat) _chat->refresh();
  _voice_members.clear();
  if (_incoming.channel.id) hushCall();
  _incoming = {};
  _late = {};
  if (_calls && !isBot()) {
    _calls->clear();
    _calls->account(authorization());
  }
  if (_recovery.recovering()) {
    _recovery.gatewayBack(now);
    showReconnecting(previous.channel);
    // Is there still somebody? See tickRecovery().
    if (isDirect(previous.channel.serverId)) {
      lookForCall(previous.channel.id);
      _call_asked_until = now + 8000;
    }
  } else if (previous.state == State::Failed) {
    _voice_status = previous;
  }

  auto response = getServers();
  if (response.statusCode != SleepyDiscord::OK ||
      !DiscordLists::parse(response.text, _servers, IPCStruct::max_servers)) {
    Logger::write("Unable to load server list (HTTP %d)\n", response.statusCode);
  } else {
    _permissions = ChannelAccess::permissions(response.text);
    DiscordLists::sort_servers(_servers, _server_order);
  }
}

void SwiscordClient::onServerOrder(const std::vector<std::string> &order) {
  _server_order.clear();
  for (const auto &id : order)
    _server_order.push_back(DiscordLists::snowflake(id.data(), id.size()));
  DiscordLists::sort_servers(_servers, _server_order);
  Logger::write("Order of the servers: %zu\n", order.size());
}

void SwiscordClient::onResumed() {
  Logger::write("SwiscordClient: onResume\n");
  _ready = true;
  _channels.clear();
  if (_chat) _chat->refresh();
  // Same session: voice and Go Live have their own sockets and may be fine.
  // If voice died meanwhile, Discord never heard us leave: it would ignore a
  // request for the same channel, and show us there after the user has left.
  if (!_current_voice_connection && _voice_server)
    leaveVoice(serverOf(_voice_server));
  _recovery.gatewayBack(NetworkWatch::clock());
}

// Can run inside a timer: connections are only closed by the next tick.
void SwiscordClient::onDisconnect() {
  _ready = false;
  if (_voice_status.state == IPCStruct::VoiceConnectionState::Connecting &&
      !_current_voice_connection)
    _join_interrupted = true;
}

void SwiscordClient::onServer(SleepyDiscord::Server server) {
  Logger::write("SwiscordClient: onServer %s %ld\n", server.name.c_str(),
                server.ID.number());
  addServer(server);

  for (auto &state : server.voiceStates) {
    if (state.channelID.string().empty()) continue;
    state.serverID = server.ID;
    onEditVoiceState(state);
  }
}

void SwiscordClient::onEditServer(SleepyDiscord::Server editServer) {
  Logger::write("SwiscordClient: onEditServer %s %ld\n", editServer.name.c_str(),
                editServer.ID.number());

  auto it = std::find_if(_servers.begin(), _servers.end(),
                         [&editServer](const IPCStruct::DiscordServer &server) {
                           return editServer.ID.number() == server.id;
                         });
  if (it != _servers.end() && !editServer.name.empty()) {
    IPCStruct::DiscordServer discord_server = IPCStruct::create_discord_server(
        editServer.name, editServer.ID.number(), editServer.icon);
    *it = discord_server;
  }
}

void SwiscordClient::onDeleteServer(
    SleepyDiscord::UnavailableServer unavailableServer) {
  Logger::write("SwiscordClient: onDeleteServer %ld\n",
                unavailableServer.ID.number());

  _voice_members.removeServer(unavailableServer.ID.number());
  _servers.erase(
      std::remove_if(
          _servers.begin(), _servers.end(),
          [&unavailableServer](const IPCStruct::DiscordServer &server) {
            return unavailableServer.ID.number() == server.id;
          }),
      _servers.end());
}

void SwiscordClient::addServer(const SleepyDiscord::Server &serverToAdd) {
  if (serverToAdd.ID.number() == 0) return;
  auto it =
      std::find_if(_servers.begin(), _servers.end(),
                   [&serverToAdd](const IPCStruct::DiscordServer &server) {
                     return serverToAdd.ID.number() == server.id;
                   });
  if (it != _servers.end()) {
    return;
  }

  if (_servers.size() < IPCStruct::max_servers) {
    _servers.push_back(IPCStruct::create_discord_server(
        serverToAdd.name, serverToAdd.ID.number(), serverToAdd.icon));
    DiscordLists::sort_servers(_servers, _server_order);
  }
}

inline IPCStruct::DiscordChannel create_ipc_channel(
    const SleepyDiscord::Channel &channel) {
  return IPCStruct::create_discord_channel(
      channel.name, channel.serverID.number(), channel.ID.number(),
      static_cast<IPCStruct::DiscordChannelType>(channel.type),
      channel.position, channel.parentID.number());
}

inline bool listed_channel(const SleepyDiscord::Channel &channel) {
  return DiscordLists::listed(static_cast<int>(channel.type));
}

void SwiscordClient::onChannel(SleepyDiscord::Channel channel) {
  Logger::write("SwiscordClient: onChannel %s %ld\n", channel.name.c_str(),
                channel.ID.number());

  auto channels = getChannelsPtr(channel);
  if (channels && listed_channel(channel) &&
      channels->size() < SwiscordLimits::channels_per_guild) {
    auto it = std::find_if(channels->begin(), channels->end(),
                           [&channel](const auto &item) { return item.id == channel.ID.number(); });
    if (it == channels->end()) {
      channels->push_back(create_ipc_channel(channel));
      DiscordLists::sort_channels(*channels);
    }
  }
}

void SwiscordClient::onEditChannel(SleepyDiscord::Channel channel) {
  Logger::write("SwiscordClient: onEditChannel %s %ld\n", channel.name.c_str(),
                channel.ID.number());

  auto channels = getChannelsPtr(channel);
  if (channels) {
    auto it = std::find_if(
        channels->begin(), channels->end(),
        [&channel](const IPCStruct::DiscordChannel &cached_channel) {
          return channel.ID.number() == cached_channel.id;
        });

    if (!listed_channel(channel)) {
      if (it != channels->end()) channels->erase(it);
    } else if (it != channels->end()) {
      *it = create_ipc_channel(channel);
    } else if (channels->size() < SwiscordLimits::channels_per_guild) {
      channels->push_back(create_ipc_channel(channel));
    }
    DiscordLists::sort_channels(*channels);
  }
}

void SwiscordClient::onDeleteChannel(SleepyDiscord::Channel channel) {
  Logger::write("SwiscordClient: onDeleteChannel %s %ld\n", channel.name.c_str(),
                channel.ID.number());

  auto channels = getChannelsPtr(channel);
  if (channels) {
    channels->erase(
        std::remove_if(
            channels->begin(), channels->end(),
            [&channel](const IPCStruct::DiscordChannel &cached_channel) {
              return channel.ID.number() == cached_channel.id;
            }),
        channels->end());
  }
}

bool SwiscordClient::fillChannels(
    const SleepyDiscord::Snowflake<SleepyDiscord::Server> &channel) {
  std::vector<IPCStruct::DiscordChannel> &cached_channels =
      _channels[channel.number()];
  auto response = getServerChannels(channel);
  if (response.statusCode != SleepyDiscord::OK ||
      !DiscordLists::parse(response.text, cached_channels,
                           SwiscordLimits::channels_per_guild, channel.number())) {
    Logger::write("Unable to load channels (HTTP %d)\n", response.statusCode);
    _channels.erase(channel.number());
    return false;
  }
  hideChannels(channel.number(), response.text, cached_channels);
  DiscordLists::sort_channels(cached_channels);
  return true;
}

const std::vector<IPCStruct::DiscordChannel> &SwiscordClient::getCachedChannels(
    int64_t serverId) {
  if (serverId == IPCStruct::direct_messages) return getDirectChannels();
  SleepyDiscord::Snowflake<SleepyDiscord::Server> serverSnowflake(serverId);
  auto channels = getChannelsPtr(serverSnowflake);
  if (channels) {
    return *channels;
  } else {
    static const std::vector<IPCStruct::DiscordChannel> empty;
    if (serverId <= 0 || !SwiscordLimits::make_room(
            _channels, serverId, _current_voice_context.serverID.number(),
            SwiscordLimits::cached_guilds)) return empty;
    if (!fillChannels(serverSnowflake)) return empty;
    return _channels[serverId];
  }
}

static std::string member_name(const SleepyDiscord::ServerMember &member) {
  if (!member.nick.empty()) return member.nick;
  return member.user.globalName.empty() ? member.user.username
                                        : member.user.globalName;
}

void SwiscordClient::onEditVoiceState(const SleepyDiscord::VoiceState &state) {
  if (state.userID.number() == 0) return;
  if (state.userID == getID() && _voice_status.channel.id != 0 &&
      state.channelID.number() != 0 &&
      state.channelID.number() != _voice_status.channel.id)
    _voice_moved = true;

  uint32_t flags = 0;
  if (state.mute || state.selfMute || state.suppress)
    flags |= IPCStruct::MemberFlag::Muted;
  if (state.deaf || state.selfDeaf) flags |= IPCStruct::MemberFlag::Deafened;
  if (state.selfStream) flags |= IPCStruct::MemberFlag::Streaming;
  // Private calls have no server, and do not say the names.
  const bool direct = state.serverID.string().empty();
  const int64_t server =
      direct ? IPCStruct::direct_messages : state.serverID.number();
  const int64_t user = state.userID.number(), channel = state.channelID.number();
  std::string name = member_name(state.serverMember);
  std::string avatar = state.serverMember.user.avatar;
  if (direct) {
    if (!person(user).name[0] && channel) knowPeople();
    const auto friendly = person(user);
    name = friendly.name;
    avatar = friendly.avatar;
  }
  const auto *known = _voice_members.get(server, user);
  const int64_t old_channel = known ? known->channel : 0;
  const uint32_t old_flags = known ? known->flags : 0;
  _voice_members.update(server, channel, user, name, avatar, flags);
  announce(server, user, old_channel, old_flags);
  if (direct && channel && _calls && state.userID == getID()) {
    _calls->quiet(channel, user);  // answered, here or on another device
    updateIncoming();
  }
}

void SwiscordClient::onMemberChunk(
    SleepyDiscord::Snowflake<SleepyDiscord::Server> serverId,
    std::vector<SleepyDiscord::ServerMember> members) {
  Logger::write("SwiscordClient: names of %zu members\n", members.size());
  for (const auto &member : members) {
    _voice_members.resolve(serverId.number(), member.user.ID.number(),
                           member_name(member), member.user.avatar);
  }
}

void SwiscordClient::hideChannels(
    int64_t serverId, const std::string &json,
    std::vector<IPCStruct::DiscordChannel> &channels) {
  const auto known = _permissions.find(serverId);
  if (known == _permissions.end() ||
      (known->second & ChannelAccess::administrator) ||
      !ChannelAccess::restricted(json))
    return;
  std::vector<int64_t> roles;
  const auto response = getMember(
      SleepyDiscord::Snowflake<SleepyDiscord::Server>(serverId), getID());
  if (response.statusCode != SleepyDiscord::OK ||
      !ChannelAccess::roles(response.text, roles)) {
    // Better one channel too many than one missing.
    Logger::write("Roles not available (HTTP %d)\n", response.statusCode);
    return;
  }
  _roles[serverId] = {roles, NetworkWatch::clock() + 600000};
  const auto hidden = ChannelAccess::hidden(json, serverId, getID().number(),
                                            roles, known->second);
  const size_t before = channels.size();
  channels.erase(
      std::remove_if(channels.begin(), channels.end(),
                     [&](const IPCStruct::DiscordChannel &item) {
                       return item.type != IPCStruct::DiscordChannelType::SERVER_CATEGORY &&
                              item.id != _voice_status.channel.id &&
                              std::find(hidden.begin(), hidden.end(), item.id) !=
                                  hidden.end();
                     }),
      channels.end());
  Logger::write("Channels: %zu of %zu visible\n", channels.size(), before);
}

const std::vector<IPCStruct::DiscordChannel> &
SwiscordClient::getDirectChannels() {
  const int64_t now = NetworkWatch::clock();
  if (!isConnected() || now < _direct_until) return _direct;
  _direct_asked = now;
  const auto response = getDirectMessageChannels();
  const bool good = response.statusCode == SleepyDiscord::OK &&
                    parse_direct_messages(response.text, _direct, 100, &_people);
  for (const int64_t user :
       _voice_members.unknown(IPCStruct::direct_messages, now)) {
    const auto known = person(user);
    _voice_members.resolve(IPCStruct::direct_messages, user, known.name,
                           known.avatar);
  }
  if (!good)
    Logger::write("Unable to load private chats (HTTP %d)\n",
                  response.statusCode);
  _direct_until = NetworkWatch::clock() + (good ? 60000 : 15000);
  return _direct;
}

void SwiscordClient::fillSnapshot(int64_t serverId,
                                IPCStruct::Snapshot &snapshot) {
  _seen_at = NetworkWatch::clock();
  snapshot.valid = true;
  snapshot.connected = isConnected();
  snapshot.connecting = isConnecting();
  snapshot.token_available = tokenAvailable();
  snapshot.mode = {_self_muted, _self_deafened};
  snapshot.microphone_volume = _previous_mic_volume;
  const auto &self = getSelf();
  snapshot.self = IPCStruct::create_discord_user(
      getID().number(),
      self.globalName.empty() ? self.username : self.globalName, self.avatar);
  snapshot.voice = _voice_status;
  snapshot.live = _go_live_status;
  snapshot.options = {_settings->notices(), _settings->sounds(),
                      _settings->chats()};
  snapshot.microphone_gain = _settings->microphoneGain();
  snapshot.microphone_threshold = _settings->microphoneThreshold();
  snapshot.output_volume = _settings->outputVolume();
  if (_notices) _notices->fill(snapshot.badges);
  snapshot.incoming = _incoming;
  if (_calls)
    for (const auto &call : _calls->all())
      if (snapshot.calls.size < std::size(snapshot.calls.items))
        snapshot.calls.items[snapshot.calls.size++] = call.first;

  std::map<int64_t, uint32_t> ssrcs;
  AudioReceiver *receiver = nullptr;
  if (isConnectedVoiceChannel()) {
    ssrcs = _current_voice_connection->copyUserSSRCs();
    receiver = dynamic_cast<AudioReceiver *>(
        &_current_voice_connection->getAudioOutput());
  }

  // The members of our own channel first: they must never be cut off.
  auto &out = snapshot.members;
  const int64_t channel = _voice_status.channel.id;
  for (const bool ours : {true, false}) {
    for (const auto &entry : _voice_members.entries()) {
      const bool same = channel != 0 && entry.channel == channel;
      if (same != ours || (!ours && entry.server != serverId)) continue;
      if (out.size >= std::size(out.items)) break;
      IPCStruct::DiscordMember &item = out.items[out.size++];
      item.user = entry.user;
      item.channelId = entry.channel;
      item.flags = entry.flags;
      item.volume = _user_volumes.get(entry.user.id);
      if (!same || !receiver) continue;
      if (entry.user.id == snapshot.self.id) {
        if (!_self_muted &&
            _previous_mic_volume >
                std::max(_settings->microphoneThreshold(), 0.00001f))
          item.flags |= IPCStruct::MemberFlag::Speaking;
      } else {
        const auto it = ssrcs.find(entry.user.id);
        if (it != ssrcs.end() && receiver->_player.isSpeaking(it->second))
          item.flags |= IPCStruct::MemberFlag::Speaking;
      }
    }
  }

  // Those whose phone is ringing: they appear before they answer.
  if (_calls)
    for (const auto &call : _calls->all()) {
      if (call.first != channel && !isDirect(serverId)) continue;
      for (const int64_t user : call.second) {
        const auto *entry = _voice_members.get(IPCStruct::direct_messages, user);
        if (user == snapshot.self.id || out.size >= std::size(out.items) ||
            (entry && entry->channel == call.first))
          continue;
        IPCStruct::DiscordMember &item = out.items[out.size++];
        item.user = person(user);
        item.channelId = call.first;
        item.flags = IPCStruct::MemberFlag::Ringing;
        item.volume = _user_volumes.get(user);
      }
    }

  if (isConnected() && serverId > 0) {
    const auto users =
        _voice_members.unknown(serverId, NetworkWatch::clock());
    if (!users.empty())
      requestMembers(SleepyDiscord::Snowflake<SleepyDiscord::Server>(serverId),
                     users);
  }
}

void SwiscordClient::setSelfVoiceMode(const IPCStruct::SelfVoiceMode &mode) {
  if (mode.deafened != _self_deafened)
    cue(mode.deafened ? Sound::Deafen : Sound::Undeafen);
  else if (mode.muted != _self_muted)
    cue(mode.muted ? Sound::Mute : Sound::Unmute);
  _self_muted = mode.muted || mode.deafened;
  _self_deafened = mode.deafened;
  using State = IPCStruct::VoiceConnectionState;
  if (!isConnected() || (_voice_status.state != State::Connected &&
                         _voice_status.state != State::Connecting))
    return;
  if (_dial_waiting) return;  // not in yet: it goes with the request
  updateVoiceMode(
      serverOf(_voice_server),
      SleepyDiscord::Snowflake<SleepyDiscord::Channel>(_voice_status.channel.id),
      _self_muted, _self_deafened);
}

void SwiscordClient::joinVoiceChannel(int64_t serverId, int64_t channelId) {
  Logger::write("Joining voice channel %ld %ld\n", serverId, channelId);

  if (!isConnected() || (serverId <= 0 && !isDirect(serverId)) ||
      channelId <= 0) {
    _voice_status.state = IPCStruct::VoiceConnectionState::Failed;
    setVoiceDetail(tr("Connect to Discord first, then choose a channel."));
    return;
  }
  if ((_voice_status.state == IPCStruct::VoiceConnectionState::Connecting ||
       isConnectedVoiceChannel()) && _voice_status.channel.id == channelId) return;
  _recovery.userJoined();
  if (_calls && isDirect(serverId)) {  // answered: our other phones stop too
    _calls->quiet(channelId, getID().number());
    updateIncoming();
  }
  openVoice(serverId, channelId);
}

void SwiscordClient::openVoice(int64_t serverId, int64_t channelId) {
  closeVoice();
  _voice_moved = false;
  _voice_server = serverId;
  _voice_status.state = IPCStruct::VoiceConnectionState::Connecting;
  _voice_status.channel = IPCStruct::create_discord_channel(
      tr("Voice channel"), serverId, channelId, IPCStruct::DiscordChannelType::SERVER_VOICE);
  auto cached = _channels.find(serverId);
  if (cached != _channels.end()) {
    for (const auto &item : cached->second) {
      if (item.id == channelId) { _voice_status.channel = item; break; }
    }
  }
  if (isDirect(serverId)) _voice_status.channel = directChannel(channelId);
  setVoiceDetail(tr("Request sent. Waiting for the voice server..."));
  _voice_started = Utils::current_time_millis();

  SleepyDiscord::Snowflake<SleepyDiscord::Channel> channel(channelId);

  SleepyDiscord::VoiceContext &context =
      createVoiceContext(serverOf(serverId), channel);
  context.startVoiceHandler<VoiceEventHandler>(*this);
  connectToVoiceChannel(
      context, static_cast<VoiceMode>((_self_muted ? mute : normal) |
                                      (_self_deafened ? deafen : normal)));
}

void SwiscordClient::disconnectVoiceChannel() {
  _recovery.clear();
  closeVoice();
}

void SwiscordClient::closeVoice() {
  _join_interrupted = false;
  stopGoLive();
  disconnectAllVoiceChannels();
  _current_voice_connection = nullptr;
  _current_voice_context = LocalVoiceContext();
  _voice_status = {};
  _voice_started = 0;
  _dialing = 0;
  _calling_until = -1;
  _dial_waiting = _call_answered = false;
}

void SwiscordClient::showReconnecting(const IPCStruct::DiscordChannel &channel) {
  _voice_status = {};
  _voice_status.state = IPCStruct::VoiceConnectionState::Reconnecting;
  _voice_status.channel = channel;
  setVoiceDetail(
      tr("Connection lost: joining again as soon as the network is back."));
  if (_recovery.liveWanted())
    setGoLiveStatus(IPCStruct::GoLiveState::Reconnecting,
                      tr("Stream interrupted: it resumes by itself. A to stop it."));
}

void SwiscordClient::giveUpVoice(const char *reason) {
  Logger::write("Voice recovery stopped: %s\n", reason);
  const auto channel = _voice_status.channel;
  _recovery.clear();
  _voice_kicked = false;
  // Keep Go Live as it is shown: tickRecovery() tells that it is over.
  const auto live = _go_live_status;
  closeVoice();
  _go_live_status = live;
  _voice_status.state = IPCStruct::VoiceConnectionState::Failed;
  _voice_status.channel = channel;
  setVoiceDetail(reason);
}
void SwiscordClient::onEditVoiceServer(SleepyDiscord::VoiceServerUpdate &update) {
  const auto &ours = _voice_status.channel;
  if (ours.id != 0 &&
      (update.serverID.string().empty()
           ? isDirect(ours.serverId) && update.channelID.number() == ours.id
           : update.serverID.number() == ours.serverId) &&
      _voice_status.state != IPCStruct::VoiceConnectionState::Connecting)
    _voice_server_changed_at = NetworkWatch::clock();
}

void SwiscordClient::tickRecovery() {
  using State = IPCStruct::VoiceConnectionState;
  const int64_t now = NetworkWatch::clock();
  const bool asking = _calls && isDirect(_voice_status.channel.serverId) &&
                      now < _call_asked_until &&
                      !_calls->has(_voice_status.channel.id);
  if (_recovery.expired(now)) {
    giveUpVoice(tr("The break was too long: join again when you want."));
  } else if (_voice_status.state == State::Reconnecting && isConnected() &&
             !asking && _recovery.voiceDue(now)) {
    const auto channel = _voice_status.channel;
    // Discord closes with the same code when it moves the voice server, but
    // then it also announces the new one.
    const bool server_changed = _voice_server_changed_at >= 0 &&
        _voice_server_changed_at >= _voice_closed_at - 15000;
    if (_voice_kicked && (_voice_moved || !server_changed)) {
      giveUpVoice(
          tr("Discord disconnected or moved you: join again if you want."));
    } else if (_calls && isDirect(channel.serverId) &&
               !_calls->has(channel.id)) {
      // Going back in would start another one, with nobody.
      giveUpVoice(tr("The call has ended."));
    } else {
      Logger::write("Rejoining voice channel\n");
      openVoice(channel.serverId, channel.id);
      _voice_status.channel = channel;  // its name may no longer be cached
      if (_recovery.liveWanted())
        setGoLiveStatus(IPCStruct::GoLiveState::Reconnecting,
                      tr("Stream interrupted: it resumes by itself. A to stop it."));
    }
  }
  if (_voice_status.state == State::Connected && isConnected() &&
      _recovery.liveDue(now)) {
    Logger::write("Resuming Go Live\n");
    openGoLive();
    if (_go_live_status.state == IPCStruct::GoLiveState::Failed &&
        _recovery.liveLost(now))
      setGoLiveStatus(IPCStruct::GoLiveState::Reconnecting,
                      tr("Stream interrupted: it resumes by itself. A to stop it."));
  }
  if (_go_live_status.state == IPCStruct::GoLiveState::Reconnecting &&
      !_recovery.liveWanted())
    setGoLiveStatus(IPCStruct::GoLiveState::Failed,
                    tr("The stream did not resume: start it again."));
}

// ---- notices and sounds

void SwiscordClient::setOptions(const IPCStruct::Options &options) {
  const bool silent = !_settings->sounds();
  _settings->setNotices(options.notices);
  _settings->setSounds(options.sounds);
  _settings->setChats(options.chats);
  if (_notices) _notices->showServers(options.chats);
  if (options.sounds && silent) cue(Sound::Mention);  // this is how it sounds
}

void SwiscordClient::setNotices(NoticeService *notices) {
  _notices = notices;
  // Ultrahand looks for new notices three times per second.
  _notices->onShown(
      [this](Sound sound, bool shown) { cue(sound, shown ? 110 : 0); });
}

void SwiscordClient::cue(Sound sound, int delay_ms) {
  if (!_settings || !_settings->sounds()) return;
  if (FILE *file = fopen(
          (std::string(SOUNDS_PATH) + sound_name(sound) + ".wav").c_str(),
          "rb")) {
    std::string data;
    std::vector<int16_t> samples;
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    rewind(file);
    if (size > 0 && static_cast<size_t>(size) <= SoundBoard::max_file) {
      data.resize(size);
      data.resize(fread(&data[0], 1, data.size(), file));
    }
    fclose(file);
    if (SoundBoard::wav(data, samples)) {
      sound_board().play(std::move(samples), delay_ms, sound);
      return;
    }
    Logger::write("Sound %s: file not usable\n", sound_name(sound));
  }
  sound_board().play(sound, delay_ms);
}

bool SwiscordClient::onScreen() const {
  // Both ask four times per second. In the background the app is suspended.
  return _seen_at >= 0 && NetworkWatch::clock() - _seen_at < 2000;
}

void SwiscordClient::notice(Sound sound, const std::string &title,
                            const std::string &text, int duration_ms,
                            int64_t user, const std::string &avatar) {
  // A call is never too much, and has its own sound: see tickCalls().
  const bool call = sound == Sound::Ring;
  const bool sent =
      _settings && _settings->notices() && !onScreen() &&
      (call || _alert_limiter.allow(NetworkWatch::clock())) && _notices &&
      _notices->push(title, text, duration_ms, user, avatar, sound);
  if (!sent && !call) cue(sound);
}

void SwiscordClient::messageLost(const std::string &reason) {
  notice(Sound::Mention, "Swiscord", reason, 6000, 0, "");
}

void SwiscordClient::onUnread(
    const std::vector<std::pair<std::string, int>> &list) {
  if (!_notices) return;
  std::vector<std::pair<int64_t, int>> unread;
  for (const auto &item : list)
    unread.emplace_back(
        DiscordLists::snowflake(item.first.data(), item.first.size()),
        item.second);
  _notices->account(authorization());
  _notices->unread(unread);
  Logger::write("Channels with unread mentions: %zu\n", unread.size());
}

void SwiscordClient::announce(int64_t serverId, int64_t userId,
                            int64_t old_channel, uint32_t old_flags) {
  const int64_t ours = _voice_status.channel.id;
  if (!_current_voice_connection || !ours || serverId != _voice_server ||
      userId == getID().number())
    return;
  const auto *entry = _voice_members.get(serverId, userId);
  const int64_t channel = entry ? entry->channel : 0;
  if (channel == ours && old_channel != ours) {
    notice(Sound::Join, entry->known ? entry->user.name : "Swiscord",
           entry->known ? tr("Is now in voice with you")
                        : tr("Somebody is now in voice with you"),
           4000, userId, entry->user.avatar);
  } else if (channel != ours && old_channel == ours) {
    cue(Sound::Leave);
  } else if (channel == ours) {
    const uint32_t streaming = IPCStruct::MemberFlag::Streaming;
    if ((entry->flags ^ old_flags) & streaming)
      cue(entry->flags & streaming ? Sound::StreamOn : Sound::StreamOff);
  }
}

bool SwiscordClient::haveRole(int64_t serverId,
                            const std::vector<int64_t> &wanted) {
  const int64_t now = NetworkWatch::clock();
  Roles &known = _roles[serverId];
  if (now >= known.until) {
    const auto response = getMember(
        SleepyDiscord::Snowflake<SleepyDiscord::Server>(serverId), getID());
    std::vector<int64_t> roles;
    const bool good = response.statusCode == SleepyDiscord::OK &&
                      ChannelAccess::roles(response.text, roles);
    if (good) known.list = std::move(roles);
    known.until = now + (good ? 600000 : 60000);
  }
  for (const int64_t role : wanted)
    if (std::find(known.list.begin(), known.list.end(), role) !=
        known.list.end())
      return true;
  return false;
}

void SwiscordClient::onMessageEvent(const std::string &message) {
  int64_t read = 0;
  int left = 0;
  if (_notices && Alerts::read_ack(message, read, left)) {
    _notices->read(read, left);
    return;
  }
  Alerts::Mention mention;
  if (!_settings ||
      !Alerts::read_mention(message, getID().number(), mention,
                            _settings->chats()) ||
      (!mention.direct && !haveRole(mention.server, mention.roles)))
    return;
  // Also for the chat that is open: it is marked as read right after.
  if (_notices) _notices->called(mention.server, mention.channel);
  if (mention.call && _calls) {
    // The phone rings by itself, a moment before or after this message.
    if (_people.count(mention.user) || _people.size() < most_people)
      _people[mention.user] = IPCStruct::create_discord_user(
          mention.user, mention.author, mention.avatar);
    if (_incoming.channel.id != mention.channel)
      _late = {NetworkWatch::clock() + 3000, mention};
    return;
  }
  showMention(mention);
}

void SwiscordClient::showMention(const Alerts::Mention &mention) {
  if (_chat && _chat->showing(mention.channel)) return;
  std::string place;
  if (mention.server == IPCStruct::direct_messages) {
    for (const auto &channel : _direct)
      if (channel.id == mention.channel &&
          channel.type == IPCStruct::DiscordChannelType::GROUP_DM)
        place = channel.name;
  } else {
    const auto channels = _channels.find(mention.server);
    if (channels != _channels.end())
      for (const auto &channel : channels->second)
        if (channel.id == mention.channel)
          place = std::string("#") + channel.name;
    if (place.empty())
      for (const auto &server : _servers)
        if (server.id == mention.server) place = server.name;
  }
  notice(Sound::Mention, Alerts::title(mention.author, place),
         Alerts::shorten(mention.text, 90), 6000, mention.user, mention.avatar);
}

void SwiscordClient::tickAlerts() {
  _call_cues.update(_voice_status, _go_live_status,
                    [this](Sound sound) { cue(sound); });
  const int64_t now = NetworkWatch::clock();
  // Between two rings the audio output stays open.
  if (sound_board().playing() || (_sound_player && _incoming.channel.id)) {
    _sound_until = now + 300;  // what is already queued must be heard too
    if (!_sound_player && voiceConnections.empty())
      _sound_player = std::make_shared<SwiscordAudioPlayer>();
  } else if (_sound_player && now >= _sound_until) {
    _sound_player.reset();
  }
}

void SwiscordClient::tick() {
  using State = IPCStruct::VoiceConnectionState;
  // Before the sockets: after standby they fail at once.
  _recovery.tick(NetworkWatch::clock());
  switch (_network.poll()) {
    case NetworkWatch::Event::Lost:
      Logger::write("Network lost\n");
      DiscordSession::closeIdle();
      break;
    case NetworkWatch::Event::Back:
      Logger::write("Network back\n");
      networkRestored();
      break;
    case NetworkWatch::Event::None:
      break;
  }
  tickStart();
  DiscordClient::tick();
  tickVolumes();
  if (_settings) _settings->tick(NetworkWatch::clock());
  tickGoLive();
  if (_join_interrupted) {
    const auto channel = _voice_status.channel;
    if (_recovery.attemptInterrupted(NetworkWatch::clock())) {
      closeVoice();
      showReconnecting(channel);
    } else {
      giveUpVoice(tr("Discord disconnected while joining. Try again."));
    }
  }
  if ((_voice_status.state == State::Failed ||
       _voice_status.state == State::Reconnecting) && !voiceConnections.empty()) {
    const auto failed = _voice_status;
    const auto live = _go_live_status;
    closeVoice();
    _voice_status = failed;
    _go_live_status = live;
  }
  if (_voice_status.state == State::Connecting &&
      Utils::current_time_millis() - _voice_started >= 30000) {
    Logger::write("Voice join timed out\n");
    const auto channel = _voice_status.channel;
    if (_recovery.voiceLost(true, NetworkWatch::clock())) {
      closeVoice();
      showReconnecting(channel);
    } else {
      giveUpVoice(
          tr("No answer from voice. Check the network and your permissions."));
    }
  }
  tickRecovery();
  tickCalls();
  tickAlerts();
}

void SwiscordClient::loadSettings(std::unique_ptr<SwiscordSettings> settings) {
  _settings = std::move(settings);
  _token = _settings->token();
  if (_notices) _notices->showServers(_settings->chats());
  _start_waiting = tokenAvailable();
  if (FILE *file = fopen(VOLUMES_PATH, "r")) {
    std::string text(32 * 1024, '\0');
    text.resize(fread(&text[0], 1, text.size(), file));
    fclose(file);
    _user_volumes.parse(text);
  }
}

void SwiscordClient::startConnection() {
  _start_waiting = false;
  if (_settings) _settings->setToken(_token);
  if (isConnected()) return;
  if (isQuiting())
    DiscordClient::startConnection();
  else
    networkRestored();  // it was waiting before the next attempt: do not
}

// Signed in before: be there as soon as there is a network, without waiting
// for someone to open the app.
void SwiscordClient::tickStart() {
  if (!_start_waiting) return;
  const int64_t now = NetworkWatch::clock();
  if (_start_by < 0) _start_by = now + 60000;
  // A console that hides from Nintendo may never look connected: try anyway.
  if (!_network.online() && now < _start_by) return;
  Logger::write("Signing in by itself\n");
  startConnection();
}

void SwiscordClient::setVoiceUserMultiplier(int64_t user_id, float multiplier) {
  if (!_user_volumes.set(user_id, multiplier)) return;
  _volumes_changed_at = NetworkWatch::clock();
  applyUserVolumes();
}

// A speaker gets a new ID at every call: match it with the saved volume.
void SwiscordClient::applyUserVolumes() {
  if (!isConnectedVoiceChannel()) return;
  auto *receiver = dynamic_cast<AudioReceiver *>(
      &_current_voice_connection->getAudioOutput());
  if (!receiver) return;
  for (const auto &user : _current_voice_connection->copyUserSSRCs())
    receiver->_player.setSSRCMultiplier(user.second,
                                        _user_volumes.get(user.first));
}

void SwiscordClient::tickVolumes() {
  const int64_t now = NetworkWatch::clock();
  if (now - _volumes_synced_at >= 250) {
    _volumes_synced_at = now;
    applyUserVolumes();
  }
  // Moving the slider changes the volume many times: write it once.
  if (_volumes_changed_at >= 0 && now - _volumes_changed_at >= 2000) {
    _volumes_changed_at = -1;
    if (FILE *file = fopen(VOLUMES_PATH, "w")) {
      const std::string text = _user_volumes.serialize();
      fwrite(text.data(), 1, text.size(), file);
      fclose(file);
    }
  }
}
