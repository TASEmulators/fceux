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
// PaletteConf.cpp
//
#include <QTextEdit>
#include <QApplication>
#include <QStyleFactory>
#include <QFileDialog>
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QScrollArea>
#include <QSpinBox>
#include <QSlider>
#include <QDial>
#include <QSettings>
#include <QPainter>
#include <QStyleOption>

#include "Qt/GuiConf.h"
#include "Qt/main.h"
#include "Qt/input.h"
#include "Qt/config.h"
#include "Qt/keyscan.h"
#include "Qt/fceuWrapper.h"
#include "Qt/ConsoleWindow.h"
#include "Qt/ConsoleUtilities.h"

static int writeQPaletteToFile( const char *path, QPalette *pal );
static int readQPaletteFromFile( const char *path, QPalette *pal );

static GuiPaletteEditDialog_t *editDialog = nullptr;

static QString stylePreset()
{
	const QString preset = QSettings().value("Application/StylePreset", "custom").toString();
	if (preset == "default" || preset == "dark2026" || preset == "darkeum"
		|| preset == "integrid" || preset == "combinear" || preset == "adaptic" || preset == "custom")
	{
		return preset;
	}
	qWarning("Unknown style preset '%s'; using Custom.", qPrintable(preset));
	return QStringLiteral("custom");
}

