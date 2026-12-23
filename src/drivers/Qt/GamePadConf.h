// GamePadConf.h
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
#include <QFrame>
#include <QTimer>
#include <QTabBar>
#include <QGroupBox>
#include <QPainter>
#include <QTreeView>
#include <QTreeWidget>
#include <QStackedWidget>

#include "Qt/main.h"
#include "Qt/input.h"

class GamePadConfigButton_t : public QPushButton
{
public:
	GamePadConfigButton_t(int i);

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;

	int idx;
};

class GamePadConfigHotKey_t : public QPushButton
{
public:
	GamePadConfigHotKey_t( int idx, gamepad_function_key_t *k );

	void setCaptureState(bool s){ captureState = s; };

	void setKeyNameLbl( QLineEdit *lbl );
protected:
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;

	int idx;
	QLineEdit *keySeqLbl;
	gamepad_function_key_t *k;
	bool captureState;
};

class HotKeySelectDialog_t : public QDialog
{
	Q_OBJECT

public:
	HotKeySelectDialog_t( QWidget *parent = 0);
	~HotKeySelectDialog_t(void);

	int  getSelHotKey(void){ return hotKeyIdx; };
protected:
	void closeEvent(QCloseEvent *bar) override;

	QTreeWidget *tree;
	QPushButton *okButton;
	QPushButton *cancelButton;

	int   hotKeyIdx;

public slots:
	void closeWindow(void);
private slots:
	void acceptCB(void);
	void rejectCB(void);
	void hotkeyItemClicked(QTreeWidgetItem *item, int column);
};

class GamePadFuncConfigDialog : public QDialog
{
	Q_OBJECT

public:
	GamePadFuncConfigDialog( int portNum, gamepad_function_key_t *fk, QWidget *parent = 0);
	~GamePadFuncConfigDialog(void);

protected:
	void closeEvent(QCloseEvent *bar) override;

	void changeButton(int x);

	QLineEdit *btnLbl[2];
	QLineEdit *keySeqLbl[2];

	GamePadConfigButton_t  *b[2];
	GamePadConfigHotKey_t  *hk[2];
	gamepad_function_key_t *k;

	int  portNum;
	int  buttonConfigStatus;
	bool editMode;

public slots:
	void closeWindow(void);
private slots:
	void acceptCB(void);
	void rejectCB(void);
	void changeButton0(void);
	void changeButton1(void);
	void changeKeySeq0(void);
	void changeKeySeq1(void);
	void clearButton0(void);
	void clearButton1(void);
	void clearButton2(void);
	void clearButton3(void);
};

class GamePadView_t : public QWidget
{
	Q_OBJECT

public:
	GamePadView_t(QWidget *parent = 0);
	~GamePadView_t(void);

	void setPort(int port);

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	//void contextMenuEvent(QContextMenuEvent *event);

	void setFontPixelSize(int px);
	void drawLetterOnButton(QPainter &painter, QRect &rect, QColor &color, int ch);

	int portNum;
	int viewWidth;
	int viewHeight;
	int pxCharWidth;
	int pxCharHeight;
	int pxLineSpacing;
	int pxLineLead;
	int pxLineLead2;
	int pxLeftBearing;

	QFont font;
};

class GamePadConfDialog_t : public QDialog
{
	Q_OBJECT

public:
	GamePadConfDialog_t(QWidget *parent = 0);
	~GamePadConfDialog_t(void);

protected:
	void resizeEvent(QResizeEvent *event) override;

	QWidget *mainWidget;
	QTimer *inputTimer;
	QComboBox *portSel;
	QComboBox *devSel;
	QComboBox *mapSel;
	QComboBox *profSel;
	QCheckBox *efs_chkbox;
	QGroupBox *advOptLayout;
	QStackedWidget *confStack;
	QLabel *guidLbl;
	QLabel *mapMsg;
	QLabel *keyName[GAMEPAD_NUM_BUTTONS];
	QLabel *keyState[GAMEPAD_NUM_BUTTONS];
	GamePadConfigButton_t *button[GAMEPAD_NUM_BUTTONS];
	GamePadView_t *gpView;
	QTabBar *confTabBar;
	QPushButton *clearAllBtn;
	QPushButton *changeSeqBtn;

	QPushButton *newKeyBindBtn;
	QPushButton *editKeyBindBtn;
	QPushButton *delKeyBindBtn;
	QTreeWidget *keyBindTree;
	QCheckBox *modBlockInputChkBox;
	QCheckBox *modPauseEmuChkBox;

	int portNum;
	int configIndex;
	int buttonConfigStatus;
	int changeSeqStatus; // status of sequentally changing buttons mechanism
						 //    0 - we can start new change process
						 // 1-10 - changing in progress
						 //   -1 - changing is aborted
	bool keyBindColumnsInitialized;

	void changeButton(int port, int button);
	void clearButton(int port, int button);
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;
	void closeEvent(QCloseEvent *bar) override;

	void refreshKeyBindTree( bool reset = false );

private:
	void updateCntrlrDpy(void);
	void updateModifierOptionDpy(void);
	void createNewProfile(const char *name);
	void loadMapList(void);
	void saveConfig(void);
	int  promptToSave(void);
	void openFuncEditWindow( int mode, gamepad_function_key_t *k );

public slots:
	void closeWindow(void);
private slots:
	void changeButton0(void);
	void changeButton1(void);
	void changeButton2(void);
	void changeButton3(void);
	void changeButton4(void);
	void changeButton5(void);
	void changeButton6(void);
	void changeButton7(void);
	void changeButton8(void);
	void changeButton9(void);
	void clearButton0(void);
	void clearButton1(void);
	void clearButton2(void);
	void clearButton3(void);
	void clearButton4(void);
	void clearButton5(void);
	void clearButton6(void);
	void clearButton7(void);
	void clearButton8(void);
	void clearButton9(void);
	void clearAllCallback(void);
	void btnConfigChanged(int index);
	void ena4score(bool state);
	void oppDirEna(bool state);
	void modBlockInputChanged(bool state);
	void modPauseEmuChanged(bool state);
	void portSelect(int index);
	void deviceSelect(int index);
	void newProfileCallback(void);
	void loadProfileCallback(void);
	void saveProfileCallback(void);
	void deleteProfileCallback(void);
	void updatePeriodic(void);
	void changeSequentallyCallback(void);
	void newKeyBindingCallback(void);
	void editKeyBindingCallback(void);
	void delKeyBindingCallback(void);
	void saveAll(void);
};

int openGamePadConfWindow(QWidget *parent);

int closeGamePadConfWindow(void);
