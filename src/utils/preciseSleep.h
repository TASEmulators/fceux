// preciseSleep.h
#pragma once

#include <chrono>

namespace FCEU
{
	// Waits until the deadline with sleeps planned to end spinMargin before it, then spins for
	// the remainder. The oversleep of each sleep is measured during the call and subtracted from
	// the next request, so the final spin stays close to spinMargin.
	void preciseSleepUntil(std::chrono::steady_clock::time_point deadline,
	                       std::chrono::nanoseconds spinMargin = std::chrono::microseconds(250));

	inline void preciseSleepFor(std::chrono::nanoseconds duration,
	                            std::chrono::nanoseconds spinMargin = std::chrono::microseconds(250))
	{
		preciseSleepUntil(std::chrono::steady_clock::now() + duration, spinMargin);
	}
}
