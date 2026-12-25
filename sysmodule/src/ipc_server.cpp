#include "ipc_server.hpp"

#include <malloc.h>

#include <algorithm>
#include <common/careful.hpp>
#include <cstring>

extern "C" size_t nx_inner_heap_size;

namespace {
template <typename T>
const T *input(const IpcPort::Call &call) {
  if (call.in && call.in_size >= sizeof(T))
    return static_cast<const T *>(call.in);
  Logger::write("Command %u: wrong size, update app, panel and module together\n",
                call.command);
  return nullptr;
}

template <typename T>
T *output(const IpcPort::Call &call) {
  if (call.out && call.out_size >= sizeof(T)) return static_cast<T *>(call.out);
  Logger::write("Command %u: wrong size, update app, panel and module together\n",
                call.command);
  return nullptr;
}

template <size_t size>
std::string string_of(const char (&text)[size]) {
  return std::string(text, strnlen(text, size));
}

// Copies one page of a list.
template <typename Page, typename Item>
void fill_page(Page &page, const std::vector<Item> &list, size_t start) {
  page.size = start < list.size()
                  ? std::min(list.size() - start, std::size(page.items))
                  : 0;
  std::copy_n(list.begin() + std::min(start, list.size()), page.size,
              page.items);
}

void fill_result(IPCStruct::LoginResult &out, bool success, bool has2fa,
                 const std::string &error) {
  out = {};
  out.success = success;
  out.has2fa = has2fa;
  IPCStruct::copy_text(out.error_message, sizeof(out.error_message), error);
}
}  // namespace

IPCServer::IPCServer(SwiscordClient &client, std::mutex &client_mutex,
                     ChatService &chat, PictureStore &pictures,
                     PhoneSignIn &phone)
    : _client(client),
      _client_mutex(client_mutex),
      _chat(chat),
      _pictures(pictures),
      _phone(phone),
      _port([this](const IpcPort::Call &call) {
        bool good = false;
        careful("Command", [&] { good = answer(call); });
        return good;
      }),
      _thread(this, [](IPCServer *self) { self->_port.step(1000000000); },
              0x20000) {
  const Result rc = _port.open(SERVICE_NAME);
  if (R_FAILED(rc))
    Logger::write("Service not available: 0x%x\n", rc);
  else
    _thread.start();
}

void IPCServer::openChat(const IPCStruct::ChatTarget &target) {
  if (target.channelId <= 0) {
    _chat.close();
    return;
  }
  std::string authorization;
  int64_t self = 0;
  {
    std::scoped_lock lock(_client_mutex);
    authorization = _client.authorization();
    self = _client.getID().number();
  }
  _chat.open(authorization, self, target.channelId);
}

void IPCServer::savePicture(const IPCStruct::PictureSave &picture) {
  if (picture.data.size > sizeof(picture.data.bytes)) return;
  // Voice and the stream come first: pictures only take memory to spare.
  const size_t used = static_cast<size_t>(mallinfo().uordblks);
  const size_t reserve =
      _pictures.bytes() < 256 * 1024 ? 1536 * 1024 : 3584 * 1024;
  if (used + reserve > nx_inner_heap_size) return;
  _pictures.save(string_of(picture.key.value), picture.data.bytes,
                 picture.data.size);
}

bool IPCServer::answerAtOnce(const IpcPort::Call &call, bool &known) {
  known = true;
  switch (static_cast<Command>(call.command)) {
    case Command::OpenChat: {
      const auto *target = input<IPCStruct::ChatTarget>(call);
      if (target) openChat(*target);
      return target;
    }
    case Command::GetChat: {
      const auto *query = input<IPCStruct::ChatQuery>(call);
      auto *page = output<IPCStruct::ChatPage>(call);
      if (query && page) _chat.fill(*query, *page);
      return query && page;
    }
    case Command::LoadOlderChat:
      _chat.older();
      return true;
    case Command::SendChat: {
      const auto *message = input<IPCStruct::ChatSend>(call);
      if (message) _chat.send(message->channelId, string_of(message->text));
      return message;
    }
    case Command::LoadPicture: {
      const auto *key = input<IPCStruct::PictureKey>(call);
      auto *data = output<IPCStruct::PictureData>(call);
      if (key && data)
        data->size = static_cast<uint32_t>(_pictures.load(
            string_of(key->value), data->bytes, sizeof(data->bytes)));
      return key && data;
    }
    case Command::SavePicture: {
      const auto *picture = input<IPCStruct::PictureSave>(call);
      if (picture) savePicture(*picture);
      return picture;
    }
    case Command::GetPhoneSignIn: {
      auto *out = output<IPCStruct::PhoneSignIn>(call);
      if (out) _phone.ask(*out);
      return out;
    }
    default:
      known = false;
      return false;
  }
}

