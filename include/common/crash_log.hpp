#pragma once

#include <switch.h>

#include <common/logger.hpp>
#include <cstdlib>
#include <cstring>

// Include it once in a program: what is written when it crashes or gives up.
namespace CrashLog {
inline bool readable(u64 address, MemoryInfo &info) {
  u32 page = 0;
  return R_SUCCEEDED(svcQueryMemory(&info, &page, address)) &&
         (info.perm & Perm_R) && address + 16 <= info.addr + info.size;
}

// Who called whom, the last one first. The program is loaded in another place
// every time: addresses are counted from its beginning, as in the file with the
// names of the functions.
inline void trail(u64 frame, u64 here = 0) {
  MemoryInfo info{};
  if (!readable(reinterpret_cast<u64>(&trail), info)) return;
  const u64 begin = info.addr, end = info.addr + info.size;
  if (here >= begin && here < end)
    Logger::write("  at 0x%lx\n", here - begin);
  for (int i = 0; i < 16 && !(frame & 7) && readable(frame, info); ++i) {
    const u64 *saved = reinterpret_cast<const u64 *>(frame);
    if (saved[1] < begin || saved[1] >= end) return;
    Logger::write("  from 0x%lx\n", saved[1] - begin);
    if (saved[0] <= frame) return;
    frame = saved[0];
  }
}
}  // namespace CrashLog

extern "C" {
// The checks inside the libraries: without this they end the program silently.
void __assert_func(const char *file, int line, const char *,
                   const char *condition) {
  const char *name = std::strrchr(file, '/');
  Logger::quiet = false;
  Logger::write("Check failed in %s:%d: %s\n", name ? name + 1 : file, line,
                condition);
  std::abort();
}

alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

void __libnx_exception_handler(ThreadExceptionDump *ctx) {
  Logger::later = true;  // one write to the card for all of it
  Logger::quiet = false;
  Logger::write("Crashed with error 0x%x\n", ctx->error_desc);
  for (int i = 0; i < 29; i++)
    Logger::write("[X%d]: 0x%lx\n", i, ctx->cpu_gprs[i].x);
  Logger::write("fp 0x%lx, lr 0x%lx, sp 0x%lx, pc 0x%lx\n", ctx->fp.x,
                ctx->lr.x, ctx->sp.x, ctx->pc.x);
  Logger::write("pstate 0x%x, afsr0 0x%x, afsr1 0x%x, esr 0x%x, far 0x%lx\n",
                ctx->pstate, ctx->afsr0, ctx->afsr1, ctx->esr, ctx->far.x);
  CrashLog::trail(ctx->fp.x, ctx->pc.x);
  Logger::flush();
}
}
