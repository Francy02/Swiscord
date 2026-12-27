#include <switch.h>

#include <atomic>
#include <common/careful.hpp>
#include <common/crash_log.hpp>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <common/loop_thread.hpp>
#include <common/panel_buttons.hpp>
#include <exception>
#include <swiscord/discord_session.hpp>
#include <swiscord/media_cryptor.hpp>
#include <swiscord/swiscord_client.hpp>
#include <swiscord/notice_service.hpp>
#include <swiscord/phone_sign_in.hpp>
#include <swiscord/picture_store.hpp>

#include "console_album.hpp"
#include "ipc_server.hpp"
#include "module_memory.hpp"
#include "pictures.hpp"
#include "ultrahand_line.hpp"

extern "C" {
u32 __nx_applet_type = AppletType_None;

void userAppInit(void) {
  // Seems like every thread on the switch needs to sleep for a little
  // or it will block the entire console
  // Specifically in Kosmos Toolbox's case, you need to wait about 0.2 sec
  // or it won't let you turn it on/off the sysmodule after a few tries
  svcSleepThread(2e+8L);

  Result rc = smInitialize();
  if (R_FAILED(rc)) {
    fatalThrow(rc);
  }

  SocketInitConfig sockConf = {
      .tcp_tx_buf_size = 0x2000,
      .tcp_rx_buf_size = 0x2000,
      .tcp_tx_buf_max_size = 0x8000,
      .tcp_rx_buf_max_size = 0x8000,

      .udp_tx_buf_size = 0x10000,
      .udp_rx_buf_size = 0xA500,

      .sb_efficiency = 4,

      // A blocked receive keeps a session: voice and Go Live take one each, so
      // the default of 3 leaves a single one for all the traffic.
      .num_bsd_sessions = 8,
  };
  rc = socketInitialize(&sockConf);
  if (R_FAILED(rc)) {
    sockConf.num_bsd_sessions = 0;  // library default
    rc = socketInitialize(&sockConf);
  }
  if (R_FAILED(rc)) {
    fatalThrow(rc);
  }

  rc = csrngInitialize();
  if (R_FAILED(rc)) {
    fatalThrow(rc);
  }

  rc = audoutInitialize();
  if (R_FAILED(rc)) {
    fatalThrow(rc);
  }

  rc = audinInitialize();
  if (R_FAILED(rc)) {
    fatalThrow(rc);
  }

}

// This program never ends by itself: whoever comes here gave up.
void userAppExit(void) {
  Logger::quiet = false;
  Logger::write("Closing services\n");
  CrashLog::trail(reinterpret_cast<u64>(__builtin_frame_address(0)));
  Logger::flush();
  audinExit();
  audoutExit();
  csrngExit();
  socketExit();
  smExit();
}

}

namespace Logger {
std::string_view log_name = "swiscord-sys";
}

// Runs in the chat's own thread, with the same headers as every other request.
static ChatService::Reply chat_request(const std::string &authorization,
                                       const char *method,
                                       const std::string &path,
                                       const std::string &body) {
  const bool post = !std::strcmp(method, "POST");
  std::vector<SleepyDiscord::HeaderPair> header;
  if (!authorization.empty())
    header.push_back({"Authorization", authorization});
  if (authorization.compare(0, 4, "Bot ") == 0)
    header.push_back({"User-Agent", "DiscordBot (Swiscord, 1.0)"});
  if (post) header.push_back({"Content-Type", "application/json"});
  DiscordSession session;
  session.setUrl("https://discord.com/api/v9/" + path);
  session.setHeader(header);
  if (post) session.setBody(&body);
  Logger::quiet = true;
  auto response =
      session.request(post ? SleepyDiscord::Post : SleepyDiscord::Get);
  Logger::quiet = false;
  ChatService::Reply reply;
  reply.status = static_cast<int>(response.statusCode);
  if (reply.status == 429)
    reply.retry_ms = static_cast<int>(
        std::strtod(response.header["retry-after"].c_str(), nullptr) * 1000);
  // Never what was written, by us or by others.
  if (reply.status < 200 || reply.status >= 300)
    Logger::write("Chat %s: HTTP %d\n", method, reply.status);
  reply.text = std::move(response.text);
  return reply;
}