bool IPCServer::answer(const IpcPort::Call &call) {
  bool known = false;
  const bool good = answerAtOnce(call, known);
  if (known) return good;

  std::scoped_lock lock(_client_mutex);
  // With the value that came in, if there is one.
  const auto with = [&call](auto *type, const auto &run) {
    const auto *value = input<std::remove_pointer_t<decltype(type)>>(call);
    if (value) run(*value);
    return value != nullptr;
  };
  constexpr float *number = nullptr;
  constexpr bool *flag = nullptr;
  switch (static_cast<Command>(call.command)) {
    case Command::AttemptLogin: {
      const auto *login = input<IPCStruct::Login>(call);
      auto *out = output<IPCStruct::LoginResult>(call);
      if (!login || !out) return false;
      bool has2fa = false;
      std::string error;
      const bool success = _client.setLoginCredentials(
          string_of(login->email), string_of(login->password), &has2fa, &error);
      fill_result(*out, success, has2fa, error);
      return true;
    }
    case Command::Submit2faCode: {
      const auto *mfa = input<IPCStruct::MfaCode>(call);
      auto *out = output<IPCStruct::LoginResult>(call);
      if (!mfa || !out) return false;
      std::string error;
      const bool success =
          _client.submit2faTicket(string_of(mfa->code), &error);
      fill_result(*out, success, !success, error);
      return true;
    }
    case Command::StartConnection:
      _client.startConnection();
      return true;
    case Command::Logout:
      _client.logout();
      return true;
    case Command::GetSnapshot: {
      const auto *server = input<int64_t>(call);
      auto *out = output<IPCStruct::Snapshot>(call);
      if (!server || !out) return false;
      std::memset(static_cast<void *>(out), 0, sizeof(*out));
      _client.fillSnapshot(*server, *out);
      return true;
    }
    case Command::GetServers: {
      auto *out = output<IPCStruct::DiscordServers>(call);
      if (out) fill_page(*out, _client.getCachedServers(), 0);
      return out;
    }
    case Command::GetChannels: {
      const auto *request = input<IPCStruct::DiscordChannelsRequest>(call);
      auto *out = output<IPCStruct::DiscordChannels>(call);
      if (!request || !out || request->offset > 100) return false;
      fill_page(*out, _client.getCachedChannels(request->serverId),
                request->offset * std::size(out->items));
      return true;
    }
    case Command::JoinVoiceChannel:
      return with(static_cast<IPCStruct::DiscordChannel *>(nullptr),
                  [&](const auto &channel) {
                    _client.joinVoiceChannel(channel.serverId, channel.id);
                  });
    case Command::DisconnectVoiceChannel:
      _client.disconnectVoiceChannel();
      return true;
    case Command::SetSelfVoiceMode:
      return with(static_cast<IPCStruct::SelfVoiceMode *>(nullptr),
                  [&](const auto &mode) { _client.setSelfVoiceMode(mode); });
    case Command::SetGoLive:
      return with(flag, [&](bool enabled) { _client.setGoLive(enabled); });
    case Command::SetVoiceUserMultiplier:
      return with(static_cast<IPCStruct::DiscordVoiceUserMultiplier *>(nullptr),
                  [&](const auto &user) {
                    _client.setVoiceUserMultiplier(user.user_id,
                                                   user.multiplier);
                  });
    case Command::SetMicrophoneAmplifier:
      return with(number, [&](float value) {
        _client.getSettings().setMicrophoneGain(value);
      });
    case Command::SetMicrophoneThreshold:
      return with(number, [&](float value) {
        _client.getSettings().setMicrophoneThreshold(value);
      });
    case Command::SetGlobalAudioVolume:
      return with(number, [&](float value) {
        _client.getSettings().setOutputVolume(value);
      });
    case Command::SetOptions:
      return with(static_cast<IPCStruct::Options *>(nullptr),
                  [&](const auto &options) { _client.setOptions(options); });
    default:
      return false;
  }
}