static QString presetResourceBase(const QString &preset)
{
	if (preset == "dark2026")
	{
		return QStringLiteral(":/qss/Dark2026");
	}
	if (preset == "darkeum")
	{
		return QStringLiteral(":/qss/Darkeum");
	}
	if (preset == "integrid")
	{
		return QStringLiteral(":/qss/Integrid");
	}
	if (preset == "combinear")
	{
		return QStringLiteral(":/qss/Combinear");
	}
	if (preset == "adaptic")
	{
		return QStringLiteral(":/qss/Adaptic");
	}
	return QString();
}
//----------------------------------------------------
GuiConfDialog_t::GuiConfDialog_t(QWidget *parent)
	: QDialog(parent)
{
	int useNativeFileDialogVal;
	int useNativeMenuBarVal, pauseOnMenuAccessVal, toolWindowTaskbarVal;
	int useCustomQssVal, useCustomQPalVal, contextMenuEnable;
	QVBoxLayout *mainLayout, *vbox1, *vbox2;
	QHBoxLayout *hbox, *hbox1;
	QPushButton *closeButton, *button;
	QMenuBar    *menuBar;
	QMenu       *fileMenu, *colorMenu;
	QAction     *act;
	QLabel      *lbl;
	QStringList  styleKeys;
	QString      selStyle;
	QGroupBox   *frame;
	QFrame      *hline;
	std::string  qssFile, qpalFile;
	QSettings    settings;

	//resize( 512, 600 );
	//printf("Style: %s \n", style()->objectName().toLocal8Bit().constData() );

	selStyle = style()->objectName();
	const QString preset = stylePreset();
	QString configuredStyle;
	g_config->getOption("SDL.GuiStyle", &configuredStyle);
	if (!configuredStyle.isEmpty())
	{
		selStyle = configuredStyle;
	}
	else if (selStyle.isEmpty())
	{
		selStyle = QStringLiteral("fusion");
	}

	// sync with config
	g_config->getOption("SDL.UseNativeFileDialog", &useNativeFileDialogVal);
	g_config->getOption("SDL.UseNativeMenuBar", &useNativeMenuBarVal);
	g_config->getOption("SDL.UseCustomQss", &useCustomQssVal);
	g_config->getOption("SDL.UseCustomQPal", &useCustomQPalVal);
	g_config->getOption("SDL.PauseOnMainMenuAccess", &pauseOnMenuAccessVal);
	g_config->getOption("SDL.ToolWindowTaskbarEntry", &toolWindowTaskbarVal);
	g_config->getOption("SDL.ContextMenuEnable", &contextMenuEnable);

	setWindowTitle(tr("GUI Config"));

	menuBar = new QMenuBar(this);

	menuBar->setNativeMenuBar( useNativeMenuBarVal ? true : false );

	//-----------------------------------------------------------------------
	// Menu Start
	//-----------------------------------------------------------------------
	// File
	fileMenu = menuBar->addMenu(tr("&File"));
	fileMenu->setToolTipsVisible(true);

	// File -> Test Style
	act = new QAction(tr("&Style Preview..."), this);
	//act->setShortcut(QKeySequence::Close);
	act->setToolTip(tr("Preview widgets using the current interface style."));
	connect(act, SIGNAL(triggered()), this, SLOT(openTestWindow(void)) );
	
	fileMenu->addAction(act);

	// File -> Close
	act = new QAction(tr("&Close"), this);
	act->setShortcut(QKeySequence::Close);
	act->setToolTip(tr("Close GUI Configuration."));
	connect(act, SIGNAL(triggered()), this, SLOT(closeWindow(void)) );
	
	fileMenu->addAction(act);

	// Color
	colorMenu = menuBar->addMenu(tr("&Color"));
	colorMenu->setToolTipsVisible(true);

	// Color -> View QPalette
	act = new QAction(tr("&Edit Interface Colors..."), this);
	//act->setShortcut(QKeySequence::Close);
	act->setToolTip(tr("Edit interface colors; these do not change the NES game palette."));
	connect(act, SIGNAL(triggered()), this, SLOT(openQPalette(void)) );
	
	colorMenu->addAction(act);

	//-----------------------------------------------------------------------
	// Menu End
	//-----------------------------------------------------------------------
	
	mainLayout = new QVBoxLayout();

	mainLayout->setMenuBar( menuBar );

	useNativeFileDialog = new QCheckBox(tr("Use Native OS File Dialog"));
	useNativeMenuBar    = new QCheckBox(tr("Use Native OS Menu Bar"));
	pauseOnMenuAccess   = new QCheckBox(tr("Pause On Menu Access"));
	toolWindowTaskbar   = new QCheckBox(tr("Separate Taskbar Entry for Tool Windows"));
	toolWindowTaskbar->setToolTip(tr("Applies to tool windows opened after the change."));
	ctxMenuEnable       = new QCheckBox(tr("Enable Right-Click Context Menu"));
	showSplashScreen    = new QCheckBox(tr("Show Splash Screen at Startup"));
	useNativeFileDialog->setToolTip(tr("Use the operating system's file picker instead of Qt's dialogs."));
	useNativeMenuBar->setToolTip(tr("Use the desktop's native menu bar when supported by the platform."));
	pauseOnMenuAccess->setToolTip(tr("Pause emulation while a main-window menu, gamepad menu, state-slot context menu, or ROM file browser is open."));
	ctxMenuEnable->setToolTip(tr("Show the game-view context menu when you right-click the game."));
	showSplashScreen->setToolTip(tr("Show the startup splash screen the next time FCEUX launches."));

	useNativeFileDialog->setChecked(useNativeFileDialogVal);
	useNativeMenuBar->setChecked(useNativeMenuBarVal);
	pauseOnMenuAccess->setChecked(pauseOnMenuAccessVal);
	toolWindowTaskbar->setChecked(toolWindowTaskbarVal);
	ctxMenuEnable->setChecked(contextMenuEnable);
	showSplashScreen->setChecked( settings.value("mainWindow/showSplashScreen", false).toBool() );

	connect(useNativeFileDialog, SIGNAL(toggled(bool)), this, SLOT(useNativeFileDialogChanged(bool)));
	connect(useNativeMenuBar   , SIGNAL(toggled(bool)), this, SLOT(useNativeMenuBarChanged(bool)));
	connect(pauseOnMenuAccess  , SIGNAL(toggled(bool)), this, SLOT(pauseOnMenuAccessChanged(bool)));
	connect(toolWindowTaskbar  , SIGNAL(toggled(bool)), this, SLOT(toolWindowTaskbarChanged(bool)));
	connect(ctxMenuEnable      , SIGNAL(toggled(bool)), this, SLOT(contextMenuEnableChanged(bool)));
	connect(showSplashScreen   , SIGNAL(toggled(bool)), this, SLOT(showSplashScreenChanged(bool)));

#if defined(Q_OS_LINUX)
	waylandPlatformOverride = new QCheckBox(tr("Use X11 (xcb) on Wayland (restart required)"));
	waylandPlatformOverride->setToolTip(tr("Restart the application for changes to take effect. "
		"An externally set QT_QPA_PLATFORM takes precedence over this option."));
	waylandPlatformOverride->setChecked(settings.value("Application/WaylandPlatformOverride", false).toBool());
	connect(waylandPlatformOverride, SIGNAL(toggled(bool)), this, SLOT(waylandPlatformOverrideChanged(bool)));
#endif

	styleComboBox = new QComboBox();
	styleComboBox->setEnabled(presetResourceBase(preset).isEmpty());
	styleComboBox->setToolTip(tr("Built-in color presets use Fusion. Default and Custom use the selected base style."));

	styleKeys = QStyleFactory::keys();

	for (int i=0; i<styleKeys.size(); i++)
	{
		styleComboBox->addItem( styleKeys[i], i );

		if ( selStyle.compare( styleKeys[i], Qt::CaseInsensitive ) == 0 )
		{
			//printf("Style Match: %s \n", selStyle.toLocal8Bit().constData() );
			styleComboBox->setCurrentIndex(i);
		}
	}
	connect(styleComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(styleChanged(int)));

	frame = new QGroupBox( tr("Style:") );
	vbox1 = new QVBoxLayout();
	vbox2 = new QVBoxLayout();
	hbox  = new QHBoxLayout();

	frame->setLayout( vbox1 );

	presetComboBox = new QComboBox();
	presetComboBox->setObjectName(QStringLiteral("stylePresetComboBox"));
	presetComboBox->addItem(tr("Default"), QStringLiteral("default"));
	presetComboBox->addItem(tr("Dark 2026"), QStringLiteral("dark2026"));
	presetComboBox->addItem(tr("Darkeum"), QStringLiteral("darkeum"));
	presetComboBox->addItem(tr("Integrid"), QStringLiteral("integrid"));
	presetComboBox->addItem(tr("Combinear"), QStringLiteral("combinear"));
	presetComboBox->addItem(tr("Adaptic"), QStringLiteral("adaptic"));
	presetComboBox->addItem(tr("Custom"), QStringLiteral("custom"));
	presetComboBox->setCurrentIndex(presetComboBox->findData(preset));
	presetComboBox->setToolTip(tr("Select a built-in interface theme or Custom to configure the base style, palette, and stylesheet."));
	presetComboBox->setWhatsThis(tr("Presets change the colors and styles used by FCEUX's Qt interface. They do not affect the palette used to render NES games. Choose Custom to configure a Qt base style, a QPalette file, or a Qt stylesheet."));
	QHBoxLayout *presetLayout = new QHBoxLayout();
	presetLayout->addWidget(new QLabel(tr("Preset:")), 1);
	presetLayout->addWidget(presetComboBox, 10);
	vbox1->addLayout(presetLayout);
	connect(presetComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(presetChanged(int)));

	vbox1->addLayout( hbox );

	lbl  = new QLabel( tr("Base:") );

	hbox->addWidget( lbl, 1 );
	hbox->addWidget( styleComboBox, 10 );

	customStyleGroup = new QGroupBox( tr("Custom Palette and Stylesheet") );
	customStyleGroup->setLayout( vbox2 );
	customStyleGroup->setEnabled(preset == "custom");
	vbox1->addWidget( customStyleGroup );

	useCustomPalette = new QCheckBox(tr("Use Custom Interface Colors (QPalette)"));
	useCustomPalette->setChecked(useCustomQPalVal);
	useCustomPalette->setToolTip(tr("Use colors loaded from the selected .qpal file for the application interface, not for NES games."));
	useCustomPalette->setWhatsThis(tr("QPalette is Qt's set of interface colors, such as window backgrounds and text. It is separate from the NES color palette selected in Palette Config."));
	connect(useCustomPalette, SIGNAL(toggled(bool)), this, SLOT(useCustomQPaletteChanged(bool)));

	vbox2->addWidget( useCustomPalette );

	hbox   = new QHBoxLayout();
	button = new QPushButton(tr("Open"));
	button->setToolTip(tr("Load a .qpal file containing Qt interface colors."));
	button->setIcon(style()->standardIcon(QStyle::SP_FileDialogStart));
	connect(button, SIGNAL(clicked(void)), this, SLOT(openQPal(void)));
	hbox->addWidget(button);

	button = new QPushButton(tr("Clear"));
	button->setToolTip(tr("Stop using the selected custom interface palette file."));
	button->setIcon(style()->standardIcon(QStyle::SP_LineEditClearButton));
	connect(button, SIGNAL(clicked(void)), this, SLOT(clearQPal(void)));
	hbox->addWidget(button);
	vbox2->addLayout( hbox );

	g_config->getOption("SDL.QPaletteFile", &qpalFile);

	custom_qpal_path = new QLineEdit();
	custom_qpal_path->setReadOnly(true);
	custom_qpal_path->setText(qpalFile.c_str());
	vbox2->addWidget( custom_qpal_path );

	hline = new QFrame(this);
	hline->setFrameShape(QFrame::HLine); 
	hline->setFrameShadow(QFrame::Sunken);
	hline->setLineWidth(2);
	vbox2->addWidget( hline );

	useCustomStyle = new QCheckBox( tr("Use Custom Stylesheet") );
	useCustomStyle->setChecked(useCustomQssVal);
	useCustomStyle->setToolTip(tr("Apply the selected Qt stylesheet (.qss) to the application interface."));
	useCustomStyle->setWhatsThis(tr("Qt stylesheets use a CSS-like syntax to change widget appearance. A stylesheet can override colors and layout details from the selected theme; an invalid stylesheet may make controls difficult to read."));
	connect(useCustomStyle, SIGNAL(toggled(bool)), this, SLOT(useCustomStyleChanged(bool)));

	vbox2->addWidget( useCustomStyle );

	hbox   = new QHBoxLayout();
	button = new QPushButton(tr("Open"));
	button->setToolTip(tr("Load a Qt stylesheet (.qss) for the application interface."));
	button->setIcon(style()->standardIcon(QStyle::SP_FileDialogStart));
	connect(button, SIGNAL(clicked(void)), this, SLOT(openQss(void)));
	hbox->addWidget(button);

	button = new QPushButton(tr("Clear"));
	button->setToolTip(tr("Stop using the selected custom stylesheet."));
	button->setIcon(style()->standardIcon(QStyle::SP_LineEditClearButton));
	connect(button, SIGNAL(clicked(void)), this, SLOT(clearQss(void)));
	hbox->addWidget(button);
	vbox2->addLayout( hbox );

	g_config->getOption("SDL.QtStyleSheet", &qssFile);

	custom_qss_path = new QLineEdit();
	custom_qss_path->setReadOnly(true);
	custom_qss_path->setText(qssFile.c_str());
	vbox2->addWidget( custom_qss_path );

	hbox1 = new QHBoxLayout();
	vbox1 = new QVBoxLayout();

	mainLayout->addLayout(hbox1);
	hbox1->addLayout(vbox1);
	hbox1->addWidget(frame);

	vbox1->addWidget(useNativeFileDialog, 1);
	vbox1->addWidget(useNativeMenuBar, 1);
	vbox1->addWidget(pauseOnMenuAccess, 1);
	vbox1->addWidget(toolWindowTaskbar, 1);
	vbox1->addWidget(ctxMenuEnable, 1);
	vbox1->addWidget(showSplashScreen, 1);
#if defined(Q_OS_LINUX)
	vbox1->addWidget(waylandPlatformOverride, 1);
#endif
	vbox1->addStretch(10);

	closeButton = new QPushButton( tr("Close") );
	closeButton->setIcon(style()->standardIcon(QStyle::SP_DialogCloseButton));
	connect(closeButton, SIGNAL(clicked(void)), this, SLOT(closeWindow(void)));


	hbox = new QHBoxLayout();
	hbox->addStretch(3);
	addWhatsThisButton(hbox, this);
	hbox->addWidget( closeButton, 3 );
	hbox->addStretch(3);
	mainLayout->addLayout( hbox );

	setLayout(mainLayout);
}