// A screenshot goes straight from the microSD to the place that Discord said.
// slowly: the game is being streamed, which needs the network more.
static ChatService::Reply send_screenshot(const std::string &address,
                                          AlbumPicture picture, bool slowly) {
  const size_t size = picture.size();
  const u64 start = armGetSystemTick();
  const std::vector<SleepyDiscord::HeaderPair> header = {
      {"Content-Type", "image/jpeg"}};
  DiscordSession session;
  session.setUrl(address);
  session.setPicture(64 * 1024);  // the answer, and nothing in the log
  session.setHeader(header);
  session.setFile(size, [&](unsigned char *out, size_t space) {
    if (slowly) svcSleepThread(60000000);  // 270 KB a second at most
    return picture.read(out, space);
  });
  Logger::quiet = true;
  const auto response = session.request(SleepyDiscord::Put);
  Logger::quiet = false;
  Logger::write("Screenshot: %zu KB in %llu ms, HTTP %d\n", size / 1024,
                armTicksToNs(armGetSystemTick() - start) / 1000000,
                static_cast<int>(response.statusCode));
  ChatService::Reply reply;
  reply.status = static_cast<int>(response.statusCode);
  return reply;
}

// For the day the panel stops all of a sudden.
static PanelGuard::Console panel_rescue() {
  static constexpr u64 loader = 0x420000000007E51A;
  PanelGuard::Console console;
  console.give_buttons = [] {
    Result rc = hidsysInitialize();
    if (R_SUCCEEDED(rc)) {
      if (R_SUCCEEDED(rc = pmdmntInitialize())) {
        panel_takes_buttons(false);
        pmdmntExit();
      }
      hidsysExit();
    }
    Logger::write("The panel stopped by itself: buttons back to the game 0x%x\n",
                  rc);
  };
  console.loader_runs = [] {
    // Two of them would disturb each other: if unsure, it is there.
    if (R_FAILED(pmdmntInitialize())) return true;
    u64 process = 0;
    const bool found = R_SUCCEEDED(pmdmntGetProcessId(&process, loader));
    pmdmntExit();
    return found;
  };
  console.start_loader = [] {
    Result rc = pmshellInitialize();
    if (R_SUCCEEDED(rc)) {
      const NcmProgramLocation place{loader, NcmStorageId_None, {}};
      u64 process = 0;
      rc = pmshellLaunchProgram(0, &place, &process);
      pmshellExit();
    }
    Logger::write("Ultrahand started again: 0x%x\n", rc);
  };
  console.milliseconds = [] { return armTicksToNs(armGetSystemTick()) / 1000000; };
  return console;
}

// Our icon, small, in a corner of the picture: it tells where the notice comes
// from. As the first button of the panel, white on dark: alone it would not be
// seen on a light picture.
static const Discord::Pixels &notice_mark() {
  static const Discord::Pixels mark = [] {
    Discord::Pixels icon;
    icon.size = 50;
    icon.rgba.resize(50 * 50 * 4);
    FILE *file =
        fopen("/config/ultrahand/assets/notifications/swiscord.rgba", "rb");
    const bool good = file && fread(icon.rgba.data(), 1, icon.rgba.size(),
                                    file) == icon.rgba.size();
    if (file) fclose(file);
    if (!good) return Discord::Pixels{};
    return Discord::on_disc(Discord::resize(icon, 16), 24, 49, 51, 56);
  }();
  return mark;
}

