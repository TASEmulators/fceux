/* FCE Ultra - NES/Famicom Emulator
 *
 * Copyright notice for this file:
 *  Copyright (C) 2020 mjbudd77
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
/// \file
/// \brief Handles emulation speed throttling using the SDL timing functions.

#include "Qt/sdl.h"
#include "Qt/NetPlay.h"
#include "Qt/throttle.h"
#include "Qt/VsyncMonitor.h"
#include "Qt/TimingSampleAverage.h"
#ifdef __FCEU_TEST_SERVER_ENABLE__
#include "Qt/TestServer.h"
#endif
#include "utils/timeStamp.h"
#include "utils/preciseSleep.h"
#include "../../profiler.h"

#if defined(__linux__) || defined(__APPLE__) || defined(__unix__)
#include <time.h>
#endif

#ifdef __linux__
#include <sys/timerfd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>

static const double Slowest = 0.015625; // 1/64x speed (around 1 fps on NTSC)
static const double Fastest = 32;       // 32x speed   (around 1920 fps on NTSC)
static const double Normal  = 1.0;      // 1x speed    (around 60 fps on NTSC)

static uint32 frameLateCounter = 0;

// Frame presentation tracking; only touched on the GUI thread
static const int presentPatternLen = 32;
static uint32_t presentLatestId = 0;
static uint32_t presentShownId = 0;
static bool     presentHaveLatest = false;
static bool     presentHaveShown = false;
static unsigned int presentSwapCount = 0;
static unsigned int presentRepeatCount = 0;
static unsigned int presentDropCount = 0;
static char     presentPattern[presentPatternLen];
static int      presentPatternHead = 0;

// Test load injection. Set by the GUI thread with the emulation wrapper lock held, and the
// emulation thread applies the emulation delay with that lock held. The draw delay is only
// used by the GUI thread.
static bool   loadEnabled = false;
static double loadEmuDelay = 0.0;
static int    loadEmuEvery = 1;
static double loadDrawDelay = 0.0;
static int    loadDrawEvery = 1;
static FCEU::timeStampRecord Lasttime, Nexttime, Latetime;
static FCEU::timeStampRecord DesiredFrameTime, HalfFrameTime, QuarterFrameTime, DoubleFrameTime;
static FCEU::timeStampRecord emuSignalTx, guiSignalRx, emuSignalLatency;
static double desired_frametime = (1.0 / 60.099823);
static double desired_frameRate = (60.099823);
static double baseframeRate     = (60.099823);
static double frameDeltaCur = 0.0;
static double frameDeltaMin = 1.0;
static double frameDeltaMax = 0.0;
static double frameIdleCur = 0.0;
static double frameIdleMin = 1.0;
static double frameIdleMax = 0.0;
static double videoLastTs  = 0.0;
static double videoPeriodCur  = 0.0;
static double videoPeriodMin  = 1.0;
static double videoPeriodMax  = 0.0;
static double emuLatencyCur  = 0.0;
static double emuLatencyMin  = 1.0;
static double emuLatencyMax  = 0.0;
static std::atomic<bool> keepFrameTimeStats(false);
static std::mutex timingAverageMutex;
static TimingSampleAverage framePeriodAverage, frameDeltaAverage, frameIdleAverage, frameWorkAverage;
static TimingSampleAverage frameIdlePercentAverage, frameWorkPercentAverage;
static TimingSampleAverage videoPeriodAverage, emuLatencyAverage;
static unsigned int timingSampleCount = 60;
static int InFrame = 0;
double g_fpsScale = Normal; // used by sdl.cpp
bool MaxSpeed = false;
bool useIntFrameRate = false;
static double frmRateAdjRatio = 1.000000f; // Frame Rate Adjustment Ratio
extern bool turbo;

int NetPlayThrottleControl();

double getHighPrecTimeStamp(void)
{
	double t;

	if (FCEU::timeStampModuleInitialized())
	{
		FCEU::timeStampRecord ts;

		ts.readNew();

		t = ts.toSeconds();
	}
	else
	{
		t = (double)SDL_GetTicks();

		t = t * 1e-3;
	}
	return t;
}

#ifdef __linux__
static char useTimerFD = 0;
static int  timerfd = -1;

static void setTimer( double hz )
{
	struct itimerspec ispec;

	if ( !useTimerFD )
	{
		if ( timerfd != -1 )
		{
			::close( timerfd ); timerfd = -1;
		}
		return;
	}

	if ( timerfd == -1 )
	{
		timerfd = timerfd_create( CLOCK_REALTIME, 0 );

		if ( timerfd == -1 )
		{
			perror("timerfd_create failed: ");
			return;
		}
	}
	ispec.it_interval.tv_sec  = 0;
	ispec.it_interval.tv_nsec = (long)( 1.0e9 / hz );
	ispec.it_value.tv_sec  = ispec.it_interval.tv_sec;
	ispec.it_value.tv_nsec = ispec.it_interval.tv_nsec;

	if ( timerfd_settime( timerfd, 0, &ispec, NULL ) == -1 )
	{
		perror("timerfd_settime failed: ");
	}

	//printf("Timer Set: %li ns\n", ispec.it_value.tv_nsec );

	Lasttime.readNew();
	Nexttime = Lasttime + DesiredFrameTime;
	Latetime = Nexttime + HalfFrameTime;
}
#endif

// Vsync paced timing: the GUI thread posts once per video buffer swap and the
// emulation thread waits for that post instead of sleeping. The refresh period
// is measured from the post intervals, and each swap grants the emulator
// (refresh period / frame time) frames, so the emulation rate stays at the
// target rate on displays that are not running at that rate.
static std::atomic<bool> useVsyncSync(false);
static std::atomic<bool> usePreciseSleep(false);
static std::mutex vsyncMutex;
static std::condition_variable vsyncCond;
static bool   vsyncPending = false; // swap posted but not yet consumed
static bool   vsyncStale   = false; // posts stopped; frames are timer paced until one arrives
static double vsyncCredit  = 0.0;   // frames owed to the emulator
static const std::chrono::milliseconds vsyncWaitTimeout(50);

static const int    refreshWarmupSamples = 8;   // swaps ignored while the swap chain settles
static const int    refreshBootSamples   = 32;  // swaps used for the initial estimate
static const int    refreshMaxRejects    = 16;  // consecutive outliers before the estimate is dropped
static const double refreshSnapTolerance = 0.01;
static double refreshPeriod    = 0.0; // seconds; 0 until measured
static double refreshLastPost  = 0.0;
static double refreshBoot[refreshBootSamples];
static int    refreshWarmup    = 0;
static int    refreshBootCount = 0;
static int    refreshRejects   = 0;

static void resetVsyncState(void)
{
	std::lock_guard<std::mutex> lock(vsyncMutex);
	vsyncPending = false;
	vsyncStale   = false;
	vsyncCredit  = 0.0;
}

void videoVsyncResetRefresh(void)
{
	std::lock_guard<std::mutex> lock(vsyncMutex);
	refreshPeriod    = 0.0;
	refreshLastPost  = 0.0;
	refreshWarmup    = 0;
	refreshBootCount = 0;
	refreshRejects   = 0;
}

double videoVsyncRefreshPeriod(void)
{
	std::lock_guard<std::mutex> lock(vsyncMutex);
	return refreshPeriod;
}

int getFramePacingState(void)
{
	if ( !useVsyncSync )
	{
		return PACING_TIMER;
	}
	double now = std::chrono::duration<double>( std::chrono::steady_clock::now().time_since_epoch() ).count();

	std::lock_guard<std::mutex> lock(vsyncMutex);

	if ( (refreshLastPost <= 0.0) || ((now - refreshLastPost) > 0.25) )
	{
		return PACING_VSYNC_NO_SWAPS;
	}
	return (refreshPeriod > 0.0) ? PACING_VSYNC_LOCKED : PACING_VSYNC_MEASURING;
}

static void updateRefreshEstimate( double period )
{
	if ( refreshPeriod <= 0.0 )
	{
		if ( refreshWarmup < refreshWarmupSamples )
		{
			refreshWarmup++;
			return;
		}
		refreshBoot[refreshBootCount++] = period;

		if ( refreshBootCount == refreshBootSamples )
		{
			std::sort( refreshBoot, refreshBoot + refreshBootCount );
			refreshPeriod = refreshBoot[refreshBootCount / 2];
			refreshBootCount = 0;
			refreshRejects = 0;
		}
		return;
	}

	if ( period > (refreshPeriod * 0.75) && period < (refreshPeriod * 1.25) )
	{
		refreshPeriod += (period - refreshPeriod) * (1.0 / 64.0);
		refreshRejects = 0;
	}
	else if ( ++refreshRejects >= refreshMaxRejects )
	{	// Display change or a long stall; measure again
		refreshPeriod    = 0.0;
		refreshWarmup    = 0;
		refreshBootCount = 0;
		refreshRejects   = 0;
	}
}

void videoVsyncSignalPost(void)
{
	double now = std::chrono::duration<double>( std::chrono::steady_clock::now().time_since_epoch() ).count();
	{
		std::lock_guard<std::mutex> lock(vsyncMutex);

		if ( refreshLastPost > 0.0 )
		{
			updateRefreshEstimate( now - refreshLastPost );
		}
		refreshLastPost = now;
		vsyncPending = true;
	}
	vsyncCond.notify_one();
}

// Frames the emulator is owed for one swap, rounded to an exact ratio when the
// display rate is within a percent of an integer multiple or divisor of the frame rate.
static double vsyncFramesPerSwap(void)
{
	double f = refreshPeriod / desired_frametime;

	if ( f >= 1.0 )
	{
		double n = std::floor( f + 0.5 );

		if ( std::fabs( (f / n) - 1.0 ) < refreshSnapTolerance )
		{
			f = n;
		}
	}
	else if ( f > 0.0 )
	{
		double k = std::floor( (1.0 / f) + 0.5 );

		if ( std::fabs( (f * k) - 1.0 ) < refreshSnapTolerance )
		{
			f = 1.0 / k;
		}
	}
	return f;
}

int getTimingMode(void)
{
	if ( useVsyncSync )
	{
		return TIMING_MECH_VSYNC;
	}
	if ( usePreciseSleep )
	{
		return TIMING_MECH_PRECISE;
	}
#ifdef __linux__
	if ( useTimerFD )
	{
		return TIMING_MECH_TIMERFD;
	}
#endif
	return TIMING_MECH_SLEEP;
}

int setTimingMode( int mode )
{
#ifdef __linux__
	useTimerFD = (mode == TIMING_MECH_TIMERFD);
#endif
	useVsyncSync = (mode == TIMING_MECH_VSYNC);
	usePreciseSleep = (mode == TIMING_MECH_PRECISE);
	resetVsyncState();
	videoVsyncResetRefresh();

	if ( useVsyncSync )
	{
		vsyncMonitorStart();
	}
	else
	{
		vsyncMonitorStop();
	}
	return 0;
}

// Called with timingAverageMutex held.
static void clearTimingAverages(void)
{
	framePeriodAverage.clear();
	frameDeltaAverage.clear();
	frameIdleAverage.clear();
	frameWorkAverage.clear();
	frameIdlePercentAverage.clear();
	frameWorkPercentAverage.clear();
	videoPeriodAverage.clear();
	emuLatencyAverage.clear();
}

void setFrameTimingSampleCount(unsigned int count)
{
	if (count < 2 || count > 10000)
	{
		std::fprintf(stderr, "Invalid frame timing sample count: %u\n", count);
		return;
	}
	std::lock_guard<std::mutex> lock(timingAverageMutex);
	if (timingSampleCount != count)
	{
		timingSampleCount = count;
		clearTimingAverages();
	}
}

void setFrameTimingEnable( bool enable )
{
	std::lock_guard<std::mutex> lock(timingAverageMutex);
	if (keepFrameTimeStats != enable)
	{
		clearTimingAverages();
		videoLastTs = 0.0;
	}
	keepFrameTimeStats = enable;
}

int  getFrameTimingStats( struct frameTimingStat_t *stats )
{
	stats->enabled   = keepFrameTimeStats;
	stats->lateCount = frameLateCounter;
	stats->swapCount = presentSwapCount;
	stats->repeatCount = presentRepeatCount;
	stats->dropCount = presentDropCount;

	stats->frameTimeAbs.tgt = desired_frametime;
	stats->frameTimeAbs.cur = frameDeltaCur;
	stats->frameTimeAbs.min = frameDeltaMin;
	stats->frameTimeAbs.max = frameDeltaMax;

	stats->frameTimeDel.tgt = 0.0;
	stats->frameTimeDel.cur = frameDeltaCur - desired_frametime;
	stats->frameTimeDel.min = frameDeltaMin - desired_frametime;
	stats->frameTimeDel.max = frameDeltaMax - desired_frametime;

	stats->frameTimeIdle.tgt = desired_frametime * 0.50;
	stats->frameTimeIdle.cur = frameIdleCur;
	stats->frameTimeIdle.min = frameIdleMin;
	stats->frameTimeIdle.max = frameIdleMax;

	stats->frameTimeWork.tgt = desired_frametime - stats->frameTimeIdle.tgt;
	stats->frameTimeWork.cur = desired_frametime - frameIdleCur;
	stats->frameTimeWork.min = desired_frametime - frameIdleMax;
	stats->frameTimeWork.max = desired_frametime - frameIdleMin;

	if ( stats->frameTimeWork.cur < 0 )
	{
		stats->frameTimeWork.cur = 0;
	}
	if ( stats->frameTimeWork.min < 0 )
	{
		stats->frameTimeWork.min = 0;
	}
	if ( stats->frameTimeWork.max < 0 )
	{
		stats->frameTimeWork.max = 0;
	}

	stats->videoTimeDel.tgt = desired_frametime;
	stats->videoTimeDel.cur = videoPeriodCur;
	stats->videoTimeDel.min = videoPeriodMin;
	stats->videoTimeDel.max = videoPeriodMax;

	stats->emuSignalDelay.tgt = 0.0;
	stats->emuSignalDelay.cur = emuLatencyCur;
	stats->emuSignalDelay.min = emuLatencyMin;
	stats->emuSignalDelay.max = emuLatencyMax;

	{
		std::lock_guard<std::mutex> lock(timingAverageMutex);
		stats->frameTimeAbs.avg = stats->frameTimeDel.avg = 0.0;
		stats->frameTimeIdle.avg = stats->frameTimeWork.avg = 0.0;
		stats->videoTimeDel.avg = stats->emuSignalDelay.avg = 0.0;
		stats->frameIdlePercentAvg = stats->frameWorkPercentAvg = 0.0;
		stats->frameTimeAbs.stddev = stats->frameTimeDel.stddev = 0.0;
		stats->frameTimeIdle.stddev = stats->frameTimeWork.stddev = 0.0;
		stats->videoTimeDel.stddev = stats->emuSignalDelay.stddev = 0.0;
		stats->frameIdlePercentStddev = stats->frameWorkPercentStddev = 0.0;
		stats->frameAverageValid = framePeriodAverage.result(stats->frameTimeAbs.avg, stats->frameTimeAbs.stddev);
		frameDeltaAverage.result(stats->frameTimeDel.avg, stats->frameTimeDel.stddev);
		frameIdleAverage.result(stats->frameTimeIdle.avg, stats->frameTimeIdle.stddev);
		frameWorkAverage.result(stats->frameTimeWork.avg, stats->frameTimeWork.stddev);
		frameIdlePercentAverage.result(stats->frameIdlePercentAvg, stats->frameIdlePercentStddev);
		frameWorkPercentAverage.result(stats->frameWorkPercentAvg, stats->frameWorkPercentStddev);
		stats->videoAverageValid = videoPeriodAverage.result(stats->videoTimeDel.avg, stats->videoTimeDel.stddev);
		stats->signalAverageValid = emuLatencyAverage.result(stats->emuSignalDelay.avg, stats->emuSignalDelay.stddev);
	}
	return 0;
}

void videoBufferSwapMark(void)
{
	if ( keepFrameTimeStats )
	{
		std::lock_guard<std::mutex> lock(timingAverageMutex);
		if (!keepFrameTimeStats)
			return;
		double ts = getHighPrecTimeStamp();

		if (videoLastTs <= 0.0)
		{
			videoLastTs = ts;
			return;
		}
		videoPeriodCur = ts - videoLastTs;
		videoPeriodAverage.add(videoPeriodCur, timingSampleCount);

		if ( videoPeriodCur < videoPeriodMin )
		{
			videoPeriodMin = videoPeriodCur;
		}
		if ( videoPeriodCur > videoPeriodMax )
		{
			videoPeriodMax = videoPeriodCur;
		}
		videoLastTs = ts;
	}
}

void emuSignalSendMark(void)
{
	if ( keepFrameTimeStats )
	{
		emuSignalTx.readNew();
	}
}

void guiSignalRecvMark(void)
{
	if ( keepFrameTimeStats )
	{
		guiSignalRx.readNew();
		emuSignalLatency = guiSignalRx - emuSignalTx;

		emuLatencyCur = emuSignalLatency.toSeconds();

		{
			std::lock_guard<std::mutex> lock(timingAverageMutex);
			if (keepFrameTimeStats)
				emuLatencyAverage.add(emuLatencyCur, timingSampleCount);
		}
		if ( emuLatencyCur < emuLatencyMin )
		{
			emuLatencyMin = emuLatencyCur;
		}
		if ( emuLatencyCur > emuLatencyMax )
		{
			emuLatencyMax = emuLatencyCur;
		}
	}
}

void resetFrameTiming(void)
{
	{
		std::lock_guard<std::mutex> lock(timingAverageMutex);
		clearTimingAverages();
		videoLastTs = 0.0;
	}
	frameLateCounter = 0;
	presentSwapCount = 0;
	presentRepeatCount = 0;
	presentDropCount = 0;
	memset( presentPattern, ' ', sizeof(presentPattern) );
	frameDeltaMax = 0.0;
	frameDeltaMin = 1.0;
	frameIdleMax = 0.0;
	frameIdleMin = 1.0;
	videoPeriodMin = 1.0;
	videoPeriodMax = 0.0;
	emuLatencyMin =  1.0;
	emuLatencyMax =  0.0;
}

void videoFrameTransferMark(uint32_t frameId)
{
#ifdef __FCEU_TEST_SERVER_ENABLE__
	testPresentationMark("transfer", frameId);
#endif
	// The blit count restarts when the video is reinitialized; start a new baseline
	if ( presentHaveLatest && (frameId < presentLatestId) )
	{
		presentHaveShown = false;
	}
	presentLatestId = frameId;
	presentHaveLatest = true;
}

void clearFramePresentHistory(void)
{
	memset( presentPattern, ' ', sizeof(presentPattern) );
	presentPatternHead = 0;
	presentHaveLatest = false;
	presentHaveShown = false;
}

void videoFramePresentMark(void)
{
	char c;

	if ( !presentHaveLatest )
	{
		return;
	}

	if ( !presentHaveShown )
	{
		presentHaveShown = true;
		presentShownId = presentLatestId;
		c = 'N';
	}
	else if ( presentLatestId == presentShownId )
	{
		presentRepeatCount++;
		c = 'R';
	}
	else
	{
		uint32_t lost = presentLatestId - presentShownId - 1;

		presentShownId = presentLatestId;

		if ( lost )
		{
			presentDropCount += lost;
			for (uint32_t i = 0; i < lost; i++)
			{
				presentPattern[presentPatternHead] = 'D';
				presentPatternHead = (presentPatternHead + 1) % presentPatternLen;
			}
			c = 'N';
		}
		else
		{
			c = 'N';
		}
	}
	presentSwapCount++;
#ifdef __FCEU_TEST_SERVER_ENABLE__
	testPresentationMark("present", presentLatestId);
#endif
	presentPattern[presentPatternHead] = c;
	presentPatternHead = (presentPatternHead + 1) % presentPatternLen;
}

int getFramePresentPattern(char *buf, int bufSize)
{
	int n = 0;

	for (int i = 0; (i < presentPatternLen) && (n < (bufSize - 1)); i++)
	{
		char c = presentPattern[(presentPatternHead + i) % presentPatternLen];

		if ( c > ' ' )
		{
			buf[n++] = c;
		}
	}
	buf[n] = 0;
	return n;
}

void setLoadInjection(const loadInjection_t &conf)
{
	loadEnabled   = conf.enabled;
	loadEmuDelay  = conf.emuDelayMs;
	loadEmuEvery  = (conf.emuEveryN < 1) ? 1 : conf.emuEveryN;
	loadDrawDelay = conf.drawDelayMs;
	loadDrawEvery = (conf.drawEveryN < 1) ? 1 : conf.drawEveryN;
}

void getLoadInjection(loadInjection_t &conf)
{
	conf.enabled     = loadEnabled;
	conf.emuDelayMs  = loadEmuDelay;
	conf.emuEveryN   = loadEmuEvery;
	conf.drawDelayMs = loadDrawDelay;
	conf.drawEveryN  = loadDrawEvery;
}

static void busyWaitMs( double ms )
{
	auto end = std::chrono::steady_clock::now() + std::chrono::duration<double, std::milli>(ms);

	while ( std::chrono::steady_clock::now() < end )
	{
	}
}

// Artificial load slows the game down, which hardcore mode does not allow.
static bool loadInjectionActive(void)
{
	return loadEnabled && !FCEU_HardcoreActive();
}

void injectEmuLoad(void)
{
	static int count = 0;

	if ( (loadEmuDelay > 0.0) && loadInjectionActive() )
	{
		if ( ++count >= loadEmuEvery )
		{
			count = 0;
			busyWaitMs( loadEmuDelay );
		}
	}
}

void injectDrawLoad(void)
{
	static int count = 0;

	if ( (loadDrawDelay > 0.0) && loadInjectionActive() )
	{
		if ( ++count >= loadDrawEvery )
		{
			count = 0;
			busyWaitMs( loadDrawDelay );
		}
	}
}

/* LOGMUL = exp(log(2) / 3)
 *
 * This gives us a value such that if we do x*=LOGMUL three times,
 * then after that, x is twice the value it was before.
 *
 * This gives us three speed steps per order of magnitude.
 *
 */
