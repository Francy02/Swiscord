#include "console.hpp"

#include <strings.h>

#include <algorithm>
#include <common/logger.hpp>
#include <cstdio>
#include <cstring>

extern "C" {
u32 __nx_applet_type = AppletType_None;
// The library takes 8 MB for the graphics driver. We only show pictures.
u32 __nx_nv_transfermem_size = 0x40000;

// Where the memory of malloc ends.
extern char *fake_heap_end;

static u64 loader_heap = 0;  // as it was, when we made it larger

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
  // Nothing of ours runs after this. If it fails, the next panel finds it.
  void *start = nullptr;
  if (loader_heap) svcSetHeapSize(&start, loader_heap);
}
}

namespace Console {

size_t more_memory(size_t bytes) {
  const size_t given = envGetHeapOverrideSize();
  const u64 end = reinterpret_cast<u64>(fake_heap_end);
  u64 start = 0;
  MemoryInfo last{}, next{};
  u32 page = 0;
  // Ours must be the last piece of the heap, or what is added is not next to it.
  if (!given || loader_heap ||
      R_FAILED(svcGetInfo(&start, InfoType_HeapRegionAddress,
                          CUR_PROCESS_HANDLE, 0)) ||
      end <= start || (end - start) % 0x200000 ||
      R_FAILED(svcQueryMemory(&last, &page, end - 1)) ||
      last.type != MemType_Heap || R_FAILED(svcQueryMemory(&next, &page, end)))
    return given;
  const u64 before = end - start;
  if (next.type == MemType_Heap) {  // the panel before us could not return it
    bytes = std::min<u64>(bytes, next.addr + next.size - end);
    std::memset(fake_heap_end, 0, bytes);
  } else {
    void *same = nullptr;
    const Result rc = svcSetHeapSize(&same, before + bytes);
    if (R_FAILED(rc)) {
      Logger::write("No more memory for the panel: 0x%x\n", rc);
      return given;
    }
  }
  loader_heap = before;
  fake_heap_end += bytes;
  return given + bytes;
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
