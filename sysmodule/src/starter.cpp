// The only part of Swiscord that the console starts by itself. Atmosphère stops
// everything when a program of its list finds no memory (boot2, 0xFFE): this one
// is tiny, waits for the list to end and then starts the module, if there is room.
#include <switch.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>

#include "module_memory.hpp"

namespace {
constexpr u64 kBoot2 = 0x0100000000000008, kModule = 0x5600000000000001;
// Program and stack, what it takes at the start, and something for the others.
constexpr u64 kNeeded = 5 * 1024 * 1024 + ModuleMemory::first + 2 * 1024 * 1024;

char heap[0x8000];

bool running(u64 program) {
  u64 process = 0;
  return R_SUCCEEDED(pmdmntGetProcessId(&process, program)) && process;
}

u64 system_free() {
  u64 total = 0, busy = 0;
  if (R_FAILED(svcGetSystemInfo(&total, SystemInfoType_TotalPhysicalMemorySize,
                                INVALID_HANDLE, PhysicalMemorySystemInfo_System)) ||
      R_FAILED(svcGetSystemInfo(&busy, SystemInfoType_UsedPhysicalMemorySize,
                                INVALID_HANDLE, PhysicalMemorySystemInfo_System)))
    return ~0ull;  // nobody knows: the system itself will say no
  return total - busy;
}

// The module did not start: its log is ours.
void tell(const char *format, ...) {
  if (R_FAILED(fsdevMountSdmc())) return;
  if (FILE *file = fopen("sdmc:/config/swiscord/swiscord-sys.txt", "a")) {
    char date[32] = "";
    const time_t now = time(nullptr);
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S: ", localtime(&now));
    fputs(date, file);
    va_list values;
    va_start(values, format);
    vfprintf(file, format, values);
    va_end(values);
    fclose(file);
  }
  fsdevUnmountAll();
}
}  // namespace

extern "C" {
u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;

void __libnx_init_time(void);  // the hour of the console, for the log

void __libnx_initheap(void) {
  extern char *fake_heap_start, *fake_heap_end;
  fake_heap_start = heap;
  fake_heap_end = heap + sizeof(heap);
}

// Whatever is missing, we leave in silence: the console goes on without us.
void __appInit(void) {
  if (R_FAILED(smInitialize())) svcExitProcess();
  if (R_SUCCEEDED(setsysInitialize())) {
    SetSysFirmwareVersion version;
    if (R_SUCCEEDED(setsysGetFirmwareVersion(&version)))
      hosversionSet(MAKEHOSVERSION(version.major, version.minor, version.micro));
    setsysExit();
  }
  if (R_FAILED(fsInitialize()) || R_FAILED(pmdmntInitialize()) ||
      R_FAILED(pmshellInitialize()))
    svcExitProcess();
  if (R_SUCCEEDED(timeInitialize())) __libnx_init_time();
}

void __appExit(void) {
  timeExit();
  pmshellExit();
  pmdmntExit();
  fsExit();
  smExit();
}
}

int main() {
  for (int tries = 0; tries < 300 && running(kBoot2); ++tries)
    svcSleepThread(100000000);
  if (running(kModule)) return 0;
  const u64 free = system_free();
  if (free < kNeeded) {
    tell("Not started: %llu KB free in the system, %llu needed\n",
         static_cast<unsigned long long>(free / 1024),
         static_cast<unsigned long long>(kNeeded / 1024));
    return 0;
  }
  const NcmProgramLocation place{kModule, NcmStorageId_None, {}};
  u64 process = 0;
  const Result rc = pmshellLaunchProgram(0, &place, &process);
  if (R_FAILED(rc)) {
    tell("Not started: error 0x%x, %llu KB free in the system\n", rc,
         static_cast<unsigned long long>(free / 1024));
    return 0;
  }
  svcSleepThread(3000000000);
  if (!running(kModule))
    tell("Started, and closed at once: %llu KB were free in the system\n",
         static_cast<unsigned long long>(free / 1024));
  return 0;
}
