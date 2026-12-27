#!/usr/bin/env python3
"""Text chat of the background module: messages, requests, hidden channels, pictures.

Run with: python3 tests/test_chat.py
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

source = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <swiscord/chat_feed.hpp>
#include <swiscord/picture_store.hpp>
namespace Flag = IPCStruct::ChatFlag;

std::string message(int64_t id, const std::string &text, const std::string &more = "", int type = 0, const char *channel = "7") {
  return R"({"id":")" + std::to_string(id) + R"(","channel_id":")" + channel + R"(","type":)" + std::to_string(type) +
         R"(,"content":")" + text + R"(","author":{"id":"5","username":"marco_92","global_name":"Marco","avatar":"abc"})" + more + "}";
}
std::string list(int from, int count) {  // newest first
  std::string out = "[";
  for (int i = 0; i < count; ++i) out += (i ? "," : "") + message(from - i, "m" + std::to_string(from - i));
  return out + "]";
}
std::string event(const char *type, const std::string &data) { return std::string(R"({"t":")") + type + R"(","s":3,"op":0,"d":)" + data + "}"; }

std::string read(const std::string &text, const std::string &more = "", int type = 0) {
  ChatFeed feed;
  assert(feed.load("[" + message(1, text, more, type) + "]", 77) == 1);
  return feed.messages().at(0).text;
}

struct Asked { std::string authorization, method, path, body; };
std::vector<Asked> asked;
std::deque<ChatService::Reply> answers;
std::function<void()> meanwhile;
int64_t now_ms = 1000000;

int main() {
  Language::use("it");
  // What a message looks like.
  assert(read("ciao **a** ~~tutti~~") == "ciao a tutti");
  assert(read("<@77> <@!77> <@9> <@&3> <#4>", R"(,"mentions":[{"id":"77","username":"fra","global_name":null}])") == "@fra @fra @utente @ruolo #canale");
  assert(read("<:bello:123> <a:balla:9> 3 < 4 > 2 <t") == ":bello: :balla: 3 < 4 > 2 <t");
  assert(read("||segreto|| fine") == "[spoiler] fine");
  assert(read("😂 è 👍🏽 ❤️ 🇮🇹 🦄") == ":joy: è :thumbsup: :heart: IT :emoji:");
  assert(read("", R"(,"attachments":[{"filename":"a.png","content_type":"image/png"},{"filename":"b.zip"}])") == "[Immagine] a.png\n[File] b.zip");
  assert(read("guarda", R"(,"embeds":[{"title":"Titolo"}],"sticker_items":[{"name":"Gatto"}])") == "guarda\n[Adesivo] Gatto\n[Link] Titolo");
  assert(read("") == "[Contenuto non visibile qui]");
  assert(read("", "", 7) == "è entrato nel server.");
  assert(read("", R"(,"message_snapshots":[{"message":{"content":"altrove"}}])") == "[Inoltrato] altrove");
  // Pictures: shown as they are, except in the notices over the game.
  {
    using Kind = IPCStruct::PictureKind;
    const auto see = [](const std::string &more, const std::string &text = "") { ChatFeed feed; assert(feed.load("[" + message(1, text, more) + "]", 77) == 1); return feed; };
    const auto media = [](const char *name, int w, int h, const std::string &link, const std::string &more = "") {
      return "{\"filename\":\"" + std::string(name) + "\",\"width\":" + std::to_string(w) + ",\"height\":" + std::to_string(h) + ",\"proxy_url\":\"" + link + "\"" + more + "}"; };
    const std::string good = "https://media.discordapp.net/attachments/1/2/a.png?ex=1&is=2&hm=3&", outside = "https://images-ext-1.discordapp.net/external/x/https/e.it/a.png", image = ",\"content_type\":\"image/png\"";
    auto feed = see(",\"attachments\":[" + media("a.png", 1280, 720, good, image) + "]");
    const auto &m = feed.messages()[0];
    assert(!m.text[0] && m.picture_count == 1 && m.pictures[0].width == 1280 && m.pictures[0].height == 720 && m.pictures[0].kind == Kind::Still);
    assert(feed.picture(1, 0) == good && feed.picture(1, 1).empty() && feed.picture(2, 0).empty());
    // A notice, or the message it answers to: words only.
    rapidjson::Document raw; const std::string text = message(1, "", ",\"attachments\":[" + media("a.png", 1280, 720, good, image) + "]"); raw.Parse(text.c_str());
    IPCStruct::ChatMessage plain{}; assert(ChatFeed::parse(raw, 77, plain) && !strcmp(plain.text, "[Immagine] a.png") && plain.picture_count == 0);
    // A video keeps its line, a GIF moves elsewhere, a spoiler stays hidden.
    feed = see(",\"attachments\":[" + media("v.mp4", 640, 360, good, ",\"content_type\":\"video/mp4\"") + "," + media("g.gif", 9, 9, good, ",\"content_type\":\"image/gif\"") + "," + media("SPOILER_s.png", 9, 9, good, image) + "," + media("t.png", 9, 9, good, image + ",\"flags\":8") + "]", "ecco");
    assert(!strcmp(feed.messages()[0].text, "ecco\n[Video] v.mp4\n[Immagine] SPOILER_s.png\n[Immagine] t.png") && feed.messages()[0].picture_count == 2 && feed.messages()[0].pictures[0].kind == Kind::Video && feed.messages()[0].pictures[1].kind == Kind::Moving);
    // Ten at most, as Discord sends them, the others are named. Very large ones do not overflow.
    std::string many; for (int i = 0; i < 12; ++i) many += (i ? "," : "") + media(("p" + std::to_string(i)).c_str(), 100000, 50000, good, image);
    feed = see(",\"attachments\":[" + many + "]"); assert(feed.messages()[0].picture_count == 10 && !strcmp(feed.messages()[0].text, "[Immagine] p10\n[Immagine] p11") && feed.messages()[0].pictures[9].width == 16384 && feed.messages()[0].pictures[9].height == 8192 && feed.picture(1, 9) == good && feed.picture(1, 10).empty());
    // Only from Discord's servers, whatever the message says.
    for (const std::string bad : {"http://media.discordapp.net/a", "https://media.discordapp.net.evil.it/a", "https://evil.it/media.discordapp.net/", "https://evil.it#.discordapp.net/a", "https://a@evil.it:1/.discordapp.net/", "https://u:p@media.discordapp.net/a", "https://.discordapp.net", "https://media.discordapp.net/a b", "https://media.discordapp.net/a\\r\\nX: y", "", "https://media.discordapp.net/"}) {
      const std::string link = bad == "https://media.discordapp.net/" ? bad + std::string(1100, 'x') : bad;
      feed = see(",\"attachments\":[" + media("a.png", 10, 10, link, image) + "]"); assert(feed.messages()[0].picture_count == 0 && !strcmp(feed.messages()[0].text, "[Immagine] a.png") && feed.picture(1, 0).empty()); }
    feed = see(",\"attachments\":[{\"filename\":\"a.png\",\"content_type\":\"image/png\",\"proxy_url\":\"" + good + "\"}," + media("b.png", -5, 10, good, image) + "]"); assert(feed.messages()[0].picture_count == 0);
    // Previews of addresses: the address alone disappears, with other words it stays.
    const auto embed = [&](const char *type, const char *part, int w, int h) { return std::string(",\"embeds\":[{\"type\":\"") + type + "\",\"url\":\"https://e.it/x\",\"title\":\"Titolo\",\"" + part + "\":" + media("", w, h, outside) + "}]"; };
    feed = see(embed("gifv", "thumbnail", 498, 280), "https://e.it/x"); assert(!feed.messages()[0].text[0] && feed.messages()[0].picture_count == 1 && feed.messages()[0].pictures[0].kind == Kind::Moving && feed.picture(1, 0) == outside);
    feed = see(embed("image", "thumbnail", 498, 280), "guarda https://e.it/x"); assert(!strcmp(feed.messages()[0].text, "guarda https://e.it/x") && feed.messages()[0].picture_count == 1);
    feed = see(embed("video", "thumbnail", 1280, 720), "https://e.it/x"); assert(!strcmp(feed.messages()[0].text, "https://e.it/x\n[Link] Titolo") && feed.messages()[0].pictures[0].kind == Kind::Video);
    feed = see(embed("rich", "thumbnail", 512, 256), ""); assert(!strcmp(feed.messages()[0].text, "[Link] Titolo") && feed.messages()[0].pictures[0].width == 80 && feed.messages()[0].pictures[0].height == 40);
    feed = see(embed("rich", "image", 512, 256), ""); assert(feed.messages()[0].pictures[0].width == 512);
    // Forwarded, then changed, then deleted: the addresses follow.
    feed = see(",\"message_snapshots\":[{\"message\":{\"content\":\"altrove\",\"attachments\":[" + media("a.png", 8, 8, good, image) + "]}}]"); assert(!strcmp(feed.messages()[0].text, "[Inoltrato] altrove") && feed.picture(1, 0) == good);
    rapidjson::Document edited; const std::string later = message(1, "senza"); edited.Parse(later.c_str()); assert(feed.edit(edited, 77) && feed.messages()[0].picture_count == 0 && feed.picture(1, 0).empty());
    assert(feed.add(raw, 77) && feed.picture(1, 0) == good && feed.remove(1) && feed.picture(1, 0).empty());
    // A long chat keeps only the addresses of the messages it has.
    for (int i = 1; i <= 150; ++i) { rapidjson::Document one; const std::string body = message(i, "", ",\"attachments\":[" + media("a.png", 8, 8, good, image) + "]"); one.Parse(body.c_str()); feed.add(one, 77); }
    assert(feed.messages().size() == 100 && feed.picture(150, 0) == good && feed.picture(51, 0) == good && feed.picture(50, 0).empty() && feed.picture(1, 0).empty());
    feed.clear(); assert(feed.picture(150, 0).empty());
  }
  std::string accents; for (int i = 0; i < 900; ++i) accents += "è";
  const std::string cut = read(accents);
  assert(cut.size() < 1200 && cut.substr(cut.size() - 3) == "..." && (cut.size() - 3) % 2 == 0);
  {
    ChatFeed feed;
    feed.load("[" + message(9, "si", R"(,"mentions":[{"id":"77"}],"edited_timestamp":"x","referenced_message":{"content":"prima\nriga","author":{"id":"6","username":"giulia"}})", 19) + "]", 77);
    const auto &m = feed.messages()[0];
    assert(!strcmp(m.reply, "giulia: prima riga") && m.flags == (Flag::Mention | Flag::Edited));
    assert(!strcmp(m.author.name, "Marco") && !strcmp(m.author.avatar, "abc"));
    assert(feed.load("{\"message\":\"no\"}", 77) == -1 && feed.load("[{}, 3, null, []]", 77) == 4 && feed.messages().size() == 1);
    assert(feed.load("[{\"id\":\"3\"", 77) == -1);
  }
  assert(IPCStruct::chat_time(175928847299117063ll) == 1462015105);  // Discord's own example

  // The service: one request at a time, never while holding its lock.
  ChatService chat([](const std::string &a, const char *method, const std::string &path, const std::string &body) {
    asked.push_back({a, method, path, body});
    if (meanwhile) { auto f = meanwhile; meanwhile = nullptr; f(); }
    assert(!answers.empty());
    auto reply = answers.front(); answers.pop_front();
    return reply;
  }, [] { return now_ms; });
  auto page = std::make_unique<IPCStruct::ChatPage>();
  auto look = [&](uint32_t version = 0, uint32_t offset = 0) -> IPCStruct::ChatPage & { chat.fill({version, offset}, *page); return *page; };
  assert(!chat.step() && !chat.active());
  chat.open("segreto", 77, 7);
  assert(chat.active() && !look().loaded);
  // An event while the list is on its way is not lost nor duplicated.
  answers.push_back({200, list(100, 30)});
  assert(chat.step() && asked.back().path == "channels/7/messages?limit=30" && asked.back().authorization == "segreto" && asked.back().method == "GET");
  assert(look().loaded && page->total == 30 && page->size == 20 && page->items[0].id == 71 && !page->at_start);
  const uint32_t version = page->version;
  assert(look(0, 20).size == 10 && page->items[9].id == 100);
  assert(look(version).size == 0 && page->version == version);
  assert(!chat.step());

  // Live events, only of this channel.
  assert(chat.gateway(event("MESSAGE_CREATE", message(101, "nuovo"))) && look().total == 31);
  assert(chat.gateway(event("MESSAGE_CREATE", message(102, "altrove", "", 0, "8"))) && look().total == 31);
  assert(chat.gateway(event("MESSAGE_CREATE", message(103, "parla del canale \\\"7\\\"", "", 0, "8"))) && look().total == 31);
  assert(chat.gateway(event("MESSAGE_UPDATE", message(101, "corretto"))));
  assert(chat.gateway(event("MESSAGE_UPDATE", R"({"id":"101","channel_id":"7","embeds":[]})")));  // without author: ignored
  assert(!strcmp(look(0, 20).items[10].text, "corretto"));
  assert(chat.gateway(event("MESSAGE_UPDATE", message(5, "vecchissimo"))) && look().total == 31);
  assert(chat.gateway(event("MESSAGE_DELETE", R"({"id":"101","channel_id":"7"})")) && look().total == 30);
  assert(chat.gateway(event("MESSAGE_DELETE_BULK", R"({"ids":["99","100"],"channel_id":"7"})")) && look().total == 28);
  assert(!chat.gateway(event("GUILD_UPDATE", R"({"name":"MESSAGE_CREATE"})")) && !chat.gateway("{"));
  assert(!ChatService::wants("VOICE_STATE_UPDATE") && ChatService::wants("MESSAGE_CREATE"));

  // Older ones, once, up to the beginning.
  chat.older(); chat.older(); assert(look().loading_older);
  answers.push_back({200, list(70, 30)}); assert(chat.step() && asked.back().path == "channels/7/messages?limit=30&before=71");
  assert(!look().loading_older && page->total == 58 && page->items[0].id == 41 && !page->at_start);
  chat.older(); answers.push_back({200, list(40, 4)}); chat.step();
  assert(look().at_start && page->total == 62);
  chat.older(); assert(!chat.step());

  // Sending: JSON escaping, the answer is shown, refusals are explained.
  chat.send(7, "ciao \"tu\"\nè 😀"); chat.send(8, "altrove"); chat.send(7, "");
  assert(look().sending);
  answers.push_back({200, message(200, "ciao")}); chat.step();
  assert(asked.back().method == "POST" && asked.back().path == "channels/7/messages" && asked.back().body == "{\"content\":\"ciao \\\"tu\\\"\\nè 😀\"}");
  assert(look().sent == 1 && !page->sending && page->total == 63);
  assert(chat.gateway(event("MESSAGE_CREATE", message(200, "ciao"))) && look().total == 63);  // the same one
  chat.send(7, "a"); chat.send(7, "b");
  answers.push_back({403, "{}"}); chat.step();
  assert(look().failed == 1 && !page->sending && strstr(page->error, "permesso di scrivere"));
  assert(!chat.step());  // never tried again by itself
  chat.send(7, "c"); assert(!look().error[0]);
  answers.push_back({429, "{}", 2500}); chat.step();
  const size_t count = asked.size();
  assert(!chat.step()); now_ms += 2400; assert(!chat.step() && asked.size() == count && look().sending);
  now_ms += 200; answers.push_back({200, message(201, "c")}); chat.step(); assert(look().sent == 2 && !page->sending);
  chat.send(7, "robot?"); answers.push_back({400, R"({"captcha_key":["x"]})"}); chat.step(); assert(strstr(look().error, "telefono"));

  // What the Gateway missed is asked now and then, more often if it is needed.
  now_ms += 21000; look();
  answers.push_back({200, list(202, 1)}); assert(chat.step() && asked.back().path == "channels/7/messages?limit=30&after=201");
  now_ms += 5100; look(); answers.push_back({200, "[]"}); assert(chat.step()); 
  now_ms += 5100; look(); assert(!chat.step());

  // Nobody looks: no traffic, no events. Coming back everything is read again,
  // and what was deleted meanwhile disappears.
  now_ms += 60000; assert(!chat.step() && !chat.active());
  look(); assert(chat.active());
  answers.push_back({200, "[" + message(202, "x") + "," + message(200, "y") + "]"}); assert(chat.step() && asked.back().path == "channels/7/messages?limit=30");
  { bool found = false; for (uint32_t o = 0; o < look().total; o += 20) for (uint32_t i = 0; i < look(0, o).size; ++i) found |= page->items[i].id == 201; assert(!found); }

  // Another channel while the answer is on its way: it is not mixed.
  chat.refresh(); meanwhile = [&] { chat.open("segreto", 77, 9); };
  answers.push_back({200, list(300, 30)}); chat.step(); assert(look().channelId == 9 && page->total == 0 && !page->loaded);
  // No permission: said once, not asked for ever. The network: tried again.
  answers.push_back({403, "{}"}); chat.step(); assert(strstr(look().error, "leggere") && !page->loaded);
  now_ms += 8000; look(); assert(!chat.step());
  chat.open("segreto", 77, 10); answers.push_back({0, ""}); chat.step(); assert(look().error[0]);
  assert(!chat.step()); now_ms += 5100; answers.push_back({200, "[]"}); assert(chat.step() && look().loaded && !page->error[0] && page->at_start);

  // Written and closed at once: it still leaves, for its own channel.
  chat.send(10, "ultimo"); chat.close(); assert(!chat.active());
  answers.push_back({200, message(400, "ultimo")}); assert(chat.step() && asked.back().path == "channels/10/messages" && asked.back().method == "POST");
  assert(!chat.step());
  // Signing out forgets the key and what was waiting.
  chat.open("segreto", 77, 10); chat.send(10, "mai"); chat.forget(); assert(!chat.step());
  // Another account writes while the last message of the first one is leaving: each has its own answer.
  { std::vector<std::string> lost; chat.onLost([&](const std::string &reason) { lost.push_back(reason); chat.refresh(); });  // nothing is locked
    chat.open("uno", 77, 10); chat.send(10, "vecchio"); const uint32_t sent = look().sent; answers = {{200, message(401, "vecchio")}};
    meanwhile = [&] { chat.forget(); chat.open("due", 78, 12); chat.send(12, "nuovo"); }; assert(chat.step() && look().sending && page->total == 0 && page->sent == sent);
    answers = {{200, message(402, "nuovo", "", 0, "12")}}; assert(chat.step() && asked.back().authorization == "due" && asked.back().path == "channels/12/messages" && asked.back().body == R"({"content":"nuovo"})");
    assert(!look().sending && page->sent == sent + 1 && lost.empty());
    // One that does not leave: on screen it is read there, otherwise somebody else has to say it.
    const uint32_t failed = page->failed; chat.send(12, "perso"); look(); answers = {{0, ""}}; chat.step(); assert(look().failed == failed + 1 && page->error[0] && lost.empty());
    chat.send(12, "perso"); now_ms += 2500; answers = {{0, ""}}; chat.step(); assert(lost.size() == 1 && strstr(lost[0].c_str(), "non inviato"));
    chat.send(12, "perso"); chat.close(); answers = {{403, "{}"}}; chat.step(); assert(lost.size() == 2 && strstr(lost[1].c_str(), "permesso di scrivere"));
    chat.open("due", 78, 12); chat.send(12, "perso"); chat.open("due", 78, 13); const uint32_t others = look().failed; answers = {{0, ""}}; chat.step(); assert(lost.size() == 2 && look().failed == others + 1 && !page->error[0] && !page->sending);
    chat.onLost(nullptr); }

  // Never more than a hundred, whatever happens.
  chat.open("k", 77, 11); answers.push_back({200, list(1000, 30)}); chat.step();
  for (int i = 1001; i < 1500; ++i) { chat.gateway(event("MESSAGE_CREATE", message(i, "x", "", 0, "11"))); assert(look().total <= 100); }
  assert(look(0, 80).items[19].id == 1499);
  // Far behind: no invisible hole between old and new messages.
  chat.refresh(); answers.push_back({200, list(9000, 30)}); chat.step(); assert(look().total == 30);

  // Hidden channels, as in Discord's documentation: everyone, roles, person.
  const std::string rules = R"([
    {"id":"1","permission_overwrites":[]},
    {"id":"2","permission_overwrites":[{"id":"50","type":0,"allow":"0","deny":"1024"}]},
    {"permission_overwrites":[{"id":"50","allow":"0","deny":"1024"},{"id":"60","allow":"1024","deny":"0"}],"id":"3"},
    {"id":"4","permission_overwrites":[{"id":"50","allow":"0","deny":"1024"},{"id":"61","allow":"1024","deny":"0"}],"available_tags":[{"id":"99"}]},
    {"id":"5","permission_overwrites":[{"id":"60","allow":"1024","deny":"0"},{"id":"77","allow":"0","deny":"1024"}]},
    {"id":"6","permission_overwrites":[{"id":"60","allow":"0","deny":"2048"}]}])";
  using V = std::vector<int64_t>;
  assert((ChannelAccess::hidden(rules, 50, 77, {60}, 1024) == V{2, 4, 5}));
  assert((ChannelAccess::hidden(rules, 50, 77, {60}, 0) == V{1, 2, 4, 5, 6}));
  assert(ChannelAccess::hidden(rules, 50, 77, {60}, 8).empty() && ChannelAccess::hidden("[{", 50, 77, {}, 0).empty());
  assert(ChannelAccess::restricted(rules) && !ChannelAccess::restricted(R"([{"id":"1","permission_overwrites":[{"id":"50","allow":"0","deny":"2048"}]}])"));
  V roles; assert(ChannelAccess::roles(R"({"roles":["60","61"],"user":{}})", roles) && roles.size() == 2 && !ChannelAccess::roles("{}", roles));
  auto may = ChannelAccess::permissions(R"([{"id":"50","owner":false,"permissions":"2251799813685247"},{"id":"51","owner":true,"permissions":"0"},{"id":"52"}])");
  assert(may.size() == 2 && may[50] == 2251799813685247ull && may[51] == 8);

  // Private chats, last used first.
  std::vector<IPCStruct::DiscordChannel> direct;
  assert(parse_direct_messages(R"([{"id":"10","type":1,"last_message_id":"500","recipients":[{"id":"5","username":"marco","global_name":"Marco","avatar":"abc"}]},
    {"id":"11","type":3,"last_message_id":"900","name":null,"icon":"../x","recipients":[{"id":"5","username":"a"},{"id":"6","username":"b"}]},
    {"id":"12","type":1,"last_message_id":null,"recipients":[]},{"id":"13","type":2}])", direct, 100));
  assert(direct.size() == 3 && direct[0].id == 11 && !strcmp(direct[0].name, "a, b") && !direct[0].icon[0]);
  assert(direct[1].userId == 5 && !strcmp(direct[1].icon, "abc") && direct[1].serverId == IPCStruct::direct_messages);
  assert(!parse_direct_messages("{}", direct, 100) && direct.size() == 3);

  // In a list text comes before voice, and what cannot be opened is left out.
  std::vector<IPCStruct::DiscordChannel> all;
  assert(DiscordLists::parse(R"([{"id":"1","name":"v","type":2,"position":0},{"id":"2","name":"t","type":0,"position":9},{"id":"3","name":"n","type":5,"position":4},{"id":"4","type":15},{"id":"5","type":13}])", all, 10, 50));
  DiscordLists::sort_channels(all);
  assert(all.size() == 3 && all[0].id == 3 && all[1].id == 2 && all[2].id == 1);

  // A screenshot: Discord says where, it goes there, and then the message.
  {
    asked.clear(); answers.clear();
    std::vector<std::string> taken; std::deque<int> results; size_t size = 654321;
    ChatService with([](const std::string &a, const char *method, const std::string &path, const std::string &body) {
      asked.push_back({a, method, path, body}); if (meanwhile) { auto f = meanwhile; meanwhile = nullptr; f(); }
      assert(!answers.empty()); auto reply = answers.front(); answers.pop_front(); return reply; }, [] { return now_ms; },
      {[&](const std::string &id) { assert(id == "foto"); return size; }, [](const std::string &) { return std::string("screenshot.jpg"); },
       [&](const std::string &address, const std::string &id) { taken.push_back(address + "|" + id); assert(!results.empty()); const int status = results.front(); results.pop_front(); return ChatService::Reply{status}; }});
    auto state = [&]() -> IPCStruct::ChatPage & { with.fill({0, 0}, *page); return *page; };
    const std::string where = R"({"attachments":[{"id":"0","upload_url":"https://up.example/a?key=1","upload_filename":"abc/screenshot.jpg"}]})";
    with.open("segreto", 77, 7); answers.push_back({200, "[]"}); with.step(); asked.clear();
    with.send(7, "", "foto"); assert(state().sending); answers.push_back({200, where}); assert(with.step());
    assert(asked.size() == 1 && asked[0].method == "POST" && asked[0].path == "channels/7/attachments" && asked[0].body == R"({"files":[{"id":"0","filename":"screenshot.jpg","file_size":654321}]})" && taken.empty());
    results = {200}; assert(with.step() && asked.size() == 1 && taken.size() == 1 && taken[0] == "https://up.example/a?key=1|foto" && state().sending);
    answers.push_back({200, message(500, "")}); assert(with.step());
    assert(asked[1].path == "channels/7/messages" && asked[1].body == R"({"content":"","attachments":[{"id":"0","filename":"screenshot.jpg","uploaded_filename":"abc/screenshot.jpg"}]})");
    assert(state().sent == 1 && !page->sending && page->total == 1 && !page->error[0] && !with.step());
    // With words, and Discord asking to wait each time: nothing is done twice.
    with.send(7, "guarda", "foto"); answers = {{429, "", 1500}}; with.step(); assert(!with.step()); now_ms += 1600; answers = {{200, where}}; results = {200}; with.step(); with.step();
    answers = {{429, "", 1500}}; with.step(); now_ms += 1600; answers = {{200, message(501, "guarda")}}; with.step(); assert(taken.size() == 2 && state().sent == 2 && asked.back().body.find(R"("content":"guarda")") != std::string::npos);
    // The network goes away: once more from the beginning, then it is said.
    with.send(7, "", "foto"); answers = {{200, where}, {200, where}}; results = {0, 503}; with.step(); with.step(); assert(!with.step() && state().sending); now_ms += 1100; with.step(); with.step();
    assert(answers.empty() && results.empty() && state().failed == 1 && !page->sending && strstr(page->error, "Screenshot non inviato")); assert(!with.step());
    // It may not be sent here, it is gone, the answer is something else: no other request.
    with.send(7, "", "foto"); answers = {{403, "{}"}}; with.step(); assert(state().failed == 2 && strstr(page->error, "immagini"));
    with.send(7, "", "foto"); size = 0; assert(with.step() && state().failed == 3 && strstr(page->error, "non c'è più") && answers.empty()); size = 5;
    for (const char *bad : {"", "{}", R"({"attachments":[]})", R"({"attachments":[{"upload_url":"http://up.example/","upload_filename":"a"}]})", R"({"attachments":[{"upload_url":"https://up.example/"}]})", R"({"attachments":[3]})"}) {
      const uint32_t failed = state().failed; with.send(7, "", "foto"); answers = {{200, bad}}; with.step(); assert(state().failed == failed + 1 && page->error[0] && !page->sending); }
    // Closed while it leaves: it arrives in its own chat. Another account: it stays here.
    with.send(7, "", "foto"); with.close(); answers = {{200, where}, {200, message(502, "")}}; results = {200}; with.step(); with.step(); with.step(); assert(asked.back().path == "channels/7/messages" && answers.empty());
    with.open("segreto", 77, 7); answers = {{200, "[]"}}; with.step(); with.send(7, "", "foto"); answers = {{200, where}}; meanwhile = [&] { with.forget(); }; assert(with.step() && !with.step() && taken.size() == 5);
    // Without an album nobody can send one.
    ChatService none([](const std::string &, const char *, const std::string &, const std::string &) { return ChatService::Reply{200, "[]"}; }, [] { return now_ms; });
    none.open("a", 1, 7); none.step(); none.send(7, "", "foto"); none.step(); none.fill({0, 0}, *page); assert(page->failed == 1 && page->error[0]);
  }

  // Pictures: within their space, the ones not used go first.
  PictureStore store(100000);
  std::vector<uint8_t> data(30000, 1), out(IPCStruct::max_picture_bytes);
  for (uint8_t i = 0; i < 3; ++i) { data[0] = i; store.save(std::string(1, 'a' + i), data.data(), data.size()); }
  assert(store.load("a", out.data(), out.size()) == 30000 && out[0] == 0);
  store.save("d", data.data(), data.size());
  assert(store.count() == 3 && store.bytes() == 90000 && !store.load("b", out.data(), out.size()) && store.load("a", out.data(), out.size()));
  store.save("a", data.data(), 10); assert(store.bytes() == 60010 && store.load("a", out.data(), out.size()) == 10);
  assert(!store.load("c", out.data(), 100));
  store.save("big", data.data(), IPCStruct::max_picture_bytes + 1); store.save("", data.data(), 5); store.save("z", data.data(), 0);
  assert(store.count() == 3);
  puts("Chat: messages, requests, permissions and pictures tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-chat-") as temp:
    temp = Path(temp)
    cpp, binary = temp / "chat_test.cpp", temp / "chat_test"
    cpp.write_text(source, encoding="utf-8")
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