//----------------------------------------------------
GuiConfDialog_t::~GuiConfDialog_t(void)
{
	//printf("Destroy GUI Config Close Window\n");
}
//----------------------------------------------------------------------------
void GuiConfDialog_t::closeEvent(QCloseEvent *event)
{
	//printf("GUI Config Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------
void GuiConfDialog_t::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------
void GuiConfDialog_t::useNativeFileDialogChanged(bool state)
{
	int value = (!state) ? 0 : 1;

	g_config->setOption("SDL.UseNativeFileDialog", value);
}
//----------------------------------------------------
void GuiConfDialog_t::useNativeMenuBarChanged(bool state)
{
	int value = (!state) ? 0 : 1;

	g_config->setOption("SDL.UseNativeMenuBar", value);

	consoleWindow->menuBar()->setNativeMenuBar(value);
}
//----------------------------------------------------
void GuiConfDialog_t::pauseOnMenuAccessChanged(bool state)
{
	int value = (!state) ? 0 : 1;

	g_config->setOption("SDL.PauseOnMainMenuAccess", value);

	consoleWindow->setMenuAccessPauseEnable( value );
}
//----------------------------------------------------
void GuiConfDialog_t::toolWindowTaskbarChanged(bool state)
{
	g_config->setOption("SDL.ToolWindowTaskbarEntry", state ? 1 : 0);
}
//----------------------------------------------------
void GuiConfDialog_t::contextMenuEnableChanged(bool state)
{
	int value = (!state) ? 0 : 1;

	g_config->setOption("SDL.ContextMenuEnable", value);

	consoleWindow->setContextMenuEnable( value );
}
//----------------------------------------------------
void GuiConfDialog_t::showSplashScreenChanged(bool state)
{
	QSettings settings;
	bool value = state;

	settings.setValue("mainWindow/showSplashScreen", value );
	settings.sync();
}
#if defined(Q_OS_LINUX)
//----------------------------------------------------
void GuiConfDialog_t::waylandPlatformOverrideChanged(bool state)
{
	QSettings settings;
	settings.setValue("Application/WaylandPlatformOverride", state);
	settings.sync();
}
#endif
//----------------------------------------------------
void GuiConfDialog_t::useCustomStyleChanged(bool state)
{
	int value = (!state) ? 0 : 1;

	QApplication::setStyle( new fceuStyle() );

	g_config->setOption("SDL.UseCustomQss", value);
}
//----------------------------------------------------
void GuiConfDialog_t::useCustomQPaletteChanged(bool state)
{
	int value = (!state) ? 0 : 1;

	QApplication::setStyle( new fceuStyle() );

	g_config->setOption("SDL.UseCustomQPal", value);
}
//----------------------------------------------------
void GuiConfDialog_t::styleChanged(int index)
{
	QString s;

	s = styleComboBox->currentText();

	g_config->setOption("SDL.GuiStyle", s.toLocal8Bit().constData() );

	QApplication::setStyle( new fceuStyle() );
}
//----------------------------------------------------
void GuiConfDialog_t::presetChanged(int index)
{
	const QString preset = presetComboBox->itemData(index).toString();
	// End the palette editor's live preview before replacing the theme.
	if (editDialog != nullptr)
	{
		editDialog->closeWindow();
		editDialog = nullptr;
	}
	QSettings settings;
	settings.setValue("Application/StylePreset", preset);
	settings.sync();
	if (settings.status() != QSettings::NoError)
	{
		qWarning("Could not save style preset to '%s'.", qPrintable(settings.fileName()));
	}
	styleComboBox->setEnabled(presetResourceBase(preset).isEmpty());
	customStyleGroup->setEnabled(preset == "custom");
	QApplication::setStyle(new fceuStyle());
}
//----------------------------------------------------
void GuiConfDialog_t::clearQss(void)
{
	custom_qss_path->setText("");

	g_config->setOption("SDL.QtStyleSheet", "");
	g_config->save();

	QApplication::setStyle( new fceuStyle() );
}
//----------------------------------------------------
void GuiConfDialog_t::openQss(void)
{
	int ret, useNativeFileDialogVal; //, useCustom;
	QString filename;
	std::string last, iniPath;
	std::string dir;
	const char *exePath = nullptr;
	QFileDialog dialog(this, tr("Open Qt Stylesheet (QSS)"));
	QList<QUrl> urls;
	QDir d;

	exePath = fceuExecutablePath();

	//urls = dialog.sidebarUrls();
	urls << QUrl::fromLocalFile(QDir::rootPath());
	urls << QUrl::fromLocalFile(QStandardPaths::standardLocations(QStandardPaths::HomeLocation).first());
	urls << QUrl::fromLocalFile(QDir(FCEUI_GetBaseDirectory()).absolutePath());

	if (exePath[0] != 0)
	{
		d.setPath(QString(exePath) + "/../qss");

		if (d.exists())
		{
			urls << QUrl::fromLocalFile(d.absolutePath());
			iniPath = d.absolutePath().toLocal8Bit().constData();
		}
	}
#ifdef WIN32

#else
	d.setPath("/usr/share/fceux/qss");

	if (d.exists())
	{
		urls << QUrl::fromLocalFile(d.absolutePath());
		iniPath = d.absolutePath().toLocal8Bit().constData();
	}
#endif

	dialog.setFileMode(QFileDialog::ExistingFile);

	dialog.setNameFilter(tr("Qt Stylesheets (*.qss *.QSS) ;; All files (*)"));

	dialog.setViewMode(QFileDialog::List);
	dialog.setFilter(QDir::AllEntries | QDir::AllDirs | QDir::Hidden);
	dialog.setLabelText(QFileDialog::Accept, tr("Load"));

	g_config->getOption("SDL.QtStyleSheet", &last);

	if (last.size() == 0)
	{
		last.assign(iniPath);
	}

	getDirFromFile(last.c_str(), dir);

	dialog.setDirectory(tr(dir.c_str()));

	// Check config option to use native file dialog or not
	g_config->getOption("SDL.UseNativeFileDialog", &useNativeFileDialogVal);

	dialog.setOption(QFileDialog::DontUseNativeDialog, !useNativeFileDialogVal);
	dialog.setSidebarUrls(urls);

	ret = dialog.exec();

	if (ret)
	{
		QStringList fileList;
		fileList = dialog.selectedFiles();

		if (fileList.size() > 0)
		{
			filename = fileList[0];
		}
	}

	if (filename.isNull())
	{
		return;
	}
	qDebug() << "selected file path : " << filename.toLocal8Bit();

	custom_qss_path->setText(filename.toLocal8Bit().constData());

	g_config->setOption("SDL.QtStyleSheet", filename.toLocal8Bit().constData() );
	g_config->save();

	QApplication::setStyle( new fceuStyle() );

	return;
}
//----------------------------------------------------
void GuiConfDialog_t::clearQPal(void)
{
	custom_qpal_path->setText("");

	g_config->setOption("SDL.QPaletteFile", "");
	g_config->save();

	QApplication::setStyle( new fceuStyle() );
}
//----------------------------------------------------
void GuiConfDialog_t::openQPal(void)
{
	int ret, useNativeFileDialogVal; //, useCustom;
	QString filename;
	std::string last, iniPath;
	std::string dir;
	const char *exePath = nullptr;
	QFileDialog dialog(this, tr("Open Qt QPalette File (QPAL)"));
	QList<QUrl> urls;
	QDir d;

	exePath = fceuExecutablePath();

	//urls = dialog.sidebarUrls();
	urls << QUrl::fromLocalFile(QDir::rootPath());
	urls << QUrl::fromLocalFile(QStandardPaths::standardLocations(QStandardPaths::HomeLocation).first());
	urls << QUrl::fromLocalFile(QDir(FCEUI_GetBaseDirectory()).absolutePath());

	if (exePath[0] != 0)
	{
		d.setPath(QString(exePath) + "/../qss");

		if (d.exists())
		{
			urls << QUrl::fromLocalFile(d.absolutePath());
			iniPath = d.absolutePath().toLocal8Bit().constData();
		}
	}
#ifdef WIN32

#else
	d.setPath("/usr/share/fceux/qss");

	if (d.exists())
	{
		urls << QUrl::fromLocalFile(d.absolutePath());
		iniPath = d.absolutePath().toLocal8Bit().constData();
	}
#endif

	dialog.setFileMode(QFileDialog::ExistingFile);

	dialog.setNameFilter(tr("Qt Stylesheets (*.qpal *.QPAL) ;; All files (*)"));

	dialog.setViewMode(QFileDialog::List);
	dialog.setFilter(QDir::AllEntries | QDir::AllDirs | QDir::Hidden);
	dialog.setLabelText(QFileDialog::Accept, tr("Load"));

	g_config->getOption("SDL.QPaletteFile", &last);

	if (last.size() == 0)
	{
		last.assign(iniPath);
	}

	getDirFromFile(last.c_str(), dir);

	dialog.setDirectory(tr(dir.c_str()));

	// Check config option to use native file dialog or not
	g_config->getOption("SDL.UseNativeFileDialog", &useNativeFileDialogVal);

	dialog.setOption(QFileDialog::DontUseNativeDialog, !useNativeFileDialogVal);
	dialog.setSidebarUrls(urls);

	ret = dialog.exec();

	if (ret)
	{
		QStringList fileList;
		fileList = dialog.selectedFiles();

		if (fileList.size() > 0)
		{
			filename = fileList[0];
		}
	}

	if (filename.isNull())
	{
		return;
	}
	qDebug() << "selected file path : " << filename.toLocal8Bit();

	custom_qpal_path->setText(filename.toLocal8Bit().constData());

	g_config->setOption("SDL.QPaletteFile", filename.toLocal8Bit().constData() );
	g_config->save();

	QApplication::setStyle( new fceuStyle() );

	return;
}
//----------------------------------------------------
void GuiConfDialog_t::openQPalette(void)
{
	if ( editDialog )
	{
		return;
	}
	editDialog = new GuiPaletteEditDialog_t(this);

	editDialog->show();
}
//----------------------------------------------------
void GuiConfDialog_t::openTestWindow(void)
{
	guiStyleTestDialog *dialog = new guiStyleTestDialog(this);

	dialog->show();
}
//----------------------------------------------------
//---------------------------------------------------- 
// Custom Style Wrapper Class
//---------------------------------------------------- 
//---------------------------------------------------- 
fceuStyle::fceuStyle(void) : fceuStyle(styleBase()){}

fceuStyle::fceuStyle(QStyle *style) : QProxyStyle(style)
{
	//printf("New Style!!!\n");

	if (style != nullptr)
	{
		setObjectName( style->objectName() );
	}
	else
	{
		setObjectName("fusion");
	}
}

fceuStyle::~fceuStyle(void)
{
	//printf("Style Deleted: %s\n", objectName().toLocal8Bit().constData() );

	if ( rccFilePath.size() > 0 )
	{
		if ( QResource::unregisterResource( QString::fromStdString(rccFilePath) ) )
		{
			//printf("Removed Resource: '%s'\n", rccFilePath.c_str() );
			rccFilePath.clear();
		}
	}
}

void fceuStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option,
	QPainter *painter, const QWidget *widget) const
{
	QProxyStyle::drawPrimitive(element, option, painter, widget);

	if ((element != PE_IndicatorCheckBox && element != PE_IndicatorItemViewItemCheck)
		|| !(option->state & (State_On | State_NoChange))
		|| option->palette.color(QPalette::Window).lightness()
			>= option->palette.color(QPalette::WindowText).lightness())
	{
		return;
	}

	// Preserve the native checkmark while making its outline visible on dark surfaces.
	const qreal width = option->fontMetrics.height() * 0.08;
	const qreal inset = width / 2;
	painter->save();
	painter->setPen(QPen(option->palette.color(QPalette::Light), width));
	painter->setBrush(Qt::NoBrush);
	painter->drawRect(QRectF(option->rect).adjusted(inset, inset, -inset, -inset));
	painter->restore();
}

