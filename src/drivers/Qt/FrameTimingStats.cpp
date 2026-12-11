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
// FrameTimingStats.cpp
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include <SDL.h>
#include <QHeaderView>
#include <QCloseEvent>
#include <QSettings>

#include "Qt/main.h"
#include "Qt/dface.h"
#include "Qt/input.h"
#include "Qt/config.h"
#include "Qt/keyscan.h"
#include "Qt/throttle.h"
#include "Qt/VsyncMonitor.h"
#include "Qt/fceuWrapper.h"
#include "Qt/FrameTimingStats.h"
#include "Qt/WindowLayoutManager.h"
#include "../../profiler.h"

//----------------------------------------------------------------------------
static FrameTimingDialog_t *frameTimingWin = nullptr;
//----------------------------------------------------------------------------
int openFrameTimingWindow( QWidget *parent )
{
	if ( frameTimingWin != nullptr )
	{
		frameTimingWin->activateWindow();
		frameTimingWin->raise();
		return -1;
	}
	frameTimingWin = new FrameTimingDialog_t(parent);

	frameTimingWin->show();

	return 0;
}
//----------------------------------------------------------------------------
FrameTimingDialog_t::FrameTimingDialog_t(QWidget *parent)
	: QDialog(parent)
{
	QVBoxLayout *mainLayout, *vbox;
	QHBoxLayout *hbox;
	QTreeWidgetItem *item;
	QPushButton *resetBtn, *closeButton;
	struct frameTimingStat_t stats;
	QSettings settings;

	getFrameTimingStats(&stats);

	setWindowTitle("Frame Timing Statistics");

	resize(512, 512);

	mainLayout = new QVBoxLayout();
	vbox = new QVBoxLayout();
	statFrame = new QGroupBox(tr("Timing Statistics"));
	statFrame->setLayout(vbox);

	tree = new QTreeWidget();
	vbox->addWidget(tree);

	tree->setColumnCount(4);

	item = new QTreeWidgetItem();
	item->setText(0, tr("Parameter"));
	item->setText(1, tr("Target"));
	item->setText(2, tr("Current"));
	item->setText(3, tr("Minimum"));
	item->setText(4, tr("Maximum"));
	item->setTextAlignment(0, Qt::AlignLeft);
	item->setTextAlignment(1, Qt::AlignCenter);
	item->setTextAlignment(2, Qt::AlignCenter);
	item->setTextAlignment(3, Qt::AlignCenter);
	item->setTextAlignment(4, Qt::AlignCenter);

	tree->setHeaderItem(item);
	tree->header()->setSectionResizeMode(QHeaderView::Stretch);
	tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

	frameTimeAbs = new QTreeWidgetItem();
	frameTimeDel = new QTreeWidgetItem();
	frameTimeWork = new QTreeWidgetItem();
	frameTimeIdle = new QTreeWidgetItem();
	frameTimeWorkPct = new QTreeWidgetItem();
	frameTimeIdlePct = new QTreeWidgetItem();
	frameLateCount = new QTreeWidgetItem();
	frameRepeatCount = new QTreeWidgetItem();
	frameDropCount = new QTreeWidgetItem();
	videoTimeAbs = new QTreeWidgetItem();
	emuSignalDelay = new QTreeWidgetItem();

	tree->addTopLevelItem(frameTimeAbs);
	tree->addTopLevelItem(frameTimeDel);
	tree->addTopLevelItem(frameTimeWork);
	tree->addTopLevelItem(frameTimeIdle);
	tree->addTopLevelItem(frameTimeWorkPct);
	tree->addTopLevelItem(frameTimeIdlePct);
	tree->addTopLevelItem(videoTimeAbs);
	tree->addTopLevelItem(emuSignalDelay);
	tree->addTopLevelItem(frameLateCount);
	tree->addTopLevelItem(frameRepeatCount);
	tree->addTopLevelItem(frameDropCount);

	frameTimeAbs->setFlags(Qt::ItemIsEnabled | Qt::ItemNeverHasChildren);
	frameTimeDel->setFlags(Qt::ItemIsEnabled | Qt::ItemNeverHasChildren);

	frameTimeAbs->setText(0, tr("Frame Period ms"));
	frameTimeDel->setText(0, tr("Frame Delta ms"));
	frameTimeWork->setText(0, tr("Frame Work ms"));
	frameTimeIdle->setText(0, tr("Frame Idle ms"));
	frameTimeWorkPct->setText(0, tr("Frame Work %"));
	frameTimeIdlePct->setText(0, tr("Frame Idle %"));
	frameLateCount->setText(0, tr("Frame Late Count"));
	frameRepeatCount->setText(0, tr("Frames Repeated"));
	frameDropCount->setText(0, tr("Frames Dropped"));
	emuSignalDelay->setText(0, tr("EMU Signal Delay ms"));
	videoTimeAbs->setText(0, tr("Video Period ms"));

	frameTimeAbs->setTextAlignment(0, Qt::AlignLeft);
	frameTimeDel->setTextAlignment(0, Qt::AlignLeft);
	frameTimeWork->setTextAlignment(0, Qt::AlignLeft);
	frameTimeIdle->setTextAlignment(0, Qt::AlignLeft);
	frameTimeWorkPct->setTextAlignment(0, Qt::AlignLeft);
	frameTimeIdlePct->setTextAlignment(0, Qt::AlignLeft);
	frameLateCount->setTextAlignment(0, Qt::AlignLeft);
	frameRepeatCount->setTextAlignment(0, Qt::AlignLeft);
	frameDropCount->setTextAlignment(0, Qt::AlignLeft);
	videoTimeAbs->setTextAlignment(0, Qt::AlignLeft);
	emuSignalDelay->setTextAlignment(0, Qt::AlignLeft);

	for (int i = 0; i < 4; i++)
	{
		frameTimeAbs->setTextAlignment(i + 1, Qt::AlignCenter);
		frameTimeDel->setTextAlignment(i + 1, Qt::AlignCenter);
		frameTimeWork->setTextAlignment(i + 1, Qt::AlignCenter);
		frameTimeIdle->setTextAlignment(i + 1, Qt::AlignCenter);
		frameTimeWorkPct->setTextAlignment(i + 1, Qt::AlignCenter);
		frameTimeIdlePct->setTextAlignment(i + 1, Qt::AlignCenter);
		frameLateCount->setTextAlignment(i + 1, Qt::AlignCenter);
		frameRepeatCount->setTextAlignment(i + 1, Qt::AlignCenter);
		frameDropCount->setTextAlignment(i + 1, Qt::AlignCenter);
		videoTimeAbs->setTextAlignment(i + 1, Qt::AlignCenter);
		emuSignalDelay->setTextAlignment(i + 1, Qt::AlignCenter);
	}

	hbox = new QHBoxLayout();
	timingEnable = new QCheckBox(tr("Enable Timing Statistics Calculations"));
	resetBtn = new QPushButton(tr("Reset"));
	resetBtn->setIcon(style()->standardIcon(QStyle::SP_DialogResetButton));

	timingEnable->setChecked(stats.enabled);
	statFrame->setEnabled(stats.enabled);

	hbox->addWidget(timingEnable);
	hbox->addWidget(resetBtn);

	connect(timingEnable, SIGNAL(toggled(bool)), this, SLOT(timingEnableChanged(bool)));
	connect(resetBtn, SIGNAL(clicked(void)), this, SLOT(resetTimingClicked(void)));

	mainLayout->addLayout(hbox);

	pacingLabel = new QLabel();
	pacingLabel->setWordWrap(true);
	mainLayout->addWidget(pacingLabel);
	patternLabel = new QLabel();
	patternLabel->setWordWrap(true);
	patternLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	mainLayout->addWidget(patternLabel);
	mainLayout->addWidget(statFrame);

	closeButton = new QPushButton( tr("Close") );
	closeButton->setIcon(style()->standardIcon(QStyle::SP_DialogCloseButton));
	connect(closeButton, SIGNAL(clicked(void)), this, SLOT(closeWindow(void)));

	hbox = new QHBoxLayout();
	hbox->addStretch(5);
	hbox->addWidget( closeButton, 1 );
	mainLayout->addLayout( hbox );

	setLayout(mainLayout);

	updateTimingStats();
	updatePacingLabel();

	updateTimer = new QTimer(this);

	connect(updateTimer, &QTimer::timeout, this, &FrameTimingDialog_t::updatePeriodic);

	updateTimer->start(200); // 5hz

	WindowLayoutManager *layoutMgr = WindowLayoutManager::instance();

	layoutMgr->registerWindow( this, "FrameTiming" );

	if ( !layoutMgr->restorePendingLayout( this ) )
	{
		restoreGeometry(settings.value("frameTimingWindow/geometry").toByteArray());
	}

	connect( this, SIGNAL(rejected(void)), this, SLOT(deleteLater(void)));
}
//----------------------------------------------------------------------------
FrameTimingDialog_t::~FrameTimingDialog_t(void)
{
	QSettings settings;

	WindowLayoutManager::instance()->unregisterWindow( this );

	if ( frameTimingWin == this )
	{
		frameTimingWin = nullptr;
	}

	//printf("Destroy Frame Timing Window\n");
	updateTimer->stop();

	settings.setValue("frameTimingWindow/geometry", saveGeometry());
}
//----------------------------------------------------------------------------
bool FrameTimingDialog_t::event(QEvent *event)
{
	if (event->type() == QEvent::UpdateRequest)
	{
		FCEU_PROFILE_FUNC("Frame Timing Dialog Flush");
		return QDialog::event(event);
	}
	if (event->type() == QEvent::LayoutRequest)
	{
		FCEU_PROFILE_FUNC("Frame Timing Dialog Layout");
		return QDialog::event(event);
	}
	return QDialog::event(event);
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::closeEvent(QCloseEvent *event)
{
	//printf("Frame Timing Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::updateTimingStats(void)
{
	char stmp[128];
	struct frameTimingStat_t stats;

	getFrameTimingStats(&stats);

	// Absolute
	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeAbs.tgt * 1e3);
	frameTimeAbs->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeAbs.cur * 1e3);
	frameTimeAbs->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeAbs.min * 1e3);
	frameTimeAbs->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeAbs.max * 1e3);
	frameTimeAbs->setText(4, tr(stmp));

	// Delta
	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeDel.tgt * 1e3);
	frameTimeDel->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeDel.cur * 1e3);
	frameTimeDel->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeDel.min * 1e3);
	frameTimeDel->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeDel.max * 1e3);
	frameTimeDel->setText(4, tr(stmp));

	// Work
	snprintf(stmp, sizeof(stmp), "lt %.3f", stats.frameTimeWork.tgt * 1e3);
	frameTimeWork->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeWork.cur * 1e3);
	frameTimeWork->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeWork.min * 1e3);
	frameTimeWork->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeWork.max * 1e3);
	frameTimeWork->setText(4, tr(stmp));

	// Idle
	snprintf(stmp, sizeof(stmp), "gt %.3f", stats.frameTimeIdle.tgt * 1e3);
	frameTimeIdle->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeIdle.cur * 1e3);
	frameTimeIdle->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeIdle.min * 1e3);
	frameTimeIdle->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.frameTimeIdle.max * 1e3);
	frameTimeIdle->setText(4, tr(stmp));

	// Work %
	snprintf(stmp, sizeof(stmp), "lt %.1f", 100.0 * stats.frameTimeWork.tgt / stats.frameTimeAbs.tgt);
	frameTimeWorkPct->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.1f", 100.0 * stats.frameTimeWork.cur / stats.frameTimeAbs.tgt);
	frameTimeWorkPct->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.1f", 100.0 * stats.frameTimeWork.min / stats.frameTimeAbs.tgt);
	frameTimeWorkPct->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.1f", 100.0 * stats.frameTimeWork.max / stats.frameTimeAbs.tgt);
	frameTimeWorkPct->setText(4, tr(stmp));

	// Idle %
	snprintf(stmp, sizeof(stmp), "gt %.1f", 100.0 * stats.frameTimeIdle.tgt / stats.frameTimeAbs.tgt);
	frameTimeIdlePct->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.1f", 100.0 * stats.frameTimeIdle.cur / stats.frameTimeAbs.tgt);
	frameTimeIdlePct->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.1f", 100.0 * stats.frameTimeIdle.min / stats.frameTimeAbs.tgt);
	frameTimeIdlePct->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.1f", 100.0 * stats.frameTimeIdle.max / stats.frameTimeAbs.tgt);
	frameTimeIdlePct->setText(4, tr(stmp));

	// Video
	snprintf(stmp, sizeof(stmp), "%.3f", stats.videoTimeDel.tgt * 1e3);
	videoTimeAbs->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.videoTimeDel.cur * 1e3);
	videoTimeAbs->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.videoTimeDel.min * 1e3);
	videoTimeAbs->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.videoTimeDel.max * 1e3);
	videoTimeAbs->setText(4, tr(stmp));

	// Emulator to GUI Thread Signal Delay
	snprintf(stmp, sizeof(stmp), "%.3f", stats.emuSignalDelay.tgt * 1e3);
	emuSignalDelay->setText(1, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.emuSignalDelay.cur * 1e3);
	emuSignalDelay->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.emuSignalDelay.min * 1e3);
	emuSignalDelay->setText(3, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%.3f", stats.emuSignalDelay.max * 1e3);
	emuSignalDelay->setText(4, tr(stmp));

	// Late Count
	snprintf(stmp, sizeof(stmp), "%u", stats.lateCount);
	frameLateCount->setText(1, QStringLiteral("0"));
	frameLateCount->setText(2, tr(stmp));

	// Presentation counts, only the Current column is used
	snprintf(stmp, sizeof(stmp), "%u", stats.repeatCount);
	frameRepeatCount->setText(1, QStringLiteral("-"));
	frameRepeatCount->setText(2, tr(stmp));

	snprintf(stmp, sizeof(stmp), "%u", stats.dropCount);
	frameDropCount->setText(1, QStringLiteral("0"));
	frameDropCount->setText(2, tr(stmp));

	statFrame->setEnabled(stats.enabled);

	tree->viewport()->update();
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::updatePeriodic(void)
{
	FCEU_PROFILE_FUNC("Frame Timing Dialog update");
	updateTimingStats();
	updatePacingLabel();
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::updatePacingLabel(void)
{
	QString text;
	double period = videoVsyncRefreshPeriod();

	switch ( getFramePacingState() )
	{
		case PACING_VSYNC_LOCKED:
			text = tr("Frame pacing: Video VSync, locked to the display");
			if ( vsyncMonitorActive() )
			{
				text += tr(" vblank");
			}
			if ( period > 0.0 )
			{
				text += tr(" (%1 Hz)").arg( 1.0 / period, 0, 'f', 3 );
			}
			break;
		case PACING_VSYNC_MEASURING:
			text = tr("Frame pacing: Video VSync, measuring the display refresh (sleep timer paced)");
			break;
		case PACING_VSYNC_NO_SWAPS:
			if ( vsyncMonitorSupported() )
			{
				text = tr("Frame pacing: sleep timer fallback. Video VSync is selected but no display vblanks arrive; "
					"the display may be asleep or disconnected.");
				break;
			}
			text = tr("Frame pacing: sleep timer fallback. Video VSync is selected but no video swaps arrive; "
				"it needs the OpenGL or Vulkan driver with Enable Vertical Sync turned on.");
			break;
		default:
			text = tr("Frame pacing: sleep timer");
			break;
	}
	pacingLabel->setText(text);

	char pattern[64];

	getFramePresentPattern(pattern, sizeof(pattern));
	patternLabel->setText(tr("Presented frames, newest last (N new, R repeated, D after dropped): %1").arg(pattern));
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::timingEnableChanged(bool state)
{
	setFrameTimingEnable(state);
}
//----------------------------------------------------------------------------
void FrameTimingDialog_t::resetTimingClicked(void)
{
	resetFrameTiming();
}
//----------------------------------------------------------------------------
