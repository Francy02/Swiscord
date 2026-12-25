#include <common/logger.hpp>
#include <swiscord/discord_session.hpp>
#include <swiscord/discord_websocket.hpp>
#include <swiscord/phone_sign_in.hpp>
#include <vector>

namespace {
class PhoneLine : public PhoneSignIn::Line,
                  private SleepyDiscord::GenericMessageReceiver {
 public:
  explicit PhoneLine(std::unique_ptr<MBedTLSWrapper> connection)
      : _websocket(this, connection) {}

  void send(const std::string &text) override {
    if (_websocket.queue_message(text) != 0) _over = true;
  }

  bool step(const std::function<void(const std::string &)> &give) override {
    _websocket.tick();
    for (const auto &message : _arrived) give(message);
    _arrived.clear();
    return !_over;
  }

 private:
  void processMessage(const std::string &message) override {
    _arrived.push_back(message);
  }
  void processStream(SleepyDiscord::JsonInputStream &) override {}
  void processCloseCode(const int16_t code) override {
    if (!_over) Logger::write("Phone sign-in: closed with %d\n", code);
    _over = true;
  }

  std::vector<std::string> _arrived;
  bool _over = false;
  DiscordWebsocket _websocket;
};
}  // namespace

std::unique_ptr<PhoneSignIn::Line> open_phone_line() {
  auto connection = DiscordWebsocket::open(
      "wss://remote-auth-gateway.discord.gg/?v=2", "https://discord.com");
  if (!connection) return nullptr;
  return std::make_unique<PhoneLine>(std::move(connection));
}

PhoneSignIn::Reply exchange_phone_ticket(const std::string &ticket) {
  // Letters, digits, dots and lines: nothing to escape. Anything else is wrong.
  for (const char c : ticket)
    if (static_cast<unsigned char>(c) < 0x20 || c == '"' || c == '\\')
      return {400, ""};
  const std::string body = "{\"ticket\":\"" + ticket + "\"}";
  const std::vector<SleepyDiscord::HeaderPair> header = {
      {"Content-Type", "application/json"}};
  DiscordSession session;
  session.setUrl("https://discord.com/api/v9/users/@me/remote-auth/login");
  session.setHeader(header);
  session.setBody(&body);
  auto response = session.request(SleepyDiscord::Post);
  if (response.statusCode == SleepyDiscord::GENERAL_ERROR) return {};
  return {static_cast<int>(response.statusCode), std::move(response.text)};
}
