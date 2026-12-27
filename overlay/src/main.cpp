#include <malloc.h>
#include <switch.h>

#include <atomic>
#include <cstring>
#include <exception>

#include <common/careful.hpp>
#include <common/ipc_client.hpp>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <common/panel_buttons.hpp>
#include <controls.hpp>
#include <fonts.hpp>
#include <pictures.hpp>
#include <screen_layout.hpp>
#include <session.hpp>
#include <view.hpp>

#include "console.hpp"

extern "C" {
void __libnx_init_time(void);
extern u64 __nx_vi_layer_id;  // the layer that viCreateLayer opens
}

// Discord over the game. Ultrahand opens it from its list or with the buttons
// written in /config/ultrahand/overlays.ini. It always ends when it is closed:
// Ultrahand comes back and listens to the buttons again.

namespace Logger {
std::string_view log_name = "swiscord-overlay";
}

namespace {
using Discord::seconds;

// The game stays visible above and below. A height that is a multiple of 128
// wastes no memory: two pictures of the panel take 2.2 of the 6 MB we have.
constexpr int panel_width = 448, panel_height = 640;
constexpr int panel_top = (720 - panel_height) / 2;
constexpr float corner = 18;
constexpr double open_time = 0.22, close_time = 0.16;

// The left side of the screen, above everything else.
class Screen {
 public:
  bool open() {
    Result rc = viInitialize(ViServiceType_Manager);
    if (R_FAILED(rc)) return failed("viInitialize", rc);
    _vi = true;
    if (R_FAILED(rc = viOpenDefaultDisplay(&_display)))
      return failed("viOpenDefaultDisplay", rc);
    if (R_FAILED(rc = viCreateManagedLayer(&_display,
                                           static_cast<ViLayerFlags>(0), 0,
                                           &__nx_vi_layer_id)))
      return failed("viCreateManagedLayer", rc);
    if (R_FAILED(rc = viCreateLayer(&_display, &_layer)))
      return failed("viCreateLayer", rc);
    _has_layer = true;
    viSetLayerScalingMode(&_layer, ViScalingMode_PreserveAspectRatio);
    s32 top = 0;
    if (R_SUCCEEDED(viGetZOrderCountMax(&_display, &top)) && top > 0)
      viSetLayerZ(&_layer, top);
    // The layer is placed on a 1920x1080 screen.
    viSetLayerSize(&_layer, panel_width * 3 / 2, panel_height * 3 / 2);
    viSetLayerPosition(&_layer, 0, panel_top * 1.5f);
    if (R_FAILED(rc = nwindowCreateFromLayer(&_window, &_layer)))
      return failed("nwindowCreateFromLayer", rc);
    _has_window = true;
    if (R_FAILED(rc = framebufferCreate(&_buffer, &_window, panel_width,
                                        panel_height, PIXEL_FORMAT_RGBA_8888,
                                        2)))
      return failed("framebufferCreate", rc);
    _has_buffer = true;
    return true;
  }

  ~Screen() {
    if (_has_buffer) framebufferClose(&_buffer);
    if (_has_window) nwindowClose(&_window);
    if (_has_layer) {
      ViLayer copy = _layer;  // viCloseLayer wipes it
      viCloseLayer(&_layer);
      viDestroyManagedLayer(&copy);
    }
    if (_vi) viExit();
  }

  uint32_t *begin(u32 *stride = nullptr) {
    return static_cast<uint32_t *>(framebufferBegin(&_buffer, stride));
  }
  void end() { framebufferEnd(&_buffer); }

 private:
  ViDisplay _display{};
  ViLayer _layer{};
  NWindow _window{};
  Framebuffer _buffer{};
  bool _vi = false, _has_layer = false, _has_window = false,
       _has_buffer = false;