#define LOGMUL 1.259921049894873

/**
 * Refreshes the FPS throttling variables.
 */
void
RefreshThrottleFPS(void)
{
	double hz;
	int32_t fps = FCEUI_GetDesiredFPS(); // Do >> 24 to get in Hz
	int32_t T;

	// Hardcore mode only allows normal speed.
	if ( FCEU_HardcoreActive() )
	{
		g_fpsScale = Normal;
		MaxSpeed = false;
	}

	hz = ( ((double)fps) / 16777216.0 );

	desired_frametime = 1.0 / ( hz * g_fpsScale );

	if ( useIntFrameRate )
	{
		hz = (double)( (int)(hz) );

		frmRateAdjRatio = (1.0 / ( hz * g_fpsScale )) / desired_frametime;

		//printf("frameAdjRatio:%f \n", frmRateAdjRatio );
	}
	else
	{
		frmRateAdjRatio = 1.000000f;
	}
	desired_frametime = 1.0 / ( hz * g_fpsScale );
	desired_frameRate = ( hz * g_fpsScale );
	baseframeRate = hz;

	T = (int32_t)( desired_frametime * 1000.0 );

	if ( T < 0 ) T = 1;

	DesiredFrameTime.fromSeconds( desired_frametime );
	HalfFrameTime = DesiredFrameTime / 2;
	QuarterFrameTime = DesiredFrameTime / 4;
	DoubleFrameTime = DesiredFrameTime * 2;

	//printf("FrameTime: %f  %f  %f  %f \n", DesiredFrameTime.toSeconds(),
	//		HalfFrameTime.toSeconds(), QuarterFrameTime.toSeconds(), DoubleFrameTime.toSeconds() );
	//printf("FrameTime: %llu  %llu  %f  %lf \n", fps, fps >> 24, hz, desired_frametime );

	Lasttime.zero();
	Nexttime.zero();
	InFrame=0;
	resetVsyncState();

#ifdef __linux__
	setTimer( hz * g_fpsScale );
#endif

}

