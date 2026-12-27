#!/usr/bin/env python3
"""One JSON library, with the same options in every file.

rapidjson changes the size of its objects with the options. Two files that do
not agree are linked together without a word, and then one of them reads the
objects of the other: the module ended as soon as Discord told a name.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SLEEPY = ROOT / "third_party/sleepy-discord"

STUBS = {
    "common/logger.hpp": "#pragma once\nnamespace Logger { inline void write(const char *, ...) {} }\n",
    "swiscord/phone_key.hpp": """#pragma once
#include <memory>
#include <string>
class PhoneKey {
 public:
  static std::unique_ptr<PhoneKey> create() { return std::make_unique<PhoneKey>(); }
  std::string text() { return "k"; }
  std::string fingerprint() { return "f"; }
  bool read(const std::string &, std::string &) { return false; }
  static std::string linkLetters(const std::string &t) { return t; }
};
""",
}

# As in third_party/sleepy-discord/src: server.cpp wants the whole client.
NAMES = """
#include <sleepy_discord/server_member.h>
#include <sleepy_discord/voice.h>
namespace SleepyDiscord {
User::User(const json::Value &json) : User(json::fromJSON<User>(json)) {}
ServerMember::ServerMember(const json::Value &json) : ServerMember(json::fromJSON<ServerMember>(json)) {}
VoiceState::VoiceState(const json::Value &json) : VoiceState(json::fromJSON<VoiceState>(json)) {}
VoiceServerUpdate::VoiceServerUpdate(const json::Value &json) : VoiceServerUpdate(json::fromJSON<VoiceServerUpdate>(json)) {}
}
"""

CHECKS = r"""
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <sleepy_discord/server_member.h>
#include <sleepy_discord/voice.h>
#include <swiscord/phone_sign_in.hpp>

struct Line : PhoneSignIn::Line {
  std::vector<std::string> in{"{\"op\":\"hello\",\"timeout_ms\":146000,\"heartbeat_interval\":41250}",
                              "{\"op\":\"pending_remote_init\",\"fingerprint\":\"f\"}"};
  void send(const std::string &) override {}
  bool step(const std::function<void(const std::string &)> &give) override {
    for (const auto &text : in) give(text);
    in.clear();
    return true;
  }
};

int main() {
  // The names of the people in a voice channel, as Discord writes them.
  rapidjson::Document data;
  data.Parse(R"({"user":{"username":"anna","public_flags":0,"id":"41","global_name":"Anna","discriminator":"0","bot":true,"avatar":null},
    "roles":["7","8"],"premium_since":null,"pending":false,"nick":"Annina","mute":false,"joined_at":"2020-01-01","flags":0,"deaf":true})");
  assert(!data.HasParseError());
  const SleepyDiscord::ServerMember member(data);
  assert(member.user.ID.number() == 41 && member.user.username == "anna" && member.user.globalName == "Anna");
  assert(member.user.bot && member.user.avatar.empty());
  assert(member.nick == "Annina" && member.roles.size() == 2 && member.deaf && !member.mute);

  // In a private call there is no server: null, or nothing at all.
  for (const char *guild : {"\"guild_id\":null,", "", "\"guild_id\":\"50\","}) {
    rapidjson::Document a, b;
    a.Parse(("{" + std::string(guild) + R"("channel_id":"501","user_id":"41","session_id":"s","deaf":false,"mute":false,"self_deaf":false,"self_mute":true,"self_video":false,"suppress":false,"request_to_speak_timestamp":null})").c_str());
    b.Parse(("{" + std::string(guild) + R"("channel_id":"501","token":"t","endpoint":"rtc.example:443"})").c_str());
    assert(!a.HasParseError() && !b.HasParseError());
    const SleepyDiscord::VoiceState state(a);
    const SleepyDiscord::VoiceServerUpdate update(b);
    const std::string server = std::string(guild).find("50") == std::string::npos ? "" : "50";
    assert(state.serverID.string() == server && state.channelID.number() == 501 && state.userID.number() == 41 && state.selfMute);
    assert(update.serverID.string() == server && update.channelID.number() == 501 && update.token == "t");
  }

  int64_t now = 100000;
  PhoneSignIn phone([] { return std::make_unique<Line>(); }, [](const std::string &) { return PhoneSignIn::Reply{}; },
                    [](const std::string &, std::string &) { return false; }, [&] { return now; });
  IPCStruct::PhoneSignIn state{};
  for (int i = 0; i < 4; ++i) { phone.ask(state); phone.step(); now += 20; }
  phone.ask(state);
  assert(state.step == IPCStruct::PhoneStep::Ready && std::string(state.link) == "https://discord.com/ra/f");
  puts("names and phone sign-in read the same objects");
}
"""


def main():
    # Only json_wrapper.h sets the options: all the others go through it.
    own = [path for folder in ("core", "common", "include", "sysmodule", "app",
                               "overlay", "ui")
           for path in (ROOT / folder).rglob("*") if path.suffix in (".cpp", ".hpp", ".h")]
    direct = [str(path.relative_to(ROOT)) for path in own
              if re.search(r'#include\s*[<"][^">]*rapidjson/', path.read_text(encoding="utf-8"))]

    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        for name, text in STUBS.items():
            path = folder / "stubs" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        (folder / "main.cpp").write_text(CHECKS, encoding="utf-8")
        (folder / "names.cpp").write_text(NAMES, encoding="utf-8")
        flags = ["-std=c++17", "-O2", "-I", str(folder / "stubs"),
                 "-I", str(ROOT / "include"), "-I", str(SLEEPY / "include"),
                 "-I", str(SLEEPY / "include/sleepy_discord")]
        # In the order of the module: the first copy of a function wins.
        sources = [ROOT / "core/src/phone_sign_in.cpp",
                   ROOT / "common/src/language.cpp", ROOT / "common/src/ipc_structures.cpp",
                   folder / "names.cpp", folder / "main.cpp"]
        pieces = [str(folder / (source.stem + ".o")) for source in sources]

        def build(source, piece):
            subprocess.run(["g++", *flags, "-c", str(source), "-o", piece], check=True)

        with ThreadPoolExecutor() as jobs:
            list(jobs.map(build, sources, pieces))
        binary = folder / "json_library.exe"
        subprocess.run(["g++", *pieces, "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
    assert not direct, "they must include sleepy_discord/json_wrapper.h: " + ", ".join(direct)
    print("rapidjson: one set of options")


if __name__ == "__main__":
    main()
