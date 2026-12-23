// fceuWrapper.h
//
#include "Qt/config.h"
#include "Qt/dface.h"

//*****************************************************************
// Define Global Variables to be shared with FCEU Core
//*****************************************************************
extern int dendy;
extern int eoptions;
extern int isLoaded;
extern int pal_emulation;
extern int gametype;
extern int closeFinishedMovie;
extern bool turbo;
extern bool swapDuty;
extern bool pauseAfterPlayback;
extern bool suggestReadOnlyReplay;
extern bool emulatorCycleToggle;
extern bool showStatusIconOpt;
extern bool drawInputAidsEnable;
extern bool usePaletteForVideoBg;
extern unsigned int gui_draw_area_width;
extern unsigned int gui_draw_area_height;
extern unsigned int emulatorCycleCount;
extern double emulatorMeasuredFps;

// global configuration object
extern Config *g_config;

//int LoadGame(const char *path, bool silent = false, bool netPlayRequested = false);
int CloseGame(void);
int reloadLastGame(void);
int LoadGameFromLua( const char *path );

int  fceuWrapperPreInit( int argc, char *argv[] );
int  fceuWrapperInit( int argc, char *argv[] );
int  fceuWrapperMemoryCleanup( void );
int  fceuWrapperClose( void );
int  fceuWrapperUpdate( void );
int  fceuWrapperLock(void);
int  fceuWrapperLock(const char *filename, int line, const char *func);
bool fceuWrapperTryLock(int timeout = 1000);
bool fceuWrapperTryLock(const char *filename, int line, const char *func, int timeout = 1000);
bool fceuWrapperIsLocked(void);
void fceuWrapperUnLock(void);
void fceuWrapperYieldLock(void);
int  fceuWrapperReleaseLock(void);
void fceuWrapperReacquireLock(int depth);
int  fceuWrapperSoftReset(void);
int  fceuWrapperHardReset(void);
int  fceuWrapperTogglePause(void);
bool fceuWrapperGameLoaded(void);
// Region the loaded game must run in (0 = NTSC, 1 = PAL, 2 = Dendy), from the region
// settings, or the game's own region when hardcore mode is active.
int  fceuWrapperRegionForGame(void);
void fceuWrapperRequestAppExit(void);
void fceuWrapperClearArchiveFileLoadIndex(void);
void fceuWrapperSetArchiveFileLoadIndex(int idx);
#ifdef __FCEU_TEST_SERVER_ENABLE__
void fceuWrapperTestModeEnable(void);
void fceuWrapperTestModeDisable(void);
void fceuWrapperTestPause(void);
void fceuWrapperTestSetRealtime(bool enabled, bool paused);
int fceuWrapperTestFrameAdvance(int frames, int timeoutMs);
#endif

class  fceuScopedLock
{
	public:
		fceuScopedLock(const char *filename, int lineNum, const char *func)
		{
			fceuWrapperLock( filename, lineNum, func );
		}

		~fceuScopedLock(void)
		{
			fceuWrapperUnLock();
		}
};

// Nested scopes temporarily pause a loaded game. An explicit wrapper pause
// toggle takes ownership of the pause state.
class  fceuScopedPause
{
	public:
		explicit fceuScopedPause(bool enabled = true);
		~fceuScopedPause(void);

		fceuScopedPause(const fceuScopedPause&) = delete;
		fceuScopedPause& operator=(const fceuScopedPause&) = delete;
		fceuScopedPause(fceuScopedPause&&) = delete;
		fceuScopedPause& operator=(fceuScopedPause&&) = delete;

	private:
		const bool enabled;
};

// Temporarily releases one lock level already owned by the current thread.
class  fceuScopedUnlock
{
	public:
		fceuScopedUnlock(const char *filename, int lineNum, const char *func)
			: filename(filename), lineNum(lineNum), func(func)
		{
			fceuWrapperUnLock();
		}

		~fceuScopedUnlock(void)
		{
			fceuWrapperLock( filename, lineNum, func );
		}

		fceuScopedUnlock(const fceuScopedUnlock&) = delete;
		fceuScopedUnlock& operator=(const fceuScopedUnlock&) = delete;
		fceuScopedUnlock(fceuScopedUnlock&&) = delete;
		fceuScopedUnlock& operator=(fceuScopedUnlock&&) = delete;

	private:
		const char *filename;
		int lineNum;
		const char *func;
};

#define  FCEU_WRAPPER_LOCK()   \
	fceuWrapperLock( __FILE__, __LINE__, __func__ )

#define  FCEU_WRAPPER_TRYLOCK(timeout)   \
	fceuWrapperTryLock( __FILE__, __LINE__, __func__, timeout )

#define  FCEU_WRAPPER_UNLOCK()   \
	fceuWrapperUnLock()

#define  FCEU_WRAPPER_SCOPED_LOCK_CONCAT_INNER(a, b)  a ## b
#define  FCEU_WRAPPER_SCOPED_LOCK_CONCAT(a, b)  FCEU_WRAPPER_SCOPED_LOCK_CONCAT_INNER(a, b)

#define  FCEU_WRAPPER_SCOPED_LOCK()  \
	fceuScopedLock FCEU_WRAPPER_SCOPED_LOCK_CONCAT(fceuScopedLock_, __LINE__)(__FILE__, __LINE__, __func__)

#define  FCEU_WRAPPER_SCOPED_UNLOCK()  \
	fceuScopedUnlock FCEU_WRAPPER_SCOPED_LOCK_CONCAT(fceuScopedUnlock_, __LINE__)(__FILE__, __LINE__, __func__)