double getBaseFrameRate(void)
{
	return baseframeRate;
}

double getFrameRate(void)
{
	return desired_frameRate;
}

double getFrameRateAdjustmentRatio(void)
{
	return frmRateAdjRatio;
}

static int highPrecSleep( FCEU::timeStampRecord &ts )
{
	int ret = 0;
#if defined(__linux__) || defined(__APPLE__) || defined(__unix__)
	struct timespec req, rem;
	
	req = ts.toTimeSpec();

	ret = nanosleep( &req, &rem );
#else
	SDL_Delay( ts.toMilliSeconds() );
#endif
	return ret;
}

// Waits for time_left. With the precise mechanism, a wait that ends at the frame deadline sleeps to
// shortly before it and spins for the rest; partial waits and paused waits only sleep.
static void frameWait( FCEU::timeStampRecord &time_left, bool endsAtDeadline )
{
	if ( usePreciseSleep && endsAtDeadline )
	{
		FCEU::preciseSleepFor( std::chrono::microseconds( time_left.toMicroSeconds() ) );
	}
	else
	{
		highPrecSleep( time_left );
	}
}

static void recordFrameStats( FCEU::timeStampRecord cur_time, FCEU::timeStampRecord idleStart )
{
	if ( !keepFrameTimeStats )
	{
		return;
	}
	FCEU::timeStampRecord diffTime = (cur_time - Lasttime);

	frameDeltaCur = diffTime.toSeconds();

	if ( frameDeltaCur < frameDeltaMin )
	{
		frameDeltaMin = frameDeltaCur;
	}
	if ( frameDeltaCur > frameDeltaMax )
	{
		frameDeltaMax = frameDeltaCur;
	}

	diffTime = (cur_time - idleStart);

	frameIdleCur = diffTime.toSeconds();

	{
		std::lock_guard<std::mutex> lock(timingAverageMutex);
		if (keepFrameTimeStats)
		{
			framePeriodAverage.add(frameDeltaCur, timingSampleCount);
			frameDeltaAverage.add(frameDeltaCur - desired_frametime, timingSampleCount);
			frameIdleAverage.add(frameIdleCur, timingSampleCount);
			const double work = std::max(0.0, desired_frametime - frameIdleCur);
			frameWorkAverage.add(work, timingSampleCount);
			frameIdlePercentAverage.add(100.0 * frameIdleCur / desired_frametime, timingSampleCount);
			frameWorkPercentAverage.add(100.0 * work / desired_frametime, timingSampleCount);
		}
	}
	if ( frameIdleCur < frameIdleMin )
	{
		frameIdleMin = frameIdleCur;
	}
	if ( frameIdleCur > frameIdleMax )
	{
		frameIdleMax = frameIdleCur;
	}
}

