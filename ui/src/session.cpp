#include "session.hpp"

#include <switch.h>

#include <algorithm>
#include <common/careful.hpp>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <cstring>

namespace Discord {
namespace {
uint64_t now_ms() { return armTicksToNs(armGetSystemTick()) / 1000000; }
}  // namespace

Session::Session(std::shared_ptr<IPCClient> module)
    : _module(std::move(module)),
      _thread(this,
              [](Session *self) {
                careful("Interface", [self] { self->work(); });
              },
              0x20000, true, 0x2E) {
  _thread.start();
}

Session::~Session() {
  _thread.stop();
  // The last choices, such as a volume moved just before closing.
  for (auto &command : _commands) command.second(*_module);
}

bool Session::refresh(Model &model) {
  std::scoped_lock lock(_mutex);
  if (_seen == _version) return false;
  _seen = _version;
  model = _model;
  return true;
}

void Session::change(const std::function<void(Model &)> &edit) {
  std::scoped_lock lock(_mutex);
  edit(_model);
  ++_version;
}

void Session::send(const std::string &name, Command command) {
  std::scoped_lock lock(_mutex);
  for (auto &waiting : _commands)
    if (!name.empty() && waiting.first == name) {
      waiting.second = std::move(command);
      return;
    }
  _commands.emplace_back(name, std::move(command));
}

void Session::selectServer(int64_t server) {
  change([server](Model &model) {
    model.server = server;
    model.channels.clear();
    model.channels_loaded = false;
  });
}

void Session::join(int64_t server, int64_t channel) {
  send("", [=](IPCClient &m) { m.joinVoiceChannel(server, channel); });
}

void Session::callChat(int64_t channel) {
  send("", [=](IPCClient &m) { m.callPrivateChat(channel); });
}

void Session::declineCall(int64_t channel) {
  send("", [=](IPCClient &m) { m.declineCall(channel); });
}

void Session::leave() {
  send("", [](IPCClient &m) { m.disconnectVoiceChannel(); });
}

void Session::openChat(int64_t server, int64_t channel) {
  change([channel](Model &model) {
    model.chat = {};
    model.chat.channel = channel;
  });
  send("chat", [=](IPCClient &m) {
    _chat_server = server;
    _chat_channel = channel;
    _chat_version = 0;
    _chat_misses = 0;
    m.openChat(server, channel);
  });
}

void Session::olderChat() {
  send("older", [](IPCClient &m) { m.loadOlderChat(); });
}

void Session::sendChat(int64_t channel, const std::string &text,
                       const std::string &screenshot) {
  change([](Model &model) { model.chat.sending = true; });
  send("", [=](IPCClient &m) { m.sendChat(channel, text, screenshot); });
}

void Session::openAlbum(bool open) {
  change([](Model &model) { model.album = {}; });
  if (open) olderScreenshots();
}

void Session::olderScreenshots() {
  send("album", [this](IPCClient &m) { readAlbum(m); });
}

// The ones after those we have.
void Session::readAlbum(IPCClient &module) {
  Album album;
  {
    std::scoped_lock lock(_mutex);
    album = _model.album;
  }
  auto all = std::make_shared<std::vector<IPCStruct::Screenshot>>();
  if (album.shots) *all = *album.shots;
  const std::string last = all->empty() ? "" : all->back().id;
  auto page = std::make_unique<IPCStruct::ScreenshotPage>();
  module.getScreenshots(last, *page);
  const size_t size = std::min<size_t>(page->size, std::size(page->items));
  all->insert(all->end(), page->items, page->items + size);
  change([&](Model &model) {
    // Closed, or opened again, in the meantime.
    if (model.album.shots != album.shots) return;
    model.album.loaded = true;
    model.album.readable = page->readable || !last.empty();
    model.album.more =
        page->more && size && all->size() < IPCStruct::max_screenshots;
    model.album.shots = std::move(all);
  });
}

void Session::searchGifs(const std::string &words) {
  // The app and the panel must not take the answer of each other.
  _gif_serial = std::max(_gif_serial + 1, static_cast<uint32_t>(now_ms()));
  const uint32_t serial = _gif_serial;
  change([serial](Model &model) {
    model.gifs = {};
    model.gifs.serial = serial;
  });
  send("gifs", [=](IPCClient &m) { m.searchGifs(serial, true, words); });
}

void Session::closeGifs() {
  change([](Model &model) { model.gifs = {}; });
  send("gifs", [](IPCClient &m) { m.searchGifs(0, false, ""); });
}

void Session::pollGifs(uint32_t serial) {
  auto page = std::make_unique<IPCStruct::GifPage>();
  _module->getGifs(*page);
  if (page->serial != serial || !page->loaded) return;
  const size_t size = std::min<size_t>(page->size, std::size(page->items));
  auto found = std::make_shared<std::vector<IPCStruct::Gif>>(
      page->items, page->items + size);
  change([&](Model &model) {
    if (model.gifs.serial != serial) return;  // another search meanwhile
    model.gifs.loaded = true;
    model.gifs.error = page->error;
    model.gifs.found = std::move(found);
  });
}

void Session::setVoiceMode(bool muted, bool deafened) {
  send("mode", [=](IPCClient &m) {
    m.setSelfVoiceMode({muted, deafened});
  });
}

void Session::setLive(bool enabled) {
  send("", [=](IPCClient &m) { m.setGoLive(enabled); });
}

void Session::setUserVolume(int64_t user, float volume) {
  send("volume" + std::to_string(user), [=](IPCClient &m) {
    m.setVoiceUserMultiplier(user, volume);
  });
}

void Session::setMicrophoneGain(float gain) {
  send("gain", [=](IPCClient &m) { m.setMicrophoneAmplifier(gain); });
}

void Session::setOutputVolume(float volume) {
  send("output", [=](IPCClient &m) { m.setGlobalAudioVolume(volume); });
}

void Session::setMicrophoneThreshold(float threshold) {
  send("threshold",
       [=](IPCClient &m) { m.setMicrophoneThreshold(threshold); });
}

void Session::setOptions(const IPCStruct::Options &options) {
  send("options", [=](IPCClient &m) { m.setOptions(options); });
}

void Session::signInResult(const IPCStruct::LoginResult &result,
                           const std::string &fallback) {
  change([&](Model &model) {
    model.signing_in = false;
    if (result.success) {
      model.needs_code = false;
    } else if (result.has2fa) {
      if (model.needs_code) model.sign_in_error = fallback;
      model.needs_code = true;
    } else {
      model.sign_in_error =
          result.error_message[0] ? result.error_message : fallback;
    }
  });
  if (result.success) _auto_connect = true;
}

void Session::signIn(const std::string &email, const std::string &password) {
  change([](Model &model) {
    model.signing_in = true;
    model.sign_in_error.clear();
  });
  send("", [=](IPCClient &m) {
    signInResult(m.attemptLogin(IPCStruct::create_login(email, password)),
                 tr("Could not sign in. Check what you wrote and try again."));
  });
}

void Session::sendCode(const std::string &code) {
  change([](Model &model) {
    model.signing_in = true;
    model.sign_in_error.clear();
  });
  send("", [=](IPCClient &m) {
    signInResult(m.submit2faTicket(code), tr("The code is not right."));
  });
}

void Session::cancelCode() {
  change([](Model &model) {
    model.needs_code = model.signing_in = false;
    model.sign_in_error.clear();
  });
}

void Session::connect() {
  send("connect", [](IPCClient &m) { m.startConnection(); });
}

void Session::signOut() {
  send("", [](IPCClient &m) { m.logout(); });
}

std::string Session::keyboard(const std::string &title,
                              const std::string &initial, bool secret) {
  SwkbdConfig config;
  if (R_FAILED(swkbdCreate(&config, 0))) return initial;
  if (secret)
    swkbdConfigMakePresetPassword(&config);
  else
    swkbdConfigMakePresetDefault(&config);
  swkbdConfigSetHeaderText(&config, title.c_str());
  swkbdConfigSetStringLenMin(&config, 0);
  swkbdConfigSetStringLenMax(&config, 250);
  if (!secret) swkbdConfigSetInitialText(&config, initial.c_str());
  char value[1024]{};
  const Result result = swkbdShow(&config, value, sizeof(value));
  swkbdClose(&config);
  std::string typed = R_SUCCEEDED(result) ? value : initial;
  std::memset(value, 0, sizeof(value));
  return typed;
}

bool Session::write(const std::string &title, std::string &text) {
  SwkbdConfig config;
  if (R_FAILED(swkbdCreate(&config, 0))) return false;
  swkbdConfigMakePresetDefault(&config);
  swkbdConfigSetHeaderText(&config, title.c_str());
  swkbdConfigSetOkButtonText(&config, tr("Send"));
  swkbdConfigSetStringLenMin(&config, 1);
  swkbdConfigSetStringLenMax(&config, 500);
  swkbdConfigSetInitialText(&config, text.c_str());
  std::vector<char> value(IPCStruct::max_chat_bytes + 1);
  const Result result = swkbdShow(&config, value.data(), value.size() - 1);
  swkbdClose(&config);
  if (R_FAILED(result)) return false;
  text = value.data();
  return true;
}

void Session::work() {
  std::vector<std::pair<std::string, Command>> commands;
  {
    std::scoped_lock lock(_mutex);
    commands.swap(_commands);
  }
  for (auto &command : commands) command.second(*_module);
  const uint64_t now = now_ms();
  if (!commands.empty()) _next_poll = now;  // show the effect at once
  if (now >= _next_poll) {
    poll(now);
    _next_poll = now_ms() + 250;
  }
  svcSleepThread(15000000);
}

void Session::poll(uint64_t now) {
  int64_t server, chat;
  uint32_t gifs;
  {
    std::scoped_lock lock(_mutex);
    server = _model.server;
    chat = _model.chat.channel;
    gifs = _model.gifs.loaded ? 0 : _model.gifs.serial;
  }
  const IPCStruct::Snapshot snapshot = _module->getSnapshot(server);
  _failures = snapshot.valid ? 0 : _failures + 1;
  if (!snapshot.valid && _failures < 4) return;
  // Nothing new since the last time: the screen stays as it is.
  bool same;
  {
    std::scoped_lock lock(_mutex);
    same = _model.loaded && _model.module_ready && snapshot.valid &&
           !std::memcmp(&_model.now, &snapshot, sizeof(snapshot));
  }
  if (!same) change([&](Model &model) {
    model.loaded = true;
    model.module_ready = snapshot.valid;
    if (snapshot.valid) model.now = snapshot;
    if (!snapshot.token_available) {
      model.servers.clear();
      model.servers_loaded = false;
    }
  });
  if (!snapshot.valid) return;
  if (!snapshot.token_available) pollPhone();

  if (_auto_connect && snapshot.token_available) {
    _auto_connect = false;
    if (!snapshot.connected) _module->startConnection();
  }

  if (snapshot.connected != _connected) {
    _connected = snapshot.connected;
    _next_servers = _next_channels = 0;
  }
  if (!_connected) return;

  if (chat) pollChat(chat);
  if (gifs) pollGifs(gifs);

  if (now >= _next_servers) {
    auto servers = _module->getServers();
    // Right after connecting the list may still be on its way.
    _next_servers = now + (servers.empty() ? 1500 : 20000);
    change([&](Model &model) {
      model.servers = std::move(servers);
      model.servers_loaded = true;
    });
  }
  if (server && (now >= _next_channels || server != _shown_server)) {
    _shown_server = server;
    auto channels = _module->getChannels(server);
    _next_channels = now_ms() + 10000;
    change([&](Model &model) {
      if (model.server != server) return;  // changed while we were asking
      model.channels = std::move(channels);
      model.channels_loaded = true;
    });
  }
}

// Nobody is signed in: the module prepares a code for the phone while we ask.
void Session::pollPhone() {
  {
    std::scoped_lock lock(_mutex);
    if (_model.needs_code) return;
  }
  const IPCStruct::PhoneSignIn phone = _module->getPhoneSignIn();
  bool same;
  {
    std::scoped_lock lock(_mutex);
    same = !std::memcmp(&_model.phone, &phone, sizeof(phone));
  }
  if (!same) change([&](Model &model) { model.phone = phone; });
}

void Session::pollChat(int64_t channel) {
  if (_chat_channel != channel) return;  // still to be asked
  if (!_page) _page = std::make_unique<IPCStruct::ChatPage>();
  IPCStruct::ChatPage &page = *_page;
  _module->getChat({_chat_version, 0}, page);
  if (!page.valid) return;
  if (page.channelId != channel) {
    // The module forgot it, for example after signing in again.
    if (++_chat_misses < 8) return;
    _chat_misses = 0;
    _chat_version = 0;
    _module->openChat(_chat_server, channel);
    return;
  }
  _chat_misses = 0;
  if (page.version == _chat_version) return;

  Chat chat;
  chat.channel = channel;
  chat.answered = true;
  chat.loaded = page.loaded;
  chat.at_start = page.at_start;
  chat.loading_older = page.loading_older;
  chat.sending = page.sending;
  chat.sent = page.sent;
  chat.failed = page.failed;
  chat.error = page.error;
  const uint32_t version = page.version;
  auto lines = std::make_shared<std::vector<ChatLine>>();
  while (true) {
    for (size_t i = 0; i < std::min<size_t>(page.size, std::size(page.items));
         ++i) {
      const auto &item = page.items[i];
      lines->push_back(
          {item.id, item.author, item.flags, item.reply, item.text,
           {item.pictures,
            item.pictures + std::min<size_t>(item.picture_count,
                                             std::size(item.pictures))}});
    }
    if (lines->size() >= page.total || page.size == 0) break;
    _module->getChat({0, static_cast<uint32_t>(lines->size())}, page);
    // Something arrived in the meantime: all again at the next round.
    if (!page.valid || page.channelId != channel || page.version != version)
      return;
  }
  chat.lines = std::move(lines);
  _chat_version = version;
  change([&](Model &model) {
    if (model.chat.channel == channel) model.chat = chat;
  });
}

}  // namespace Discord
