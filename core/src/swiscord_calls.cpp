// The calls of the private chats. Once we are in, they are voice channels like
// the others, without a server: here is what comes before and after.
#include <algorithm>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <common/utils.hpp>
#include <cstring>
#include <swiscord/swiscord_client.hpp>

SleepyDiscord::Snowflake<SleepyDiscord::Server> SwiscordClient::serverOf(
    int64_t id) {
  if (id <= 0) return {};
  return SleepyDiscord::Snowflake<SleepyDiscord::Server>(id);
}

IPCStruct::DiscordUser SwiscordClient::person(int64_t user) const {
  const auto &self = getSelf();
  if (user == getID().number())
    return IPCStruct::create_discord_user(
        user, self.globalName.empty() ? self.username : self.globalName,
        self.avatar);
  const auto it = _people.find(user);
  if (it != _people.end()) return it->second;
  return IPCStruct::create_discord_user(user, "", "");
}

IPCStruct::DiscordChannel SwiscordClient::directChannel(int64_t channel) const {
  for (const auto &item : _direct)
    if (item.id == channel) return item;
  return IPCStruct::create_discord_channel(
      tr("Private call"), IPCStruct::direct_messages, channel,
      IPCStruct::DiscordChannelType::DM);
}

// Names and pictures come with the list of the private chats: it is asked again
// only for somebody new.
void SwiscordClient::knowPeople() {
  const int64_t now = NetworkWatch::clock();
  if (_direct_asked >= 0 && now - _direct_asked < 5000) return;
  _direct_until = -1;
  getDirectChannels();
}

void SwiscordClient::onCallEvent(const std::string &message) {
  using Kind = PrivateCalls::Event::Kind;
  if (!_calls || isBot()) return;
  const auto event = _calls->gateway(message);
  if (event.kind == Kind::None) return;
  Logger::write("Private call: %s, %zu ringing (%d listed), %zu inside%s\n",
                event.kind == Kind::Created   ? "created"
                : event.kind == Kind::Updated ? "updated"
                                              : "over",
                _calls->ringing(event.channel).size(), event.listed,
                event.people.size(),
                _calls->rings(event.channel, getID().number()) ? ", for us" : "");
  if (event.channel == _voice_status.channel.id &&
      !_calls->ringing(event.channel).empty())
    _calling_until = -1;  // from now on it is Discord that says who rings
  if (event.kind == Kind::Created) {
    bool strangers = false;
    _voice_members.removeChannel(event.channel);
    for (const auto &state : event.people) {
      const auto user = person(state.user);
      strangers = strangers || !user.name[0];
      _voice_members.update(IPCStruct::direct_messages, event.channel,
                            state.user, user.name, user.avatar, state.flags);
    }
    if (strangers) knowPeople();
  } else if (event.kind == Kind::Deleted && !event.outage) {
    endCall(event.channel);
  }
  updateIncoming();
}

void SwiscordClient::endCall(int64_t channel) {
  using State = IPCStruct::VoiceConnectionState;
  _voice_members.removeChannel(channel);
  if (_voice_status.channel.id != channel) return;
  // While we are joining, this is the end of the one before.
  if (_voice_status.state == State::Connected ||
      (_voice_status.state == State::Failed && _voice_status.close_code == 4022))
    disconnectVoiceChannel();
  else if (_voice_status.state == State::Reconnecting)
    giveUpVoice(tr("The call has ended."));
}

// The channel we are in or entering, if any.
int64_t SwiscordClient::ownVoice() const {
  using State = IPCStruct::VoiceConnectionState;
  return _voice_status.state == State::Disconnected ||
                 _voice_status.state == State::Failed
             ? 0
             : _voice_status.channel.id;
}

// Who is calling us, if anybody is.
void SwiscordClient::updateIncoming() {
  const int64_t self = getID().number();
  // The one we are already entering does not ring for us.
  const int64_t ours = ownVoice();
  const auto rings = [&](int64_t channel) {
    return channel != ours &&
           (_calls->rings(channel, self) || _calls->assumed(channel));
  };
  int64_t channel = rings(_incoming.channel.id) ? _incoming.channel.id : 0;
  for (const auto &call : _calls->all())
    if (!channel && rings(call.first)) channel = call.first;
  if (channel == _incoming.channel.id) return;
  if (_incoming.channel.id) hushCall();
  _incoming = {};
  if (!channel) return;

  if (std::none_of(_direct.begin(), _direct.end(),
                   [channel](const auto &item) { return item.id == channel; }))
    knowPeople();
  _incoming.channel = directChannel(channel);
  int64_t caller = _incoming.channel.userId;
  for (const auto &entry : _voice_members.entries())
    if (entry.channel == channel && entry.user.id != self) {
      caller = entry.user.id;
      break;
    }
  _incoming.caller = person(caller);
  if (!_incoming.caller.name[0])
    IPCStruct::copy_text(_incoming.caller.name, sizeof(_incoming.caller.name),
                         _incoming.channel.name);
  if (_late.mention.channel == channel) _late = {};
  const int64_t now = NetworkWatch::clock();
  _ring_until = now + 60000;
  _ring_next = now + ring_every;
  cue(Sound::Ring);
  tellCall();
}

