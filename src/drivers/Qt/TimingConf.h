// TimingConf.h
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
#include <QSlider>
#include <QFrame>
#include <QGroupBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QTreeView>
#include <QTreeWidget>

#include "Qt/main.h"

class TimingConfDialog_t : public QDialog
{
	Q_OBJECT

public:
	TimingConfDialog_t(QWidget *parent = 0);
	~TimingConfDialog_t(void);

protected:
	void closeEvent(QCloseEvent *event) override;

	QCheckBox *emuPrioCtlEna;
#ifdef WIN32
	QComboBox *emuSchedPrioBox;
	QComboBox *guiSchedPrioBox;
#else
	QComboBox *emuSchedPolicyBox;
	QSlider *emuSchedPrioSlider;
	QSlider *emuSchedNiceSlider;
	QLabel *emuSchedPrioLabel;
	QLabel *emuSchedNiceLabel;
	QComboBox *guiSchedPolicyBox;
	QSlider *guiSchedPrioSlider;
	QSlider *guiSchedNiceSlider;
	QLabel *guiSchedPrioLabel;
	QLabel *guiSchedNiceLabel;
#endif
	QComboBox *timingDevSelBox;
	QLabel *timingMechNote;

	QGroupBox *ppuOverClockBox;
	QSpinBox  *postRenderBox;
	QSpinBox  *vblankScanlinesBox;
	QGroupBox *loadInjectBox;
	QDoubleSpinBox *emuLoadMsBox;
	QSpinBox  *emuLoadEveryBox;
	QDoubleSpinBox *drawLoadMsBox;
	QSpinBox  *drawLoadEveryBox;
	QCheckBox *no7bitSamples;

	QTimer    *updateTimer;

private:
	void updatePolicyBox(void);
	void updateSliderLimits(void);
	void updateSliderValues(void);
	void updateTimingMech(void);
	void updateVsyncAvailability(void);
	void updateOverclocking(void);
	void saveValues(void);
	QString getSchedPrioErrorMsg(const char* funcName, int errorCode);

public slots:
	void closeWindow(void);
private slots:
	void periodicUpdate(void);
	void emuSchedCtlChange(bool state);
	void emuSchedNiceChange(int val);
	void emuSchedPrioChange(int val);
	void emuSchedPolicyChange(int index);
	void guiSchedNiceChange(int val);
	void guiSchedPrioChange(int val);
	void guiSchedPolicyChange(int index);
	void emuTimingMechChange(int index);
	void overclockingToggled(bool on);
	void postRenderChanged(int value);
	void vblankScanlinesChanged(int value);
	void no7bitChanged(bool value);
	void loadInjectionChanged(void);
};
