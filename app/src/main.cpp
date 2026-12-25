#include <switch.h>

#include <common/crash_log.hpp>
#include <common/ipc_client.hpp>
#include <common/language.hpp>
#include <common/logger.hpp>

#include <app.hpp>

extern "C" {
// The library takes 8 MB for the graphics driver. We only show pictures.
u32 __nx_nv_transfermem_size = 0x40000;
// Opened by the HOME menu: a game may be suspended behind us, and the system
// keyboard needs its share of the applet memory.
u32 __nx_applet_type = AppletType_LibraryApplet;
size_t __nx_heap_size = 0x4000000;
}

namespace Logger {
std::string_view log_name = "swiscord-client";
}

int main() {
  // For the secure connections of the pictures: mbedtls does not say when it
  // has no random numbers.
  Result rc = csrngInitialize();
  if (R_FAILED(rc)) Logger::write("csrngInitialize: 0x%x\n", rc);
  Language::fromConsole();
  rc = plInitialize(PlServiceType_User);
  if (R_FAILED(rc)) Logger::write("plInitialize: 0x%x\n", rc);
  const SocketInitConfig network = {
      .tcp_tx_buf_size = 0x2000,
      .tcp_rx_buf_size = 0x8000,
      .tcp_tx_buf_max_size = 0x8000,
      .tcp_rx_buf_max_size = 0x10000,

      .udp_tx_buf_size = 0x800,
      .udp_rx_buf_size = 0x1000,

      .sb_efficiency = 4,

      // Three pictures are downloaded at the same time.
      .num_bsd_sessions = 4,
  };
  rc = socketInitialize(&network);
  if (R_FAILED(rc)) Logger::write("socketInitialize: 0x%x\n", rc);

  Discord::run(std::make_shared<IPCClient>());

  socketExit();
  plExit();
  csrngExit();
  return 0;
}
