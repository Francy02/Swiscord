#!/usr/bin/env python3
"""The panel over the game: narrow interface, real software drawing.

Run with: python3 tests/test_panel.py
With "--png DIR" the exact pixels of every scene are saved (needs Pillow).
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
view_test = (ROOT / "tests/test_discord_view.py").read_text(encoding="utf-8")
# The fake backend and people of the app's test, with the real drawing.
fake = view_test[view_test.index("struct Fake : Backend {"):view_test.index("Recorder canvas;")]
member = view_test[view_test.index("void member("):view_test.index("'''\n\nchecks")]

harness = r'''
#include <cassert>
#include <common/language.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <stb_truetype.h>
#define private public  // to forget what was painted
#include "canvas_soft.hpp"
#undef private
#include "screen_layout.hpp"
#include "view.hpp"
using namespace Discord;
using IPCStruct::VoiceConnectionState;
namespace Flag = IPCStruct::MemberFlag;
''' + fake + r'''
Fake fake;
''' + member + r'''
std::string load(const char *path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}
std::shared_ptr<const Pixels> photo(const Picture &p) {
  if (p.hash == "missing") return nullptr;
  auto image = std::make_shared<Pixels>();
  image->size = 52;
  for (int y = 0; y < 52; ++y) for (int x = 0; x < 52; ++x) {
    const uint8_t c = uint8_t(p.id % 5 * 40);
    for (uint8_t v : {uint8_t(80 + x * 3), uint8_t(60 + y * 3), uint8_t(200 - c), uint8_t(255)}) image->rgba.push_back(v);
  }
  return image;
}

int asked_photos = 0;
std::shared_ptr<const Photograph> snapshot(const Photo &p) {
  ++asked_photos;
  if (p.message % 4 == 3) return nullptr;  // still on its way
  auto image = std::make_shared<Photograph>();
  image->width = p.width - p.index % 2; image->height = p.height;  // rounded in another way
  for (int y = 0; y < image->height; ++y) for (int x = 0; x < image->width; ++x)
    image->pixels.push_back(uint16_t(x * 31 / image->width | (y * 63 / image->height) << 5 | (31 - x * 31 / image->width) << 11));
  return image;
}

constexpr uint32_t W = 448, H = 640, STRIDE = W * 4;
constexpr uint32_t GUARD = 0x5A5A5A5A;
const std::vector<uint32_t> clean(STRIDE / 4 * H + 2048, GUARD);
// The two pictures that the screen shows in turn, and one made all at once.
std::vector<uint32_t> shown[2] = {clean, clean}, whole;
int turn = 0;
#define memory shown[turn]
size_t steps = 0, unchanged = 0, pixels = 0;
ScreenLayout layout(W, H, STRIDE);
CanvasSoft canvas(W, H, photo, snapshot);
View *view;
double now_s = 1;
const char *folder;
int hidden = 0;

// As the console does. Drawing only what changed must give the same picture.
void paint(float radius = 18) {
  if (!canvas.finish(radius)) {
    ++unchanged;
    return;
  }
  turn ^= 1;
  canvas.paint(memory.data() + 1024, layout.column.data(), layout.row.data());
  ++steps;
  pixels += canvas.painted();
  whole = clean;
  const auto history = canvas._shown;
  canvas._shown.clear();
  canvas.paint(whole.data() + 1024, layout.column.data(), layout.row.data());
  canvas._shown = history;
  assert(canvas.painted() == W * H);
  assert(whole == memory);
}
bool step(Input input = {}) {
  now_s += 1.0 / 60;
  canvas.begin(hidden);
  if (!view->frame(input, fake.model, now_s)) return false;
  paint();
  return true;
}
bool press(bool Input::*key) { Input i; i.*key = true; const bool open = step(i); return step() && open; }
void tap(float x, float y) { Input i; i.touching = true; i.tx = x; i.ty = y; step(i); step(i); step(); step(); }
uint32_t at(int x, int y) { return memory[1024 + layout.column[x] + layout.row[y]]; }
void shot(const char *name) {
  step();
  if (!folder) return;
  FILE *f = fopen((std::string(folder) + "/" + name + ".rgba").c_str(), "wb");
  for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) { const uint32_t p = at(x, y); fwrite(&p, 1, 4, f); }
  fclose(f);
}

int main(int argc, char **argv) {
  Language::use("it");
  const std::string regular = load(argv[1]), bold = load(argv[2]);
  if (argc > 3) folder = argv[3];
  canvas.addFont(Font::Regular, regular.data());
  canvas.addFont(Font::Bold, bold.data());

  // Same places as the formula proven on the console with 2 bytes.
  ScreenLayout two(W, H, W * 2, 2);
  for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) {
    uint32_t p = ((y & 127) / 16) + (x / 32 * 8) + ((y / 16 / 8) * (((W / 2) / 16 * 8)));
    p *= 16 * 16 * 4;
    p += ((y % 16) / 8) * 512 + ((x % 32) / 16) * 256 + ((y % 8) / 2) * 64 + ((x % 16) / 8) * 32 + (y % 2) * 16 + (x % 8) * 2;
    assert(two.column[x] + two.row[y] == p / 2);
  }
  // With 4 bytes no two pixels share a place and none is outside.
  std::vector<bool> used(STRIDE / 4 * H);
  for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) {
    const uint32_t p = layout.column[x] + layout.row[y];
    assert(p < used.size() && !used[p]);
    used[p] = true;
  }

  View app(canvas, fake, W, H);
  view = &app;
  Model &m = fake.model;
  step(); assert(app.animating());
  m.loaded = m.module_ready = true;
  step(); assert(app.animating());
  m.phone.step = IPCStruct::PhoneStep::Ready; strcpy(m.phone.link, "https://discord.com/ra/UZ0-kOVzXDZTFVV5_QlpURSO2BQHrtkKWHNpIGoDI0k");
  step(); step(); shot("panel-1-accesso");
  assert(!app.animating());
  m.now.token_available = m.now.connected = true;
  m.now.self = IPCStruct::create_discord_user(77, "Filiberto", "abc");
  const char *names[] = {"Gli Amici del Bar", "Mario Kart Italia", "SalaGiochi", "Minecraft"};
  for (int i = 0; i < 4; ++i) m.servers.push_back(IPCStruct::create_discord_server(names[i], S + i, i == 1 ? "" : "aa"));
  m.servers_loaded = true;
  step(); step(); assert(app.animating());  // waiting for the channels
  m.channels = {channel("Lobby", 11), channel("Canali vocali", 91, 4), channel("Generale", 12), channel("Giochiamo insieme", 13), channel("Musica", 14)};
  m.channels_loaded = true;
  member(1ll << 22, "Marco", 12, Flag::Speaking, "abc");
  member(2ll << 22, "Giulia", 12, Flag::Muted);
  member(3ll << 22, "Luca il Conquistatore di mondi", 12, Flag::Muted | Flag::Deafened, "abc");
  member(4ll << 22, "Sara", 13, Flag::Streaming);
  fake.take();
  step(); step(); step();
  // Opened outside a call: on the first channel, A enters.
  press(&Input::a); assert(fake.take() == "join 11;");
  press(&Input::down); press(&Input::down);
  shot("panel-2-canali");
  press(&Input::a); assert(fake.take() == "join 12;");

  m.now.voice.state = VoiceConnectionState::Connected;
  m.now.voice.channel = channel("Generale", 12);
  member(77, "Filiberto", 12, 0, "abc");
  // Opened during a call: on our channel, volumes a few buttons away.
  View again(canvas, fake, W, H);
  view = &again;
  step(); step(); step();
  shot("panel-3-chiamata");
  assert(!again.animating());
  press(&Input::down); press(&Input::down); press(&Input::a);
  for (int i = 0; i < 4; ++i) press(&Input::right);
  assert(fabs(fake.volumes[2ll << 22] - 1.2f) < 0.001f);
  shot("panel-4-volume");
  assert(press(&Input::b));  // closes the box, not the panel
  press(&Input::y); assert(fake.take().find("mode 10;") != std::string::npos);
  now_s += 3; press(&Input::y); fake.take();
  tap(260, 552); assert(fake.take() == "live 1;");
  assert(again.animating());  // the message has to disappear by itself
  now_s += 5; step(); assert(!again.animating());
  m.now.live.state = IPCStruct::GoLiveState::Live;
  shot("panel-5-diretta");
  tap(260, 552); assert(fake.take() == "live 0;");
  m.now.live.state = IPCStruct::GoLiveState::Failed;
  strcpy(m.now.live.detail, "Discord ha rifiutato la diretta.");
  shot("panel-6-errore");

  // Settings: from the first slider down to signing out, and back with B.
  m.loaded = m.now.valid = true; step(); step();
  m.now.options = {true, false, true};
  tap(423, 610); shot("panel-7-impostazioni");
  press(&Input::right); assert(fake.take().find("output") != std::string::npos);
  press(&Input::down); press(&Input::right); assert(fake.take().find("gain") != std::string::npos);
  for (int i = 0; i < 4; ++i) press(&Input::down);
  press(&Input::a); assert(fake.take() == "options 100;"); step(); shot("panel-7-chat-nascoste"); press(&Input::a); fake.take();
  press(&Input::down); press(&Input::a);
  assert(fake.take() == "signout;");
  tap(423, 610); assert(press(&Input::b)); fake.take();
  // Somebody is watching: − asks once more, and forgets it after a while.
  m.now.live.state = IPCStruct::GoLiveState::Live; press(&Input::minus); assert(fake.take().empty()); shot("panel-22-conferma-chiusura"); now_s += 4; press(&Input::minus); assert(fake.take().empty()); now_s += 1; press(&Input::minus); assert(fake.take() == "leave;"); press(&Input::minus); assert(fake.take().empty());
  m.now.live.state = IPCStruct::GoLiveState::Failed; now_s += 4; step();
  press(&Input::minus); assert(fake.take() == "leave;");
  press(&Input::r); assert(fake.take() == "server 1001;");

  // Chat over the game, with our own keyboard.
  m.now.voice.state = VoiceConnectionState::Disconnected; m.now.live = {};
  m.server = 1001;
  m.channels = {channel("Canali testuali", 80, 4), channel("generale", 81, 0), channel("annunci", 82, 5), channel("Canali vocali", 91, 4), channel("Generale", 12)};
  m.channels_loaded = true;
  step(); step(); shot("panel-8-canali-testuali"); fake.take();
  tap(250, 108); assert(fake.take() == "chat 81;");
  step(); step(); shot("panel-9-chat-caricamento");
  assert(again.animating());
  fake.conversation(); m.chat.at_start = true; now_s += 5; step(); step(); assert(!again.animating());
  shot("panel-10-chat");
  // Pictures in the messages, scrolling over them and back.
  fake.gallery(); step(); step(); shot("panel-20-immagini");
  assert(asked_photos > 0 && canvas._photos.size() >= 1);
  // One as large as the panel, then closer, and back to the same place.
  view->setLargestPhoto(512 * 1024); press(&Input::up); press(&Input::a); step(); shot("panel-23-immagine-grande");
  for (int i = 0; i < 6; ++i) press(&Input::l); shot("panel-24-immagine-prima"); press(&Input::a); { Input i; i.rx = 1; for (int k = 0; k < 40; ++k) step(i); } shot("panel-25-immagine-da-vicino");
  assert(fake.take().empty()); press(&Input::minus); press(&Input::x); assert(fake.take().empty()); press(&Input::b); step(); assert(fake.take().empty()); shot("panel-26-di-nuovo-in-chat");
  for (int i = 0; i < 12; ++i) press(&Input::up);
  shot("panel-21-immagini-insieme"); press(&Input::r); press(&Input::r); press(&Input::r); press(&Input::down); press(&Input::down);
  unchanged = 0; for (int i = 0; i < 10; ++i) step(); assert(unchanged == 10);
  fake.conversation(); m.chat.at_start = true; step(); step(); press(&Input::l); press(&Input::r); press(&Input::r); fake.take();
  assert(canvas._photos.empty()); press(&Input::down);
  press(&Input::a);  // opens the keyboard on the letter g, the first is large
  press(&Input::a); press(&Input::right); press(&Input::a); press(&Input::x); press(&Input::r);
  shot("panel-11-simboli"); press(&Input::r);
  for (int i = 0; i < 2; ++i) press(&Input::down);
  press(&Input::a); shot("panel-12-tastiera");
  press(&Input::plus); { const auto sent = fake.take(); assert(sent == "send 81 Gh ù;"); }
  // A screenshot over the game: with the keyboard open, and what is written leaves with it.
  press(&Input::b); press(&Input::a); press(&Input::a); { const auto before = fake.model.album; tap(34, 345); assert(fake.take() == "album;"); fake.screenshots(40, true); step(); step(); shot("panel-27-album");
    now_s += 1; press(&Input::r); press(&Input::r); press(&Input::r); step(); shot("panel-28-album-sotto"); fake.take(); for (int k = 0; k < 20; ++k) press(&Input::up); assert(press(&Input::b) && fake.take() == "album closed;");
    press(&Input::a); fake.screenshots(40); step(); step(); fake.take(); press(&Input::right); press(&Input::a); step(); shot("panel-29-invio"); unchanged = 0; for (int i = 0; i < 10; ++i) step(); assert(unchanged == 10);
    press(&Input::a); const auto sent = fake.take(); assert(sent == "send 81 G + " + std::string((*m.album.shots)[1].id) + ";album closed;"); m.album = before; m.chat.sending = false; now_s += 5; step(); step(); press(&Input::a); }
  // The GIFs over the game: the words are written with the same keyboard, and the message that was begun waits.
  { press(&Input::a); tap(70, 345); assert(fake.take() == "gifs ;"); step(); shot("panel-30-gif-attesa"); fake.moving(40); step(); step(); shot("panel-31-gif"); unchanged = 0; for (int i = 0; i < 10; ++i) step(); assert(unchanged == 10);
    press(&Input::x); press(&Input::a); press(&Input::x); press(&Input::a); press(&Input::right); press(&Input::a); assert(fake.take().empty()); shot("panel-32-gif-ricerca"); press(&Input::y); press(&Input::y); press(&Input::plus); assert(fake.take() == "gifs g;"); fake.moving(20); step(); step(); shot("panel-33-gif-trovate");
    press(&Input::x); press(&Input::b); assert(fake.take().empty()); press(&Input::down); press(&Input::down); press(&Input::r); press(&Input::r); for (int k = 0; k < 20; ++k) press(&Input::up); press(&Input::down); press(&Input::a); assert(fake.take() == "send 81 https://klipy.com/gifs/ciao-1;gifs closed;"); shot("panel-34-dopo-la-gif");
    // Too many words are not taken. The arrow of the console closes one thing at a time.
    press(&Input::a); tap(70, 345); fake.take(); fake.moving(7); step(); press(&Input::x); { Input i; i.a = true; for (int n = 0; n < 200; ++n) step(i); } press(&Input::plus); { const auto asked = fake.take(); assert(asked.size() == 6 + 100); } press(&Input::x); press(&Input::b); press(&Input::b); assert(fake.take() == "gifs closed;");
    press(&Input::right); press(&Input::a); press(&Input::plus); assert(fake.take() == "send 81 G;"); }
  // Touch, delete an accent in one go, a full message, nothing beyond its limit.
  tap(20, 428); tap(20, 428); press(&Input::y); tap(400, 610); assert(fake.take() == "send 81 Q;");
  press(&Input::y); press(&Input::plus); assert(fake.take().empty());
  press(&Input::up);
  { Input i; i.a = true; for (int n = 0; n < 2100; ++n) step(i); }
  shot("panel-13-messaggio-lungo");
  press(&Input::plus); { const auto sent = fake.take(); assert(sent.size() >= 2000 && sent.size() <= 2010); }
  assert(press(&Input::b));  // the keyboard
  tap(25, 24); assert(fake.take() == "chat 0;");  // the arrow
  step(); press(&Input::a); assert(fake.take() == "chat 81;"); step();
  press(&Input::y); assert(fake.take().find("mode") != std::string::npos);
  assert(press(&Input::b)); assert(fake.take() == "chat 0;");
  step();

  // A private chat, its phone, and somebody who calls while playing.
  const auto channels = m.channels;
  tap(36, 36); assert(fake.take() == "server -1;");
  { auto d = channel("Marco", 501, 1); d.serverId = -1; d.userId = 1ll << 22; strcpy(d.icon, "abc"); m.channels = {d}; }
  step(); step();
  tap(250, 78); assert(fake.take() == "chat 501;");
  fake.conversation(); m.chat.at_start = true; step(); step(); shot("panel-15-chat-privata"); fake.take();
  tap(414, 24); shot("panel-16-chiama"); press(&Input::a); { const auto done = fake.take(); assert(done == "call 501;chat 0;"); }
  m.now.voice.state = VoiceConnectionState::Connected; m.now.voice.channel = m.channels[0]; strcpy(m.now.voice.detail, "Sta squillando...");
  const auto people = m.now.members; m.now.members.size = 0;
  member(77, "Filiberto", 501, 0, "abc"); member(1ll << 22, "Marco", 501, Flag::Ringing, "abc");
  step(); step(); shot("panel-17-squilla");
  // Refused: it says why in full, and there is no stream to start.
  tap(260, 552); assert(fake.take() == "live 1;");
  m.now.voice.state = VoiceConnectionState::Failed; strcpy(m.now.voice.detail, "Discord non ti permette di chiamare questa persona. Siete amici?");
  step(); step(); shot("panel-19-rifiutata"); tap(260, 552); assert(fake.take().empty());
  m.now.voice = {}; m.now.members = people; fake.take();
  // It appears in front of everything, even while writing.
  press(&Input::a); step(); press(&Input::a); fake.take();
  // The finger was on a letter, then where the answer appears: nothing happens.
  { Input i; i.touching = true; i.tx = 120; i.ty = 520; step(i); fake.ring(m.channels[0], 1ll << 22, "Marco"); step(i); step(); step(); }
  tap(120, 400); assert(fake.take().empty());
  now_s += 1; step(); shot("panel-18-chiamata-in-arrivo");
  tap(120, 400); { const auto done = fake.take(); assert(done.find("join 501;") == 0); }
  m.now.incoming = {}; m.channels = channels; press(&Input::left); press(&Input::r); press(&Input::r); assert(fake.take().find("server 1001;") != std::string::npos); step(); step();

  // Rounded on the right: the game shows through the corners. On the left the
  // panel touches the edge of the screen.
  step();
  for (int y : {0, int(H) - 1}) assert(at(W - 1, y) == 0 && at(0, y) >> 24 == 255);
  for (int x : {0, 1, 18, int(W) / 2, int(W) - 19}) assert(at(x, 0) >> 24 == 255 && at(x, H - 1) >> 24 == 255);
  assert(at(0, 18) >> 24 == 255 && at(W - 1, H - 19) >> 24 == 255);
  // Coming in: the right side of the panel first, nothing on its right.
  std::vector<uint32_t> still;
  for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) still.push_back(at(x, y));
  for (int s : {1, 100, 300, 447, 448}) {
    hidden = s; step();
    for (uint32_t y = 0; y < H; ++y) for (int x = 0; x < int(W); ++x)
      assert(at(x, y) == (x + s < int(W) ? still[y * W + x + s] : 0));
  }
  hidden = 150; shot("panel-14-scorrimento");
  hidden = 0; step();
  for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) assert(at(x, y) == still[y * W + x]);
  hidden = 200;

  // Nothing is written outside the screen, whatever is drawn.
  for (int i = 0; i < 1024; ++i) assert(memory[i] == GUARD && memory[memory.size() - 1 - i] == GUARD);
  canvas.begin(hidden);
  canvas.fill({0, 0, 448, 640}, {40, 40, 40}, 0);
  for (float v : {-500.f, -30.f, 440.f, 715.f, 5000.f}) {
    canvas.fill({v, v, 60, 60}, {1, 2, 3, 128}, 20);
    canvas.fill({v, v, 3000, 3000}, {1, 2, 3}, 900);
    canvas.text(v, v, "Prova è 日本 😀", 28, {255, 255, 255}, Font::Regular);
    canvas.icon(Icon::Logo, {v, v, 90, 90}, {9, 9, 9});
    canvas.picture({Picture::Kind::User, 1, "a"}, {v, v, 48, 48}, 24);
    canvas.photo({4, 1, 260, 146}, v, v, 8); canvas.photo({4, 0, 1, 1}, v, v, 8);
    const Rect outside{v, v, 10, 10};
    canvas.clip(&outside);
    canvas.fill({0, 0, 448, 720}, {9, 9, 9}, 5);
    canvas.clip(nullptr);
  }
  paint();
  for (int i = 0; i < 1024; ++i) assert(memory[i] == GUARD && memory[memory.size() - 1 - i] == GUARD);

  hidden = 0;
  step(); step(); step();
  unchanged = 0;
  for (int i = 0; i < 100; ++i) step();
  assert(unchanged == 100);  // nobody touches it: nothing is drawn
  printf("%zu frames compared, %.0f%% of each one drawn\n", steps, 100. * pixels / steps / (W * H));
  assert(!press(&Input::b));  // with nothing open B closes the panel
  puts("Panel: drawing, focus, volumes and closing tests passed");
}
'''

pictures = Path(sys.argv[sys.argv.index("--png") + 1]) if "--png" in sys.argv else None
with tempfile.TemporaryDirectory(prefix="swiscord-panel-") as temp:
    temp = Path(temp)
    cpp, binary = temp / "panel_test.cpp", temp / "panel_test"
    cpp.write_text(harness, encoding="utf-8")
    shared = ROOT / "ui/src"
    subprocess.run([
        "g++", "-std=c++17", "-O2", "-Wall", "-Wno-unused-function", "-fsanitize=address,undefined",
        "-I" + str(ROOT / "include"), "-I" + str(shared),
        "-I" + str(ROOT / "third_party/stb"), str(cpp),
        str(shared / "canvas_soft.cpp"), str(shared / "view.cpp"), str(shared / "qr_code.cpp"), str(shared / "pixels.cpp"),
        str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    result = subprocess.run([str(binary), str(ROOT / "ui/assets/Inter-500.ttf"), str(ROOT / "ui/assets/Inter-700.ttf")]
                            + ([str(temp)] if pictures else []))
    if pictures:
        from PIL import Image
        pictures.mkdir(parents=True, exist_ok=True)
        for scene in sorted(temp.glob("*.rgba")):
            # On a stand-in for the game, where it is on the console.
            game = Image.linear_gradient("L").resize((1280, 720)).convert("RGB")
            game = Image.merge("RGB", [game.getchannel(0).point(lambda v, k=k: 60 + v * k // 255) for k in (60, 150, 90)])
            panel = Image.frombytes("RGBA", (448, 640), scene.read_bytes())
            game.paste(panel.convert("RGB"), (0, 40), panel.getchannel("A"))
            game.save(pictures / (scene.stem + ".png"))
    result.check_returncode()
