#!/usr/bin/env python3
"""Who is in each voice channel, saved volumes, channel order, icon hashes."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
code = r'''
#include <cassert>
#include <cstring>
#include <swiscord/discord_list_parser.hpp>
#include <swiscord/voice_directory.hpp>
#include <swiscord/voice_mixer.hpp>
int main() {
  VoiceDirectory d;
  // First connection: no names. Asked once a minute at most.
  d.update(1, 10, 100001234, "", "", 0);
  assert(!strcmp(d.entries()[0].user.name, "Utente 1234"));
  assert(d.unknown(2, 0).empty());
  assert(d.unknown(1, 0).size() == 1 && d.unknown(1, 30000).empty() && d.unknown(1, 60000).size() == 1);
  d.resolve(1, 100001234, "Marco", "a_0123456789abcdef0123456789abcdef");
  assert(!strcmp(d.entries()[0].user.name, "Marco") && d.unknown(1, 999999).empty());
  assert(strlen(d.entries()[0].user.avatar) == 34);
  // Moving and muting keep the name; an update without it does too.
  d.update(1, 11, 100001234, "", "", 1);
  assert(d.entries().size() == 1 && d.entries()[0].channel == 11 && d.entries()[0].flags == 1);
  assert(!strcmp(d.entries()[0].user.name, "Marco"));
  // A music bot can be in two servers; leaving one keeps the other.
  d.update(2, 20, 100001234, "Marco", "", 0);
  assert(d.entries().size() == 2);
  d.update(1, 0, 100001234, "", "", 0);
  assert(d.entries().size() == 1 && d.entries()[0].server == 2);
  d.update(0, 30, 5, "DM", "", 0);  // private call
  d.update(3, 0, 6, "", "", 0);     // unknown user leaving
  assert(d.entries().size() == 1);
  d.removeServer(2);
  assert(d.entries().empty());
  for (int i = 1; i <= 5000; ++i) d.update(1, 10, i, "x", "", 0);
  assert(d.entries().size() == SwiscordLimits::voice_members);

  // An address in place of a hash is refused.
  assert(!IPCStruct::create_discord_user(1, "x", "../../evil?x=1").avatar[0]);
  assert(!IPCStruct::create_discord_server("x", 1, std::string(200, 'a')).icon[0]);

  UserVolumes v;
  assert(v.get(7) == 1 && v.set(7, 1.5f) && !v.set(7, 1.5f) && v.set(8, 0) && v.set(9, 5));
  assert(v.get(9) == 2 && !v.set(7, 0.0f / 0.0f) && !v.set(-1, 1.2f));
  UserVolumes w;
  w.parse(v.serialize() + "rubbish\n12 -5\n13 900\n\n14");
  assert(w.get(7) == 1.5f && w.get(8) == 0 && w.get(9) == 2 && w.get(12) == 0 && w.get(13) == 2 && w.get(14) == 1);
  assert(w.set(7, 1) && w.serialize().find("7 ") != 0);

  // Channels in Discord's order.
  std::vector<IPCStruct::DiscordChannel> c;
  assert(DiscordLists::parse(R"([
    {"id":"5","name":"B2","type":2,"position":7,"parent_id":"2"},
    {"id":"1","name":"Cat A","type":4,"position":1},{"id":"2","name":"Cat B","type":4,"position":0,"parent_id":null},
    {"id":"3","name":"A1","type":2,"position":3,"parent_id":"1","permission_overwrites":[{"id":"9","type":0}]},
    {"id":"4","name":"B1","type":2,"position":2,"parent_id":"2"},{"id":"6","name":"testo","type":0,"position":0},
    {"id":"7","name":"Fuori","type":2,"position":9}, {"id":"8","name":"Orfano","type":2,"position":1,"parent_id":"777"}])", c, 500, 1));
  DiscordLists::sort_channels(c);
  { // Servers: as the user wants them, the new ones first, none is lost.
    std::vector<IPCStruct::DiscordServer> all; const auto ids = [&all] { std::vector<int64_t> out; for (const auto &one : all) out.push_back(one.id); return out; };
    for (int64_t id : {1, 2, 3, 4, 5}) all.push_back(IPCStruct::create_discord_server("s", id));
    DiscordLists::sort_servers(all, {}); assert((ids() == std::vector<int64_t>{1, 2, 3, 4, 5}));
    DiscordLists::sort_servers(all, {4, 77, 1, 3}); assert((ids() == std::vector<int64_t>{2, 5, 4, 1, 3}));
    DiscordLists::sort_servers(all, {5, 4, 3, 2, 1}); assert((ids() == std::vector<int64_t>{5, 4, 3, 2, 1})); }
  std::string order;
  for (auto &x : c) order += std::string(x.name) + ",";
  assert(order == "testo,Orfano,Fuori,Cat B,B1,B2,Cat A,A1,");
  std::vector<IPCStruct::DiscordServer> s;
  assert(DiscordLists::parse(R"([{"id":"1","name":"Uno","icon":"a_ff00"},{"id":"2","name":"Due","icon":null}])", s, 10));
  assert(!strcmp(s[0].icon, "a_ff00") && !s[1].icon[0]);

  // Speaking follows the sound and bridges short pauses.
  VoiceMixer mixer;
  std::vector<int16_t> packet(VoiceMixer::frame_samples, 500), out(VoiceMixer::frame_samples);
  auto gain = [](uint32_t) { return 1.0f; };
  assert(!mixer.speaking(1));
  for (int i = 0; i < 6; ++i) mixer.push(1, packet.data(), packet.size());
  mixer.mix(out.data(), gain);
  assert(mixer.speaking(1) && !mixer.speaking(2));
  for (int i = 0; i < 9; ++i) mixer.mix(out.data(), gain);
  assert(mixer.speaking(1));
  for (int i = 0; i < 20; ++i) mixer.mix(out.data(), gain);
  assert(!mixer.speaking(1));
  puts("Voice presence, volumes and channel order tests passed");
}
'''
with tempfile.TemporaryDirectory(prefix="swiscord-directory-") as temp:
    cpp, binary = Path(temp) / "test.cpp", Path(temp) / "test"
    cpp.write_text(code)
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined",
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "third_party/sleepy-discord/include"), str(cpp),
        str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
