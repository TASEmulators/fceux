/* FCE Ultra - NES/Famicom Emulator
 *
 * Copyright notice for this file:
 *  Copyright (C) 2026 mjbudd77
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */
// VsyncMonitor.cpp
#include "Qt/VsyncMonitor.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

#include "Qt/throttle.h"

// Minimal D3DKMT declarations (d3dkmthk.h); the functions are exported by gdi32.dll
// and are looked up at run time.
namespace
{
typedef LONG kmtStatus_t;
typedef UINT kmtHandle_t;

struct kmtOpenAdapterFromHdc_t
{
	HDC          hDc;
	kmtHandle_t  hAdapter;
	LUID         AdapterLuid;
	UINT         VidPnSourceId;
};

struct kmtCloseAdapter_t
{
	kmtHandle_t  hAdapter;
};

struct kmtWaitForVerticalBlankEvent_t
{
	kmtHandle_t  hAdapter;
	kmtHandle_t  hDevice;
	UINT         VidPnSourceId;
};

typedef kmtStatus_t (APIENTRY *kmtOpenAdapterFromHdcFn)(kmtOpenAdapterFromHdc_t *);
typedef kmtStatus_t (APIENTRY *kmtCloseAdapterFn)(const kmtCloseAdapter_t *);
typedef kmtStatus_t (APIENTRY *kmtWaitForVerticalBlankEventFn)(const kmtWaitForVerticalBlankEvent_t *);

kmtOpenAdapterFromHdcFn        kmtOpenAdapterFromHdc = nullptr;
kmtCloseAdapterFn              kmtCloseAdapter = nullptr;
kmtWaitForVerticalBlankEventFn kmtWaitForVerticalBlankEvent = nullptr;

std::once_flag     loadOnce;
bool               kmtLoaded = false;

std::mutex         ctlMutex;
std::thread        monThread;
std::atomic<bool>  stopRequest(false);
std::atomic<bool>  monActive(false);
std::atomic<HWND>  monWindow(nullptr);

// Vblank count and period, for the GUI thread to wait on
std::mutex              vblankMutex;
std::condition_variable vblankCond;
uint64_t                vblankCount = 0;
uint64_t                drawBeginCount = 0; // vblankCount when the GUI started the current draw
double                  vblankPeriod = 1.0 / 60.0; // measured from the vblank intervals
double                  vblankTime = 0.0;          // time of the last vblank; 0 when unknown

// Time before the predicted vblank at which the GUI starts a draw
const double            drawMarginMax = 0.004;

// A wait that returns this quickly did not wait for a vblank
const double       minWaitTime = 0.001;
// Consecutive non waiting returns (display asleep or disconnected) before giving up the display
const int          maxShortWaits = 3;
// How often (in vblanks) to check whether the window moved to another display
const int          monitorCheckInterval = 30;

void loadKmt(void)
{
	HMODULE gdi = LoadLibraryW(L"gdi32.dll");

	if (gdi == nullptr)
	{
		return;
	}
	kmtOpenAdapterFromHdc = (kmtOpenAdapterFromHdcFn)GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
	kmtCloseAdapter = (kmtCloseAdapterFn)GetProcAddress(gdi, "D3DKMTCloseAdapter");
	kmtWaitForVerticalBlankEvent = (kmtWaitForVerticalBlankEventFn)GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent");

	kmtLoaded = (kmtOpenAdapterFromHdc != nullptr) && (kmtCloseAdapter != nullptr) &&
		(kmtWaitForVerticalBlankEvent != nullptr);
}

double nowSeconds(void)
{
	return std::chrono::duration<double>( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

class vblankSource
{
	public:
		~vblankSource(void)
		{
			close();
		}

		bool open(HMONITOR mon)
		{
			close();

			MONITORINFOEXW mi;
			memset(&mi, 0, sizeof(mi));
			mi.cbSize = sizeof(mi);

			if (!GetMonitorInfoW(mon, &mi))
			{
				return false;
			}
			HDC dc = CreateDCW(nullptr, mi.szDevice, nullptr, nullptr);

			if (dc == nullptr)
			{
				return false;
			}
			kmtOpenAdapterFromHdc_t oa;
			memset(&oa, 0, sizeof(oa));
			oa.hDc = dc;

			kmtStatus_t st = kmtOpenAdapterFromHdc(&oa);

			DeleteDC(dc);

			if (st != 0)
			{
				return false;
			}
			wait.hAdapter = oa.hAdapter;
			wait.hDevice = 0;
			wait.VidPnSourceId = oa.VidPnSourceId;
			isOpen = true;

			nominalPeriod = 1.0 / 60.0;

			DEVMODEW dm;
			memset(&dm, 0, sizeof(dm));
			dm.dmSize = sizeof(dm);

			if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && (dm.dmDisplayFrequency > 1))
			{
				nominalPeriod = 1.0 / (double)dm.dmDisplayFrequency;
			}
			return true;
		}

		void close(void)
		{
			if (isOpen)
			{
				kmtCloseAdapter_t ca;
				ca.hAdapter = wait.hAdapter;
				kmtCloseAdapter(&ca);
				isOpen = false;
			}
		}

		bool waitForVBlank(void)
		{
			return kmtWaitForVerticalBlankEvent(&wait) == 0;
		}

		bool   isOpen = false;
		double nominalPeriod = 1.0 / 60.0;

	private:
		kmtWaitForVerticalBlankEvent_t wait = {};
};

void monitorThreadMain(void)
{
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

	vblankSource src;
	HMONITOR curMon = nullptr;
	double lastPost = 0.0;
	int checkCount = 0;
	int shortWaits = 0;

	while (!stopRequest)
	{
		if (!src.isOpen || (++checkCount >= monitorCheckInterval))
		{
			checkCount = 0;

			HMONITOR mon = MonitorFromWindow(monWindow.load(), MONITOR_DEFAULTTOPRIMARY);

			if (mon == nullptr)
			{	// The window handle is stale (the window was recreated); use the primary display
				const POINT origin = { 0, 0 };
				mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
			}

			if (!src.isOpen || (mon != curMon))
			{
				bool moved = (curMon != nullptr) && (mon != curMon);

				monActive = false;
				lastPost = 0.0;
				shortWaits = 0;
				{
					std::lock_guard<std::mutex> lock(vblankMutex);
					vblankTime = 0.0;
				}

				if (!src.open(mon))
				{
					curMon = nullptr;
					Sleep(100);
					continue;
				}
				curMon = mon;

				if (moved)
				{	// The refresh period is measured per display
					videoVsyncResetRefresh();
				}
			}
		}

		double waitStart = nowSeconds();

		if (!src.waitForVBlank())
		{	// Display mode change or adapter loss; open the display again
			monActive = false;
			src.close();
			Sleep(10);
			continue;
		}
		double now = nowSeconds();

		if ((now - waitStart) < minWaitTime)
		{
			if (++shortWaits >= maxShortWaits)
			{	// The wait is not blocking; let the video swaps or the timer pace frames
				monActive = false;
				Sleep((DWORD)(src.nominalPeriod * 1000.0) + 1);
				continue;
			}
		}
		else
		{
			shortWaits = 0;
		}

		// Never post faster than the display can refresh
		if ((lastPost > 0.0) && ((now - lastPost) < (src.nominalPeriod * 0.5)))
		{
			continue;
		}
		lastPost = now;
		monActive = true;

		{
			std::lock_guard<std::mutex> lock(vblankMutex);

			if (vblankTime <= 0.0)
			{
				vblankPeriod = src.nominalPeriod;
			}
			else
			{
				double period = now - vblankTime;

				// Smooth the period; skip intervals that span missed vblanks
				if ((period > (vblankPeriod * 0.75)) && (period < (vblankPeriod * 1.25)))
				{
					vblankPeriod += (period - vblankPeriod) * (1.0 / 32.0);
				}
			}
			vblankTime = now;
			vblankCount++;
		}
		vblankCond.notify_all();

		videoVsyncSignalPost();
	}
	monActive = false;
	vblankCond.notify_all();
}

// Stops the thread on exit paths that skip vsyncMonitorStop(); a joinable std::thread
// would otherwise terminate the process when destroyed.
struct monitorExitGuard_t
{
	~monitorExitGuard_t(void)
	{
		vsyncMonitorStop();
	}
} monitorExitGuard;

} // namespace

bool vsyncMonitorSupported(void)
{
	std::call_once(loadOnce, loadKmt);
	return kmtLoaded;
}

void vsyncMonitorStart(void)
{
	if (!vsyncMonitorSupported())
	{
		return;
	}
	std::lock_guard<std::mutex> lock(ctlMutex);

	if (monThread.joinable())
	{
		return;
	}
	stopRequest = false;
	monThread = std::thread(monitorThreadMain);
}

void vsyncMonitorStop(void)
{
	std::lock_guard<std::mutex> lock(ctlMutex);

	if (!monThread.joinable())
	{
		return;
	}
	stopRequest = true;
	monThread.join();
	monActive = false;
}

bool vsyncMonitorActive(void)
{
	return monActive;
}

void vsyncMonitorSetWindow(void *nativeWindow)
{
	monWindow = (HWND)nativeWindow;
}

void vsyncMonitorWaitPresent(void)
{
	if (!monActive)
	{
		return;
	}
	std::unique_lock<std::mutex> lock(vblankMutex);
	const uint64_t start = drawBeginCount;
	// Bounded so a stalled monitor cannot hold up the GUI thread
	const auto timeout = std::chrono::duration<double>(vblankPeriod * 1.5);

	vblankCond.wait_for(lock, timeout, [start] { return (vblankCount != start) || !monActive; });
}

void vsyncMonitorDrawBegin(void)
{
	std::lock_guard<std::mutex> lock(vblankMutex);
	drawBeginCount = vblankCount;
}

int vsyncMonitorDrawDelayMs(void)
{
	if (!monActive)
	{
		return 0;
	}
	double now = nowSeconds();
	double untilNext;
	double period;
	{
		std::lock_guard<std::mutex> lock(vblankMutex);

		if (vblankTime <= 0.0)
		{
			return 0;
		}
		period = vblankPeriod;

		double since = now - vblankTime;

		if (since < 0.0)
		{
			since = 0.0;
		}
		// Next predicted vblank, stepping over any the monitor has not reported yet
		untilNext = period - std::fmod(since, period);
	}
	double margin = std::min(period * 0.5, drawMarginMax);
	double delay = untilNext - margin;

	// The timer has 1 ms resolution; round down so the draw is not late
	return (delay >= 0.001) ? (int)(delay * 1000.0) : 0;
}

#else

bool vsyncMonitorSupported(void)
{
	return false;
}

void vsyncMonitorStart(void)
{
}

void vsyncMonitorStop(void)
{
}

bool vsyncMonitorActive(void)
{
	return false;
}

void vsyncMonitorSetWindow(void *nativeWindow)
{
	(void)nativeWindow;
}

void vsyncMonitorWaitPresent(void)
{
}

void vsyncMonitorDrawBegin(void)
{
}

int vsyncMonitorDrawDelayMs(void)
{
	return 0;
}

#endif
