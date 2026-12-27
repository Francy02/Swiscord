#!/usr/bin/env python3
"""Every language: nothing missing, nothing out of the screen, dates and times.

Run with: python3 tests/test_languages.py [--png FOLDER] [--fonts FILE.ttf ...]
The fonts stand for the ones of the console, for the letters that ours lacks:
without them those languages are drawn, but not measured.
"""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
subprocess.run([sys.executable, str(ROOT / "tools/languages.py"), "--check"], check=True)

# The same screen and the same fake service as the test of the panel.
source = ROOT / "tests/test_panel.py"
text = source.read_text(encoding="utf-8")
scope = {"__file__": str(source), "__name__": "panel"}
exec(compile(text[:text.index("\npictures = ")], str(source), "exec"), scope)
base = scope["harness"][:scope["harness"].index("int main(int argc")]
base = base.replace("STRIDE / 4 * H + 2048", "STRIDE / 4 * ((H + 127) / 128 * 128) + 2048")

scenes = r'''
std::string language;
bool measured = true;
int bad = 0;
// What is written must be inside the screen, and inside its button.
void look(const char *name) {
  step(); step();
  for (size_t i = 0; measured && i < canvas._steps.size(); ++i) {
    const auto &s = canvas._steps[i];
    if (s.kind != CanvasSoft::Step::Kind::Text) continue;
    bool good = s.shape.x0 >= 0 && s.shape.x1 <= int(W) - 2;
    const auto *under = i ? &canvas._steps[i - 1] : nullptr;
    if (under && under->kind == CanvasSoft::Step::Kind::Fill && under->radius == 4 && under->shape.y1 - under->shape.y0 >= 40 && s.shape.y0 > under->shape.y0 && s.shape.y1 < under->shape.y1)
      good = good && s.shape.x0 >= under->shape.x0 + 4 && s.shape.x1 <= under->shape.x1 - 4;
    if (!good) { ++bad; printf("%s, %s: too long, from %d to %d at height %d\n", language.c_str(), name, s.shape.x0, s.shape.x1, s.shape.y0); }
  }
  shot((language + "-" + (W < 900 ? "panel" : "app") + "-" + name).c_str());
}
int main(int argc, char **argv) {
  language = argv[3]; measured = argv[4][0] == '1';
  if (argv[5][0]) folder = argv[5];
  const std::string regular = load(argv[1]), bold = load(argv[2]);
  canvas.addFont(Font::Regular, regular.data()); canvas.addFont(Font::Bold, bold.data());
  std::vector<std::string> more; for (int i = 6; i < argc; ++i) more.push_back(load(argv[i]));
  for (const auto &font : more) canvas.addFallbackFont(font.data());

  Language::use("en-US"); assert(Language::clock(0, 5) == "12:05 AM" && Language::clock(16, 42) == "4:42 PM" && Language::date(24, 12, 2026) == "December 24, 2026" && !Language::hours24());
  Language::use("en-GB"); assert(Language::clock(0, 5) == "00:05" && Language::date(1, 1, 2027) == "1 January 2027" && std::string(tr("Close")) == "Close");
  Language::use("it"); assert(Language::clock(16, 42) == "16:42" && Language::date(24, 12, 2026) == "24 dicembre 2026" && std::string(tr("Close")) == "Chiudi" && std::string(tr("not there")) == "not there");
  Language::use("ja"); assert(Language::date(24, 12, 2026) == "2026年12月24日");
  assert(Language::fill("%2 %1 100% %3", {"a", "%1"}) == "%1 a 100% %3" && Language::fill("%", {"a"}) == "%" && Language::fill("", {}).empty());
  const auto is = [](const char *code, const char *found) { Language::use(code); return std::string(Language::current()) == found; };
  assert(is("pt-BR", "pt") && is("es-419", "es") && is("fr-CA", "fr") && is("zh-CN", "zh-Hans") && is("zh-TW", "zh-Hant") && is("zh-Hant", "zh-Hant") && is("xx", "en") && is("", "en") && is("i", "en"));
  Language::use(language);
  for (int month = 1; month <= 12; ++month) assert(Language::date(9, month, 2026).find('|') == std::string::npos && Language::date(9, month, 2026).size() > 8);

  Model &m = fake.model;
  { View v(canvas, fake, W, H); view = &v; step(); m.loaded = true; look("0-service"); m.module_ready = true; look("1-account"); m.phone.step = IPCStruct::PhoneStep::Scanned; strcpy(m.phone.name, "a_name_with_thirty_two_letters_it"); { const std::string longest = Language::fill(tr("Discord asks for a captcha. Write your token with no password, or put it in %1"), {"/config/swiscord/swiscord.ini"}); assert(longest.size() < sizeof(m.phone.error)); strcpy(m.phone.error, longest.c_str()); } look("1-phone"); m.phone = {}; m.needs_code = true; look("2-code"); m.needs_code = false; }
  View v(canvas, fake, W, H); view = &v;
  m.now.token_available = true; look("3-network"); m.now.connected = m.now.valid = true;
  m.now.self = IPCStruct::create_discord_user(77, "Filiberto", "abc"); m.now.options = {true, true, true};
  m.servers.push_back(IPCStruct::create_discord_server("Gli Amici del Bar", S, "aa")); m.servers_loaded = true;
  step(); m.channels = {channel("generale", 81, 0), channel("Lobby", 11), channel("Generale", 12)}; m.channels_loaded = true;
  member(1ll << 22, "Marco", 12, Flag::Speaking, "abc"); member(2ll << 22, "Giulia", 12, Flag::Muted); member(3ll << 22, "Luca", 12, 0, "abc");
  step(); step(); step();
  press(&Input::down); look("4-channels");
  m.now.voice.state = VoiceConnectionState::Reconnecting; m.now.voice.channel = channel("Generale", 12); strcpy(m.now.voice.detail, tr("Connection lost: joining again as soon as the network is back.")); look("5-voice");
  m.now.voice.state = VoiceConnectionState::Connected; m.now.live.state = IPCStruct::GoLiveState::Live; strcpy(m.now.live.detail, "x"); look("6-stream");
  m.now.live = {}; m.now.voice = {};
  if (W < 900) tap(423, 610); else tap(284, 690);
  look("7-settings"); press(&Input::b);
  m.channels = {channel("generale", 81, 0)}; step(); press(&Input::up); press(&Input::up); press(&Input::up);
  if (W < 900) tap(250, 70); else tap(200, 70);
  fake.conversation(); m.chat.at_start = true; now_s += 5; look("8-chat");
  if (W < 900) { press(&Input::a); look("9-keyboard"); press(&Input::r); press(&Input::r); look("9-letters"); }
  if (W < 900) press(&Input::b);
  press(&Input::b); step();
  { auto d = channel("Marco", 501, 1); d.serverId = -1; d.userId = 1ll << 22; tap(36, 36); m.channels = {d}; }
  if (W < 900) tap(250, 78); else tap(200, 78);
  step(); press(&Input::minus); look("10-call"); press(&Input::a);
  m.now.voice.state = VoiceConnectionState::Connected; m.now.voice.channel = m.channels[0]; strcpy(m.now.voice.detail, tr("Nobody has answered yet: you can wait or leave."));
  m.now.members.size = 0; member(77, "Filiberto", 501, 0, "abc"); member(1ll << 22, "Marco", 501, Flag::Ringing, "abc"); step(); step(); look("10-ringing");
  fake.ring(m.channels[0], 1ll << 22, "Marco"); m.now.voice.channel.id = 12; step(); now_s += 1; look("10-answer"); m.now.voice = {}; look("10-answer-free");
  assert(!fake.take().empty());
  return bad != 0;
}
'''

