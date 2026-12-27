#include <algorithm>
#include <common/ipc_client.hpp>
#include <common/logger.hpp>
#include <cstring>
#include <memory>

namespace {
constexpr Result no_module = MAKERESULT(10, 2);

// The system makes who asks for a missing service wait until somebody offers
// it: with the module stopped, for ever and with the buttons already taken.
// Atmosphère has a question that is answered at once.
bool offered() {
  const SmServiceName name = smEncodeName(SERVICE_NAME);
  u8 there = 0;
  const Result rc =
      tipcDispatchInOut(smGetServiceSessionTipc(), 65100, name, there);
  if (R_SUCCEEDED(rc)) return there & 1;
  // Without it: a name that is taken cannot be taken again.
  Handle door;
  if (R_FAILED(smRegisterService(&door, name, false, 1))) return true;
  svcCloseHandle(door);
  smUnregisterService(name);
  return false;
}
}  // namespace

std::shared_ptr<IPCClient::Link> IPCClient::link() {
  std::scoped_lock lock(_mutex);
  if (_link || !offered()) return _link;
  auto link = std::make_shared<Link>();
  if (R_SUCCEEDED(smGetService(&link->service, SERVICE_NAME)))
    _link = std::move(link);
  return _link;
}

bool IPCClient::call(Command command, const void *in, size_t in_size, void *out,
                     size_t out_size) {
  constexpr u32 give = SfBufferAttr_HipcMapAlias | SfBufferAttr_In;
  constexpr u32 take = SfBufferAttr_HipcMapAlias | SfBufferAttr_Out;
  const u32 id = static_cast<u32>(command);
  const auto link = this->link();
  if (!link) {
    if (_last_error.exchange(no_module) != no_module)
      Logger::write("No background module\n");
    return false;
  }
  Service *service = &link->service;
  Result rc;
  if (in && out)
    rc = serviceDispatch(service, id, .buffer_attrs = {give, take},
                         .buffers = {{in, in_size}, {out, out_size}});
  else if (in)
    rc = serviceDispatch(service, id, .buffer_attrs = {give},
                         .buffers = {{in, in_size}});
  else if (out)
    rc = serviceDispatch(service, id, .buffer_attrs = {take},
                         .buffers = {{out, out_size}});
  else
    rc = serviceDispatch(service, id);
  if (rc == KERNELRESULT(ConnectionClosed)) {  // the module has stopped
    std::scoped_lock lock(_mutex);
    if (_link == link) _link.reset();
  }
  // Asked several times a second: a module that is gone is written once.
  if (_last_error.exchange(rc) != rc && R_FAILED(rc))
    Logger::write("Command %u: 0x%x\n", id, rc);
  return R_SUCCEEDED(rc);
}

IPCStruct::LoginResult IPCClient::attemptLogin(const IPCStruct::Login &login) {
  IPCStruct::LoginResult result{};
  call(Command::AttemptLogin, &login, sizeof(login), &result, sizeof(result));
  return result;
}

IPCStruct::LoginResult IPCClient::submit2faTicket(const std::string &code) {
  IPCStruct::MfaCode mfa{};
  IPCStruct::copy_text(mfa.code, sizeof(mfa.code), code);
  IPCStruct::LoginResult result{};
  call(Command::Submit2faCode, &mfa, sizeof(mfa), &result, sizeof(result));
  return result;
}

IPCStruct::PhoneSignIn IPCClient::getPhoneSignIn() {
  IPCStruct::PhoneSignIn state{};
  call(Command::GetPhoneSignIn, nullptr, 0, &state, sizeof(state));
  return state;
}

// The answers are large: they stay out of the stack.
IPCStruct::Snapshot IPCClient::getSnapshot(int64_t serverId) {
  IPCStruct::Snapshot snapshot{};
  call(Command::GetSnapshot, &serverId, sizeof(serverId), &snapshot,
       sizeof(snapshot));
  return snapshot;
}

std::vector<IPCStruct::DiscordServer> IPCClient::getServers() {
  auto page = std::make_unique<IPCStruct::DiscordServers>();
  page->size = 0;
  call(Command::GetServers, nullptr, 0, page.get(), sizeof(*page));
  return {page->items,
          page->items + std::min(page->size, std::size(page->items))};
}

