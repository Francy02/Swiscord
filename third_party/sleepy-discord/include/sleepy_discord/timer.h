#pragma once
#include <ctime>
#include <functional>

namespace SleepyDiscord {
	typedef std::function<void()> TimedTask;

	struct Timer {
	public:
		typedef std::function<void()> StopTimerFunction;
		Timer() {}
		Timer(StopTimerFunction stopTimer) :
			implStop(stopTimer) {}
		inline void stop() const { implStop(); }
		inline bool isValid() const { return implStop != nullptr; }
	private:
		StopTimerFunction implStop;
	};

	class GenericScheduleHandler {
	public:
		virtual ~GenericScheduleHandler() = default;
		virtual Timer schedule(TimedTask code, const time_t milliseconds) = 0;
	};
}