pictures = Path(sys.argv[sys.argv.index("--png") + 1]) if "--png" in sys.argv else None
fonts = sys.argv[sys.argv.index("--fonts") + 1:] if "--fonts" in sys.argv else []
names = ["en-US"] + sorted(path.stem for path in (ROOT / "languages").glob("*.json"))
with tempfile.TemporaryDirectory(prefix="swiscord-languages-") as temp:
    temp = Path(temp)
    shared = ROOT / "ui/src"
    objects = []
    builds = []
    for size, name in (("W = 448, H = 640", "panel"), ("W = 1280, H = 720", "app")):
        (temp / f"{name}.cpp").write_text(base.replace("W = 448, H = 640", size) + scenes, encoding="utf-8")
        builds.append((name, [str(temp / f"{name}.cpp")]))
    common = [str(shared / "canvas_soft.cpp"), str(shared / "view.cpp"), str(shared / "qr_code.cpp"), str(shared / "pixels.cpp"),
              str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp")]
    from concurrent.futures import ThreadPoolExecutor

    def build(item):
        name, own = item
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wno-unused-function", "-fsanitize=address,undefined",
                        "-I" + str(ROOT / "include"), "-I" + str(shared), "-I" + str(ROOT / "third_party/stb"),
                        *own, *common, "-o", str(temp / name)], check=True)

    def draw(item):
        program, language = item
        latin = not language.startswith(("ru", "ja", "ko", "zh"))
        out = temp / f"{program}-{language}"
        out.mkdir()
        return subprocess.run([str(temp / program), str(ROOT / "ui/assets/Inter-500.ttf"), str(ROOT / "ui/assets/Inter-700.ttf"),
                               language, "1" if latin or fonts else "0", str(out) if pictures else "", *fonts]).returncode

    with ThreadPoolExecutor(4) as pool:
        list(pool.map(build, builds))
        results = list(pool.map(draw, [(name, language) for name, _ in builds for language in names]))
    if pictures:
        from PIL import Image
        pictures.mkdir(parents=True, exist_ok=True)
        for scene in sorted(temp.glob("*/*.rgba")):
            size = (448, 640) if "-panel-" in scene.stem else (1280, 720)
            Image.frombytes("RGBA", size, scene.read_bytes()).convert("RGB").save(pictures / (scene.stem + ".png"))
    if any(results):
        sys.exit("some texts are too long, or a scene failed")
print(f"Languages: {len(names)} drawn, tests passed")
