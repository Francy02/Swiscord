#!/usr/bin/env python3
"""The memory the panel borrows from the console, and gives back when it closes.

Run with: python3 tests/test_panel_memory.py
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

SWITCH = r'''#pragma once
#include <cstddef>
#include <cstdint>
typedef uint64_t u64; typedef uint32_t u32; typedef uint8_t u8; typedef u32 Result; typedef u32 Handle;
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
#define CUR_PROCESS_HANDLE 0xFFFF8001
enum { AppletType_None = -2, PlServiceType_User = 0, InfoType_HeapRegionAddress = 4, MemType_Heap = 5 };
struct MemoryInfo { u64 addr, size; u32 type; };
Result svcSetHeapSize(void **address, u64 size);
Result svcGetInfo(u64 *out, u32 id, Handle handle, u64 sub);
Result svcQueryMemory(MemoryInfo *info, u32 *page, u64 address);
size_t envGetHeapOverrideSize();
[[noreturn]] void diagAbortWithResult(Result);
''' + "".join("inline Result %s { return 0; }\n" % name for name in (
    "smInitialize()", "fsInitialize()", "fsdevMountSdmc()", "hidInitialize()", "hidsysInitialize()", "plInitialize(int)",
    "pmdmntInitialize()", "setsysInitialize()")) + "".join("inline void %s() {}\n" % name for name in (
    "smExit", "setsysExit", "pmdmntExit", "plExit", "hidsysExit", "hidExit", "fsExit")) + r'''
inline int fsdevUnmountAll() { return 0; }
enum : u64 { HidNpadButton_A = 1, HidNpadButton_B = 2, HidNpadButton_X = 4, HidNpadButton_Y = 8, HidNpadButton_L = 16, HidNpadButton_R = 32, HidNpadButton_ZL = 64,
  HidNpadButton_ZR = 128, HidNpadButton_AnySL = 256, HidNpadButton_AnySR = 512, HidNpadButton_StickL = 1024, HidNpadButton_StickR = 2048, HidNpadButton_Plus = 4096,
  HidNpadButton_Minus = 8192, HidNpadButton_Up = 1 << 14, HidNpadButton_Down = 1 << 15, HidNpadButton_Left = 1 << 16, HidNpadButton_Right = 1 << 17 };
'''

CHECKS = r'''
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "console.cpp"
constexpr u64 MB = 1024 * 1024;
char *fake_heap_end;
// The console: a heap that grows by whole blocks of 2 MB, as long as there are.
alignas(4096) static char region[16 * MB];
u64 heap = 0, spare = 0, given = 0; int asked = 0; bool stuck = false;
const u64 base = reinterpret_cast<u64>(region);
Result svcGetInfo(u64 *out, u32 id, Handle handle, u64) { assert(id == InfoType_HeapRegionAddress && handle == CUR_PROCESS_HANDLE); *out = base; return 0; }
Result svcSetHeapSize(void **address, u64 size) {
  ++asked; if (size % (2 * MB) || size > sizeof(region)) return 1;
  if (size > heap && size - heap > spare) return 2;
  if (size < heap && stuck) return 3;
  if (size > heap) memset(region + heap, 0, size - heap);
  spare += heap - size; heap = size; *address = region; return 0;
}
Result svcQueryMemory(MemoryInfo *info, u32 *, u64 at) {
  *info = at < base + heap ? MemoryInfo{base, heap, MemType_Heap} : MemoryInfo{base + heap, 1ull << 30, 0}; return 0;
}
size_t envGetHeapOverrideSize() { return given; }
void diagAbortWithResult(Result) { abort(); }
// The loader: 6 MB, the program first and then what malloc may use.
void open(u64 nro) { loader_heap = 0; given = 6 * MB - nro; fake_heap_end = region + 6 * MB; }

int main() {
  heap = 6 * MB; spare = 20 * MB;
  for (int i = 0; i < 3; ++i) {  // opened and closed: nothing is lost
    open(1984 * 1024);
    assert(Console::more_memory(2 * MB) == 8 * MB - 1984 * 1024 && heap == 8 * MB && fake_heap_end == region + 8 * MB && spare == 18 * MB);
    memset(fake_heap_end - 2 * MB, 7, 2 * MB);  // all of it is ours
    assert(Console::more_memory(2 * MB) == given && heap == 8 * MB);  // once only
    __appExit(); assert(heap == 6 * MB && spare == 20 * MB);
  }
  // None to spare: as before, and there is nothing to return.
  spare = MB; open(MB); assert(Console::more_memory(2 * MB) == 5 * MB && fake_heap_end == region + 6 * MB && heap == 6 * MB);
  asked = 0; __appExit(); assert(!asked);
  // It could not be returned: the next one finds it, clean, and tries again.
  spare = 8 * MB; open(MB); assert(Console::more_memory(2 * MB) == 7 * MB); memset(region + 6 * MB, 9, 2 * MB); stuck = true; __appExit(); assert(heap == 8 * MB);
  asked = 0; open(MB); assert(Console::more_memory(2 * MB) == 7 * MB && !asked && fake_heap_end == region + 8 * MB && heap == 8 * MB);
  for (u64 i = 6 * MB; i < 8 * MB; ++i) assert(!region[i]);
  stuck = false; __appExit(); assert(heap == 6 * MB && spare == 8 * MB);
  // A loader that does it in another way: we touch nothing.
  open(MB); given = 0; assert(Console::more_memory(2 * MB) == 0 && heap == 6 * MB);
  open(MB); fake_heap_end -= 4096; assert(Console::more_memory(2 * MB) == 5 * MB && heap == 6 * MB);
  assert(Console::parse_combo("ZL+ZR+DUP") == (HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Up) && !Console::parse_combo("ZL+BOH"));
  puts("Panel memory: borrowed, refused and returned tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-panel-memory-") as temp:
    temp = Path(temp)
    (temp / "common").mkdir()
    (temp / "switch.h").write_text(SWITCH)
    (temp / "common/logger.hpp").write_text("#pragma once\nnamespace Logger { inline void write(const char *, ...) {} }\n")
    (temp / "main.cpp").write_text(CHECKS)
    subprocess.run(["g++", "-std=gnu++20", "-O1", "-Wall", "-I" + str(temp), "-I" + str(ROOT / "overlay/src"),
                    str(temp / "main.cpp"), "-o", str(temp / "memory")], check=True)
    subprocess.run([str(temp / "memory")], check=True)