// The title and, on the right, the time on the console. Where people say
// "4:42 PM" Ultrahand does it by itself.
static bool notice_time(std::string &title) {
  u64 now = 0;
  TimeCalendarTime calendar;
  TimeCalendarAdditionalInfo more;
  if (!Language::hours24() ||
      R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock, &now)) ||
      R_FAILED(timeToCalendarTimeWithMyRule(now, &calendar, &more)))
    return false;
  const std::string time = Language::clock(calendar.hour, calendar.minute);

  std::string line, config(8192, '\0');
  FILE *file = fopen("/config/ultrahand/config.ini", "rb");
  config.resize(file ? fread(&config[0], 1, config.size(), file) : 0);
  if (file) fclose(file);
  // The fonts are the console's own: only while we measure.
  const Result rc = plInitialize(PlServiceType_User);
  if (R_FAILED(rc)) {
    Logger::write("Notice time: no fonts, 0x%x\n", rc);
  } else {
    Discord::UltrahandLine letters;
    std::vector<PlSharedFontType> order{PlSharedFontType_NintendoExt};
    const std::string language = Language::current();
    if (language == "zh-Hans")
      order.push_back(PlSharedFontType_ChineseSimplified);
    else if (language == "zh-Hant")
      order.push_back(PlSharedFontType_ChineseTraditional);
    else if (language == "ko")
      order.push_back(PlSharedFontType_KO);
    order.insert(order.end(),
                 {PlSharedFontType_Standard, PlSharedFontType_ChineseSimplified,
                  PlSharedFontType_ChineseTraditional, PlSharedFontType_KO});
    for (const auto type : order) {
      PlFontData font;
      if (R_SUCCEEDED(plGetSharedFontByType(&font, type)))
        letters.addFont(font.address, type == PlSharedFontType_Standard);
    }
    line = letters.spread(title, time, Discord::UltrahandLine::room(config));
    plExit();
  }
  title = line.empty() ? title + " \u00B7 " + time : line;
  return true;
}

// The picture of a person, round and as large as Ultrahand wants it.
static std::string notice_face(PictureStore &pictures, int64_t user,
                               const std::string &avatar) {
  const std::string key = std::to_string(user) + "/" + avatar;
  std::string data(IPCStruct::max_picture_bytes, '\0');
  size_t size = 0;
  for (const char *kept : {"/64", "/128"})  // from the panel, from the app
    if (!size)
      size = pictures.load(key + kept, reinterpret_cast<uint8_t *>(&data[0]),
                           data.size());
  data.resize(size);
  if (data.empty()) {
    Logger::quiet = true;
    DiscordSession session;
    session.setUrl("https://cdn.discordapp.com/avatars/" + key + ".png?size=64");
    auto response = session.request(SleepyDiscord::Get);
    Logger::quiet = false;
    if (response.statusCode != 200) {
      Logger::write("Notice picture: HTTP %d\n", response.statusCode);
      return "";
    }
    data = std::move(response.text);
    if (pictures.bytes() < 1024 * 1024)
      pictures.save(key + "/64", reinterpret_cast<const uint8_t *>(data.data()),
                    data.size());
  }
  Discord::Pixels image = Discord::decode_png(data);
  if (image.rgba.empty()) return "";
  if (image.size != 50) image = Discord::resize(image, 50);
  Discord::round_corners(image, 25);
  if (notice_mark().size) Discord::stamp(image, notice_mark(), 2);
  return std::string(image.rgba.begin(), image.rgba.end());
}

