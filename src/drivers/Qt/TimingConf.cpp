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
//
// TimingConf.cpp
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#ifndef WIN32
#include <unistd.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/resource.h>
#endif

#include <SDL.h>
#include <QHeaderView>
#include <QCloseEvent>
#include <QStandardItemModel>

#include "fceu.h"
#include "Qt/main.h"
#include "Qt/dface.h"
#include "Qt/input.h"
#include "Qt/config.h"
#include "Qt/keyscan.h"
#include "Qt/throttle.h"
#include "Qt/VsyncMonitor.h"
#include "Qt/fceuWrapper.h"
#include "Qt/ConsoleWindow.h"
#include "Qt/TimingConf.h"
#include "Qt/ConsoleUtilities.h"

//----------------------------------------------------------------------------
static bool hasNicePermissions(int val)
{
#ifndef WIN32
	int usrID;
	bool usrRoot;

	usrID = geteuid();

	usrRoot = (usrID == 0);

	if (usrRoot)
	{
		return true;
	}
#ifdef __linux__
	struct rlimit r;

	if (getrlimit(RLIMIT_NICE, &r) == 0)
	{
		int ncur = 20 - r.rlim_cur;

		if (val >= ncur)
		{
			return true;
		}
		//printf("RLim Cur: %lu \n", r.rlim_cur );
		//printf("RLim Max: %lu \n", r.rlim_max );
	}
#endif

#endif
	return false;
}
//----------------------------------------------------------------------------
TimingConfDialog_t::TimingConfDialog_t(QWidget *parent)
	: QDialog(parent)
{
	int opt;
	QVBoxLayout *mainLayout, *vbox;
	QHBoxLayout *hbox;
	QGridLayout *grid;
	QPushButton *closeButton;
	QGroupBox *emuPrioBox, *guiPrioBox;

	setWindowTitle("Timing Configuration");

	mainLayout = new QVBoxLayout();

	emuPrioCtlEna = new QCheckBox(tr("Set Scheduling Parameters at Startup"));
	emuPrioCtlEna->setToolTip(tr("Apply the saved thread scheduling settings at startup. Changes made below affect the running threads immediately and may require privileges."));
	emuPrioCtlEna->setWhatsThis(tr("These options change scheduling priority for the emulation and GUI threads. Real-time policies can make other applications unresponsive if set too aggressively, and the operating system may reject the request."));

	emuPrioBox = new QGroupBox(tr("EMU Thread Scheduling Parameters"));
	guiPrioBox = new QGroupBox(tr("GUI Thread Scheduling Parameters"));
	grid = new QGridLayout();
	emuPrioBox->setLayout(grid);

	mainLayout->addWidget(emuPrioCtlEna);
	mainLayout->addWidget(emuPrioBox);
	mainLayout->addWidget(guiPrioBox);

#ifdef WIN32
	emuSchedPrioBox = new QComboBox();
	guiSchedPrioBox = new QComboBox();
	emuSchedPrioBox->setToolTip(tr("Set the Windows priority for the emulation thread."));
	guiSchedPrioBox->setToolTip(tr("Set the Windows priority for the GUI thread."));

	grid->addWidget(emuSchedPrioBox, 0, 0);

	grid = new QGridLayout();
	guiPrioBox->setLayout(grid);

	grid->addWidget(guiSchedPrioBox, 0, 0);

	emuSchedPrioBox->addItem(tr("Idle"), QThread::IdlePriority);
	emuSchedPrioBox->addItem(tr("Lowest"), QThread::LowestPriority);
	emuSchedPrioBox->addItem(tr("Low"), QThread::LowPriority);
	emuSchedPrioBox->addItem(tr("Normal"), QThread::NormalPriority);
	emuSchedPrioBox->addItem(tr("High"), QThread::HighPriority);
	emuSchedPrioBox->addItem(tr("Highest"), QThread::HighestPriority);
	emuSchedPrioBox->addItem(tr("Time Critical"), QThread::TimeCriticalPriority);
	emuSchedPrioBox->addItem(tr("Inherit"), QThread::InheritPriority);

	guiSchedPrioBox->addItem(tr("Idle"), QThread::IdlePriority);
	guiSchedPrioBox->addItem(tr("Lowest"), QThread::LowestPriority);
	guiSchedPrioBox->addItem(tr("Low"), QThread::LowPriority);
	guiSchedPrioBox->addItem(tr("Normal"), QThread::NormalPriority);
	guiSchedPrioBox->addItem(tr("High"), QThread::HighPriority);
	guiSchedPrioBox->addItem(tr("Highest"), QThread::HighestPriority);
	guiSchedPrioBox->addItem(tr("Time Critical"), QThread::TimeCriticalPriority);
	guiSchedPrioBox->addItem(tr("Inherit"), QThread::InheritPriority);
#else
	emuSchedPolicyBox = new QComboBox();
	emuSchedPrioSlider = new QSlider(Qt::Horizontal);
	emuSchedNiceSlider = new QSlider(Qt::Horizontal);
	emuSchedPrioLabel = new QLabel(tr("Priority (RT)"));
	emuSchedNiceLabel = new QLabel(tr("Priority (Nice)"));

	emuSchedPolicyBox->addItem(tr("SCHED_OTHER"), SCHED_OTHER);
	emuSchedPolicyBox->addItem(tr("SCHED_FIFO"), SCHED_FIFO);
	emuSchedPolicyBox->addItem(tr("SCHED_RR"), SCHED_RR);

	grid->addWidget(new QLabel(tr("Policy")), 0, 0);
	grid->addWidget(emuSchedPolicyBox, 0, 1);
	grid->addWidget(emuSchedPrioLabel, 1, 0);
	grid->addWidget(emuSchedPrioSlider, 1, 1);
	grid->addWidget(emuSchedNiceLabel, 2, 0);
	grid->addWidget(emuSchedNiceSlider, 2, 1);

	grid = new QGridLayout();
	guiPrioBox->setLayout(grid);

	guiSchedPolicyBox = new QComboBox();
	guiSchedPrioSlider = new QSlider(Qt::Horizontal);
	guiSchedNiceSlider = new QSlider(Qt::Horizontal);
	guiSchedPrioLabel = new QLabel(tr("Priority (RT)"));
	guiSchedNiceLabel = new QLabel(tr("Priority (Nice)"));
	emuSchedPolicyBox->setToolTip(tr("Select the Unix scheduling policy for the emulation thread. SCHED_FIFO and SCHED_RR are real-time policies."));
	guiSchedPolicyBox->setToolTip(tr("Select the Unix scheduling policy for the GUI thread. SCHED_FIFO and SCHED_RR are real-time policies."));
	emuSchedPrioSlider->setToolTip(tr("Real-time priority for the emulation thread; used only with SCHED_FIFO or SCHED_RR."));
	guiSchedPrioSlider->setToolTip(tr("Real-time priority for the GUI thread; used only with SCHED_FIFO or SCHED_RR."));
	emuSchedNiceSlider->setToolTip(tr("Nice priority for the emulation thread under normal scheduling. Higher slider values request more CPU priority."));
	guiSchedNiceSlider->setToolTip(tr("Nice priority for the GUI thread under normal scheduling. Higher slider values request more CPU priority."));
	emuSchedPolicyBox->setWhatsThis(tr("SCHED_OTHER is normal time-sharing. SCHED_FIFO and SCHED_RR are real-time policies and may require elevated privileges; misconfiguration can prevent other processes from receiving CPU time."));
	guiSchedPolicyBox->setWhatsThis(emuSchedPolicyBox->whatsThis());

	guiSchedPolicyBox->addItem(tr("SCHED_OTHER"), SCHED_OTHER);
	guiSchedPolicyBox->addItem(tr("SCHED_FIFO"), SCHED_FIFO);
	guiSchedPolicyBox->addItem(tr("SCHED_RR"), SCHED_RR);

	grid->addWidget(new QLabel(tr("Policy")), 0, 0);
	grid->addWidget(guiSchedPolicyBox, 0, 1);
	grid->addWidget(guiSchedPrioLabel, 1, 0);
	grid->addWidget(guiSchedPrioSlider, 1, 1);
	grid->addWidget(guiSchedNiceLabel, 2, 0);
	grid->addWidget(guiSchedNiceSlider, 2, 1);
#endif

	hbox = new QHBoxLayout();
	timingDevSelBox = new QComboBox();
	timingDevSelBox->setToolTip(tr("Select how the emulator waits between frame timing deadlines. Timer FD is available only on Linux. Precise Sleep sleeps to shortly before each deadline and spins for the rest. Video VSync follows the display refresh of the OpenGL or Vulkan viewer; on Windows it follows the display refresh directly with any video driver."));
	timingDevSelBox->setWhatsThis(tr("This selects the timer mechanism used to wait between frames. Available choices depend on the operating system; Timer FD is Linux-specific."));
#ifdef WIN32
	timingDevSelBox->addItem(tr("SDL_Delay"), 0);
#else
	timingDevSelBox->addItem(tr("NanoSleep"), 0);
#endif

#ifdef __linux__
	timingDevSelBox->addItem(tr("Timer FD"), TIMING_MECH_TIMERFD);
#endif
	timingDevSelBox->addItem(tr("Precise Sleep"), TIMING_MECH_PRECISE);
	timingDevSelBox->setItemData(timingDevSelBox->count() - 1,
		tr("Sleep until shortly before each frame deadline, then spin for the remaining fraction of a millisecond. "
		   "Frame timing is more accurate than with the sleep function, at the cost of a small amount of extra CPU time."),
		Qt::ToolTipRole);
	timingDevSelBox->addItem(tr("Video VSync"), TIMING_MECH_VSYNC);
	timingDevSelBox->setItemData(timingDevSelBox->count() - 1,
		tr("Pace emulation from the display refresh. On Windows this uses a display vblank monitor with any video driver. Elsewhere it requires the OpenGL or Vulkan driver with Enable Vertical Sync turned on. If refresh notifications stop, frames fall back to timer pacing."),
		Qt::ToolTipRole);
	timingMechNote = new QLabel();
	timingMechNote->setWordWrap(true);
	timingMechNote->setVisible(false);
	hbox->addWidget(new QLabel(tr("Timing Mechanism:")));
	hbox->addWidget(timingDevSelBox);
	mainLayout->addLayout(hbox);
	mainLayout->addWidget(timingMechNote);
	updateVsyncAvailability();
	vbox = new QVBoxLayout();
	grid = new QGridLayout();
	ppuOverClockBox = new QGroupBox( tr("Overclocking (Old PPU Only)") );
	ppuOverClockBox->setToolTip(tr("Add scanlines to reduce slowdown in some games. Available only when the New PPU is disabled."));
	ppuOverClockBox->setWhatsThis(tr("These scanline settings apply only to the old PPU implementation. They change frame timing and can give games more CPU time per frame."));
	ppuOverClockBox->setCheckable(true);
	ppuOverClockBox->setChecked(overclock_enabled);
	ppuOverClockBox->setEnabled(!newppu);
	ppuOverClockBox->setLayout(vbox);
	mainLayout->addWidget( ppuOverClockBox );

	postRenderBox      = new QSpinBox();
	vblankScanlinesBox = new QSpinBox();
	no7bitSamples      = new QCheckBox( tr("Don't Overclock 7-bit Samples") );
	postRenderBox->setToolTip(tr("Add 0 to 999 scanlines after visible rendering."));
	postRenderBox->setWhatsThis(tr("Post-render scanlines are added after visible picture rendering and before vertical blank. Adding scanlines changes frame timing and may reduce slowdown in some games."));
	vblankScanlinesBox->setToolTip(tr("Add 0 to 999 scanlines during vertical blank."));
	vblankScanlinesBox->setWhatsThis(tr("These extra scanlines extend vertical blank, giving the game additional CPU time. Changing this value affects game timing."));
	no7bitSamples->setToolTip(tr("Do not apply old-PPU overclocking while playing 7-bit DMC samples."));

	postRenderBox->setRange(0, 999);
	vblankScanlinesBox->setRange(0, 999);

	postRenderBox->setValue( postrenderscanlines );
	vblankScanlinesBox->setValue( vblankscanlines );
	no7bitSamples->setChecked( skip_7bit_overclocking );

	vbox->addLayout( grid );
	grid->addWidget( new QLabel( tr("Post-render") ), 0, 0 );
	grid->addWidget( new QLabel( tr("Vblank Scanlines") ), 1, 0 );
	grid->addWidget( postRenderBox, 0, 1 );
	grid->addWidget( vblankScanlinesBox, 1, 1 );
	vbox->addWidget( no7bitSamples );

	vbox = new QVBoxLayout();
	grid = new QGridLayout();
	loadInjectBox = new QGroupBox( tr("Load Injection (Testing)") );
	loadInjectBox->setToolTip(tr("Add an artificial delay to test how the timing mechanism handles late frames. Not saved; load injection is off when FCEUX starts. Not available in Hardcore mode."));
	loadInjectBox->setCheckable(true);
	loadInjectBox->setChecked(false);
	loadInjectBox->setEnabled(!FCEU_HardcoreActive());
	loadInjectBox->setLayout(vbox);
	vbox->addLayout(grid);
	mainLayout->addWidget( loadInjectBox );

	emuLoadMsBox    = new QDoubleSpinBox();
	emuLoadEveryBox = new QSpinBox();
	drawLoadMsBox    = new QDoubleSpinBox();
	drawLoadEveryBox = new QSpinBox();

	emuLoadMsBox->setRange(0.0, 50.0);
	drawLoadMsBox->setRange(0.0, 50.0);
	emuLoadMsBox->setSingleStep(0.5);
	drawLoadMsBox->setSingleStep(0.5);
	emuLoadMsBox->setSuffix(tr(" ms"));
	drawLoadMsBox->setSuffix(tr(" ms"));
	emuLoadEveryBox->setRange(1, 600);
	drawLoadEveryBox->setRange(1, 600);

	emuLoadMsBox->setToolTip(tr("Busy wait added to the emulation thread after emulating a frame, as if the frame took longer to emulate."));
	emuLoadEveryBox->setToolTip(tr("Apply the emulation delay on every Nth frame. 1 applies it to every frame."));
	drawLoadMsBox->setToolTip(tr("Busy wait added to the GUI thread when it starts drawing a frame. Delays beyond the margin before the next vertical blank miss a refresh."));
	drawLoadEveryBox->setToolTip(tr("Apply the draw delay on every Nth draw. 1 applies it to every draw."));

	{
		loadInjection_t load;

		getLoadInjection(load);

		loadInjectBox->setChecked(load.enabled);
		emuLoadMsBox->setValue(load.emuDelayMs);
		emuLoadEveryBox->setValue(load.emuEveryN);
		drawLoadMsBox->setValue(load.drawDelayMs);
		drawLoadEveryBox->setValue(load.drawEveryN);
	}

	grid->addWidget( new QLabel( tr("Emulation delay") ), 0, 0 );
	grid->addWidget( emuLoadMsBox, 0, 1 );
	grid->addWidget( new QLabel( tr("every N frames") ), 0, 2 );
	grid->addWidget( emuLoadEveryBox, 0, 3 );
	grid->addWidget( new QLabel( tr("Draw delay") ), 1, 0 );
	grid->addWidget( drawLoadMsBox, 1, 1 );
	grid->addWidget( new QLabel( tr("every N draws") ), 1, 2 );
	grid->addWidget( drawLoadEveryBox, 1, 3 );
	closeButton = new QPushButton( tr("Close") );
	closeButton->setIcon(style()->standardIcon(QStyle::SP_DialogCloseButton));
	connect(closeButton, SIGNAL(clicked(void)), this, SLOT(closeWindow(void)));

	hbox = new QHBoxLayout();
	hbox->addStretch(5);
	addWhatsThisButton(hbox, this);
	hbox->addWidget( closeButton, 1 );
	mainLayout->addLayout( hbox );

	setLayout(mainLayout);

	g_config->getOption("SDL.SetSchedParam", &opt);

	emuPrioCtlEna->setChecked(opt);

	updatePolicyBox();
	updateSliderLimits();
	updateSliderValues();
	updateTimingMech();
	updateOverclocking();

#ifdef WIN32
	connect(emuSchedPrioBox, SIGNAL(activated(int)), this, SLOT(emuSchedPrioChange(int)));
	connect(guiSchedPrioBox, SIGNAL(activated(int)), this, SLOT(guiSchedPrioChange(int)));
#else
	connect(emuSchedPolicyBox, SIGNAL(activated(int)), this, SLOT(emuSchedPolicyChange(int)));
	connect(emuSchedNiceSlider, SIGNAL(valueChanged(int)), this, SLOT(emuSchedNiceChange(int)));
	connect(emuSchedPrioSlider, SIGNAL(valueChanged(int)), this, SLOT(emuSchedPrioChange(int)));
	connect(guiSchedPolicyBox, SIGNAL(activated(int)), this, SLOT(guiSchedPolicyChange(int)));
	connect(guiSchedNiceSlider, SIGNAL(valueChanged(int)), this, SLOT(guiSchedNiceChange(int)));
	connect(guiSchedPrioSlider, SIGNAL(valueChanged(int)), this, SLOT(guiSchedPrioChange(int)));
#endif
	connect(emuPrioCtlEna, SIGNAL(toggled(bool)), this, SLOT(emuSchedCtlChange(bool)));
	connect(timingDevSelBox, SIGNAL(activated(int)), this, SLOT(emuTimingMechChange(int)));

	connect( ppuOverClockBox   , SIGNAL(toggled(bool))    , this, SLOT(overclockingToggled(bool)));
	connect( postRenderBox     , SIGNAL(valueChanged(int)), this, SLOT(postRenderChanged(int)));
	connect( vblankScanlinesBox, SIGNAL(valueChanged(int)), this, SLOT(vblankScanlinesChanged(int)));
	connect( no7bitSamples     , SIGNAL(toggled(bool)), this, SLOT(no7bitChanged(bool)));
	connect( loadInjectBox     , SIGNAL(toggled(bool))       , this, SLOT(loadInjectionChanged()));
	connect( emuLoadMsBox      , SIGNAL(valueChanged(double)), this, SLOT(loadInjectionChanged()));
	connect( emuLoadEveryBox   , SIGNAL(valueChanged(int))   , this, SLOT(loadInjectionChanged()));
	connect( drawLoadMsBox     , SIGNAL(valueChanged(double)), this, SLOT(loadInjectionChanged()));
	connect( drawLoadEveryBox  , SIGNAL(valueChanged(int))   , this, SLOT(loadInjectionChanged()));

	updateTimer  = new QTimer( this );

	connect( updateTimer, &QTimer::timeout, this, &TimingConfDialog_t::periodicUpdate );

	updateTimer->start( 500 ); // 2Hz
}
//----------------------------------------------------------------------------
TimingConfDialog_t::~TimingConfDialog_t(void)
{
	//printf("Destroy Timing Config Window\n");
	updateTimer->stop();
	saveValues();
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::closeEvent(QCloseEvent *event)
{
	//printf("Timing Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::loadInjectionChanged(void)
{
	loadInjection_t load;

	load.enabled     = loadInjectBox->isChecked();
	load.emuDelayMs  = emuLoadMsBox->value();
	load.emuEveryN   = emuLoadEveryBox->value();
	load.drawDelayMs = drawLoadMsBox->value();
	load.drawEveryN  = drawLoadEveryBox->value();

	FCEU_WRAPPER_SCOPED_LOCK();

	setLoadInjection(load);
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::periodicUpdate(void)
{
	updateOverclocking();
	updateVsyncAvailability();
	loadInjectBox->setEnabled(!FCEU_HardcoreActive());
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::updateVsyncAvailability(void)
{
	bool driverOk = false;
	bool vsyncOn = false;

	if (consoleWindow && consoleWindow->viewport_Interface)
	{
		int driver = consoleWindow->viewport_Interface->driver();

		driverOk = (driver == ConsoleViewerBase::VIDEO_DRIVER_OPENGL) ||
			(driver == ConsoleViewerBase::VIDEO_DRIVER_VULKAN) ||
			(driver == ConsoleViewerBase::VIDEO_DRIVER_QRHI);
	}
	g_config->getOption("SDL.VideoVsync", &vsyncOn);

	// The vblank monitor thread paces frames without the video swaps
	bool available = vsyncMonitorSupported() || (driverOk && vsyncOn);
	int idx = timingDevSelBox->findData(TIMING_MECH_VSYNC);
	auto *model = qobject_cast<QStandardItemModel*>(timingDevSelBox->model());

	if (idx >= 0 && model)
	{
		model->item(idx)->setEnabled(available);
	}

	// The mode can stay selected from a saved configuration; explain why it is not in effect
	if (getTimingMode() == TIMING_MECH_VSYNC && !available)
	{
		if (!driverOk)
		{
			timingMechNote->setText(tr("Video VSync is not in effect: it requires the OpenGL, Vulkan or QRhi video driver. "
				"Frames are paced by the sleep timer instead."));
		}
		else
		{
			timingMechNote->setText(tr("Video VSync is not in effect: it requires Enable Vertical Sync in the video settings. "
				"Frames are paced by the sleep timer instead."));
		}
		timingMechNote->setVisible(true);
	}
	else
	{
		timingMechNote->setVisible(false);
	}
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::emuSchedCtlChange(bool state)
{
	g_config->setOption("SDL.SetSchedParam", (state));
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::saveValues(void)
{
#ifndef WIN32
	int policy, prio, nice;

	if (consoleWindow == NULL)
	{
		return;
	}
	nice = consoleWindow->emulatorThread->getNicePriority();

	consoleWindow->emulatorThread->getSchedParam(policy, prio);

	g_config->setOption("SDL.EmuSchedPolicy", policy);
	g_config->setOption("SDL.EmuSchedPrioRt", prio);
	g_config->setOption("SDL.EmuSchedNice", nice);

	//printf("EMU Sched: %i  %i  %i\n", policy, prio, nice );

	nice = consoleWindow->getNicePriority();

	consoleWindow->getSchedParam(policy, prio);

	g_config->setOption("SDL.GuiSchedPolicy", policy);
	g_config->setOption("SDL.GuiSchedPrioRt", prio);
	g_config->setOption("SDL.GuiSchedNice", nice);

	//printf("GUI Sched: %i  %i  %i\n", policy, prio, nice );

	g_config->save();
#endif
}
//----------------------------------------------------------------------------
QString TimingConfDialog_t::getSchedPrioErrorMsg(const char* funcName, int errorCode)
{
	QString msg = QString("Error: system call setPriority Failed\nReason: ") + QString(strerror(errorCode)) + QString("\n");
#ifdef __linux__
	msg += "Ensure that your system has the proper resource permissions set in the file:\n\n";
	msg += "        /etc/security/limits.conf \n\n";
	msg += "Adding the following lines to that file and rebooting will usually fix the issue:\n\n";
	msg += "*  -  priority   99 \n";
	msg += "*  -  rtprio     99 \n";
	msg += "*  -  nice      -20 \n";
#endif
	return msg;
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::emuSchedNiceChange(int val)
{
#ifndef WIN32
	if (consoleWindow == NULL)
	{
		return;
	}
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		if (consoleWindow->emulatorThread->setNicePriority(-val))
		{
			QString msg = getSchedPrioErrorMsg("setPriority", errno);
			printf("%s\n", msg.toLocal8Bit().constData());
			consoleWindow->QueueErrorMsgWindow(msg.toLocal8Bit().constData());
			updateSliderValues();
		}
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::emuSchedPrioChange(int val)
{
	if (consoleWindow == NULL)
	{
		return;
	}
	FCEU_WRAPPER_SCOPED_LOCK();
#ifdef WIN32
	printf("Setting EMU Thread to %i\n", val);
	consoleWindow->emulatorThread->setPriority((QThread::Priority)val);
#else
	int policy, prio;

	consoleWindow->emulatorThread->getSchedParam(policy, prio);

	if (consoleWindow->emulatorThread->setSchedParam(policy, val))
	{
		QString msg = getSchedPrioErrorMsg("pthread_setschedparam", errno);
		printf("%s\n", msg.toLocal8Bit().constData());
		consoleWindow->QueueErrorMsgWindow(msg.toLocal8Bit().constData());
		updateSliderValues();
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::emuSchedPolicyChange(int index)
{
#ifndef WIN32
	int policy, prio;

	if (consoleWindow == NULL)
	{
		return;
	}
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		consoleWindow->emulatorThread->getSchedParam(policy, prio);

		policy = emuSchedPolicyBox->itemData(index).toInt();

		if (consoleWindow->emulatorThread->setSchedParam(policy, prio))
		{
			QString msg = getSchedPrioErrorMsg("pthread_setschedparam", errno);
			printf("%s\n", msg.toLocal8Bit().constData());
			consoleWindow->QueueErrorMsgWindow(msg.toLocal8Bit().constData());
		}

		updatePolicyBox();
		updateSliderLimits();
		updateSliderValues();
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::guiSchedNiceChange(int val)
{
#ifndef WIN32
	if (consoleWindow == NULL)
	{
		return;
	}
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		if (consoleWindow->setNicePriority(-val))
		{
			QString msg = getSchedPrioErrorMsg("setPriority", errno);
			printf("%s\n", msg.toLocal8Bit().constData());
			consoleWindow->QueueErrorMsgWindow(msg.toLocal8Bit().constData());
			updateSliderValues();
		}
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::guiSchedPrioChange(int val)
{
#ifdef WIN32
	printf("Setting GUI Thread to %i\n", val);
	QThread::currentThread()->setPriority((QThread::Priority)val);
#else
	int policy, prio;

	if (consoleWindow == NULL)
	{
		return;
	}
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		consoleWindow->getSchedParam(policy, prio);

		if (consoleWindow->setSchedParam(policy, val))
		{
			QString msg = getSchedPrioErrorMsg("pthread_setschedparam", errno);
			printf("%s\n", msg.toLocal8Bit().constData());
			consoleWindow->QueueErrorMsgWindow(msg.toLocal8Bit().constData());
			updateSliderValues();
		}
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::guiSchedPolicyChange(int index)
{
#ifndef WIN32
	int policy, prio;

	if (consoleWindow == NULL)
	{
		return;
	}
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		consoleWindow->getSchedParam(policy, prio);

		policy = guiSchedPolicyBox->itemData(index).toInt();

		if (consoleWindow->setSchedParam(policy, prio))
		{
			QString msg = getSchedPrioErrorMsg("pthread_setschedparam", errno);
			printf("%s\n", msg.toLocal8Bit().constData());
			consoleWindow->QueueErrorMsgWindow(msg.toLocal8Bit().constData());
		}

		updatePolicyBox();
		updateSliderLimits();
		updateSliderValues();
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::updatePolicyBox(void)
{
	if (consoleWindow == NULL)
	{
		return;
	}
#ifdef WIN32
	int prio;

	prio = consoleWindow->emulatorThread->priority();

	printf("EMU Priority %i\n", prio);
	for (int j = 0; j < emuSchedPrioBox->count(); j++)
	{
		if (emuSchedPrioBox->itemData(j).toInt() == prio)
		{
			printf("EMU Found Priority %i  %i\n", j, prio);
			emuSchedPrioBox->setCurrentIndex(j);
		}
	}

	prio = QThread::currentThread()->priority();

	for (int j = 0; j < guiSchedPrioBox->count(); j++)
	{
		if (guiSchedPrioBox->itemData(j).toInt() == prio)
		{
			printf("GUI Found Priority %i  %i\n", j, prio);
			guiSchedPrioBox->setCurrentIndex(j);
		}
	}
#else
	int policy, prio;

	consoleWindow->emulatorThread->getSchedParam(policy, prio);

	for (int j = 0; j < emuSchedPolicyBox->count(); j++)
	{
		if (emuSchedPolicyBox->itemData(j).toInt() == policy)
		{
			//printf("Found Policy %i  %i\n",  j , policy );
			emuSchedPolicyBox->setCurrentIndex(j);
		}
	}

	consoleWindow->getSchedParam(policy, prio);

	for (int j = 0; j < guiSchedPolicyBox->count(); j++)
	{
		if (guiSchedPolicyBox->itemData(j).toInt() == policy)
		{
			//printf("Found Policy %i  %i\n",  j , policy );
			guiSchedPolicyBox->setCurrentIndex(j);
		}
	}
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::updateSliderValues(void)
{
#ifndef WIN32
	int policy, prio;
	bool hasNicePerms;

	if (consoleWindow == NULL)
	{
		return;
	}
	consoleWindow->emulatorThread->getSchedParam(policy, prio);

	emuSchedNiceSlider->setValue(-consoleWindow->emulatorThread->getNicePriority());
	emuSchedPrioSlider->setValue(prio);

	if ((policy == SCHED_RR) || (policy == SCHED_FIFO))
	{
		emuSchedPrioLabel->setEnabled(true);
		emuSchedPrioSlider->setEnabled(true);
	}
	else
	{
		emuSchedPrioLabel->setEnabled(false);
		emuSchedPrioSlider->setEnabled(false);
	}
	hasNicePerms = hasNicePermissions(consoleWindow->emulatorThread->getNicePriority());

	emuSchedNiceLabel->setEnabled(hasNicePerms);
	emuSchedNiceSlider->setEnabled(hasNicePerms);

	consoleWindow->getSchedParam(policy, prio);

	guiSchedNiceSlider->setValue(-consoleWindow->getNicePriority());
	guiSchedPrioSlider->setValue(prio);

	if ((policy == SCHED_RR) || (policy == SCHED_FIFO))
	{
		guiSchedPrioLabel->setEnabled(true);
		guiSchedPrioSlider->setEnabled(true);
	}
	else
	{
		guiSchedPrioLabel->setEnabled(false);
		guiSchedPrioSlider->setEnabled(false);
	}
	hasNicePerms = hasNicePermissions(consoleWindow->getNicePriority());

	guiSchedNiceLabel->setEnabled(hasNicePerms);
	guiSchedNiceSlider->setEnabled(hasNicePerms);
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::updateSliderLimits(void)
{
	if (consoleWindow == NULL)
	{
		return;
	}

#ifndef WIN32
	emuSchedNiceSlider->setMinimum(-20);
	emuSchedNiceSlider->setMaximum(20);
	emuSchedPrioSlider->setMinimum(consoleWindow->emulatorThread->getMinSchedPriority());
	emuSchedPrioSlider->setMaximum(consoleWindow->emulatorThread->getMaxSchedPriority());

	guiSchedNiceSlider->setMinimum(-20);
	guiSchedNiceSlider->setMaximum(20);
	guiSchedPrioSlider->setMinimum(consoleWindow->getMinSchedPriority());
	guiSchedPrioSlider->setMaximum(consoleWindow->getMaxSchedPriority());
#endif
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::emuTimingMechChange(int index)
{
	int mode;

	if (consoleWindow == NULL)
	{
		return;
	}
	FCEU_WRAPPER_SCOPED_LOCK();

	mode = timingDevSelBox->itemData(index).toInt();

	setTimingMode(mode);

	RefreshThrottleFPS();

	g_config->setOption("SDL.EmuTimingMech", mode);
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::updateTimingMech(void)
{
	int mode = getTimingMode();

	for (int j = 0; j < timingDevSelBox->count(); j++)
	{
		if (timingDevSelBox->itemData(j).toInt() == mode)
		{
			timingDevSelBox->setCurrentIndex(j);
		}
	}
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::overclockingToggled(bool on)
{
	FCEU_WRAPPER_SCOPED_LOCK();
	if ( !newppu )
	{
		overclock_enabled = on;
		g_config->setOption("SDL.OverClockEnable", overclock_enabled );
	}
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::postRenderChanged(int value)
{
	FCEU_WRAPPER_SCOPED_LOCK();
	postrenderscanlines = value;
	g_config->setOption("SDL.PostRenderScanlines", postrenderscanlines );
	//printf("Post Render %i\n", postrenderscanlines );
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::vblankScanlinesChanged(int value)
{
	FCEU_WRAPPER_SCOPED_LOCK();
	vblankscanlines = value;
	g_config->setOption("SDL.VBlankScanlines", vblankscanlines );
	//printf("Vblank Scanlines %i\n", vblankscanlines );
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::no7bitChanged(bool value)
{
	FCEU_WRAPPER_SCOPED_LOCK();
	skip_7bit_overclocking = (value);
	g_config->setOption("SDL.Skip7bitOverClocking", skip_7bit_overclocking );
	//printf("Skip 7-bit: %i\n", skip_7bit_overclocking );
}
//----------------------------------------------------------------------------
void TimingConfDialog_t::updateOverclocking(void)
{
	ppuOverClockBox->setEnabled( !newppu );
	ppuOverClockBox->setChecked( overclock_enabled );
}
//----------------------------------------------------------------------------
