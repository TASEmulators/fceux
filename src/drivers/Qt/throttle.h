// throttle.h
int SpeedThrottle(void);
void RefreshThrottleFPS(void);
int getTimingMode(void);
int setTimingMode(int mode);

// Timing mechanism ids as stored in SDL.EmuTimingMech
enum
{
	TIMING_MECH_SLEEP = 0,   // nanosleep / SDL_Delay
	TIMING_MECH_TIMERFD = 1, // Linux timerfd
	TIMING_MECH_VSYNC = 2,   // Paced by video buffer swaps in the GUI thread, or the vblank monitor thread on Windows
	TIMING_MECH_PRECISE = 3  // Sleep to shortly before the frame deadline, then spin
};

// Called from the GUI thread after each vsync paced buffer swap
void videoVsyncSignalPost(void);
// Measured swap-to-swap period in seconds; 0 until enough swaps were observed
double videoVsyncRefreshPeriod(void);

// How frames are currently paced, for display purposes
enum
{
	PACING_TIMER = 0,        // sleep, timerfd or precise mechanism selected
	PACING_VSYNC_MEASURING,  // Video VSync selected; measuring the refresh period (timer paced)
	PACING_VSYNC_LOCKED,     // Video VSync selected and locked to the display
	PACING_VSYNC_NO_SWAPS    // Video VSync selected but no swaps arrive (timer paced fallback)
};
int getFramePacingState(void);
// Discard the measured period, for example when the window moves to another screen
void videoVsyncResetRefresh(void);

struct frameTimingStat_t
{

	struct {
		double tgt;
		double cur;
		double avg;
		double stddev;
		double min;
		double max;
	} frameTimeAbs;

	struct {
		double tgt;
		double cur;
		double avg;
		double stddev;
		double min;
		double max;
	} frameTimeDel;

	struct {
		double tgt;
		double cur;
		double avg;
		double stddev;
		double min;
		double max;
	} frameTimeWork;

	struct {
		double tgt;
		double cur;
		double avg;
		double stddev;
		double min;
		double max;
	} frameTimeIdle;

	struct {
		double tgt;
		double cur;
		double avg;
		double stddev;
		double min;
		double max;
	} videoTimeDel;

	struct {
		double tgt;
		double cur;
		double avg;
		double stddev;
		double min;
		double max;
	} emuSignalDelay;

	unsigned int lateCount;
	unsigned int swapCount;   // frames submitted to the display
	unsigned int repeatCount; // submissions that showed the previous frame again
	unsigned int dropCount;   // emulated frames that were never shown

	double frameWorkPercentAvg;
	double frameIdlePercentAvg;
	double frameWorkPercentStddev;
	double frameIdlePercentStddev;
	bool frameAverageValid;
	bool videoAverageValid;
	bool signalAverageValid;
	bool enabled;
};

void resetFrameTiming(void);
// Changing the batch size clears all completed and pending averages.
void setFrameTimingSampleCount(unsigned int count);

// Frame presentation tracking, used from the GUI thread. The transfer mark is
// called when a new emulated frame (identified by its blit count) is copied
// for display, and the present mark when an image is submitted to the display.
void videoFrameTransferMark(uint32_t frameId);
void videoFramePresentMark(void);
// Clear the displayed history and presentation baseline when a ROM is unloaded.
// Timing counters are retained until resetFrameTiming() is called.
void clearFramePresentHistory(void);
// Most recent frame outcomes, oldest first: N shown, R repeated on a refresh, D dropped before a newer frame
int  getFramePresentPattern(char *buf, int bufSize);

// Artificial load for testing the timing mechanisms; a delay of 0 disables that load.
// The settings are kept but not applied while hardcore mode is active.
// Call setLoadInjection from the GUI thread with the emulation wrapper lock held.
struct loadInjection_t
{
	bool   enabled;     // master switch; the delays are ignored while false
	double emuDelayMs;  // busy wait added to every Nth emulated frame
	int    emuEveryN;
	double drawDelayMs; // busy wait added to every Nth video draw on the GUI thread
	int    drawEveryN;
};
void setLoadInjection(const loadInjection_t &conf);
void getLoadInjection(loadInjection_t &conf);
void injectEmuLoad(void);
void injectDrawLoad(void);
void setFrameTimingEnable( bool enable );
int  getFrameTimingStats( struct frameTimingStat_t *stats );
void videoBufferSwapMark(void);
void emuSignalSendMark(void);
void guiSignalRecvMark(void);
double getHighPrecTimeStamp(void);
double getFrameRate(void);
double getFrameRateAdjustmentRatio(void);
double getBaseFrameRate(void);

extern bool useIntFrameRate;