QStyle *fceuStyle::styleBase(QStyle *style) const
{
	static QStyle *base = nullptr;
#ifdef WIN32
	//QString defaultStyle("windows"); // fusion is much more stable and consistent.
	QString styleName("fusion");
#else
	QString styleName("fusion");
#endif

	if ( g_config != nullptr )
	{
		g_config->getOption("SDL.GuiStyle", &styleName );
	}
	if (styleName.isEmpty() || !presetResourceBase(stylePreset()).isEmpty())
	{
		styleName = QStringLiteral("fusion");
	}

	{
		int i, idx = -1;

		QStringList styleKeys = QStyleFactory::keys();

		for (i=0; i<styleKeys.size(); i++)
		{
			//printf("Style: '%s'\n", styleKeys[i].toLocal8Bit().constData() );

			if ( styleName.compare( styleKeys[i], Qt::CaseInsensitive ) == 0 )
			{
				//printf("Style Match: %s\n", styleKeys[i].toLocal8Bit().constData() );
				idx = i;
				break;
			}
		}

		if ( (idx >= 0) && (idx < styleKeys.size()) )
		{
			styleName = styleKeys[idx];
		}
	}

	if ( style == nullptr )
	{
		base = QStyleFactory::create(styleName);
	}
	else
	{
		base = style;
	}

	return base;
}

void fceuStyle::polish(QPalette &palette) 
{
	int useCustom;

	g_config->getOption("SDL.UseCustomQPal", &useCustom);
	//basePtr->polish(palette);
	//QStyle::polish(palette);
	
	// If the edit dialog is open, don't over write the palette
	if ( editDialog )
	{
		return;
	}

	palette = standardPalette();

	const QString preset = stylePreset();
	const QString resourceBase = presetResourceBase(preset);
	if (!resourceBase.isEmpty())
	{
		readQPaletteFromFile(qPrintable(resourceBase + ".qpal"), &palette);
		return;
	}
	if (preset == "default")
	{
		return;
	}

	if ( !useCustom )
	{
		return;
	}
	std::string qPalFilePath;

	g_config->getOption("SDL.QPaletteFile", &qPalFilePath );

	if ( qPalFilePath.size() > 0 )
	{
		readQPaletteFromFile( qPalFilePath.c_str(), &palette );
	}

}

