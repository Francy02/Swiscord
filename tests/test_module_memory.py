#!/usr/bin/env python3
"""The memory of the module: it grows only when needed, never over the limit, and
a console without enough of it starts all the same.

Run with: python3 tests/test_module_memory.py
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

SWITCH = r'''
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
typedef uint64_t u64; typedef uint32_t u32; typedef uint8_t u8; typedef u32 Result; typedef u32 Handle;
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
#define INVALID_HANDLE 0u
#define MAKEHOSVERSION(a, b, c) (((a) << 16) | ((b) << 8) | (c))
enum { SystemInfoType_TotalPhysicalMemorySize, SystemInfoType_UsedPhysicalMemorySize };
enum { PhysicalMemorySystemInfo_System = 2 };
enum { AppletType_None = -2, NcmStorageId_None = 0 };
struct MemoryInfo { u64 addr, size; };
struct NcmProgramLocation { u64 program_id; u8 storageID; u8 pad[7]; };
struct SetSysFirmwareVersion { u8 major, minor, micro; };
Result svcSetHeapSize(void **address, u64 size);
Result svcQueryMemory(MemoryInfo *info, u32 *page, u64 address);
Result svcGetSystemInfo(u64 *out, u64 id, Handle handle, u64 sub);
void svcSleepThread(int64_t ns);
[[noreturn]] void svcExitProcess();
Result pmdmntGetProcessId(u64 *pid, u64 program);
Result pmshellLaunchProgram(u32 flags, const NcmProgramLocation *place, u64 *pid);
Result fsdevMountSdmc(); int fsdevUnmountAll();
inline Result smInitialize() { return 0; } inline Result setsysInitialize() { return 0; }
inline Result setsysGetFirmwareVersion(SetSysFirmwareVersion *v) { *v = {21, 2, 0}; return 0; }
inline void hosversionSet(u32) {} inline void setsysExit() {} inline void smExit() {}
inline Result fsInitialize() { return 0; } inline void fsExit() {}
inline Result pmdmntInitialize() { return 0; } inline void pmdmntExit() {}
inline Result pmshellInitialize() { return 0; } inline void pmshellExit() {}
inline Result timeInitialize() { return 0; } inline void timeExit() {}
extern "C" inline void __libnx_init_time() {}
'''

HEAP = r'''
#include <switch.h>
#include <sys/reent.h>
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "module_memory.hpp"
constexpr size_t MB = 1024 * 1024;
alignas(16) static char memory[16 * MB];
static size_t room = 16 * MB, asked = 0; static int calls = 0;
static std::vector<uint64_t> stack(1024);
static std::string log_text;
Result svcSetHeapSize(void **address, u64 size) {
  ++calls; assert(size % (2 * MB) == 0);
  if (size > room) return 1;
  *address = memory; asked = size; return 0;
}
Result svcQueryMemory(MemoryInfo *info, u32 *, u64) { *info = {reinterpret_cast<u64>(stack.data()), stack.size() * 8}; return 0; }
Result svcGetSystemInfo(u64 *out, u64 id, Handle, u64 sub) { assert(sub == 2); *out = id == 0 ? 50 * MB : 20 * MB; return 0; }
void svcExitProcess() { std::exit(3); }
namespace Logger { void write(const char *format, ...) { char line[512]; va_list v; va_start(v, format); vsnprintf(line, sizeof(line), format, v); va_end(v); log_text += line; } }
extern "C" { void __libnx_initheap(); void *_sbrk_r(struct _reent *, ptrdiff_t); }
int main(int argc, char **) {
  struct _reent state{};
  if (argc > 1) { room = ModuleMemory::first - 2 * MB; __libnx_initheap(); return 0; }  // leaves by itself
  __libnx_initheap();
  auto more = [&](ptrdiff_t change) { return static_cast<char *>(_sbrk_r(&state, change)); };
  assert(calls == 1 && asked == ModuleMemory::first && ModuleMemory::taken() == asked);
  assert(more(0) == memory && more(ModuleMemory::first) == memory && calls == 1);
  // One byte more and the system gives one more piece, in the same place.
  assert(more(1) == memory + ModuleMemory::first && calls == 2 && asked == ModuleMemory::first + 2 * MB);
  assert(ModuleMemory::peak() == ModuleMemory::first + 1);
  // What malloc() gives back stays ours: taking it again costs nothing.
  more(-static_cast<ptrdiff_t>(3 * MB)); more(3 * MB);
  assert(calls == 2 && more(0) == memory + ModuleMemory::first + 1);
  // The system has no more: malloc() hears it, nothing moves, and it can try again.
  room = asked;
  assert(ModuleMemory::limit() == ModuleMemory::most);
  assert(more(2 * MB) == reinterpret_cast<char *>(-1) && state._errno == ENOMEM);
  assert(ModuleMemory::limit() == asked && ModuleMemory::taken() == asked && more(0) == memory + ModuleMemory::first + 1);
  assert(more(1000) == memory + ModuleMemory::first + 1);
  room = 16 * MB;
  assert(more(2 * MB) != reinterpret_cast<char *>(-1) && ModuleMemory::limit() == ModuleMemory::most);
  // Up to the limit of before, and not a byte over.
  more(static_cast<ptrdiff_t>(ModuleMemory::most) - (more(0) - memory));
  assert(asked == ModuleMemory::most && ModuleMemory::peak() == ModuleMemory::most);
  const int before = calls;
  assert(more(1) == reinterpret_cast<char *>(-1) && calls == before && ModuleMemory::limit() == ModuleMemory::most);
  static_assert(ModuleMemory::most == 12 * MB && ModuleMemory::first < ModuleMemory::most, "as much as before");
  // The log says it once, and again only when it is more.
  ModuleMemory::watch_this_stack();
  stack[1000] = 1; stack[600] = 7;
  ModuleMemory::report();
  assert(log_text == "Memory: at most 12288 KB in use, 12288 KB taken; stack 3 of 8 KB; 30720 KB free in the system\n");
  ModuleMemory::report();
  assert(log_text.find('\n') == log_text.size() - 1);
}
'''

STARTER = r'''
#include <switch.h>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
constexpr u64 MB = 1024 * 1024;
static u64 free_memory; static int boot_left, slept, launched; static bool already, stays = true; static Result answer;
Result svcGetSystemInfo(u64 *out, u64 id, Handle, u64) { *out = id == 0 ? 100 * MB : 100 * MB - free_memory; return 0; }
void svcSleepThread(int64_t) { ++slept; if (boot_left) --boot_left; }
void svcExitProcess() { std::exit(3); }
Result pmdmntGetProcessId(u64 *pid, u64 program) {
  if (program == 0x0100000000000008) { *pid = 8; return boot_left ? 0 : 1; }
  assert(program == 0x5600000000000001); *pid = 90; return already ? 0 : 1;
}
Result pmshellLaunchProgram(u32 flags, const NcmProgramLocation *place, u64 *) {
  assert((!boot_left || slept == 300) && !flags && place->program_id == 0x5600000000000001 && !place->storageID); ++launched; already = !answer && stays; return answer;
}
Result fsdevMountSdmc() { return 0; } int fsdevUnmountAll() { return 0; }
extern "C" { char *fake_heap_start, *fake_heap_end; }
int starter();
static std::string run(u64 memory, int boot, bool there, Result result) {
  free_memory = memory; boot_left = boot; already = there; answer = result; slept = launched = 0;
  std::filesystem::remove("log.txt"); assert(starter() == 0);
  std::ifstream file("log.txt"); return {std::istreambuf_iterator<char>(file), {}};
}
int main() {
  // It waits for the list of the console to end, and only then starts.
  assert(run(40 * MB, 7, false, 0).empty() && launched == 1 && slept == 7 + 1);
  // Too little memory: nobody starts, nobody stops, and the log says why.
  std::string log = run(7 * MB, 2, false, 0);
  assert(!launched && log.find("Not started: 7168 KB free in the system, ") != std::string::npos);
  // The system refuses: written, and nothing else.
  log = run(40 * MB, 0, false, 0x1234);
  assert(launched == 1 && log.find("Not started: error 0x1234") != std::string::npos);
  // Somebody else already started it (the files of 1.1.0 left on the card).
  assert(run(40 * MB, 0, true, 0).empty() && !launched);
  // A list that never ends does not hold us for ever.
  assert(run(40 * MB, 100000, false, 0).empty() && launched == 1 && slept == 300 + 1);
  // It starts and leaves at once: at least it is written.
  stays = false;
  assert(run(40 * MB, 0, false, 0).find("Started, and closed at once: 40960 KB") != std::string::npos);
}
'''

with tempfile.TemporaryDirectory(dir=ROOT / "build" if (ROOT / "build").is_dir() else None) as folder:
    folder = Path(folder)
    (folder / "other/sys").mkdir(parents=True)  # where the library of C is not the console's
    (folder / "switch.h").write_text(SWITCH)
    (folder / "other/sys/reent.h").write_text("#pragma once\nstruct _reent { int _errno; };\n")
    (folder / "heap.cpp").write_text(HEAP)
    (folder / "check.cpp").write_text(STARTER)
    starter = (ROOT / "sysmodule/src/starter.cpp").read_text(encoding="utf-8")
    assert starter.count("sdmc:/config/swiscord/swiscord-sys.txt") == 1 and starter.count("int main()") == 1
    (folder / "starter.cpp").write_text(
        starter.replace("sdmc:/config/swiscord/swiscord-sys.txt", "log.txt").replace("int main()", "int starter()"),
        encoding="utf-8")
    common = ["g++", "-std=c++17", "-Wall", "-Wextra", "-O1", f"-I{folder}", f"-I{ROOT}/include", f"-I{ROOT}/sysmodule/src",
              "-idirafter", str(folder / "other")]
    for name, sources in {"heap": [folder / "heap.cpp", ROOT / "sysmodule/src/module_memory.cpp"],
                          "start": [folder / "check.cpp", folder / "starter.cpp"]}.items():
        subprocess.run([*common, *map(str, sources), "-o", str(folder / name)], check=True)
        subprocess.run([str(folder / name)], check=True, cwd=folder)
    assert subprocess.run([str(folder / "heap"), "little"]).returncode == 3
print("ok")
