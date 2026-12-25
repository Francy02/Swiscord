#include "console.hpp"

#include <strings.h>

#include <cstdio>

extern "C" {
u32 __nx_applet_type = AppletType_None;
// The library takes 8 MB for the graphics driver. We only show pictures.
u32 __nx_nv_transfermem_size = 0x40000;

// Only the services the panel uses: it shares its memory with the loader.
void __appInit(void) {
  const auto need = [](Result rc) {
    if (R_FAILED(rc)) diagAbortWithResult(rc);
  };
  need(smInitialize());
  need(fsInitialize());
  need(fsdevMountSdmc());
  need(hidInitialize());
  need(hidsysInitialize());
  need(plInitialize(PlServiceType_User));
  need(pmdmntInitialize());
  need(setsysInitialize());
  smExit();
}

void __appExit(void) {
  setsysExit();
  pmdmntExit();
  plExit();
  hidsysExit();
  hidExit();
  fsdevUnmountAll();
  fsExit();
}
}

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

namespace Console {

void take_buttons(bool take) {
  u64 process = 0;
  // The HOME menu and the other system screens, then the game.
  for (u64 program = 0x0100000000001000; program < 0x0100000000001020;
       ++program)
    if (R_SUCCEEDED(pmdmntGetProcessId(&process, program)) && process)
      allow_buttons(process, !take);
  if (R_SUCCEEDED(pmdmntGetApplicationProcessId(&process)) && process)
    allow_buttons(process, !take);
  allow_buttons(0, true);  // us
}

u64 parse_combo(const std::string &text) {
  static constexpr struct {
    const char *name;
    u64 key;
  } names[] = {
      {"A", HidNpadButton_A},           {"B", HidNpadButton_B},         {"X", HidNpadButton_X},
      {"Y", HidNpadButton_Y},           {"L", HidNpadButton_L},         {"R", HidNpadButton_R},
      {"ZL", HidNpadButton_ZL},         {"ZR", HidNpadButton_ZR},       {"SL", HidNpadButton_AnySL},
      {"SR", HidNpadButton_AnySR},         {"LS", HidNpadButton_StickL},   {"RS", HidNpadButton_StickR},
      {"PLUS", HidNpadButton_Plus},     {"MINUS", HidNpadButton_Minus}, {"DUP", HidNpadButton_Up},
      {"DDOWN", HidNpadButton_Down},   {"DLEFT", HidNpadButton_Left}, {"DRIGHT", HidNpadButton_Right},
  };
  u64 keys = 0;
  for (size_t start = 0; start <= text.size();) {
    size_t end = text.find('+', start);
    if (end == std::string::npos) end = text.size();
    std::string name = text.substr(start, end - start);
    start = end + 1;
    while (!name.empty() && name.front() == ' ') name.erase(0, 1);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) continue;
    u64 key = 0;
    for (const auto &known : names)
      if (strcasecmp(known.name, name.c_str()) == 0) key = known.key;
    if (!key) return 0;
    keys |= key;
  }
  return keys;
}

u64 read_combo(const char *path, const std::string &section) {
  FILE *file = fopen(path, "r");
  if (!file) return 0;
  std::string text;
  char part[512];
  size_t bytes;
  while (text.size() < 128 * 1024 &&
         (bytes = fread(part, 1, sizeof(part), file)) > 0)
    text.append(part, bytes);
  fclose(file);
  bool inside = false;
  for (size_t start = 0; start < text.size();) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(start, end - start);
    start = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
      line.pop_back();
    if (!line.empty() && line[0] == '[')
      inside = line == "[" + section + "]";
    else if (inside && line.rfind("key_combo=", 0) == 0)
      return parse_combo(line.substr(10));
  }
  return 0;
}

}  // namespace Console
