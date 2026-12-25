#include <sleepy_discord/json_wrapper.h>

#include <algorithm>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <swiscord/phone_key.hpp>
#include <swiscord/phone_sign_in.hpp>

using IPCStruct::PhoneStep;

namespace {
constexpr int64_t kNobody = 4000;  // without questions, the screen is closed

std::string text_of(const rapidjson::Document &data, const char *name) {
  const auto it = data.FindMember(name);
  if (it == data.MemberEnd() || !it->value.IsString()) return "";
  return {it->value.GetString(), it->value.GetStringLength()};
}

int64_t number_of(const rapidjson::Document &data, const char *name,
                  int64_t otherwise) {
  const auto it = data.FindMember(name);
  return it != data.MemberEnd() && it->value.IsInt64() &&
                 it->value.GetInt64() > 0
             ? it->value.GetInt64()
             : otherwise;
}

bool parse(rapidjson::Document &data, const std::string &text) {
  data.Parse(text.c_str(), text.size());
  return !data.HasParseError() && data.IsObject();
}
}  // namespace

PhoneSignIn::PhoneSignIn(Open open, Exchange exchange, Finish finish,
                         Clock clock)
    : _open(std::move(open)),
      _exchange(std::move(exchange)),
      _finish(std::move(finish)),
      _clock(std::move(clock)),
      _asked(-kNobody - 1) {}

PhoneSignIn::~PhoneSignIn() = default;

void PhoneSignIn::ask(IPCStruct::PhoneSignIn &out) {
  _asked = _clock();
  std::scoped_lock lock(_mutex);
  out = _state;
}

void PhoneSignIn::show(PhoneStep step, const std::string &link,
                       const std::string &name) {
  std::scoped_lock lock(_mutex);
  _state.step = step;
  IPCStruct::copy_text(_state.link, sizeof(_state.link), link);
  IPCStruct::copy_text(_state.name, sizeof(_state.name), name);
}

void PhoneSignIn::error(const std::string &text) {
  std::scoped_lock lock(_mutex);
  IPCStruct::copy_text(_state.error, sizeof(_state.error), text);
}

void PhoneSignIn::close() {
  _line.reset();
  _key.reset();
  _ticket.clear();
  _end = End::None;
  _ready = false;
  show(PhoneStep::Preparing);
}

void PhoneSignIn::retry(const std::string &text, bool keep) {
  close();
  error(text);
  _keep_error = keep;
  _wait = std::clamp<int64_t>(_wait * 2, 5000, 60000);
  _next = _clock() + _wait;
}

bool PhoneSignIn::begin() {
  _key = PhoneKey::create();
  if (!_key) {
    Logger::write("Phone sign-in: no keys\n");
    return false;
  }
  _line = _open();
  _began = _clock();
  _answered = true;
  _interval = 0;
  _limit = _began + 20000;  // to show a code
  return _line != nullptr;
}

void PhoneSignIn::receive(const std::string &text) {
  rapidjson::Document data;
  if (_end != End::None || !parse(data, text)) return;
  const std::string op = text_of(data, "op");
  if (op == "heartbeat_ack") {
    _answered = true;
    return;
  }
  Logger::write("Phone sign-in: %.24s\n", op.c_str());
  std::string opened;
  if (op == "hello") {
    _interval = number_of(data, "heartbeat_interval", 41250);
    _beat_at = _clock() + _interval;
    _line->send("{\"op\":\"init\",\"encoded_public_key\":\"" + _key->text() +
                "\"}");
  } else if (op == "nonce_proof") {
    if (_key->read(text_of(data, "encrypted_nonce"), opened))
      _line->send("{\"op\":\"nonce_proof\",\"nonce\":\"" +
                  PhoneKey::linkLetters(opened) + "\"}");
    else
      _end = End::Broken;
  } else if (op == "pending_remote_init") {
    // Another one would sign in somebody else's console.
    if (text_of(data, "fingerprint") != _key->fingerprint()) {
      _end = End::Broken;
      return;
    }
    _ready = true;
    _limit = 0;
    if (!_keep_error) error("");
    show(PhoneStep::Ready, "https://discord.com/ra/" + _key->fingerprint());
  } else if (op == "pending_ticket") {
    // id:discriminator:avatar:name
    std::string name;
    if (_key->read(text_of(data, "encrypted_user_payload"), opened)) {
      size_t at = 0;
      for (int i = 0; i < 3 && at != std::string::npos; ++i)
        at = opened.find(':', at ? at + 1 : 0);
      if (at != std::string::npos) name = opened.substr(at + 1);
    }
    error("");
    _wait = 0;
    show(PhoneStep::Scanned, "", name);
  } else if (op == "pending_login") {
    _ticket = text_of(data, "ticket");
    _end = _ticket.empty() ? End::Broken : End::Ticket;
  } else if (op == "cancel") {
    _end = End::Cancelled;
  }
}

void PhoneSignIn::signIn() {
  show(PhoneStep::Finishing);
  _line.reset();
  const Reply reply = _exchange(_ticket);
  rapidjson::Document data;
  std::string token, reason;
  if (!reply.status) {
    reason = tr("No connection to Discord.");
  } else if (!parse(data, reply.text)) {
    reason = Language::fill(tr("The answer of Discord is not clear (%1)."),
                            {std::to_string(reply.status)});
  } else if (data.HasMember("captcha_key")) {
    reason = Language::fill(tr("Discord asks for a captcha. Write your token "
                               "with no password, or put it in %1"),
                            {"/config/swiscord/swiscord.ini"});
  } else if (!_key->read(text_of(data, "encrypted_token"), token)) {
    reason = Language::fill(tr("The answer of Discord is not clear (%1)."),
                            {std::to_string(reply.status)});
  }
  if (reason.empty() && _finish(token, reason)) {
    Logger::write("Phone sign-in: done\n");
    close();
    error("");
    _wait = 0;
    _next = _clock() + 10000;  // the screen is about to change
  } else {
    Logger::write("Phone sign-in: HTTP %d, not signed in\n", reply.status);
    retry(reason, true);
  }
  std::fill(token.begin(), token.end(), '\0');
}

void PhoneSignIn::step() {
  int64_t now = _clock();
  if (now - _asked > kNobody) {
    if (!_line && !_wait && !_next) return;
    close();
    error("");
    _wait = _next = 0;
    return;
  }
  if (!_line) {
    if (now < _next) return;
    if (!begin()) retry(tr("No connection to Discord."));
    return;
  }

  const bool open =
      _line->step([this](const std::string &text) { receive(text); });
  now = _clock();
  switch (_end) {
    case End::Ticket:
      signIn();
      return;
    case End::Cancelled:
      close();
      error(tr("Cancelled on the phone."));
      _keep_error = true;
      _next = now + 1000;
      return;
    case End::Broken:
      Logger::write("Phone sign-in: not a good answer\n");
      retry(tr("No connection to Discord."));
      return;
    case End::None:
      break;
  }
  bool lost = !open || (_limit && now >= _limit);
  if (!lost && _interval && now >= _beat_at) {
    lost = !_answered;
    _answered = false;
    _beat_at = now + _interval;
    if (!lost) _line->send("{\"op\":\"heartbeat\"}");
  }
  if (!lost) return;
  // A code lasts some minutes, then it takes a new one.
  if (_ready && now - _began > 30000) {
    close();
    _wait = 0;
    _next = now;
  } else {
    retry(tr("No connection to Discord."));
  }
}