void fceuStyle::polish(QApplication *app) 
{
	int useCustom;
	std::string s;

	if (!app) return;

	//printf("Load Style Sheet!!!\n");
	// increase font size for better reading,
	// setPointSize was reduced from +2 because when applied this way in Qt5, the
	// font is larger than intended for some reason
	//QFont defaultFont = QApplication::font();
	//defaultFont.setPointSize(defaultFont.pointSize() + 1);
	//app->setFont(defaultFont);

	g_config->getOption("SDL.UseCustomQss", &useCustom);
	g_config->getOption("SDL.QtStyleSheet", &s);
	const QString preset = stylePreset();
	const QString resourceBase = presetResourceBase(preset);
	if (!resourceBase.isEmpty())
	{
		useCustom = 1;
		s = (resourceBase + ".qss").toStdString();
	}
	else if (preset == "default")
	{
		useCustom = 0;
	}

	if ( useCustom && (s.size() > 0) )
	{
		// loadstylesheet
		QFile file( s.c_str() );

		if ( file.open(QIODevice::ReadOnly | QIODevice::Text) ) 
		{
			// set stylesheet
			QString qsStylesheet = QString::fromLatin1( file.readAll() );
			app->setStyleSheet(qsStylesheet);
			file.close();
		}
		else
		{
			qWarning("Could not load stylesheet '%s': %s", s.c_str(), qPrintable(file.errorString()));
			app->setStyleSheet(QString());
		}

		if ( preset == "custom" && rccFilePath.size() == 0 )
		{
			std::string dir, rccBase, tmpFile;

			parseFilepath( s.c_str(), &dir, &rccBase, nullptr );

			tmpFile.assign(dir);
			tmpFile.append(rccBase);
			tmpFile.append(".rcc");

			//printf("RCC: '%s%s'\n", dir.c_str(), rccBase.c_str() );

			if ( QResource::registerResource( tmpFile.c_str() ) )
			{
				//printf("Loaded RCC File: '%s'\n", tmpFile );
				rccFilePath.assign( tmpFile );
			}
		}
	}
	else
	{
		app->setStyleSheet(nullptr);
	}
}
//----------------------------------------------------
//----------------------------------------------------
// QPalette Edit Dialog Window
//----------------------------------------------------
//----------------------------------------------------
static const char *getRoleText( QPalette::ColorRole role )
{
	const char *rTxt;

	switch ( role )
	{
		case QPalette::Window:
			rTxt = "Window";
		break;
		case QPalette::WindowText:
			rTxt = "WindowText";
		break;
		case QPalette::Base:
			rTxt = "Base";
		break;
		case QPalette::AlternateBase:
			rTxt = "AlternateBase";
		break;
		case QPalette::ToolTipBase:
			rTxt = "ToolTipBase";
		break;
		case QPalette::ToolTipText:
			rTxt = "ToolTipText";
		break;
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
		case QPalette::PlaceholderText:
			rTxt = "PlaceholderText";
		break;
#endif
		case QPalette::Text:
			rTxt = "Text";
		break;
		case QPalette::Button:
			rTxt = "Button";
		break;
		case QPalette::ButtonText:
			rTxt = "ButtonText";
		break;
		case QPalette::BrightText:
			rTxt = "BrightText";
		break;
		case QPalette::Light:
			rTxt = "Light";
		break;
		case QPalette::Midlight:
			rTxt = "Midlight";
		break;
		case QPalette::Mid:
			rTxt = "Mid";
		break;
		case QPalette::Dark:
			rTxt = "Dark";
		break;
		case QPalette::Shadow:
			rTxt = "Shadow";
		break;
		case QPalette::Highlight:
			rTxt = "Highlight";
		break;
		case QPalette::HighlightedText:
			rTxt = "HighlightedText";
		break;
		case QPalette::Link:
			rTxt = "Link";
		break;
		case QPalette::LinkVisited:
			rTxt = "LinkVisited";
		break;
		case QPalette::NoRole:
			rTxt = "NoRole";
		break;
		default:
			rTxt = nullptr;
		break;
	}
	return rTxt;
}
//----------------------------------------------------
static int writeQPaletteToFile( const char *path, QPalette *pal )
{
	int i, j;
	QColor c;
	QPalette::ColorGroup g;
	QPalette::ColorRole  r;
	const char *gTxt, *rTxt;
	FILE *fp;

	fp = fopen( path, "w");

	if ( fp == nullptr )
	{
		printf("Error: Failed to Open File for writing: '%s'\n", path );
		return -1;
	}

	for (j=0; j<3; j++)
	{

		if ( j == 1 )
		{
			g = QPalette::Disabled;
			gTxt = "Disabled";
		}
		else if ( j == 2 )
		{
			g = QPalette::Inactive;
			gTxt = "Inactive";
		}
		else
		{
			g = QPalette::Active;
			gTxt = "Active";
		}

		for (i=0; i<30; i++)
		{
			r = (QPalette::ColorRole)i;

			rTxt = getRoleText( r );

			if ( rTxt )
			{
				c = pal->color( g,  r );

				fprintf( fp, "%s::%s = %s \n", gTxt, rTxt, c.name().toLocal8Bit().constData() );
			}
		}
	}

	fclose(fp);

	return 0;
}
//----------------------------------------------------
static int readQPaletteFromFile( const char *path, QPalette *pal )
{
	QFile file(QString::fromUtf8(path));
	char gTxt[128], rTxt[256];
	char colorTxt[128];
	const char *rTxtMatch;
	int i,j,k;
	QColor color;
	QPalette::ColorGroup g;
	QPalette::ColorRole  r;

	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		qWarning("Could not load palette '%s': %s", path, qPrintable(file.errorString()));
		return -1;
	}
	while (!file.atEnd())
	{
		QByteArray data = file.readLine(512);
		if (data.isEmpty() && file.error() != QFileDevice::NoError)
		{
			qWarning("Could not read palette '%s': %s", path, qPrintable(file.errorString()));
			return -1;
		}
		const char *line = data.constData();
		//printf("%s", line );

		i=0;

		while ( isspace(line[i]) ) i++;

		j=0;
		while ( isalnum(line[i]) || (line[i] == '_') )
		{
			gTxt[j] = line[i]; j++; i++;
		}
		gTxt[j] = 0;

		if ( j == 0 ) continue;

		if (line[i] == ':')
		{
			while (line[i] == ':') i++;
		}

		j=0;
		while ( isalnum(line[i]) || (line[i] == '_'))
		{
			rTxt[j] = line[i]; j++; i++;
		}
		rTxt[j] = 0;

		if ( j == 0 ) continue;

		while ( isspace(line[i]) ) i++;

		if (line[i] == '=') i++;

		while ( isspace(line[i]) ) i++;

		if ( strcmp( gTxt, "Active") == 0 )
		{
			g = QPalette::Active;
		}
		else if ( strcmp( gTxt, "Inactive") == 0 )
		{
			g = QPalette::Inactive;
		}
		else if ( strcmp( gTxt, "Disabled") == 0 )
		{
			g = QPalette::Disabled;
		}
		else
		{
			continue;
		}

		rTxtMatch = nullptr;

		r = QPalette::WindowText;

		for (k=0; k<30; k++)
		{

			rTxtMatch = getRoleText( (QPalette::ColorRole)k );

			if ( rTxtMatch )
			{
				if ( strcmp( rTxt, rTxtMatch ) == 0 )
				{
					r = (QPalette::ColorRole)k;
					break;
				}
			}
		}

		if ( rTxtMatch == nullptr ) continue;

		color = pal->color( g, r );

		j=0;
		if (line[i] == '#')
		{
			colorTxt[j] = line[i]; j++; i++;

			while ( isxdigit( line[i] ) )
			{
				colorTxt[j] = line[i]; j++; i++;
			}
			colorTxt[j] = 0;

			#if QT_VERSION >= QT_VERSION_CHECK( 6, 4, 0 )
			color = QColor::fromString( colorTxt );
			#else
			color.setNamedColor( colorTxt );
			#endif
		}

		//printf("Setting Color %s::%s = %s \n", gTxt, rTxt, colorTxt );
		pal->setColor( g, r, color );
	}


	return 0;
}
//----------------------------------------------------
GuiPaletteEditDialog_t::GuiPaletteEditDialog_t(QWidget *parent)
	: QDialog( parent )
{
	QScrollArea *scrollArea;
	QVBoxLayout *mainLayout;
	QVBoxLayout *vbox;
	QHBoxLayout *hbox1;
	QMenuBar    *menuBar;
	QMenu       *fileMenu;
	QAction     *act;
	GuiPaletteColorSelect *pcs;
	QPalette::ColorGroup g;
	QWidget *viewport;
	QFrame  *line;
	QLabel  *lbl;
	int useNativeMenuBarVal;

	setWindowTitle(tr("GUI Color Palette Edit"));

	g_config->getOption("SDL.UseNativeMenuBar", &useNativeMenuBarVal);

	menuBar = new QMenuBar(this);

	menuBar->setNativeMenuBar( useNativeMenuBarVal ? true : false );

	//-----------------------------------------------------------------------
	// Menu Start
	//-----------------------------------------------------------------------
	// File
	fileMenu = menuBar->addMenu(tr("&File"));
	fileMenu->setToolTipsVisible(true);

	// File -> Save As
	act = new QAction(tr("Save &As"), this);
	act->setShortcut(QKeySequence::SaveAs);
	act->setToolTip(tr("Save the current interface palette to a file."));
	connect(act, SIGNAL(triggered()), this, SLOT(paletteSaveAs(void)) );
	
	fileMenu->addAction(act);

	// File -> Close
	act = new QAction(tr("&Close"), this);
	act->setShortcut(QKeySequence::Close);
	act->setToolTip(tr("Close the palette editor."));
	connect(act, SIGNAL(triggered()), this, SLOT(closeWindow(void)) );
	
	fileMenu->addAction(act);

	//-----------------------------------------------------------------------
	// Menu End
	//-----------------------------------------------------------------------

	scrollArea = new QScrollArea(this);
	viewport   = new QWidget(this);
	scrollArea->setWidget( viewport );
	scrollArea->setWidgetResizable(true);
	scrollArea->setSizeAdjustPolicy( QAbstractScrollArea::AdjustToContents );
	scrollArea->setHorizontalScrollBarPolicy( Qt::ScrollBarAsNeeded );
	scrollArea->setVerticalScrollBarPolicy( Qt::ScrollBarAsNeeded );

	mainLayout = new QVBoxLayout(this);

	mainLayout->setMenuBar( menuBar );

	hbox1 = new QHBoxLayout(viewport);

	//viewport->setLayout( hbox1 );

	mainLayout->addWidget( scrollArea );

	for (int j=0; j<3; j++)
	{
		lbl = new QLabel();
		lbl->setAlignment( Qt::AlignCenter );

		if ( j == 1 )
		{
			g = QPalette::Disabled;
			lbl->setText( tr("Disabled") );
		}
		else if ( j == 2 )
		{
			g = QPalette::Inactive;
			lbl->setText( tr("Inactive") );
		}
		else
		{
			g = QPalette::Active;
			lbl->setText( tr("Active") );
		}
		line = new QFrame(this);
		line->setFrameShape(QFrame::VLine); // Vertical line
		line->setFrameShadow(QFrame::Sunken);
		line->setLineWidth(2);

		vbox = new QVBoxLayout();

		hbox1->addWidget( line );
		hbox1->addLayout( vbox );

		vbox->addWidget( lbl );

		for (int i=0; i<30; i++)
		{
			const char *rTxt = getRoleText( (QPalette::ColorRole)i );

			if ( rTxt )
			{
				pcs = new GuiPaletteColorSelect( g, (QPalette::ColorRole)i, this );

				vbox->addWidget( pcs );
			}
		}
	}

	setLayout( mainLayout );

}
//----------------------------------------------------
GuiPaletteEditDialog_t::~GuiPaletteEditDialog_t(void)
{
	if ( editDialog == this )
	{
		editDialog = nullptr;
	}
}
//----------------------------------------------------
void GuiPaletteEditDialog_t::closeEvent(QCloseEvent *event)
{
	printf("GUI Palette Edit Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------
void GuiPaletteEditDialog_t::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------
void GuiPaletteEditDialog_t::paletteSaveAs(void)
{
	int ret, useNativeFileDialogVal; //, useCustom;
	QString filename;
	std::string last, iniPath;
	std::string dir;
	const char *exePath = nullptr;
	QFileDialog dialog(this, tr("Save QPalette (qpal)"));
	QList<QUrl> urls;
	QDir d;
	QPalette pal = this->palette();

	exePath = fceuExecutablePath();

	//urls = dialog.sidebarUrls();
	urls << QUrl::fromLocalFile(QDir::rootPath());
	urls << QUrl::fromLocalFile(QStandardPaths::standardLocations(QStandardPaths::HomeLocation).first());
	urls << QUrl::fromLocalFile(QDir(FCEUI_GetBaseDirectory()).absolutePath());

	if (exePath[0] != 0)
	{
		d.setPath(QString(exePath) + "/../qss");

		if (d.exists())
		{
			urls << QUrl::fromLocalFile(d.absolutePath());
			iniPath = d.absolutePath().toLocal8Bit().constData();
		}
	}
#ifdef WIN32

#else
	d.setPath("/usr/share/fceux/qss");

	if (d.exists())
	{
		urls << QUrl::fromLocalFile(d.absolutePath());
		iniPath = d.absolutePath().toLocal8Bit().constData();
	}
#endif

	dialog.setFileMode(QFileDialog::AnyFile);

	dialog.setNameFilter(tr("Qt QPalette Files (*.qpal *.QPAL) ;; All files (*)"));

	dialog.setViewMode(QFileDialog::List);
	dialog.setFilter(QDir::AllEntries | QDir::AllDirs | QDir::Hidden);
	dialog.setLabelText(QFileDialog::Accept, tr("Save"));
	dialog.setDefaultSuffix( QStringLiteral(".qpal") );

	g_config->getOption("SDL.QPaletteFile", &last);

	if (last.size() == 0)
	{
		last.assign(iniPath);
	}

	getDirFromFile(last.c_str(), dir);

	dialog.setDirectory(tr(dir.c_str()));

	// Check config option to use native file dialog or not
	g_config->getOption("SDL.UseNativeFileDialog", &useNativeFileDialogVal);

	dialog.setOption(QFileDialog::DontUseNativeDialog, !useNativeFileDialogVal);
	dialog.setSidebarUrls(urls);

	ret = dialog.exec();

	if (ret)
	{
		QStringList fileList;
		fileList = dialog.selectedFiles();

		if (fileList.size() > 0)
		{
			filename = fileList[0];
		}
	}

	if (filename.isNull())
	{
		return;
	}
	qDebug() << "selected file path : " << filename.toLocal8Bit();

	writeQPaletteToFile( filename.toLocal8Bit().constData(), &pal );

	//g_config->setOption("SDL.QPaletteFile", filename.toLocal8Bit().constData() );
	//g_config->save();

	//QApplication::setStyle( new fceuStyle() );

	return;

}
//----------------------------------------------------
//----------------------------------------------------
GuiPaletteColorSelect::GuiPaletteColorSelect( QPalette::ColorGroup group, QPalette::ColorRole role, QWidget *parent)
	: QWidget(parent)
{
	QHBoxLayout *hbox;
	QPushButton *editBox;

	hbox = new QHBoxLayout();

	setLayout(hbox);

	editBox = new QPushButton( tr("Edit") );

	lbl = new QLabel();

	lbl->setAlignment( Qt::AlignCenter );

	hbox->addWidget(editBox, 1);
	hbox->addWidget(lbl, 10);

	this->group = group;
	this->role  = role;

	color = this->palette().color( group, role );

	setText();
	updateColor();

	connect( editBox, SIGNAL(clicked(void)), this, SLOT(colorEditClicked(void)) );

}
//----------------------------------------------------
GuiPaletteColorSelect::~GuiPaletteColorSelect(void)
{

}
//----------------------------------------------------
void GuiPaletteColorSelect::setText(void)
{
	const char *gTxt, *rTxt;
	char stmp[256];

	switch ( group )
	{
		case QPalette::Active:
			gTxt = "Active";
		break;
		case QPalette::Disabled:
			gTxt = "Disabled";
		break;
		case QPalette::Inactive:
			gTxt = "Inactive";
		break;
		default:
			gTxt = nullptr;
		break;
	}

	rTxt = getRoleText( role );

	if ( (gTxt == nullptr) || (rTxt == nullptr) )
	{
		return;
	}
	snprintf( stmp, sizeof(stmp), "%s :: %s", gTxt, rTxt );

	lbl->setText( tr(stmp) );

}
//----------------------------------------------------
void GuiPaletteColorSelect::updateColor(void)
{
	char stmp[256];
	QColor txtColor;

	if ( qGray( color.red(), color.green(), color.blue() ) > 128 )
	{
		txtColor.setRgb( 0, 0, 0 );
	}
	else
	{
		txtColor.setRgb( 255, 255, 255 );
	}
	snprintf( stmp, sizeof(stmp), "QLabel { background-color : %s; color : %s; border-color : black; }",
		       color.name().toLocal8Bit().constData(), txtColor.name().toLocal8Bit().constData() );

	lbl->setStyleSheet( stmp );
}
//----------------------------------------------------
void GuiPaletteColorSelect::colorEditClicked(void)
{
	QString title;

	guiColorPickerDialog_t *editor = new guiColorPickerDialog_t( &color, this );

	title = QStringLiteral("Pick Palette Color for ") + lbl->text();

	editor->setWindowTitle( title );

	editor->show();
}
//----------------------------------------------------
void GuiPaletteColorSelect::updatePalette(void)
{
	QPalette pal;

	pal = this->palette();

	pal.setColor( group, role, color );

	QApplication::setPalette( pal );
}
//----------------------------------------------------
//----------------------------------------------------
// Color Picker
//----------------------------------------------------
//----------------------------------------------------
guiColorPickerDialog_t::guiColorPickerDialog_t( QColor *c, QWidget *parent )
	: QDialog( parent )
{
	QVBoxLayout *mainLayout;
	QHBoxLayout *hbox;
	QPushButton *okButton;
	QPushButton *cancelButton;
	QPushButton *resetButton;
	QStyle *style;

	style = this->style();

	setWindowTitle( "Pick Palette Color" );

	colorPtr = c;
	origColor = *c;

	mainLayout = new QVBoxLayout();

	setLayout( mainLayout );

	colorDialog = new QColorDialog(this);

	mainLayout->addWidget( colorDialog );

	colorDialog->setWindowFlags(Qt::Widget);
	colorDialog->setOption( QColorDialog::DontUseNativeDialog, true );
	colorDialog->setOption( QColorDialog::NoButtons, true );
	colorDialog->setCurrentColor( *c );
	
	connect( colorDialog, SIGNAL(colorSelected(const QColor &))      , this, SLOT(colorChanged( const QColor &)) );
	connect( colorDialog, SIGNAL(currentColorChanged(const QColor &)), this, SLOT(colorChanged( const QColor &)) );

	connect( colorDialog, SIGNAL(accepted(void)), this, SLOT(colorAccepted(void)) );
	connect( colorDialog, SIGNAL(rejected(void)), this, SLOT(colorRejected(void)) );

	hbox = new QHBoxLayout();
	mainLayout->addLayout( hbox );

	okButton     = new QPushButton( tr("OK") );
	cancelButton = new QPushButton( tr("Cancel") );
	resetButton  = new QPushButton( tr("Reset") );

	okButton->setIcon( style->standardIcon( QStyle::SP_DialogApplyButton ) );
	cancelButton->setIcon( style->standardIcon( QStyle::SP_DialogCancelButton ) );
	resetButton->setIcon( style->standardIcon( QStyle::SP_DialogResetButton ) );

	hbox->addWidget( resetButton, 1  );
	hbox->addStretch( 10 );
	hbox->addWidget( okButton, 1     );
	hbox->addWidget( cancelButton, 1 );

	connect( okButton    , SIGNAL(clicked(void)), this, SLOT(colorAccepted(void)) );
	connect( cancelButton, SIGNAL(clicked(void)), this, SLOT(colorRejected(void)) );
	connect( resetButton , SIGNAL(clicked(void)), this, SLOT(resetColor(void)) );
}
//----------------------------------------------------------------------------
guiColorPickerDialog_t::~guiColorPickerDialog_t(void)
{
	//printf("guiColorPicker Destroyed\n");
}
//----------------------------------------------------------------------------
void guiColorPickerDialog_t::closeEvent(QCloseEvent *event)
{
	//printf("guiColorPicker Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------------------------------
void guiColorPickerDialog_t::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void guiColorPickerDialog_t::colorChanged( const QColor &color )
{
	//printf("Color Changed: R:%i  G%i  B%i \n", color.red(), color.green(), color.blue() );

	*colorPtr = color;

	( (GuiPaletteColorSelect*)parent())->updateColor();
	( (GuiPaletteColorSelect*)parent())->updatePalette();
}
//----------------------------------------------------------------------------
void guiColorPickerDialog_t::colorAccepted(void)
{
	//printf("guiColorPicker Accepted\n");
	deleteLater();
}
//----------------------------------------------------------------------------
void guiColorPickerDialog_t::colorRejected(void)
{
	//printf("guiColorPicker Rejected\n");

	// Reset to original color
	*colorPtr = origColor;

	( (GuiPaletteColorSelect*)parent())->updateColor();
	( (GuiPaletteColorSelect*)parent())->updatePalette();

	deleteLater();
}
//----------------------------------------------------------------------------
void guiColorPickerDialog_t::resetColor(void)
{
	// Reset to original color
	*colorPtr = origColor;

	colorDialog->setCurrentColor( origColor );

	( (GuiPaletteColorSelect*)parent())->updateColor();
	( (GuiPaletteColorSelect*)parent())->updatePalette();
}
//----------------------------------------------------------------------------
//----------------------------------------------------------------------------
// GUI Style Test Window
//----------------------------------------------------------------------------
//----------------------------------------------------------------------------
guiStyleTestDialog::guiStyleTestDialog(QWidget *parent)
	: QDialog( parent )
{
	QScrollArea *scrollArea;
	QVBoxLayout *mainLayout;
	QVBoxLayout *vbox, *vbox1, *vbox2;
	QHBoxLayout *hbox, *hbox1, *hbox2;
	QGridLayout *grid;
	QMenuBar    *menuBar;
	QMenu       *fileMenu;
	QAction     *act;
	QWidget *viewport;
	//QFrame  *line;
	QLabel  *lbl;
	QGroupBox *gbox;
	QPushButton *pushButton;
	QRadioButton *radioButton;
	QCheckBox *checkButton;
	QSlider *slider;
	QDial *dial;
	QLineEdit *lineEdit;
	QComboBox *comboBox;
	QSpinBox *spinBox;
	QTextEdit *textEdit;
	int useNativeMenuBarVal;

	setWindowTitle(tr("GUI Style Test Window"));

	g_config->getOption("SDL.UseNativeMenuBar", &useNativeMenuBarVal);

	menuBar = new QMenuBar(this);

	menuBar->setNativeMenuBar( useNativeMenuBarVal ? true : false );

	//-----------------------------------------------------------------------
	// Menu Start
	//-----------------------------------------------------------------------
	// File
	fileMenu = menuBar->addMenu(tr("&File"));
	fileMenu->setToolTipsVisible(true);

	// File -> Close
	act = new QAction(tr("&Close"), this);
	act->setShortcut(QKeySequence::Close);
	act->setToolTip(tr("Close the style preview."));
	connect(act, SIGNAL(triggered()), this, SLOT(closeWindow(void)) );
	
	fileMenu->addAction(act);

	//-----------------------------------------------------------------------
	// Menu End
	//-----------------------------------------------------------------------

	scrollArea = new QScrollArea(this);
	viewport   = new QWidget(this);
	scrollArea->setWidget( viewport );
	scrollArea->setWidgetResizable(true);
	scrollArea->setSizeAdjustPolicy( QAbstractScrollArea::AdjustToContents );
	scrollArea->setHorizontalScrollBarPolicy( Qt::ScrollBarAlwaysOn );
	scrollArea->setVerticalScrollBarPolicy( Qt::ScrollBarAlwaysOn );

	mainLayout = new QVBoxLayout(this);
	vbox1      = new QVBoxLayout(viewport);
	hbox1      = new QHBoxLayout();

	vbox1->addLayout( hbox1 );

	mainLayout->setMenuBar( menuBar );

	mainLayout->addWidget( scrollArea );

	setLayout( mainLayout );

	vbox2 = new QVBoxLayout();
	hbox1->addLayout( vbox2 );

	gbox  = new QGroupBox( tr("Text") );
	grid  = new QGridLayout();
	vbox2->addWidget( gbox );
	gbox->setLayout( grid );

	lbl = new QLabel( tr("Label Enabled") );
	lbl->setEnabled(true);
	grid->addWidget( lbl, 0, 0 );

	lineEdit = new QLineEdit();
	lineEdit->setText( tr("Line Edit Enabled") );
	lineEdit->setEnabled(true);
	grid->addWidget( lineEdit, 0, 1 );

	lbl = new QLabel( tr("Label Disabled") );
	lbl->setEnabled(false);
	grid->addWidget( lbl, 1, 0 );

	lineEdit = new QLineEdit();
	lineEdit->setText( tr("Line Edit Disabled") );
	lineEdit->setEnabled(false);
	grid->addWidget( lineEdit, 1, 1 );

	lbl = new QLabel( tr("Label Link") );
	lbl->setEnabled(true);
	grid->addWidget( lbl, 2, 0 );

	lbl = new QLabel();
	lbl->setText("<a href=\"https://fceux.com\">Website Link</a>");
	lbl->setTextInteractionFlags(Qt::TextBrowserInteraction);
	lbl->setOpenExternalLinks(false);
	grid->addWidget( lbl, 2, 1 );

	lbl = new QLabel( tr("Label Sunken") );
	lbl->setEnabled(true);
	lbl->setFrameStyle(QFrame::Panel | QFrame::Sunken);
	grid->addWidget( lbl, 3, 0 );

	lbl = new QLabel( tr("Label Raised") );
	lbl->setEnabled(true);
	lbl->setFrameStyle(QFrame::Panel | QFrame::Raised);
	grid->addWidget( lbl, 3, 1 );

	gbox  = new QGroupBox( tr("Button") );
	hbox2 = new QHBoxLayout();

	vbox2->addWidget( gbox );
	gbox->setLayout( hbox2 );

	pushButton = new QPushButton( tr("Normal") );
	pushButton->setEnabled(true);
	hbox2->addWidget( pushButton );

	pushButton = new QPushButton( tr("Disabled") );
	pushButton->setEnabled(false);
	hbox2->addWidget( pushButton );

	pushButton = new QPushButton( tr("Default") );
	pushButton->setEnabled(true);
	pushButton->setDefault(true);
	hbox2->addWidget( pushButton );

	gbox  = new QGroupBox( tr("Checkable") );
	gbox->setCheckable(true);
	grid  = new QGridLayout();

	vbox2->addWidget( gbox );
	gbox->setLayout( grid );

	radioButton = new QRadioButton( tr("Radio1") );
	radioButton->setEnabled(true);
	radioButton->setChecked(true);
	grid->addWidget( radioButton, 0, 0 );
	
	radioButton = new QRadioButton( tr("Radio2") );
	radioButton->setEnabled(true);
	radioButton->setChecked(false);
	grid->addWidget( radioButton, 0, 1 );
	
	radioButton = new QRadioButton( tr("Disabled") );
	radioButton->setEnabled(false);
	radioButton->setChecked(false);
	grid->addWidget( radioButton, 0, 2 );
	
	checkButton = new QCheckBox( tr("Checkbox") );
	checkButton->setEnabled(true);
	checkButton->setChecked(true);
	grid->addWidget( checkButton, 1, 0 );
	
	checkButton = new QCheckBox( tr("TriState") );
	checkButton->setEnabled(true);
	checkButton->setTristate(true);
	checkButton->setCheckState(Qt::PartiallyChecked);
	grid->addWidget( checkButton, 1, 1 );
	
	checkButton = new QCheckBox( tr("Disabled") );
	checkButton->setEnabled(false);
	checkButton->setChecked(true);
	grid->addWidget( checkButton, 1, 2 );
	
	vbox   = new QVBoxLayout();
	hbox   = new QHBoxLayout();
	hbox1->addLayout( vbox );

	slider = new QSlider(Qt::Horizontal);
	slider->setMinimum(-20);
	slider->setMaximum( 20);
	vbox->addWidget( slider );

	slider = new QSlider(Qt::Horizontal);
	slider->setEnabled(false);
	slider->setMinimum(-20);
	slider->setMaximum( 20);
	vbox->addWidget( slider );

	vbox->addLayout( hbox );
	slider = new QSlider(Qt::Vertical);
	slider->setMinimum(-20);
	slider->setMaximum( 20);
	hbox->addWidget( slider );

	slider = new QSlider(Qt::Vertical);
	slider->setEnabled(false);
	slider->setMinimum(-20);
	slider->setMaximum( 20);
	hbox->addWidget( slider );

	dial = new QDial();
	dial->setNotchesVisible(true);
	hbox->addWidget( dial );

	textEdit = new QTextEdit();
	textEdit->setText( tr("This is a text edit") );
	hbox->addWidget( textEdit );

	gbox  = new QGroupBox( tr("Selectable") );
	hbox2 = new QHBoxLayout();
	gbox->setLayout( hbox2 );

	vbox1->addWidget( gbox );
	comboBox = new QComboBox();
	comboBox->addItem( QStringLiteral("AAA"), 0 );
	comboBox->addItem( QStringLiteral("BBB"), 1 );
	comboBox->addItem( QStringLiteral("CCC"), 2 );
	comboBox->setEnabled(true);
	hbox2->addWidget( comboBox );

	comboBox = new QComboBox();
	comboBox->addItem( QStringLiteral("AAA"), 0 );
	comboBox->addItem( QStringLiteral("BBB"), 1 );
	comboBox->addItem( QStringLiteral("CCC"), 2 );
	comboBox->setEnabled(false);
	hbox2->addWidget( comboBox );

	spinBox = new QSpinBox();
	spinBox->setEnabled(true);
	hbox2->addWidget( spinBox );

	spinBox = new QSpinBox();
	spinBox->setEnabled(false);
	hbox2->addWidget( spinBox );

}
//----------------------------------------------------------------------------
guiStyleTestDialog::~guiStyleTestDialog(void)
{

}
//----------------------------------------------------------------------------
void guiStyleTestDialog::closeEvent(QCloseEvent *event)
{
	//printf("GUI Config Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------
void guiStyleTestDialog::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------