// Returns 0 when the frame is done waiting, 1 to keep waiting for the next
// swap, or -1 when no swaps are arriving and the timer path must pace the frame.
static int vsyncThrottle( FCEU::timeStampRecord &cur_time, FCEU::timeStampRecord idleStart )
{
	double lateLimit;

	{
		std::unique_lock<std::mutex> lock(vsyncMutex);

		if ( refreshPeriod <= 0.0 )
		{	// Still measuring the display refresh; pace frames with the timer
			vsyncPending = false;
			return -1;
		}

		if ( vsyncCredit < (1.0 - 1e-6) )
		{
			if ( vsyncStale && !vsyncPending )
			{
				return -1;
			}
			if ( !vsyncCond.wait_for( lock, vsyncWaitTimeout, [] { return vsyncPending; } ) )
			{
				vsyncStale = true;
				return -1;
			}
			vsyncPending = false;
			vsyncStale   = false;

			if ( refreshPeriod <= 0.0 )
			{	// Estimate was dropped while waiting
				return -1;
			}

			double perSwap = vsyncFramesPerSwap();
			double maxCredit = ((perSwap > 1.0) ? perSwap : 1.0) + 1.0;

			vsyncCredit += perSwap;

			// Bound the backlog so a stalled frame does not trigger a burst of catch up frames
			if ( vsyncCredit > maxCredit )
			{
				vsyncCredit = maxCredit;
			}

			if ( vsyncCredit < (1.0 - 1e-6) )
			{
				return 1; /* Display is faster than the frame rate; skip this swap */
			}
		}
		// Frames land on swaps, so the longest expected gap is a whole number of swaps
		lateLimit = (std::ceil( (desired_frametime / refreshPeriod) - 1e-6 ) + 0.5) * refreshPeriod;

		vsyncCredit -= 1.0;
	}
	cur_time.readNew();

	if ( !Lasttime.isZero() )
	{
		recordFrameStats( cur_time, idleStart );

		FCEU::timeStampRecord diffTime = (cur_time - Lasttime);

		if ( diffTime.toSeconds() > lateLimit )
		{
			frameLateCounter++;
		}
	}
	NetPlayThrottleControl();

	// Keep the timer path state current in case it takes over
	Lasttime = cur_time;
	Nexttime = Lasttime + DesiredFrameTime;
	Latetime = Nexttime + HalfFrameTime;
	InFrame = 0;

	return 0;
}

