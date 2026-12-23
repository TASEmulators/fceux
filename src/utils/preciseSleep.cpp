// preciseSleep.cpp
#include "preciseSleep.h"

#include <algorithm>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#else
#include <cerrno>
#include <time.h>
#endif

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace
{
	typedef std::chrono::steady_clock Clock;
	typedef std::chrono::nanoseconds  Nanos;

	// Requests shorter than this are spun instead; a system call is not worth it.
	const Nanos minSleep = std::chrono::microseconds(50);

	// Oversleep assumed for the first sleep of a call, and the most a measurement may reserve.
	// A larger measured oversleep is a scheduling stall, and reserving it would turn the rest of
	// the wait into a spin.
	const Nanos maxPlannedOversleep = std::chrono::milliseconds(2);

	inline void cpuRelax()
	{
#if defined(__x86_64__) || defined(__i386__)
		__builtin_ia32_pause();
#elif defined(_M_X64) || defined(_M_IX86)
		_mm_pause();
#elif defined(_M_ARM64) || defined(_M_ARM)
		__yield();
#elif defined(__aarch64__) || defined(__arm__)
		__asm__ __volatile__("yield");
#endif
	}

#ifdef _WIN32
	// One timer per thread, closed when the thread exits
	struct WaitableTimer
	{
		HANDLE handle;

		WaitableTimer()
		{
			// The high resolution flag needs Windows 10 version 1803 or later
			handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

			if (handle == nullptr)
			{
				handle = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
			}
		}
		~WaitableTimer()
		{
			if (handle != nullptr)
			{
				CloseHandle(handle);
			}
		}
	};

	// Returns false when the request is below the resolution of the available sleep
	bool systemSleep(Nanos duration)
	{
		static thread_local WaitableTimer timer;

		if (timer.handle != nullptr)
		{
			LARGE_INTEGER due;

			// Negative values are relative, in 100 ns units
			due.QuadPart = -std::max<LONGLONG>(duration.count() / 100, 1);

			if (SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE))
			{
				WaitForSingleObject(timer.handle, INFINITE);
				return true;
			}
		}
		DWORD ms = (DWORD)std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();

		if (ms == 0)
		{
			return false;
		}
		Sleep(ms);
		return true;
	}
#else
	bool systemSleep(Nanos duration)
	{
		timespec req;

		req.tv_sec  = (time_t)(duration.count() / 1000000000);
		req.tv_nsec = (long)(duration.count() % 1000000000);

		while ((nanosleep(&req, &req) == -1) && (errno == EINTR))
		{
		}
		return true;
	}
#endif
}

namespace FCEU
{

void preciseSleepUntil(Clock::time_point deadline, Nanos spinMargin)
{
	Nanos oversleep = maxPlannedOversleep;
	bool  measured  = false;
	Clock::time_point now = Clock::now();

	if (spinMargin < Nanos::zero())
	{
		spinMargin = Nanos::zero();
	}

	for (;;)
	{
		Nanos request = std::chrono::duration_cast<Nanos>(deadline - now) - spinMargin - oversleep;

		if (request < minSleep)
		{
			break;
		}
		if (!systemSleep(request))
		{
			break;
		}
		Clock::time_point after = Clock::now();
		Nanos over = std::chrono::duration_cast<Nanos>(after - now) - request;

		over = std::min(std::max(over, Nanos::zero()), maxPlannedOversleep);

		// The first measurement replaces the initial assumption; later ones keep the worst seen
		oversleep = measured ? std::max(oversleep, over) : over;
		measured  = true;
		now = after;
	}

	while (Clock::now() < deadline)
	{
		cpuRelax();
	}
}

}