std::vector<IPCStruct::DiscordChannel> IPCClient::getChannels(
    int64_t serverId) {
  std::vector<IPCStruct::DiscordChannel> channels;
  auto page = std::make_unique<IPCStruct::DiscordChannels>();
  for (IPCStruct::DiscordChannelsRequest request{0, serverId};
       request.offset < 5; ++request.offset) {
    page->size = 0;
    call(Command::GetChannels, &request, sizeof(request), page.get(),
         sizeof(*page));
    const size_t size = std::min(page->size, std::size(page->items));
    channels.insert(channels.end(), page->items, page->items + size);
    if (size < std::size(page->items)) break;
  }
  return channels;
}

void IPCClient::joinVoiceChannel(int64_t serverId, int64_t channelId) {
  IPCStruct::DiscordChannel channel{};
  channel.serverId = serverId;
  channel.id = channelId;
  send(Command::JoinVoiceChannel, channel);
}

void IPCClient::sendChat(int64_t channelId, const std::string &text,
                         const std::string &screenshot) {
  auto message = std::make_unique<IPCStruct::ChatSend>();
  message->channelId = channelId;
  IPCStruct::copy_text(message->text, sizeof(message->text), text);
  IPCStruct::copy_text(message->screenshot, sizeof(message->screenshot),
                       screenshot);
  send(Command::SendChat, *message);
}

void IPCClient::getScreenshots(const std::string &after,
                               IPCStruct::ScreenshotPage &page) {
  IPCStruct::Screenshot query{};
  IPCStruct::copy_text(query.id, sizeof(query.id), after);
  page = {};
  call(Command::GetScreenshots, &query, sizeof(query), &page, sizeof(page));
}

void IPCClient::searchGifs(uint32_t serial, bool open,
                           const std::string &words) {
  IPCStruct::GifQuery query{};
  query.serial = serial;
  query.open = open;
  IPCStruct::copy_text(query.words, sizeof(query.words), words);
  send(Command::SearchGifs, query);
}

void IPCClient::getGifs(IPCStruct::GifPage &page) {
  page = {};
  call(Command::GetGifs, nullptr, 0, &page, sizeof(page));
}

void IPCClient::getChat(const IPCStruct::ChatQuery &query,
                        IPCStruct::ChatPage &page) {
  page.valid = false;
  call(Command::GetChat, &query, sizeof(query), &page, sizeof(page));
}

std::string IPCClient::getChatPicture(int64_t message, uint32_t index) {
  const IPCStruct::ChatPictureQuery query{message, index};
  auto link = std::make_unique<IPCStruct::ChatPictureLink>();
  if (!call(Command::GetChatPicture, &query, sizeof(query), link.get(),
            sizeof(*link)))
    return "";
  return {link->url, strnlen(link->url, sizeof(link->url))};
}

bool IPCClient::loadPicture(const std::string &key, std::string &data) {
  IPCStruct::PictureKey request{};
  if (key.size() >= sizeof(request.value)) return false;
  std::strcpy(request.value, key.c_str());
  auto answer = std::make_unique<IPCStruct::PictureData>();
  answer->size = 0;
  if (!call(Command::LoadPicture, &request, sizeof(request), answer.get(),
            sizeof(*answer)) ||
      answer->size == 0 || answer->size > sizeof(answer->bytes))
    return false;
  data.assign(reinterpret_cast<const char *>(answer->bytes), answer->size);
  return true;
}

void IPCClient::savePicture(const std::string &key, const std::string &data) {
  if (data.empty() || data.size() > IPCStruct::max_picture_bytes ||
      key.size() >= sizeof(IPCStruct::PictureKey::value))
    return;
  auto request = std::make_unique<IPCStruct::PictureSave>();
  std::strcpy(request->key.value, key.c_str());
  request->data.size = static_cast<uint32_t>(data.size());
  std::memcpy(request->data.bytes, data.data(), data.size());
  send(Command::SavePicture, *request);
}
