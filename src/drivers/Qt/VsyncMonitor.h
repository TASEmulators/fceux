// VsyncMonitor.h
#pragma once

// Display vblank monitor thread for the Video VSync timing mechanism.
//
// On Windows a dedicated thread blocks on the vertical blank interrupt of the
// display that shows the main window, and posts each vblank to the emulation
// thread with videoVsyncSignalPost(). This does not depend on when the GUI thread
// buffer swaps complete, which under the desktop compositor are not display paced.
// On other platforms the monitor is not supported and the functions do nothing.

// True when this platform can monitor the display vblank
bool vsyncMonitorSupported(void);

// Start or stop the monitor thread; call from the GUI thread
void vsyncMonitorStart(void);
void vsyncMonitorStop(void);

// True while the thread is receiving vblanks and posting them. The video viewers
// must not post their buffer swaps while this is true.
bool vsyncMonitorActive(void);

// Native handle of the main window (HWND on Windows); its display is monitored
void vsyncMonitorSetWindow(void *nativeWindow);

// Called by the OpenGL viewer when it starts drawing a frame, and after the vsynced swap
// while the monitor is active. Under the desktop compositor the swap can return before
// the frame is shown; the wait blocks until the first display vblank after the draw
// began (at most 1.5 refresh periods), which is when the compositor shows the frame,
// so swap timing follows the display. It returns at once if that vblank already passed.
// The Vulkan viewer does not wait, so its GUI thread stays free for other windows.
void vsyncMonitorDrawBegin(void);
void vsyncMonitorWaitPresent(void);

// Milliseconds the GUI thread should wait before starting a draw, so the draw begins
// shortly (about 4 ms) before the predicted next vblank and any blocking in the swap
// is short. Until then the GUI thread services other events. Returns 0 to draw now,
// or when the monitor is not active.
int vsyncMonitorDrawDelayMs(void);
