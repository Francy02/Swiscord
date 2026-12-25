#include <switch.h>

#include <common/logger.hpp>
#include <common/utils.hpp>
#include <swiscord/network_watch.hpp>

namespace {
bool steady_clock_available = false;
}

NetworkWatch::NetworkWatch() {
  TimeSteadyClockTimePoint point;
  Result rc = timeInitialize();
  if (R_SUCCEEDED(rc)) {
    rc = timeGetStandardSteadyClockTimePoint(&point);
    steady_clock_available = R_SUCCEEDED(rc);
    if (!steady_clock_available) timeExit();
  }
  if (!steady_clock_available)
    Logger::write("Network watch: no standby clock (0x%x)\n", rc);

  rc = nifmInitialize(NifmServiceType_User);
  _available = R_SUCCEEDED(rc);
  if (!_available) Logger::write("Network watch: unavailable (0x%x)\n", rc);
}

NetworkWatch::~NetworkWatch() {
  if (_available) nifmExit();
  if (steady_clock_available) timeExit();
  steady_clock_available = false;
}

int64_t NetworkWatch::clock() {
  static int64_t last = 0;
  TimeSteadyClockTimePoint point;
  if (!steady_clock_available) return Utils::current_time_millis();
  if (R_SUCCEEDED(timeGetStandardSteadyClockTimePoint(&point)))
    last = point.time_point * 1000;
  return last;
}

NetworkWatch::Event NetworkWatch::poll() {
  if (!_available || !Utils::check_interval(_polled, 1000)) return Event::None;
  NifmInternetConnectionType type;
  NifmInternetConnectionStatus status;
  u32 strength = 0;
  // The call fails while there is no connection at all.
  const bool online =
      R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status)) &&
      status == NifmInternetConnectionStatus_Connected;
  if (!_known) {
    _known = true;
    _online = online;
    return Event::None;
  }
  if (online) {
    _offline_polls = 0;
    if (_online) return Event::None;
    _online = true;
    return Event::Back;
  }
  if (!_online || ++_offline_polls < 2) return Event::None;
  _online = false;
  return Event::Lost;
}
