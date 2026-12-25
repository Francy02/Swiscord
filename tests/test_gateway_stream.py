#!/usr/bin/env python3
"""Host regression tests for the production SAX parser and zlib stream.

Run: python3 tests/test_gateway_stream.py (requires g++ and system zlib).
Only Discord callbacks/model types are stubbed; parser code is taken from
the vendored source so these tests exercise the code used by the sysmodule.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "third_party/sleepy-discord/src/client.cpp").read_text()
parser = source[source.index("        struct MessageHandler"):
                source.index("\n\tvoid BaseDiscordClient::processMessage")]
client_source = (ROOT / "core/src/discord_client.cpp").read_text()
startup = client_source[client_source.index("void DiscordClient::startConnection()"):
                        client_source.index("void DiscordClient::tick()")]

harness = r'''
#include <cassert>
#include <cstring>
#include <cstdio>
#include <functional>
#include <sstream>
#include <vector>
#include <swiscord/websocket_zlib_stream.hpp>
#include <swiscord/gateway_events.hpp>
#include <sleepy_discord/json_wrapper.h>
namespace Logger { void write(const char *, ...) {} }
namespace SleepyDiscord {
using ::SizeType;
template<class T> struct Snowflake {
  std::string value;
  Snowflake &operator=(const std::string &v) { value = v; return *this; }
  const std::string &string() const { return value; }
};
struct User { Snowflake<User> ID; std::string username, globalName, avatar; };
struct VoiceState {
  Snowflake<User> serverID, userID, channelID;
  bool mute = false, deaf = false, selfMute = false, selfDeaf = false, selfStream = false;
  std::string sessionID;
  struct { std::string nick; User user; } serverMember;
};
struct Server {
  Snowflake<Server> ID;
  std::string name, icon;
  std::vector<VoiceState> voiceStates;
};
class BaseDiscordClient {
 public:
  enum { DISPATCH = 0, ERROR_NOTE = 1 };
  int lastSReceived = 0, consecutiveReconnectsCount = 0;
  std::string sessionID, last_message;
  Snowflake<User> userID;
  User self;
  std::vector<VoiceState> states;
  std::vector<std::pair<std::string, int>> unread;
  std::vector<std::string> order; int orders = 0;
  void onServerOrder(const std::vector<std::string> &list) { order = list; ++orders; }
  void onUnread(const std::vector<std::pair<std::string, int>> &list) { unread = list; }
  bool bot = false, ready = false;
  int ready_calls = 0, message_calls = 0, skipped = 0;
  int server_calls = 0;
  size_t server_voices = 0;
  std::string server_name;
  void onReady() { ++ready_calls; }
  void onEditVoiceState(const VoiceState &v) { states.push_back(v); }
  void onError(int, const std::string &) { ++skipped; }
  void onServer(Server server) { ++server_calls; server_name = server.name; server_voices = server.voiceStates.size(); }
  void onEditServer(Server server) { onServer(std::move(server)); }
  void processMessage(const std::string &s) { ++message_calls; last_message = s; }
  void processStream(JsonInputStream &);
  bool shouldProcessDispatch(const std::string &event) const { return swiscord_gateway_event(event); }
  bool useLightweightServerEvents() const { return true; }
};
'''

startup_harness = r'''
}
class DiscordClient {
 public:
  bool connection = false, _start_pending = false;
  std::string _token;
  std::vector<std::function<void()>> tasks;
  int starts = 0;
  void startConnection();
  void schedule(std::function<void()> f, int) { tasks.push_back(f); }
  void start(const std::string &, int) { ++starts; connection = true; }
};
'''

checks = r'''
int main() {
  DiscordClient startup;
  startup.startConnection();
  assert(startup.tasks.empty()); // no token, no connection attempt.
  startup._token = "test-token";
  startup.startConnection();
  startup.startConnection(); // two IPC/UI calls before the scheduler tick.
  assert(startup.tasks.size() == 1);
  startup.tasks.front()();
  assert(startup.starts == 1 && !startup._start_pending);
  startup.startConnection();
  assert(startup.tasks.size() == 1); // already connected.
  // Discord zlib-stream keeps one compression context across all messages.
  z_stream deflater{};
  assert(deflateInit(&deflater, Z_DEFAULT_COMPRESSION) == Z_OK);
  ZlibWrapper inflater;
  SleepyDiscord::BaseDiscordClient client;
  auto process = [&](const std::string &json) {
    std::string compressed;
    deflater.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(json.data()));
    deflater.avail_in = json.size();
    do {
      char out[1024];
      deflater.next_out = reinterpret_cast<Bytef *>(out);
      deflater.avail_out = sizeof(out);
      assert(deflate(&deflater, Z_SYNC_FLUSH) == Z_OK);
      compressed.append(out, sizeof(out) - deflater.avail_out);
    } while (deflater.avail_in || !deflater.avail_out);
    std::istringstream input(compressed);
    inflater.set_stream(&input);
    WebsocketZlibStream stream(inflater);
    client.processStream(stream);
    assert(stream.Peek() == '\0');
    assert(stream.Tell() == json.size());
    assert(stream.GetCache().size() <= WebsocketZlibStream::max_cache_size);
  };
  process(R"({"op":10,"d":{"heartbeat_interval":41250},"s":null,"t":null})");
  assert(client.message_calls == 1); // HELLO must reach identity handling.
  process(R"({"op":0,"d":{"user":{"id":"42","bot":true},"session_id":"session"},"s":7,"t":"READY"})");
  assert(client.ready_calls == 1 && client.ready && client.bot);
  assert(client.userID.string() == "42" && client.sessionID == "session");
  assert(client.lastSReceived == 7); // sequence can follow the READY body.
  std::string large = "[";
  for (int i = 0; i < 100000; ++i) large += "\"ignored\",";
  large += "null]";
  process("{\"op\":0,\"d\":{" + std::string("\"extra\":") + large +
          ",\"session_id\":\"second\",\"user\":{\"id\":\"43\"}},\"s\":8,\"t\":\"READY\"}");
  assert(client.ready_calls == 2 && client.lastSReceived == 8);
  assert(client.userID.string() == "43" && !client.bot);
  process("{\"op\":0,\"d\":" + large + ",\"s\":9,\"t\":\"READY_SUPPLEMENTAL\"}");
  assert(client.skipped == 0 && client.lastSReceived == 9);
  process("{\"op\":0,\"d\":" + large + ",\"s\":10,\"t\":\"CHANNEL_CREATE\"}");
  assert(client.skipped == 1 && client.lastSReceived == 10);
  process(R"({"op":11,"d":null,"s":null,"t":null})");
  assert(client.message_calls == 2); // oversized event must not break zlib.
  assert(client.last_message == R"({"op":11,"d":null,"s":null,"t":null})");
  process(R"({"op":0,"t":"READY","s":10,"d":{"session_id":"third","user":{"id":"44"}}})");
  assert(client.ready_calls == 3 && client.lastSReceived == 10);
  // A single multi-megabyte string must not grow RapidJSON's scratch buffer.
  process("{\"op\":0,\"d\":{\"settings\":\"" + std::string(4 * 1024 * 1024, 'x') +
          "\\\"ignored\\\\text\",\"session_id\":\"fourth\",\"user\":{\"id\":\"45\"}},\"s\":11,\"t\":\"READY\"}");
  assert(client.ready_calls == 4 && client.lastSReceived == 11);
  assert(client.sessionID == "fourth" && client.userID.string() == "45");
  process(R"({"op":0,"d":{"content":"ignored chat"},"s":12,"t":"MESSAGE_CREATE"})");
  assert(client.message_calls == 2 && client.lastSReceived == 12);
  process(R"({"op":0,"d":{"guild_id":"1","token":"test","endpoint":"voice"},"s":13,"t":"VOICE_SERVER_UPDATE"})");
  assert(client.message_calls == 3 && client.lastSReceived == 13);
  process("{\"op\":0,\"d\":{\"settings\":\"" + std::string(8187, 'x') +
          "\\uD83D\\uDE00more\",\"session_id\":\"fifth\",\"user\":{\"id\":\"46\"}},\"s\":14,\"t\":\"READY\"}");
  assert(client.ready_calls == 5 && client.lastSReceived == 14);
  process("{\"op\":0,\"d\":{\"settings\":\"" + std::string(8191, 'x') +
          u8"😀more\",\"session_id\":\"sixth\",\"user\":{\"id\":\"47\"}},\"s\":15,\"t\":\"READY\"}");
  assert(client.ready_calls == 6 && client.lastSReceived == 15);
  process("{\"op\":0,\"d\":{\"members\":" + large +
          ",\"id\":\"123\",\"name\":\"Large guild\",\"voice_states\":[{\"user_id\":\"1\",\"channel_id\":\"2\",\"session_id\":\"voice\"}]},\"s\":16,\"t\":\"GUILD_CREATE\"}");
  assert(client.server_calls == 1 && client.server_name == "Large guild");
  assert(client.server_voices == 1 && client.lastSReceived == 16);
  // READY with nested sessions/relationships/users arrays must never overwrite userID or sessionID.
  process(R"({"op":0,"t":"READY","s":17,"d":{"user":{"id":"777777","bot":false},"session_id":"real_sess","sessions":[{"session_id":"all"}],"relationships":[{"id":"111","user":null},{"id":"222","bot":true}],"users":[{"id":"333"}]}})");
  assert(client.ready_calls == 7 && client.lastSReceived == 17);
  assert(client.userID.string() == "777777" && client.sessionID == "real_sess" && !client.bot);
  // Own profile, and who is in voice in each server, whatever the key order.
  client.states.clear();
  process(R"({"op":0,"t":"READY","s":18,"d":{"user":{"username":"filib","global_name":"Filiberto","avatar":"abc","id":"9","primary_guild":null},"guilds":[
    {"voice_states":[{"user_id":"5","channel_id":"50","self_mute":true,"mute":false,"self_deaf":false,"self_stream":true}],"channels":[{"id":"50","name":"x"}],"id":"100","roles":[{"id":"1"}]},
    {"id":"200","voice_states":[]},
    {"id":"300","voice_states":[{"channel_id":"60","user_id":"6","deaf":true},{"channel_id":null,"user_id":"7"}]}],"session_id":"s"}})");
  assert(client.self.username == "filib" && client.self.globalName == "Filiberto" && client.self.avatar == "abc");
  assert(client.states.size() == 2);
  assert(client.states[0].serverID.string() == "100" && client.states[0].selfMute && client.states[0].selfStream && !client.states[0].mute);
  assert(client.states[1].serverID.string() == "300" && client.states[1].userID.string() == "6" && client.states[1].deaf);
  // Channels that call us, in both forms, and nothing else with an "id".
  assert(client.unread.empty());
  // The servers as arranged by the user: before or after them, in folders or not.
  assert(client.order.empty());
  process(R"({"op":0,"t":"READY","s":18,"d":{"guilds":[{"id":"1","name":"a"}],"user_settings":{"locale":"it","guild_folders":[{"name":null,"id":null,"guild_ids":["30"],"color":null},{"name":"Giochi","id":7,"guild_ids":["10","40"],"color":5}],"guild_positions":["9"]},"session_id":"f","user":{"id":"9"},"presences":[{"guild_ids":["99"]}]}})");
  assert((client.order == std::vector<std::string>{"30", "10", "40"}) && client.sessionID == "f" && client.userID.string() == "9");
  { const int before = client.orders, ready_before = client.ready_calls;
    process(R"({"op":0,"t":"USER_SETTINGS_UPDATE","s":50,"d":{"guild_positions":["10"],"guild_folders":[{"guild_ids":["10"],"id":null},{"guild_ids":["30"],"id":null}]}})");
    assert(client.orders == before + 1 && (client.order == std::vector<std::string>{"10", "30"}) && client.lastSReceived == 50 && client.ready_calls == ready_before);
    process(R"({"op":0,"t":"USER_SETTINGS_UPDATE","s":51,"d":{"theme":"dark"}})");
    assert(client.orders == before + 1 && client.order.size() == 2 && client.lastSReceived == 51); }
  process(R"({"op":0,"t":"READY","s":19,"d":{"read_state":{"version":3,"partial":false,"entries":[
    {"mention_count":2,"last_message_id":"900","id":"71"},{"id":"72","mention_count":0},{"id":"73","read_state_type":1,"badge_count":4,"mention_count":4},{"id":"74","mention_count":1,"flags":{"id":"99","mention_count":7},"list":[{"id":"98","mention_count":7}]}]},
    "user":{"username":"filib","id":"9"},"guilds":[{"id":"100","voice_states":[{"user_id":"5","channel_id":"50"}]}],"session_id":"s2"}})");
  assert(client.unread == (std::vector<std::pair<std::string, int>>{{"71", 2}, {"74", 1}}));
  assert(client.self.username == "filib" && client.userID.string() == "9" && client.sessionID == "s2" && client.states.size() == 3);
  process(R"({"op":0,"t":"READY","s":20,"d":{"session_id":"s3","read_state":[{"id":"75","mention_count":3}],"user":{"id":"9"},"guilds":[{"id":"1","read_state":[{"id":"76","mention_count":3}]}]}})");
  assert(client.unread == (std::vector<std::pair<std::string, int>>{{"75", 3}}) && client.sessionID == "s3");
  process(R"({"op":0,"t":"READY","s":21,"d":{"session_id":"s4","read_state":{"entries":[]},"user":{"id":"9","username":"dopo"}}})");
  assert(client.unread.empty() && client.self.username == "dopo");
  deflateEnd(&deflater);
  puts("Gateway regression tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-gateway-") as temp:
    temp = Path(temp)
    cpp = temp / "gateway.cpp"
    cpp.write_text(harness + parser + startup_harness + startup + checks)
    binary = temp / "gateway"
    subprocess.run([
        "g++", "-std=c++17", "-Wno-deprecated-declarations",
        "-I" + str(ROOT / "include"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include/sleepy_discord"),
        str(cpp), str(ROOT / "core/src/zlib_wrapper.cpp"),
        "-lz", "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