int main() {
  Logger::later = true;
  ModuleMemory::watch_this_stack();
  std::set_terminate([] {
    Logger::quiet = false;
    try {
      if (const auto error = std::current_exception())
        std::rethrow_exception(error);
    } catch (const std::exception &error) {
      Logger::write("Stopped by an error that nobody handled: %s\n",
                    error.what());
      std::abort();
    } catch (...) {
    }
    Logger::write("Stopped by an error that nobody handled\n");
    std::abort();
  });
  {
    Logger::write("Starting new client (build %s %s)\n", __DATE__, __TIME__);
    Logger::write("Swiscord %s: voice gateway=8 DAVE=1 encryption=%s\n",
                  SWISCORD_VERSION,
                  swiscord_hardware_encryption() ? "hardware" : "software");
    Language::fromConsole();
    const u32 hos = hosversionGet();
    Logger::write("Firmware %u.%u.%u\n", HOSVER_MAJOR(hos), HOSVER_MINOR(hos),
                  HOSVER_MICRO(hos));
    // Both end up empty when the console is turned off.
    Album album(ConsoleAlbum::find);
    std::atomic<bool> streaming{false};
    ChatService chat(
        chat_request, [] { return NetworkWatch::clock(); },
        {[&](const std::string &id) { return album.open(id).size(); },
         Album::file_name,
         [&](const std::string &address, const std::string &id) {
           return send_screenshot(address, album.open(id), streaming);
         }});
    GifSearch gifs(chat_request, [] { return NetworkWatch::clock(); });
    PictureStore pictures(1536 * 1024);
    NoticeService notices(
        chat_request, [] { return NetworkWatch::clock(); },
        [&pictures](int64_t user, const std::string &avatar) {
          return notice_face(pictures, user, avatar);
        },
        chat, "/config/ultrahand/notifications/",
        "/config/ultrahand/assets/notifications/",
        [] { return armGetSystemTick(); }, notice_time);
    PrivateCalls calls(chat_request, [] { return NetworkWatch::clock(); });
    SwiscordClient client;
    client.setChat(&chat);
    client.setCalls(&calls);
    client.setNotices(&notices);
    client.loadSettings(std::make_unique<SwiscordSettings>());
    std::mutex client_mutex;
    chat.onLost([&](const std::string &reason) {
      std::scoped_lock lock(client_mutex);
      client.messageLost(reason);
    });
    PhoneSignIn phone(
        open_phone_line, exchange_phone_ticket,
        [&](const std::string &token, std::string &error) {
          std::scoped_lock lock(client_mutex);
          if (client.tokenAvailable()) return true;  // typed in the meantime
          bool has2fa = false;
          if (!client.setLoginCredentials(token, "", &has2fa, &error))
            return false;
          client.startConnection();
          return true;
        },
        [] { return armTicksToNs(armGetSystemTick()) / 1000000; });
    IPCServer ipc_server(client, client_mutex, chat, pictures, album, gifs,
                         phone, panel_rescue());
    // After voice, the stream and the panel.
    LoopThread<ChatService *> chat_thread(
        &chat,
        [&notices, &phone, &calls, &gifs, written = u64(0),
         pictures_seen = uint32_t(0)](ChatService *service) mutable {
          const u64 now = armTicksToNs(armGetSystemTick()) / 1000000000;
          if (now >= written + 10) {
            if (now / 60 != written / 60) {
              ModuleMemory::report();
              const auto &seen = ChatFeed::seen_pictures;
              if (seen.shown != pictures_seen) {
                pictures_seen = seen.shown;
                Logger::write(
                    "Pictures in messages: %u, as text: %u over the limit, %u "
                    "hidden, %u without size, %u elsewhere\n",
                    pictures_seen, seen.too_many.load(), seen.hidden.load(),
                    seen.no_size.load(), seen.elsewhere.load());
              }
            }
            written = now;
            Logger::flush();
          }
          bool busy = false;
          const bool good = careful("Chat step", [&] {
            phone.step();
            busy = calls.step();  // somebody is waiting for the other to answer
            busy = notices.step() || busy;  // waiting for a picture at most
            busy = gifs.step() || busy;     // somebody is looking at them
            busy = service->step() || busy;
          });
          Logger::quiet = false;
          if (!good)
            svcSleepThread(1000000000);
          else if (!busy)
            svcSleepThread(100000000);
        },
        0x20000, true, 0x2F);
    chat_thread.start();

    while (true) {
      const bool good = careful("Step", [&] {
        std::scoped_lock lock(client_mutex);
        client.tick();
        streaming = client.streaming();
      });
      svcSleepThread(good ? 20000000 : 1000000000);
    }
  }
  return 0;
}
