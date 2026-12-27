#include "app.hpp"

#include <malloc.h>
#include <switch.h>

#include <algorithm>
#include <common/logger.hpp>

#include "controls.hpp"
#include "fonts.hpp"
#include "pictures.hpp"
#include "screen_layout.hpp"
#include "session.hpp"
#include "view.hpp"

namespace Discord {
namespace {
constexpr int width = 1280, height = 720;
}  // namespace

// Drawn by the processor, and only when something changes: it starts at once
// and, while nobody touches it, it leaves the console alone.
void run(std::shared_ptr<IPCClient> module) {
  const double started = seconds();
  Framebuffer buffer{};
  const Result rc = framebufferCreate(&buffer, nwindowGetDefault(), width,
                                      height, PIXEL_FORMAT_RGBA_8888, 2);
  if (R_FAILED(rc)) {
    Logger::write("framebufferCreate: 0x%x\n", rc);
    return;
  }

  Pictures pictures(
      3, 128, 128, 20 * 1024 * 1024,
      {[module](const std::string &key, std::string &data) {
         return module->loadPicture(key, data);
       },
       [module](const std::string &key, const std::string &data) {
         module->savePicture(key, data);
       },
       [module](int64_t message, int index) {
         return module->getChatPicture(message, index);
       }});
  CanvasSoft canvas(
      width, height,
      [&](const Picture &picture) { return pictures.get(picture); },
      [&](const Photo &photo) { return pictures.get(photo); },
      1024 * 1024);
  add_fonts(canvas);
  Session session(std::move(module));
  View view(canvas, session);
  Model model;
  Pad pad;
  Controls controls;
  std::unique_ptr<ScreenLayout> layout;

  bool open = true, logged = false, was_active = false;
  int frames = 2;  // still to draw
  uint32_t seen_pictures = 0;
  double slowest = 0, visible = 0;
  while (open && appletMainLoop()) {
    const double now = seconds();
    pad.scan();
    controls.buttons(pad.pressed(), pad.held(), now);
    controls.stick(pad.right().x, pad.right().y);
    if (const auto *finger = pad.finger())
      controls.touch(true, static_cast<float>(finger->x),
                     static_cast<float>(finger->y));
    else
      controls.touch(false);

    const uint32_t arrived = pictures.arrived();
    if (session.refresh(model) || arrived != seen_pictures)
      frames = std::max(frames, 1);
    seen_pictures = arrived;
    const bool active = controls.active();
    if (active || was_active) frames = 3;  // the focus settles afterwards
    was_active = active;
    if (view.animating()) frames = std::max(frames, 1);
    if (frames == 0) {
      svcSleepThread(8000000);
      continue;
    }
    --frames;

    double start = seconds();
    pictures.frame();
    canvas.begin();
    open = view.frame(controls.input(), model, now);
    double spent = seconds() - start;
    if (canvas.finish()) {
      u32 stride = 0;
      auto *pixels = static_cast<uint32_t *>(framebufferBegin(&buffer, &stride));
      if (!layout) layout = std::make_unique<ScreenLayout>(width, height, stride);
      start = seconds();
      canvas.paint(pixels, layout->column.data(), layout->row.data());
      spent += seconds() - start;
      framebufferEnd(&buffer);
    } else {
      svcSleepThread(8000000);
    }
    slowest = std::max(slowest, spent);
    controls.done();
    if (visible == 0) visible = seconds() - started;
    if (!logged && now - started > 10) {
      logged = true;
      Logger::write("App: visible after %d ms, slowest frame %d ms, %zu KB\n",
                    static_cast<int>(visible * 1000),
                    static_cast<int>(slowest * 1000),
                    static_cast<size_t>(mallinfo().uordblks) / 1024);
    }
    // The HOME menu waits for the answer of the eShop: if we just close it
    // does not get one and crashes (2162-0002). Let it close us instead, as
    // with the HOME button. Until then we stay here.
    if (!open) {
      open = true;
      const Result home = appletPerformSystemButtonPressingIfInFocus(
          AppletSystemButtonType_HomeButtonShortPressing);
      Logger::write("Back to the HOME menu: 0x%x\n", home);
    }
  }
  framebufferClose(&buffer);
  const std::string report = pictures.report();
  if (!report.empty()) Logger::write("%s\n", report.c_str());
  Logger::write("App closed\n");
}

}  // namespace Discord