  static bool failed(const char *what, Result rc) {
    Logger::write("%s: 0x%x\n", what, rc);
    return false;
  }
};

// Whatever happens while it is open, the game gets its buttons back.
class Buttons {
 public:
  explicit Buttons(IPCClient &module) : _module(module) {
    _module.holdButtons(true);  // it does the same if we disappear
    panel_takes_buttons(true);
  }
  ~Buttons() {
    giveBack();
    _module.holdButtons(false);
  }
  void giveBack() {
    if (_ours) panel_takes_buttons(false);
    _ours = false;
  }

 private:
  IPCClient &_module;
  bool _ours = true;
};

void panel() {
  const double started = seconds();
  const size_t heap = Console::more_memory(0x200000);
  // The whole screen first: it is the largest piece of memory.
  Screen screen;
  if (!screen.open()) return;

  // Until the panel is on screen the card is not touched: while the game loads
  // it is busy and everything would wait for it.
  Logger::quiet = true;
  u64 combos[2] = {};

  Event home{}, sleep{};
  const bool has_home =
      R_SUCCEEDED(hidsysAcquireHomeButtonEventHandle(&home, false));
  const bool has_sleep =
      R_SUCCEEDED(hidsysAcquireSleepButtonEventHandle(&sleep, false));
  if (has_home) eventClear(&home);
  if (has_sleep) eventClear(&sleep);

  // Icons and pictures come from different servers, and a connection that was
  // just closed keeps its part for a moment: 104 KB are enough for five.
  const bool roomy = heap > envGetHeapOverrideSize();
  const SocketInitConfig network = {
      .tcp_tx_buf_size = 0x1000,
      .tcp_rx_buf_size = 0x4000,
      .tcp_tx_buf_max_size = 0x1000,
      .tcp_rx_buf_max_size = 0x4000,
      .udp_tx_buf_size = 0x800,
      .udp_rx_buf_size = 0x1000,
      .sb_efficiency = roomy ? 4u : 2u,
      .num_bsd_sessions = 2,
  };
  bool online = false, ready = false;

  // Before the buttons: whatever happens here, the console must still listen.
  const auto module = std::make_shared<IPCClient>();
  Buttons buttons(*module);
  // An error closes the panel, and nothing else.
  careful("Panel", [&] {
    std::atomic<bool> can_download{false};
    std::unique_ptr<Discord::Pictures> pictures;
    // Pictures are the only thing that grows: this much, and in any case they
    // stop before memory ends.
    const size_t most_pictures = (roomy ? 1536 : 480) * 1024;
    bool room = true;
    size_t most_used = 0;

    Discord::CanvasSoft canvas(
        panel_width, panel_height,
        [&](const Discord::Picture &picture) {
          return pictures ? pictures->get(picture) : nullptr;
        },
        [&](const Discord::Photo &photo) {
          return pictures ? pictures->get(photo) : nullptr;
        });
    Discord::add_fonts(canvas);

    // Large objects stay out of the small stack given by the loader.
    auto session = std::make_unique<Discord::Session>(module);
    auto view =
        std::make_unique<Discord::View>(canvas, *session, panel_width,
                                        panel_height);
    auto model = std::make_unique<Discord::Model>();
    std::unique_ptr<ScreenLayout> layout;

    // Those already seen come from the module at once, the others need the
    // network, which is ready a moment later.
    pictures = std::make_unique<Discord::Pictures>(
        1, 64, 52, most_pictures,
        Discord::PictureShelf{
            [module, &can_download](const std::string &key, std::string &data) {
              const bool found = module->loadPicture(key, data);
              while (!found && !can_download) svcSleepThread(20000000);
              return found;
            },
            [module](const std::string &key, const std::string &data) {
              module->savePicture(key, data);
            },
            [module](int64_t message, int index) {
              return module->getChatPicture(message, index);
            }});
    // Two bytes each, next to the icons and to the small one it comes from.
    view->setLargestPhoto(roomy ? 400 * 1024 : 160 * 1024);
    // Leaving halfway: nobody must wait for a network that will not come.
    struct Release {
      std::atomic<bool> &wait;
      ~Release() { wait = true; }
    } const release{can_download};

    Discord::Pad pad;
    Discord::Controls controls;
    bool open = true, armed = false, logged = false;
    bool was_touching = false, was_active = false;
    int frames = 3;  // still to draw
    uint32_t seen_pictures = 0;
    double last_frame = 0;
    double opened = 0;  // when it began to appear
    double drawn_in = 0, drawn_total = 0, slowest = 0;
    int drawn_times = 0;
    int priority = 0x2E;
    u64 held = 0;

    // hidden goes from 1, all outside, to 0. Returns false to close.
    const auto draw = [&](const Discord::Input &in, double now, double hidden) {
      double start = seconds();
      pictures->frame(room);
      canvas.begin(static_cast<int>(panel_width * hidden + 0.5));
      const bool go_on = view->frame(in, *model, now);
      if (!go_on) view->frame({}, *model, now);
      drawn_in = seconds() - start;
      if (canvas.finish(corner)) {
        u32 stride = 0;
        uint32_t *pixels = screen.begin(&stride);
        if (!layout)
          layout = std::make_unique<ScreenLayout>(panel_width, panel_height,
                                                  stride);
        start = seconds();
        canvas.paint(pixels, layout->column.data(), layout->row.data());
        drawn_in += seconds() - start;
        screen.end();
        drawn_total += drawn_in;
        ++drawn_times;
        slowest = std::max(slowest, drawn_in);
      }
      return go_on;
    };
    bool slide_out = true;

    while (open) {
      const double now = seconds();
      if ((has_home && R_SUCCEEDED(eventWait(&home, 0))) ||
          (has_sleep && R_SUCCEEDED(eventWait(&sleep, 0)))) {
        slide_out = false;
        break;
      }

      const bool opening = opened == 0 || now - opened < open_time;
      if (!opening && !ready) {  // it stands still: now the slow things
        ready = true;
        Logger::quiet = false;
        combos[0] =
            Console::read_combo("sdmc:/config/ultrahand/overlays.ini", "swiscord.ovl");
        combos[1] =
            Console::read_combo("sdmc:/config/ultrahand/config.ini", "ultrahand");
        const Result rc = socketInitialize(&network);
        online = R_SUCCEEDED(rc);
        can_download = true;  // or fail at once
        if (!online) Logger::write("socketInitialize: 0x%x\n", rc);
        frames = 1;
      }

      pad.scan();
      u64 pressed = pad.pressed();
      held = pad.held();
      // The buttons that opened the panel are not for the panel.
      if (!armed) {
        armed = held == 0;
        pressed = held = 0;
      }
      bool combo = false;
      for (const u64 keys : combos)
        combo = combo || (keys && (held & keys) == keys && (pressed & keys));
      if (combo) break;
      controls.buttons(pressed, held, now);
      if (armed) controls.stick(pad.right().x, pad.right().y);
      const HidTouchState *finger = pad.finger();
      if (finger) {
        const int x = static_cast<int>(finger->x);
        const int y = static_cast<int>(finger->y) - panel_top;
        if (!was_touching && (x >= panel_width || y < 0 || y >= panel_height))
          break;  // the game
        controls.touch(true, static_cast<float>(x), static_cast<float>(y));
      } else {
        controls.touch(false);
      }

      const uint32_t arrived = pictures ? pictures->arrived() : 0;
      if (session->refresh(*model) || arrived != seen_pictures)
        frames = std::max(frames, 1);
      seen_pictures = arrived;
      const bool active = controls.active();
      if (active || was_active) frames = 3;  // the focus settles afterwards
      if (view->animating() || opening) frames = std::max(frames, 2);
      was_active = active;
      was_touching = finger != nullptr;

      // The network of the console runs on this same processor, and not before
      // us: in a call or a stream only the time that nobody else wants is ours.
      using Live = IPCStruct::GoLiveState;
      using Voice = IPCStruct::VoiceConnectionState;
      const auto live = model->now.live.state;
      const bool streaming = live != Live::Off && live != Live::Failed;
      const int wanted =
          !opening && (streaming || model->now.voice.state == Voice::Connected)
              ? 0x3B
              : 0x2E;
      if (wanted != priority) {
        priority = wanted;
        const Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, wanted);
        if (R_FAILED(rc)) Logger::write("Priority 0x%x: 0x%x\n", wanted, rc);
      }
      const double pause = opening ? 0.012 : streaming ? 0.033 : 0.015;
      if (frames == 0 || now - last_frame < pause) {
        svcSleepThread(opening ? 2000000 : 8000000);
        continue;
      }
      --frames;
      last_frame = now;

      const struct mallinfo memory = mallinfo();
      const size_t used = static_cast<size_t>(memory.uordblks);
      most_used = std::max(most_used, used);
      room = heap == 0 || used + 450 * 1024 < heap;
      // Fast at first, then it settles.
      const double left =
          opened == 0 ? 1 : std::max(0., 1 - (now - opened) / open_time);
      open = draw(controls.input(), now, left * left * left);
      if (opened == 0) opened = seconds();
      controls.done();

      if (!logged && now - opened > 5) {
        logged = true;
        Logger::write(
            "Panel: %zu of %zu KB used, visible after %d ms, %u pictures\n",
            used / 1024, heap / 1024,
            static_cast<int>((opened - started) * 1000), seen_pictures);
      }
    }
    Logger::quiet = false;
    can_download = true;
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2E);
    Logger::write("Panel: %d frames, %.1f ms each, slowest %.1f ms, at most "
                  "%zu KB\n",
                  drawn_times, drawn_total * 1000 / std::max(drawn_times, 1),
                  slowest * 1000, most_used / 1024);
    const std::string report = pictures->report();
    if (!report.empty()) Logger::write("%s\n", report.c_str());

    const double closing = seconds();
    for (double now = closing; slide_out && now - closing < close_time;
         now = seconds()) {
      const double part = (now - closing) / close_time;
      draw({}, now, part * part);
      svcSleepThread(2000000);
    }

    // Gone at once, also if a download takes a moment to stop.
    u32 stride = 0;
    if (uint32_t *pixels = screen.begin(&stride)) {
      std::memset(pixels, 0, static_cast<size_t>(stride) * panel_height);
      screen.end();
    }

    // The buttons still held must not reach the game or open Ultrahand.
    for (int i = 0; i < 40 && held; ++i) {
      svcSleepThread(16000000);
      pad.scan();
      held = pad.held();
    }
    // Now, and not when the last download has stopped: on a slow network the
    // game would stay without them for seconds.
    buttons.giveBack();
  });
  if (online) socketExit();
  if (has_home) eventClose(&home);
  if (has_sleep) eventClose(&sleep);
  Logger::write("Panel closed\n");
}
}  // namespace

int main(int argc, char *argv[]) {
  // The background service shares this processor and must always go first: its
  // threads, voice and stream included, are between 0x28 and 0x2D.
  svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2E);
  smInitialize();  // names are resolved through it at every download
  // Secure connections also want today's date, or every certificate looks not
  // valid yet, and random numbers, which mbedtls does not report as missing.
  const Result random = csrngInitialize();
  if (R_FAILED(random)) Logger::write("csrngInitialize: 0x%x\n", random);
  Language::fromConsole();
  const Result clock = timeInitialize();
  if (R_SUCCEEDED(clock))
    __libnx_init_time();
  else
    Logger::write("timeInitialize: 0x%x\n", clock);
  // The last resort, for what nobody foresaw: the module opens Ultrahand again.
  std::set_terminate([] {
    std::set_terminate(std::abort);
    panel_takes_buttons(false);
    Logger::write("Panel: stopped by an error\n");
    diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen));
  });
  panel();
  if (R_SUCCEEDED(clock)) timeExit();
  if (R_SUCCEEDED(random)) csrngExit();
  smExit();
  return 0;
}
