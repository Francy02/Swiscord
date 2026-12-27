#include <common/panel_buttons.hpp>

#include <switch.h>

namespace {
// hid:sys 503, EnableAppletToGetInput: the library only knows the form for the
// program that calls it.
void allow_buttons(u64 process, bool allow) {
  const struct {
    u8 allow;
    u8 padding[7];
    u64 process;
  } in = {allow, {}, process};
  serviceDispatchIn(hidsysGetServiceSession(), 503, in);
}
}  // namespace

void panel_takes_buttons(bool take) {
  u64 process = 0;
  // The HOME menu and the other system screens, then the game.
  for (u64 program = 0x0100000000001000; program < 0x0100000000001020;
       ++program)
    if (R_SUCCEEDED(pmdmntGetProcessId(&process, program)) && process)
      allow_buttons(process, !take);
  if (R_SUCCEEDED(pmdmntGetApplicationProcessId(&process)) && process)
    allow_buttons(process, !take);
  allow_buttons(0, true);  // who calls
}
