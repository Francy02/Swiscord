#include <chrono>
#include <common/utils.hpp>
#include <swiscord/discord_schedule_handler.hpp>
#include <vector>

SleepyDiscord::Timer DiscordScheduleHandler::schedule(
    SleepyDiscord::TimedTask code, const time_t milliseconds) {
  size_t id = _schedule_counter++;
  ScheduledFunction scheduled_function = {std::move(code), milliseconds,
                                          Utils::current_time_millis(), true};
  _scheduled_functions[id] = scheduled_function;
  return SleepyDiscord::Timer([this, id]() {
    auto it = this->_scheduled_functions.find(id);
    if (it != this->_scheduled_functions.end()) {
      it->second.enabled = false;
    }
  });
}

void DiscordScheduleHandler::tick() {
  std::vector<size_t> ready;
  for (auto it = _scheduled_functions.begin();
       it != _scheduled_functions.end();) {
    auto &item = it->second;
    if (!item.enabled) {
      it = _scheduled_functions.erase(it);
      continue;
    }
    const time_t current_time = Utils::current_time_millis();
    const time_t diff = current_time - item.previous_time;
    if (item.scheduled_time <= diff) {
      ready.push_back(it->first);
    } else {
      item.scheduled_time -= diff;
      item.previous_time = current_time;
    }
    ++it;
  }

  // A task can close a connection and stop its other timers: look each one up
  // again instead of running a task whose owner is gone.
  for (const size_t id : ready) {
    auto it = _scheduled_functions.find(id);
    if (it == _scheduled_functions.end()) continue;
    const bool enabled = it->second.enabled;
    SleepyDiscord::TimedTask task = std::move(it->second.function);
    _scheduled_functions.erase(it);
    if (enabled) task();
  }
}

void DiscordScheduleHandler::clear() { _scheduled_functions.clear(); }