// The notice over the game. Those of Ultrahand cannot be taken back: a short
// one, again and again until somebody answers.
void SwiscordClient::tellCall() {
  constexpr int shown = 8000;
  const int64_t now = NetworkWatch::clock();
  if (onScreen()) {  // there it has a card. As soon as it is closed, here.
    _tell_next = now + 500;
    return;
  }
  _tell_next = now + shown + 400;
  const bool group =
      _incoming.channel.type == IPCStruct::DiscordChannelType::GROUP_DM;
  notice(Sound::Ring,
         Alerts::title(_incoming.caller.name,
                       group ? _incoming.channel.name : ""),
         tr("Incoming call..."), shown,
         _incoming.caller.id, _incoming.caller.avatar);
}

void SwiscordClient::hushCall() {
  sound_board().stop(Sound::Ring);
  if (_notices) _notices->callOver();
}

void SwiscordClient::callPrivateChat(int64_t channelId) {
  using State = IPCStruct::VoiceConnectionState;
  if (!isConnected() || !_calls || isBot() || channelId <= 0) {
    _voice_status.state = State::Failed;
    setVoiceDetail(tr("Connect to Discord first, then choose a channel."));
    return;
  }
  if (_voice_members.others(channelId, getID().number())) {
    joinVoiceChannel(IPCStruct::direct_messages, channelId);  // they are there
    return;
  }
  if ((_voice_status.state == State::Connecting || isConnectedVoiceChannel()) &&
      _voice_status.channel.id == channelId)
    return;
  Logger::write("Calling in a private chat\n");
  const auto channel = directChannel(channelId);
  _recovery.userJoined();
  if (channel.type == IPCStruct::DiscordChannelType::GROUP_DM) {
    openVoice(IPCStruct::direct_messages, channelId);
  } else {
    // First ask if that phone can ring: entering already leaves a message.
    closeVoice();
    _voice_status.state = State::Connecting;
    _voice_status.channel = channel;
    setVoiceDetail(tr("Calling..."));
    _voice_started = Utils::current_time_millis();
    _dial_waiting = true;
    _calls->check(channelId);
  }
  _calls->drop(channelId);  // from now on, the new one
  _dialing = channelId;
}

void SwiscordClient::declineCall(int64_t channelId) {
  if (!_calls || !isConnected()) return;
  _calls->decline(channelId, getID().number());
  updateIncoming();
}

void SwiscordClient::lookForCall(int64_t channelId) {
  if (!_calls || !isConnected() || isBot() || channelId <= 0 ||
      _calls->has(channelId))
    return;
  requestCall(SleepyDiscord::Snowflake<SleepyDiscord::Channel>(channelId));
}

void SwiscordClient::tickCalls() {
  using State = IPCStruct::VoiceConnectionState;
  if (!_calls) return;
  const int64_t now = NetworkWatch::clock(), self = getID().number();

  PrivateCalls::Answer answer;
  while (_calls->answer(answer)) {
    if (!_dial_waiting || answer.channel != _dialing) continue;
    if (!answer.allowed) {
      giveUpVoice(
          tr("Discord does not let you call this person. Are you friends?"));
      continue;
    }
    openVoice(IPCStruct::direct_messages, answer.channel);
    _dialing = answer.channel;  // forgotten while closing what was before
  }

  // Only a call that exists can ring.
  if (_dialing && !_dial_waiting &&
      (_calls->has(_dialing) ||
       (_voice_status.state == State::Connected &&
        Utils::current_time_millis() - _voice_started >= 8000))) {
    if (!_voice_members.others(_dialing, self)) {
      _calls->ring(_dialing);
      _calling_until = now + 30000;
    }
    _dialing = 0;
    _calling_next = now;
  }

  if (_voice_status.state == State::Connected &&
      isDirect(_voice_status.channel.serverId)) {
    const int64_t channel = _voice_status.channel.id;
    const bool others = _voice_members.others(channel, self) > 0;
    _call_answered = _call_answered || others;
    const bool ringing = _dialing || !_calls->ringing(channel).empty() ||
                         (now < _calling_until && !_call_answered);
    const char *detail =
        others    ? tr("You are in voice. You can go back to the game.")
        : ringing ? tr("It is ringing...")
        : _call_answered
            ? tr("You are alone in the call.")
            : tr("Nobody has answered yet: you can wait or leave.");
    if (std::strcmp(_voice_status.detail, detail)) setVoiceDetail(detail);
    if (!others && ringing && now >= _calling_next) {
      _calling_next = now + 4000;
      cue(Sound::Calling);
    }
  }

  // Discord may not say that our phone rings. It is enough that somebody has
  // just called, is there waiting, and we are not in on another device.
  if (_late.at >= 0) {
    const int64_t channel = _late.mention.channel;
    const auto *us = _voice_members.get(IPCStruct::direct_messages, self);
    if (channel != ownVoice() && _voice_members.others(channel, self) &&
        (!us || us->channel != channel) && _calls->assume(channel)) {
      Logger::write("Private call: it rings because of its message\n");
      updateIncoming();
    }
  }

  if (const int64_t channel = _incoming.channel.id) {
    const bool gone =
        _calls->assumed(channel) && !_voice_members.others(channel, self);
    if (gone || now >= _ring_until) {
      _calls->quiet(channel, self);
      updateIncoming();
    } else if (isConnected()) {  // without network nobody can answer
      // Once is enough while talking. A long sound of the user is not cut.
      if (now >= _ring_next && !_current_voice_connection &&
          !sound_board().playing()) {
        _ring_next = now + ring_every;
        cue(Sound::Ring);
      }
      if (now >= _tell_next) tellCall();
    }
  }

  if (_late.at >= 0 && now >= _late.at) {
    const auto mention = std::move(_late.mention);
    _late = {};
    if (mention.channel != _voice_status.channel.id) showMention(mention);
  }
}
