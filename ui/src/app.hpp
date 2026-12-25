#pragma once

#include <common/ipc_client.hpp>
#include <memory>

namespace Discord {
// Runs until the user or the system closes the app.
void run(std::shared_ptr<IPCClient> module);
}  // namespace Discord
