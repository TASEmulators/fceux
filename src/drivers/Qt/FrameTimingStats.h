// FrameTimingStats.h
//

#pragma once

#include <QWidget>
#include <QDialog>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>
#include <QLabel>
#include <QTimer>
#include <QFrame>
#include <QGroupBox>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include "Qt/main.h"

class FrameTimingDialog_t : public QDialog
{
	Q_OBJECT

public:
	FrameTimingDialog_t(QWidget *parent = 0);
	~FrameTimingDialog_t(void);

protected:
	bool event(QEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

	QTimer *updateTimer;
	QCheckBox *timingEnable;
	QTreeWidgetItem *frameTimeAbs;
	QTreeWidgetItem *frameTimeDel;
	QTreeWidgetItem *frameTimeWork;
	QTreeWidgetItem *frameTimeWorkPct;
	QTreeWidgetItem *frameTimeIdle;
	QTreeWidgetItem *frameTimeIdlePct;
	QTreeWidgetItem *frameLateCount;
	QTreeWidgetItem *frameRepeatCount;
	QTreeWidgetItem *frameDropCount;
	QTreeWidgetItem *videoTimeAbs;
	QTreeWidgetItem *emuSignalDelay;
	QGroupBox *statFrame;
	QLabel *pacingLabel;
	QLabel *patternLabel;

	QTreeWidget *tree;

private:
	void updateTimingStats(void);
	void updatePacingLabel(void);

public slots:
	void closeWindow(void);
private slots:
	void updatePeriodic(void);
	void resetTimingClicked(void);
	void timingEnableChanged(bool state);
};

int openFrameTimingWindow( QWidget *parent );