/**
 * Perform FPS speed throttling by delaying until the next time slot.
 */
int
SpeedThrottle(void)
{
	FCEU_PROFILE_FUNC("EMU frame pacing wait");
	bool isEmuPaused = FCEUI_EmulationPaused() ? true : false;
	bool noWaitActive = (NoWaiting & 0x01) ? true : false;
	bool turboActive = (turbo || noWaitActive || NetPlaySkipWait());

	// If Emulator is paused, don't waste CPU cycles spinning on nothing.
	if ( !isEmuPaused && ((g_fpsScale >= 32) || turboActive) )
	{
		//printf("Skip Wait\n");
		return 0; /* Done waiting */
	}
	FCEU::timeStampRecord cur_time, idleStart, time_left;
    
	cur_time.readNew();
	idleStart = cur_time;

	if ( useVsyncSync && !isEmuPaused )
	{
		int ret = vsyncThrottle( cur_time, idleStart );

		if ( ret >= 0 )
		{
			return ret;
		}
	}

	if (Lasttime.isZero())
	{
		//printf("Lasttime Reset\n");
		Lasttime = cur_time;
		Latetime = Lasttime + DoubleFrameTime;
	}
    
	if (!InFrame)
	{
		InFrame = 1;
		Nexttime = Lasttime + DesiredFrameTime;
		Latetime = Nexttime + HalfFrameTime;
	}
    
	if (cur_time >= Nexttime)
	{
		time_left.zero();
	}
	else
	{
		time_left = Nexttime - cur_time;
	}
    
	// If Emulator is paused, ensure that sleep time cannot be zero
	// we don't want to waste a full CPU core on nothing.
	if (isEmuPaused)
	{
		if (time_left.toMilliSeconds() < 1)
		{
			time_left.fromMilliSeconds(1);
		}
	}

	if (time_left.toMilliSeconds() > 50)
	{
		time_left.fromMilliSeconds(50);
		/* In order to keep input responsive, don't wait too long at once */
		/* 50 ms wait gives us a 20 Hz responsetime which is nice. */
	}
	else
	{
		InFrame = 0;
	}

	//fprintf(stderr, "attempting to sleep %Ld ms, frame complete=%s\n",
	//	time_left, InFrame?"no":"yes");

#ifdef __linux__
	if ( timerfd != -1 )
	{
		uint64_t val;

		if ( read( timerfd, &val, sizeof(val) ) > 0 )
		{
			if ( val > 1 )
			{
				frameLateCounter += (val - 1);
				//printf("Late Frame: %u \n", frameLateCounter);
			}
		}
	}
	else if ( !time_left.isZero() )
	{
		frameWait( time_left, !InFrame && !isEmuPaused );
	}
	else
	{
		if ( cur_time >= Latetime )
		{
			frameLateCounter++;
			//printf("Late Frame: %u  - %llu ms\n", frameLateCounter, cur_time - Latetime);
		}
	}
#else
	if ( !time_left.isZero() )
	{
		frameWait( time_left, !InFrame && !isEmuPaused );
	}
	else
	{
		if ( cur_time >= Latetime )
		{
			frameLateCounter++;
			//printf("Late Frame: %u  - %llu ms\n", frameLateCounter, cur_time - Latetime);
		}
	}
#endif
    
	cur_time.readNew();

	if ( cur_time >= (Nexttime - QuarterFrameTime) )
	{
		recordFrameStats( cur_time, idleStart );
		NetPlayThrottleControl();

		Lasttime = Nexttime;
		Nexttime = Lasttime + DesiredFrameTime;
		Latetime = Nexttime + HalfFrameTime;

		if ( cur_time >= Nexttime )
		{
			Lasttime = cur_time;
			Nexttime = Lasttime + DesiredFrameTime;
			Latetime = Nexttime + HalfFrameTime;
		}

		return 0; /* Done waiting */
	}

	return 1; /* Must still wait some more */
}

