#!/usr/bin/env python3
"""Production Gateway reconnects and timers over days of simulated outages."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
client = (ROOT / "third_party/sleepy-discord/src/client.cpp").read_text(encoding="utf-8")
timers = (ROOT / "core/src/discord_schedule_handler.cpp").read_text(encoding="utf-8")


def method(name):
    begin = client.index("\tvoid BaseDiscordClient::" + name)
    return client[begin:client.index("\n\t}", begin) + 4]


harness = r'''
#include <cassert>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <sleepy_discord/timer.h>
namespace Utils { time_t now = 1000; time_t current_time_millis() { return now; } }
namespace SleepyDiscord { using TimedTask = std::function<void()>; }
class DiscordScheduleHandler {
  struct ScheduledFunction { SleepyDiscord::TimedTask function; time_t scheduled_time, previous_time; bool enabled; };
  size_t _schedule_counter = 0;
  std::map<size_t, ScheduledFunction> _scheduled_functions;
 public:
  SleepyDiscord::Timer schedule(SleepyDiscord::TimedTask, time_t);
  void tick(); void clear();
};
#define SLEEPY_VOICE_ENABLED
namespace SleepyDiscord {
struct VoiceConnection { int probes = 0; void probe() { ++probes; } };
class BaseDiscordClient {
 public:
  DiscordScheduleHandler timers;
  std::vector<VoiceConnection> voiceConnections{1};
  std::shared_ptr<int> connection;
  Timer reconnectTimer, heart;
  time_t heartbeatInterval = 0, lastHeartbeat = 0;
  bool wasHeartbeatAcked = true, quiting = false, ready = true, reconnectPending = false;
  int consecutiveReconnectsCount = 0, tries = 0, beats = 0, drops = 0;
  bool network = true, answers = true, acks = true;
  std::string theGateway;
  std::vector<unsigned> codes;
  bool isQuiting() const { return quiting; }
  time_t getEpochTimeMillisecond() { return Utils::now; }
  template<class F> Timer schedule(F f, time_t ms) { return timers.schedule(f, ms); }
  Timer schedule(void (BaseDiscordClient::*f)(), time_t ms) { return timers.schedule([this, f] { (this->*f)(); }, ms); }
  void getTheGateway() {}
  void disconnectWebsocket(unsigned code) { if (connection) codes.push_back(code); connection.reset(); ++drops; }
  bool connect(const std::string &, BaseDiscordClient *, std::shared_ptr<int> &c) {
    ++tries;
    if (!network) { reconnect(4000); return false; }
    c = std::make_shared<int>(1);
    if (answers) hello();
    return true;
  }
  void hello() {  // as in processMessage
    heartbeatInterval = 41250; lastHeartbeat = 0; wasHeartbeatAcked = true;
    heartbeat(); if (reconnectTimer.isValid()) reconnectTimer.stop();
    consecutiveReconnectsCount = 0;
  }
  void sendHeartbeat() { ++beats; wasHeartbeatAcked = acks; }
  void reconnect(unsigned status); void networkRestored(); void heartbeat();
  void run(int seconds) { while (seconds-- > 0) { Utils::now += 1000; timers.tick(); } }
};
'''

checks = r'''
}
int main() {
  using Client = SleepyDiscord::BaseDiscordClient;
  { Client c; c.connect("", &c, c.connection); c.run(600);
    assert(c.tries == 1 && c.beats >= 14 && c.beats <= 16);
    c.network = false; c.reconnect(4000); c.run(3 * 86400);   // three days offline
    assert(!c.connection && c.reconnectPending && c.tries > 4000);  // never gives up
    const int before = c.tries; c.run(120); assert(c.tries - before <= 3);  // nor insists
    c.network = true; c.networkRestored(); c.run(1);
    assert(c.connection && !c.reconnectPending && c.tries == before + 3);
    const int beats = c.beats; c.run(413); assert(c.beats - beats >= 9 && c.beats - beats <= 11);  // one chain only
    assert(c.voiceConnections[0].probes == 1); }
  { Client c; c.connect("", &c, c.connection);   // a socket that died in silence
    c.run(5); c.acks = false; c.run(90); assert(c.codes == std::vector<unsigned>{4000} && c.connection);
    c.acks = true; const int tries = c.tries; c.run(5); c.networkRestored(); c.run(1);
    assert(c.connection && c.tries == tries + 1); }
  { Client c; c.answers = false; c.reconnect(4000); c.run(60);   // connected, but never a HELLO
    assert(c.tries >= 3 && c.tries <= 5); c.answers = true; c.run(60); assert(c.heartbeatInterval > 0);
    const int tries = c.tries; c.run(300); assert(c.tries == tries); }
  { Client c; c.quiting = true; c.networkRestored(); c.run(5); assert(!c.tries); }
  { DiscordScheduleHandler t; int ran = 0;  // a task stops one that is due together
    SleepyDiscord::Timer second; t.schedule([&] { ++ran; second.stop(); }, 10);
    second = t.schedule([&] { ran += 100; }, 10); t.schedule([&] { ++ran; t.clear(); }, 10);
    t.schedule([&] { ran += 100; }, 10); Utils::now += 20; t.tick(); t.tick(); assert(ran == 2); }
  puts("Gateway reconnect and timer tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-reconnect-") as temp:
    temp = Path(temp)
    cpp = temp / "reconnect.cpp"
    cpp.write_text(harness + "\n".join(map(method, ("reconnect(", "networkRestored(", "heartbeat("))) +
                   checks + timers[timers.index("SleepyDiscord::Timer Disc"):], encoding="utf-8")
    binary = temp / "reconnect"
    subprocess.run(["g++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
                    "-fsanitize=address,undefined",
                    "-I" + str(ROOT / "third_party/sleepy-discord/include"),
                    str(cpp), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
