// FrameTimingStats.h
//

#pragma once

#include <QDialog>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QCheckBox>
#include <QPushButton>
#include <QTimer>
#include <QLabel>

#include "Qt/main.h"

class FrameTimingDisplay;

class FrameTimingDialog_t : public QDialog
{
	Q_OBJECT

public:
	FrameTimingDialog_t(QWidget *parent = 0);
	~FrameTimingDialog_t(void);

protected:
	bool event(QEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

	QLabel *paintOutcomeNote;
	QTimer *updateTimer;
	QCheckBox *timingEnable;
	FrameTimingDisplay *statsDisplay;

private:
	QString pacingText(void) const;

public slots:
	void closeWindow(void);
private slots:
	void updatePeriodic(void);
	void resetTimingClicked(void);
	void timingEnableChanged(bool state);
};

int openFrameTimingWindow( QWidget *parent );