/**
 * Set the emulation speed throttling to the next entry in the speed table.
 */
void IncreaseEmulationSpeed(void)
{
	g_fpsScale *= LOGMUL;
    
	if (g_fpsScale > Fastest) g_fpsScale = Fastest;

	RefreshThrottleFPS();
     
	FCEU_DispMessage("Emulation speed %.1f%%",0, g_fpsScale*100.0);
}

/**
 * Set the emulation speed throttling to the previous entry in the speed table.
 */
void DecreaseEmulationSpeed(void)
{
	g_fpsScale /= LOGMUL;
	if(g_fpsScale < Slowest)
		g_fpsScale = Slowest;

	RefreshThrottleFPS();

	FCEU_DispMessage("Emulation speed %.1f%%",0, g_fpsScale*100.0);
}

int CustomEmulationSpeed(int spdPercent)
{
   if ( spdPercent < 1 )
   {
      return -1;
   }
	g_fpsScale = ((double)spdPercent) / 100.0f;

	if (g_fpsScale < Slowest)
	{
		g_fpsScale = Slowest;
	}
	else if (g_fpsScale > Fastest)
	{
		g_fpsScale = Fastest;
	}

	RefreshThrottleFPS();

	FCEU_DispMessage("Emulation speed %.1f%%",0, g_fpsScale*100.0);

   return 0;
}

