#!/usr/bin/env python3
"""Drives the app's real interface on the host: focus, touch, volumes, calls.

Run with: python3 tests/test_discord_view.py
With "--png DIR" every scene is also saved as a picture (needs Pillow).
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FONTS = {0: ROOT / "ui/assets/Inter-500.ttf", 1: ROOT / "ui/assets/Inter-700.ttf"}

harness = r'''
#include <cassert>
#include <common/language.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include "pixels.hpp"
#include "view.hpp"
using namespace Discord;
using IPCStruct::VoiceConnectionState;
namespace Flag = IPCStruct::MemberFlag;

std::map<int, float> widths[2];

struct Recorder : Canvas {
  FILE *out = nullptr;
  std::string words;  // everything written in the frame
  void fill(const Rect &r, Color c, float radius) override {
    assert(r.w >= 0 && r.h >= 0);
    if (out) fprintf(out, "F %f %f %f %f %d %d %d %d %f\n", r.x, r.y, r.w, r.h, c.r, c.g, c.b, c.a, radius);
  }
  void text(float x, float y, const std::string &t, int size, Color c, Font font) override {
    words += t + "|";
    if (out) fprintf(out, "T %f %f %d %d %d %d %d %d %s\n", x, y, size, c.r, c.g, c.b, c.a, int(font), t.c_str());
  }
  float measure(const std::string &t, int size, Font font) override {
    float w = 0;
    for (size_t i = 0; i < t.size();) {
      const unsigned char b = t[i];
      const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
      int cp = n == 1 ? b : b & (0xFF >> (n + 1));
      for (int k = 1; k < n && i + k < t.size(); ++k) cp = cp << 6 | (t[i + k] & 63);
      auto it = widths[int(font)].find(cp);
      w += it == widths[int(font)].end() ? 0.58f : it->second;
      i += n;
    }
    return w * size;
  }
  void icon(Icon i, const Rect &r, Color c) override {
    if (out) fprintf(out, "I %d %f %f %f %f %d %d %d %d\n", int(i), r.x, r.y, r.w, r.h, c.r, c.g, c.b, c.a);
  }
  bool picture(const Picture &p, const Rect &r, float radius) override {
    if (p.hash == "missing") return false;
    if (out) fprintf(out, "P %lld %f %f %f %f %f\n", (long long)p.id, r.x, r.y, r.w, r.h, radius);
    return true;
  }
  void clip(const Rect *r) override {
    if (!out) return;
    if (r) fprintf(out, "C %f %f %f %f\n", r->x, r->y, r->w, r->h);
    else fprintf(out, "C 0 0 1280 720\n");
  }
};

struct Fake : Backend {
  Model model;
  std::string log, typed = "prova@example.com";
  std::map<int64_t, float> volumes;
  void add(const std::string &s) { log += s + ";"; }
  void selectServer(int64_t id) override { add("server " + std::to_string(id)); model.server = id; }
  void join(int64_t, int64_t c) override { add("join " + std::to_string(c)); }
  void leave() override { add("leave"); }
  void openChat(int64_t, int64_t c) override { add("chat " + std::to_string(c)); model.chat = {}; model.chat.channel = c; }
  void olderChat() override { add("older"); model.chat.loading_older = true; }
  void sendChat(int64_t c, const std::string &t) override { add("send " + std::to_string(c) + " " + t); }
  bool cancelled = false;
  bool write(const std::string &, std::string &t) override { if (!cancelled) t = typed; return !cancelled; }
  std::vector<ChatLine> lines;
  void line(int64_t minute, int64_t who, const char *name, const std::string &text, uint32_t flags = 0, const char *reply = "") {
    // Today, 10:00 UTC and later.
    const int64_t ms = (int64_t(time(nullptr)) / 86400 * 86400 + 36000) * 1000 + minute * 60000;
    lines.push_back({((ms - 1420070400000ll) << 22) + int64_t(lines.size()), IPCStruct::create_discord_user(who, name, who % 2 ? "abc" : "missing"), flags, reply, text});
  }
  void publish() { model.chat.answered = model.chat.loaded = true; model.chat.lines = std::make_shared<std::vector<ChatLine>>(lines); }
  void conversation() {
    lines.clear();
    line(-1500, 3ll << 22, "Luca", "Domani sera torneo di Mario Kart, chi viene?");
    line(-1499, 1ll << 22 | 1, "Marco", "Io ci sono! Porto anche mio fratello, quindi siamo gia in quattro e possiamo fare le squadre come l'altra volta.");
    line(-1498, 1ll << 22 | 1, "Marco", "Alle 21?");
    line(-1480, 2ll << 22, "Giulia", "ha fissato un messaggio.", IPCStruct::ChatFlag::System);
    line(0, 2ll << 22, "Giulia", "Perfetto :thumbsup:", 0, "Marco: Alle 21?");
    line(1, 2ll << 22, "Giulia", "[Immagine] pista-arcobaleno.png");
    line(12, 3ll << 22, "Luca", "@Filiberto vieni anche tu? Ti teniamo il posto", IPCStruct::ChatFlag::Mention);
    line(13, 77, "Filiberto", "Arrivo! Sto trasmettendo dalla Switch", IPCStruct::ChatFlag::Edited);
    line(14, 1ll << 22 | 1, "Marco", "https://example.com/un-indirizzo-molto-lungo-senza-spazi/che-deve-andare-a-capo-da-solo/perche-non-entra-mai-in-una-riga-sola/fine.html");
    publish();
  }
  void setVoiceMode(bool m, bool d) override { add("mode " + std::to_string(m) + std::to_string(d)); model.now.mode = {m, d}; }
  void setLive(bool on) override { add("live " + std::to_string(on)); }
  void setUserVolume(int64_t u, float v) override { volumes[u] = v; }
  void setMicrophoneGain(float) override { add("gain"); }
  void setOutputVolume(float) override { add("output"); }
  void setMicrophoneThreshold(float) override { add("threshold"); }
  void setOptions(const IPCStruct::Options &o) override { add(std::string("options ") + (o.notices ? "1" : "0") + (o.sounds ? "1" : "0") + (o.chats ? "1" : "0")); model.now.options = o; }
  void signIn(const std::string &e, const std::string &p) override { add("signin " + e + "/" + p); }
  void sendCode(const std::string &c) override { add("code " + c); }
  void cancelCode() override { add("cancel"); model.needs_code = false; }
  void connect() override { add("connect"); }
  void signOut() override { add("signout"); }
  std::string keyboard(const std::string &, const std::string &, bool) override { return typed; }
  std::string take() { auto s = log; log.clear(); return s; }
};

Recorder canvas;
Fake fake;
View *view;
double now_s = 1;
const char *folder = nullptr;

bool step(Input input = {}) {
  canvas.words.clear();
  now_s += 1.0 / 60;
  return view->frame(input, fake.model, now_s);
}
void press(bool Input::*key) { Input i; i.*key = true; step(i); step(); }
void tap(float x, float y) {
  Input i; i.touching = true; i.tx = x; i.ty = y;
  step(i); step(i); step(); step();
}
bool shows(const std::string &text) { return canvas.words.find(text) != std::string::npos; }
void shot(const char *name) {
  if (!folder) return;
  canvas.out = fopen((std::string(folder) + "/" + name + ".txt").c_str(), "w");
  step();
  fclose(canvas.out);
  canvas.out = nullptr;
}

void member(int64_t id, const char *name, int64_t channel, uint32_t flags = 0, const char *avatar = "missing", float volume = 1) {
  auto &list = fake.model.now.members;
  auto &m = list.items[list.size++];
  m.user = IPCStruct::create_discord_user(id, name, avatar);
  m.channelId = channel; m.flags = flags; m.volume = volume;
}
constexpr int64_t S = 1000, V = IPCStruct::max_servers;
IPCStruct::DiscordChannel channel(const char *name, int64_t id, int type = 2) {
  return IPCStruct::create_discord_channel(name, S, id, IPCStruct::DiscordChannelType(type));
}
'''

checks = r'''
int main(int argc, char **argv) {
  Language::use("it");
  if (argc > 1 && argv[1][0]) {
    std::ifstream file(argv[1]);
    int font, cp; float w;
    while (file >> font >> cp >> w) widths[font][cp] = w;
  }
  if (argc > 2) folder = argv[2];
  // Photos: shrinking averages, enlarging repeats, corners become transparent.
  Pixels board;
  board.size = 128;
  for (int i = 0; i < 128 * 128; ++i) {
    const uint8_t v = (i % 128 + i / 128) % 2 ? 255 : 0;
    board.rgba.insert(board.rgba.end(), {v, 40, v, 255});
  }
  for (int size : {1, 26, 32, 48, 107, 128, 300}) {
    Pixels small = resize(board, size);
    assert(small.rgba.size() == size_t(size) * size * 4);
    for (int i = 0; i < size * size; ++i) assert(small.rgba[i * 4 + 1] == 40 && small.rgba[i * 4 + 3] == 255);
    if (size == 32) assert(abs(small.rgba[0] - 128) < 3);
    round_corners(small, size / 2);
    if (size > 20) assert(small.rgba[3] == 0 && small.rgba[(size / 2 * size + size / 2) * 4 + 3] == 255);
  }
  assert(resize({}, 10).rgba.empty() && resize(board, 0).rgba.empty());

  View app(canvas, fake);
  view = &app;
  Model &m = fake.model;

  assert(step() && shows("Avvio")); shot("0-avvio");
  m.loaded = true;
  step(); assert(shows("non risponde"));
  m.module_ready = true;

  // Sign in: the token is hidden, the password is forgotten after sending it.
  step(); assert(shows("Bentornato"));
  press(&Input::a);
  assert(shows("prova@example.com"));
  assert(shows("Accedi con il telefono") && shows("Attendi") && app.animating()); shot("1-accesso-attesa");
  m.phone.step = IPCStruct::PhoneStep::Ready; strcpy(m.phone.link, "https://discord.com/ra/UZ0-kOVzXDZTFVV5_QlpURSO2BQHrtkKWHNpIGoDI0k");
  step(); step(); assert(!shows("Attendi") && !app.animating()); shot("1-accesso");
  strcpy(m.phone.error, "Annullato dal telefono."); step(); assert(shows("Annullato dal telefono.") && !shows("account aperto"));
  m.phone.step = IPCStruct::PhoneStep::Scanned; strcpy(m.phone.name, "filiberto"); m.phone.error[0] = 0;
  step(); step(); assert(shows("filiberto") && shows("Conferma sul telefono") && !app.animating()); shot("1-accesso-conferma");
  m.phone = {};
  fake.typed = "segretissimo-token-di-prova-lungo"; press(&Input::a);
  assert(!shows("segretissimo") && shows("****"));
  press(&Input::down); fake.typed = "parola"; press(&Input::a);
  assert(!shows("parola"));
  press(&Input::down); press(&Input::a);
  assert(fake.take() == "signin segretissimo-token-di-prova-lungo/parola;");
  m.needs_code = true; step(); assert(shows("due fattori"));
  press(&Input::b); assert(fake.take() == "cancel;");

  m.now.token_available = true;
  step(); assert(shows("Non sei connesso"));
  press(&Input::a); assert(fake.take() == "connect;");
  m.now.connecting = true; step(); assert(shows("Connessione a Discord"));

  // Servers and channels, with the people inside.
  m.now.connected = true; m.now.connecting = false; m.now.options = {true, true, true};
  m.now.self = IPCStruct::create_discord_user(77, "Filiberto", "abc");
  const char *names[] = {"Gli Amici del Bar", "Mario Kart Italia", "SalaGiochi", "Minecraft", "Retro Gaming Club", "Università", "Serata Film", "Pokémon"};
  for (int i = 0; i < 8; ++i)
    m.servers.push_back(IPCStruct::create_discord_server(names[i], S + i, i % 3 == 1 ? "" : "aa"));
  m.servers_loaded = true;
  step(); assert(fake.take() == "server 1000;");
  shot("2-caricamento");
  m.channels = {channel("Lobby", 11), channel("Solo testo", 90, 4), channel("Canali vocali", 91, 4), channel("Generale", 12),
                channel("Giochiamo insieme", 13), channel("Musica", 14), channel("Ospiti", 92, 4), channel("Sala d'attesa", 15)};
  m.channels_loaded = true;
  member(1ll << 22, "Marco", 12, Flag::Speaking, "abc");
  member(2ll << 22, "Giulia", 12, Flag::Muted);
  member(3ll << 22, "Luca il Conquistatore di mondi", 12, Flag::Muted | Flag::Deafened, "abc");
  member(4ll << 22, "Sara", 13, Flag::Streaming);
  step(); step();
  assert(shows("Marco") && shows("Giulia") && shows("Sara") && shows("CANALI VOCALI") && !shows("SOLO TESTO"));

  // From the server bar to the channels: the preview follows the focus.
  press(&Input::right); press(&Input::down);
  assert(shows("Entra in vocale") && shows("Giulia, Luca"));
  shot("3-canali");
  // Collapse the category: only its title remains.
  press(&Input::up); press(&Input::a); assert(!shows("Giochiamo"));
  press(&Input::a); assert(shows("Giochiamo"));
  press(&Input::down); press(&Input::a);
  assert(fake.take() == "join 12;");

  // The call.
  m.now.voice.state = VoiceConnectionState::Connecting;
  m.now.voice.channel = channel("Generale", 12);
  strcpy(m.now.voice.detail, "Richiesta inviata. Attendo il server vocale...");
  step(); assert(shows("Connessione"));
  m.now.voice.state = VoiceConnectionState::Connected;
  member(77, "Filiberto", 12, 0, "abc");
  step(); step(); assert(shows("Voce connessa") && shows("Generale / Gli Amici del Bar"));
  shot("4-chiamata");

  // Volume of one person, from the list.
  press(&Input::down);  // Filiberto (self): nothing to regulate
  press(&Input::x); assert(shows("lo regola chi ti ascolta"));
  press(&Input::down); press(&Input::x);
  assert(shows("Volume utente") && shows("Giulia"));
  for (int i = 0; i < 6; ++i) press(&Input::right);
  assert(fabs(fake.volumes[2ll << 22] - 1.3f) < 0.001f && shows("130%"));
  shot("5-volume");
  press(&Input::down); press(&Input::a); assert(fake.volumes[2ll << 22] == 0);
  press(&Input::a); assert(fabs(fake.volumes[2ll << 22] - 1.3f) < 0.001f);
  // Nothing behind the popup can be reached; B returns to the same person.
  for (int i = 0; i < 5; ++i) press(&Input::down);
  press(&Input::b); assert(!shows("Volume utente"));
  press(&Input::a); assert(shows("Volume utente")); press(&Input::b);
  assert(fake.take().empty());

  // To the tiles and the controls.
  press(&Input::right); press(&Input::a);
  const bool popup = shows("Volume utente") || shows("lo regola chi");
  assert(popup); press(&Input::b);
  for (int i = 0; i < 4; ++i) press(&Input::down);
  fake.take();
  for (int i = 0; i < 4; ++i) press(&Input::left);
  // Muting: speaking again while deafened gives the sound back.
  press(&Input::y); assert(fake.take() == "mode 10;");
  press(&Input::y); assert(fake.take() == "mode 00;");
  press(&Input::minus); assert(fake.take() == "leave;");

  // Touch: hang up, gear, sliders, close.
  tap(332 + 0, 0); fake.take();
  tap(content_right_gear_x, content_gear_y); assert(shows("VOLUME DI USCITA"));
  shot("6-impostazioni");
  { const auto was = fake.log; fake.log.clear(); m.now.options = {true, true, true};
    tap(1000, 485); assert(fake.take() == "options 011;"); step(); tap(1000, 537); assert(fake.take() == "options 001;"); step(); tap(1000, 485); assert(fake.take() == "options 101;");
    tap(1000, 589); assert(fake.take() == "options 100;"); tap(1000, 589); assert(fake.take() == "options 101;"); fake.log = was; }
  { Input i; i.touching = true; i.tx = 900; i.ty = 156; step(i); i.tx = 1000; step(i); step(); }
  assert(fake.take().find("output") != std::string::npos);
  // Every switch can be reached with the buttons too.
  for (int i = 0; i < 5; ++i) press(&Input::down);
  press(&Input::a); assert(fake.take() == "options 100;"); press(&Input::a); assert(fake.take() == "options 101;");
  press(&Input::up); press(&Input::a); assert(fake.take() == "options 111;"); press(&Input::up); press(&Input::a); assert(fake.take() == "options 011;"); press(&Input::a); fake.take();
  for (int i = 0; i < 5; ++i) press(&Input::up);
  press(&Input::a);
  assert(fake.take() == "signout;" && !shows("VOLUME DI USCITA"));
  tap(content_right_gear_x, content_gear_y); assert(shows("VOLUME DI USCITA"));
  press(&Input::b); assert(!shows("VOLUME DI USCITA")); fake.take();

  // Live.
  tap(200, 632); 
  assert(fake.take() == "live 1;");
  m.now.live.state = IPCStruct::GoLiveState::Live; strcpy(m.now.live.detail, "In diretta");
  step(); step(); assert(shows("Ferma la diretta") && shows("Sei in diretta"));
  tap(200, 632); assert(fake.take() == "live 0;");

  // Many people: the list and the tiles scroll, the focus stays on screen.
  for (int i = 0; i < 40; ++i) member((100ll + i) << 22, ("Persona " + std::to_string(i)).c_str(), 12, i % 7 ? 0 : Flag::Speaking, i % 2 ? "abc" : "missing");
  step(); shot("7-affollata");
  tap(200, 130); fake.take();
  for (int i = 0; i < 60; ++i) { press(&Input::down); }
  for (int i = 0; i < 60; ++i) { press(&Input::up); }
  { Input i; i.touching = true; i.tx = 200; for (int y = 500; y > 100; y -= 20) { i.ty = y; step(i); } step(); }
  assert(fake.take().empty());  // a drag is not a tap

  // Another server while in a call, then back at a new call.
  press(&Input::r); assert(fake.take() == "server 1001;");
  m.channels_loaded = false; step(); step();
  m.server = 0; press(&Input::down); press(&Input::left); press(&Input::a);

  // Text channels: read, scroll, write.
  m.server = 1000; m.now.members.size = 0;
  const auto call_us = [&](int64_t server, int64_t channel, uint32_t count) { auto &b = m.now.badges; b.items[b.size++] = {server, channel, count}; };
  m.channels = {channel("Canali testuali", 80, 4), channel("generale", 81, 0), channel("annunci", 82, 5), channel("Canali vocali", 91, 4), channel("Generale", 12)};
  m.channels_loaded = true;
  tap(36, 100); step(); step(); fake.take();
  // Red numbers: on the channel, its server and the private chats.
  assert(!shows("3|"));
  call_us(1000, 81, 3); call_us(1001, 5, 120); call_us(-1, 501, 7); call_us(0, 9, 5); step(); step();
  assert(shows("3|") && shows("99+|") && shows("7|") && !shows("5|")); shot("13-numeri-rossi");
  tap(200, 108); step(); assert(!shows("3|") && shows("99+|"));  // open = read
  assert(fake.take() == "chat 81;" && shows("# ") == false && shows("A  Scrivi un messaggio in #generale"));
  shot("9-chat-caricamento");
  fake.conversation(); step(); step();
  assert(shows("Ieri") && shows("Marco") && shows("(modificato)") && shows("Giulia ha fissato"));
  step(); fake.take();
  m.chat.at_start = true; m.chat.loading_older = false; step(); assert(shows("Inizio della conversazione"));
  shot("10-chat");
  m.chat.loading_older = false;
  // Cancelled: nothing leaves. Confirmed: it is sent at once, without spaces around.
  fake.cancelled = true; press(&Input::a); assert(fake.take().empty());
  fake.cancelled = false; fake.typed = "  Ciao a tutti \n"; press(&Input::a);
  assert(fake.take() == "send 81 Ciao a tutti;");
  // It did not leave: back in the box, with the reason.
  ++m.chat.failed; m.chat.error = "Non hai il permesso di scrivere qui.";
  step(); step(); assert(shows("Ciao a tutti") && shows("Non hai il permesso"));
  shot("11-chat-errore");
  m.chat.error.clear();
  fake.typed = "ok"; press(&Input::x); assert(fake.take() == "send 81 ok;");
  // Many messages: the last is in sight, going up asks for the older ones.
  m.chat.at_start = false; fake.lines.clear();
  for (int i = 0; i < 60; ++i) fake.line(i, (i / 4) << 22 | 1, "Persona", "Messaggio numero " + std::to_string(i));
  fake.publish(); step(); step();
  assert(shows("Messaggio numero 59|") && !shows("Messaggio numero 1|") && fake.take().empty());
  // Something new arrives: still at the end.
  fake.line(61, 5, "Persona", "Appena arrivato"); fake.publish(); step(); step(); assert(shows("Appena arrivato"));
  for (int i = 0; i < 12; ++i) press(&Input::up);
  assert(!shows("Appena arrivato"));
  // While reading above, a new one does not move the page.
  const std::string reading = canvas.words;
  fake.line(62, 5, "Persona", "Un altro"); fake.publish(); step(); step(); assert(canvas.words == reading);
  for (int i = 0; i < 60; ++i) press(&Input::up);
  assert(shows("Messaggio numero 0|") && fake.take() == "older;" && shows("Carico i messaggi"));
  // Older ones arrive above: what was on screen stays.
  { auto old = fake.lines; fake.lines.clear(); for (int i = 0; i < 30; ++i) fake.line(i - 100, 9, "Prima", "Vecchio " + std::to_string(i));
    fake.lines.insert(fake.lines.end(), old.begin(), old.end()); }
  m.chat.loading_older = false; fake.publish(); step(); step();
  assert(shows("Messaggio numero 0|") && shows("Vecchio 29|") && !shows("Vecchio 5|"));
  for (int i = 0; i < 120; ++i) press(&Input::down);
  assert(shows("Un altro")); fake.take();
  { Input i; i.touching = true; i.tx = 700; for (int y = 200; y < 600; y += 20) { i.ty = y; step(i); } step(); step(); }
  assert(!shows("Un altro") && fake.take().empty());
  // B goes back to the list, the chat stays; a voice channel closes it.
  press(&Input::b); press(&Input::down); press(&Input::down); press(&Input::down);
  press(&Input::a); assert(fake.take() == "chat 0;" && !shows("Messaggio numero"));
  // Private chats.
  m.server = 0; tap(36, 36); assert(fake.take() == "server -1;");
  { auto d = channel("Marco", 501, 1); d.serverId = -1; d.userId = 1 << 22; strcpy(d.icon, "abc"); auto g = channel("Torneo, Giulia", 502, 3); g.serverId = -1; m.channels = {d, g}; }
  step(); step(); assert(shows("Messaggi diretti") && shows("Torneo") && shows("7|")); shot("14-numeri-diretti");
  tap(200, 78); step(); assert(fake.take() == "chat 501;"); fake.conversation(); step(); step();
  assert(shows("@Marco")); shot("12-messaggi-diretti");
  press(&Input::b); press(&Input::left); press(&Input::r); assert(fake.take().find("server 1000;") != std::string::npos);

  // Someone leaves while the popup is open; the list becomes empty.
  m.now.members.size = 0; m.now.voice.state = VoiceConnectionState::Failed;
  strcpy(m.now.voice.detail, "Connessione di rete vocale interrotta."); m.channels.clear(); m.channels_loaded = true;
  step(); step(); assert(shows("Voce scollegata") && shows("Qui non ci sono canali"));
  shot("8-errore");
  m.servers.clear(); step(); step();

  Input quit; quit.plus = true; assert(!step(quit));
  puts("Discord view: focus, touch, call, volume and account tests passed");
}
'''
checks = checks.replace("content_right_gear_x", "315").replace("content_gear_y", "690")


def write_widths(path):
    from PIL import ImageFont
    lines = []
    for index, file in FONTS.items():
        font = ImageFont.truetype(str(file), 200)
        lines += [f"{index} {cp} {font.getlength(chr(cp)) / 200}" for cp in [*range(32, 383), 8217]]
    path.write_text("\n".join(lines))


def render(commands, target):
    from PIL import Image, ImageDraw, ImageFont
    names = (ROOT / "ui/src/icon_names.inc").read_text().replace("\n", "").split(",")
    sys.path.insert(0, str(ROOT / "ui/tools"))
    import make_icons
    z = 2
    image = Image.new("RGB", (1280 * z, 720 * z))
    clip = [0, 0, 1280 * z, 720 * z]
    fonts = {}

    def paste(color, mask, x, y):
        full = Image.new("L", image.size, 0)
        full.paste(mask, (round(x), round(y)))
        window = Image.new("L", image.size, 0)
        box = tuple(max(0, v) for v in clip)
        if box[2] > box[0] and box[3] > box[1]:
            window.paste(full.crop(box), box[:2])
        window = window.point(lambda v: v * color[3] // 255)
        image.paste(tuple(color[:3]), (0, 0), window)

    def rounded(w, h, r):
        mask = Image.new("L", (max(1, round(w)), max(1, round(h))), 0)
        r = min(r, w / 2, h / 2)
        ImageDraw.Draw(mask).rounded_rectangle([0, 0, mask.width - 1, mask.height - 1], r, fill=255)
        return mask

    for line in commands.read_text(encoding="utf-8").splitlines():
        kind, rest = line[0], line[2:]
        if kind == "T":
            x, y, size, r, g, b, a, font, text = rest.split(" ", 8)
            key = (int(font), int(size))
            face = fonts.setdefault(key, ImageFont.truetype(str(FONTS[key[0]]), key[1] * z))
            ascent, _ = face.getmetrics()
            mask = Image.new("L", (round(face.getlength(text)) + 8, key[1] * z * 2), 0)
            ImageDraw.Draw(mask).text((0, 0), text, font=face, fill=255)
            paste([int(r), int(g), int(b), int(a)], mask, float(x) * z, float(y) * z)
            continue
        v = [float(n) for n in rest.split()]
        if kind == "F":
            paste([int(n) for n in v[4:8]], rounded(v[2] * z, v[3] * z, v[8] * z), v[0] * z, v[1] * z)
        elif kind == "I":
            icon = make_icons.ICONS[names[int(v[0])]]().image.resize((max(1, round(v[3] * z)), max(1, round(v[4] * z))), Image.BOX)
            paste([int(n) for n in v[5:9]], icon, v[1] * z, v[2] * z)
        elif kind == "P":
            seed = int(v[0]) // 7 + int(v[0]) // (1 << 22) * 5
            color = [90 + seed * 53 % 130, 90 + seed * 97 % 130, 90 + seed * 31 % 130, 255]
            paste(color, rounded(v[3] * z, v[4] * z, v[5] * z), v[1] * z, v[2] * z)
        elif kind == "C":
            clip[:] = [round(v[0] * z), round(v[1] * z), round((v[0] + v[2]) * z), round((v[1] + v[3]) * z)]
    image.resize((1280, 720), Image.LANCZOS).save(target)


pictures = Path(sys.argv[sys.argv.index("--png") + 1]) if "--png" in sys.argv else None
with tempfile.TemporaryDirectory(prefix="swiscord-view-") as temp:
    temp = Path(temp)
    table = temp / "widths.txt"
    try:
        write_widths(table)
    except ImportError:
        table = ""
    cpp = temp / "view_test.cpp"
    cpp.write_text(harness + checks, encoding="utf-8")
    binary = temp / "view_test"
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "ui/src"), str(cpp),
        str(ROOT / "ui/src/view.cpp"), str(ROOT / "ui/src/qr_code.cpp"), str(ROOT / "ui/src/pixels.cpp"), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"),
        "-o", str(binary),
    ], check=True)
    result = subprocess.run([str(binary), str(table)] + ([str(temp)] if pictures else []))
    if pictures:
        pictures.mkdir(parents=True, exist_ok=True)
        from concurrent.futures import ThreadPoolExecutor
        scenes = [p for p in sorted(temp.glob("*.txt")) if p.name[0].isdigit()]
        with ThreadPoolExecutor() as pool:
            list(pool.map(lambda p: render(p, pictures / (p.stem + ".png")), scenes))
    result.check_returncode()