int NetPlayThrottleControl()
{
	NetPlayClient *client = NetPlayClient::GetInstance();

	if (client)
	{
		uint32_t inputAvailCount = client->inputAvailableCount();
		const uint32_t tailTarget = client->tailTarget;

		double targetDelta = static_cast<double>( static_cast<intptr_t>(inputAvailCount) - static_cast<intptr_t>(tailTarget) );

		// Simple linear FPS scaling adjustment based on target error.
		constexpr double speedUpSlope = (0.05) / (10.0);
		double newScale = 1.0 + (targetDelta * speedUpSlope);

		if (newScale != g_fpsScale)
		{
			double hz;
			int32_t fps = FCEUI_GetDesiredFPS(); // Do >> 24 to get in Hz
			int32_t T;

			g_fpsScale = newScale;

			hz = ( ((double)fps) / 16777216.0 );

			desired_frametime = 1.0 / ( hz * g_fpsScale );

			if ( useIntFrameRate )
			{
				hz = (double)( (int)(hz) );

				frmRateAdjRatio = (1.0 / ( hz * g_fpsScale )) / desired_frametime;

				//printf("frameAdjRatio:%f \n", frmRateAdjRatio );
			}
			else
			{
				frmRateAdjRatio = 1.000000f;
			}
			desired_frametime = 1.0 / ( hz * g_fpsScale );
			desired_frameRate = ( hz * g_fpsScale );
			baseframeRate = hz;

			T = (int32_t)( desired_frametime * 1000.0 );

			if ( T < 0 ) T = 1;

			DesiredFrameTime.fromSeconds( desired_frametime );
			HalfFrameTime = DesiredFrameTime / 2;
			QuarterFrameTime = DesiredFrameTime / 4;
			DoubleFrameTime = DesiredFrameTime * 2;
		}
		//printf("NetPlayCPUThrottle: %f   %f    %f  Target:%u  InputAvail:%u\n", newScale, desired_frameRate, targetDelta, tailTarget, inputAvailCount);
	}

   return 0;
}


/**
 * Set the emulation speed throttling to a specific value.
 */
void
FCEUD_SetEmulationSpeed(int cmd)
{
	MaxSpeed = false;
    
	switch(cmd) {
	case EMUSPEED_SLOWEST:
		g_fpsScale = Slowest;
		break;
	case EMUSPEED_SLOWER:
		DecreaseEmulationSpeed();
		break;
	case EMUSPEED_NORMAL:
		g_fpsScale = Normal;
		break;
	case EMUSPEED_FASTER:
		IncreaseEmulationSpeed();
		break;
	case EMUSPEED_FASTEST:
		g_fpsScale = Fastest;
		MaxSpeed = true;
		break;
	default:
		return;
	}

	RefreshThrottleFPS();

	FCEU_DispMessage("Emulation speed %.1f%%",0, g_fpsScale*100.0);
}
