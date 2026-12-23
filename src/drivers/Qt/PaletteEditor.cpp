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
// PaletteEditor.cpp
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <list>

#include <SDL.h>
#include <QMenu>
#include <QMenuBar>
#include <QAction>
#include <QSettings>
#include <QCloseEvent>
#include <QFileDialog>
#include <QColorDialog>
#include <QMessageBox>

#include "../../types.h"
#include "../../fceu.h"
#include "../../cart.h"
#include "../../ppu.h"
#include "../../debug.h"
#include "../../palette.h"

#include "Qt/main.h"
#include "Qt/dface.h"
#include "Qt/input.h"
#include "Qt/config.h"
#include "Qt/keyscan.h"
#include "Qt/fceuWrapper.h"
#include "Qt/PaletteEditor.h"
#include "Qt/ConsoleWindow.h"
#include "Qt/ConsoleUtilities.h"
#include "Qt/WindowLayoutManager.h"

struct colorChangeData_t
{
	int  palIdx;
	QColor  oldColor;
	QColor  newColor;
};

// One undo/redo step. Single color edits leave desc empty and hold one change.
struct colorEditOp_t
{
	QString  desc;
	std::vector <colorChangeData_t>  changes;
};

static std::vector <colorEditOp_t>  undoColorHistory;
static std::vector <colorEditOp_t>  redoColorHistory;

static QString colorEditOpText( const colorEditOp_t &op );

// RP2C04 Vs. System PPU lookup tables: Vs. palette entry n = standard palette entry vsPpuLut[n].
static const struct
{
	const char *name;
	unsigned char lut[64];
} vsPpuTables[4] =
{
	{ "RP2C04-0001", {
	  0x35,0x23,0x16,0x22,0x1C,0x09,0x1D,0x15,0x20,0x00,0x27,0x05,0x04,0x28,0x08,0x20,
	  0x21,0x3E,0x1F,0x29,0x3C,0x32,0x36,0x12,0x3F,0x2B,0x2E,0x1E,0x3D,0x2D,0x24,0x01,
	  0x0E,0x31,0x33,0x2A,0x2C,0x0C,0x1B,0x14,0x2E,0x07,0x34,0x06,0x13,0x02,0x26,0x2E,
	  0x2E,0x19,0x10,0x0A,0x39,0x03,0x37,0x17,0x0F,0x11,0x0B,0x0D,0x38,0x25,0x18,0x3A } },
	{ "RP2C04-0002", {
	  0x2E,0x27,0x18,0x39,0x3A,0x25,0x1C,0x31,0x16,0x13,0x38,0x34,0x20,0x23,0x3C,0x0B,
	  0x0F,0x21,0x06,0x3D,0x1B,0x29,0x1E,0x22,0x1D,0x24,0x0E,0x2B,0x32,0x08,0x2E,0x03,
	  0x04,0x36,0x26,0x33,0x11,0x1F,0x10,0x02,0x14,0x3F,0x00,0x09,0x12,0x2E,0x28,0x20,
	  0x3E,0x0D,0x2A,0x17,0x0C,0x01,0x15,0x19,0x2E,0x2C,0x07,0x37,0x35,0x05,0x0A,0x2D } },
	{ "RP2C04-0003", {
	  0x14,0x25,0x3A,0x10,0x0B,0x20,0x31,0x09,0x01,0x2E,0x36,0x08,0x15,0x3D,0x3E,0x3C,
	  0x22,0x1C,0x05,0x12,0x19,0x18,0x17,0x1B,0x00,0x03,0x2E,0x02,0x16,0x06,0x34,0x35,
	  0x23,0x0F,0x0E,0x37,0x0D,0x27,0x26,0x20,0x29,0x04,0x21,0x24,0x11,0x2D,0x2E,0x1F,
	  0x2C,0x1E,0x39,0x33,0x07,0x2A,0x28,0x1D,0x0A,0x2E,0x32,0x38,0x13,0x2B,0x3F,0x0C } },
	{ "RP2C04-0004", {
	  0x18,0x03,0x1C,0x28,0x2E,0x35,0x01,0x17,0x10,0x1F,0x2A,0x0E,0x36,0x37,0x0B,0x39,
	  0x25,0x1E,0x12,0x34,0x2E,0x1D,0x06,0x26,0x3E,0x1B,0x22,0x19,0x04,0x2E,0x3A,0x21,
	  0x05,0x0A,0x07,0x02,0x13,0x14,0x00,0x15,0x0C,0x3D,0x11,0x0F,0x0D,0x38,0x2D,0x24,
	  0x33,0x20,0x08,0x16,0x3F,0x2B,0x20,0x3C,0x2E,0x27,0x23,0x31,0x29,0x32,0x2C,0x09 } },
};
//----------------------------------------------------------------------------
static PaletteEditorDialog_t *paletteEditorWin = nullptr;
//----------------------------------------------------------------------------
int openPaletteEditorWindow( QWidget *parent )
{
	if ( paletteEditorWin != nullptr )
	{
		paletteEditorWin->activateWindow();
		paletteEditorWin->raise();
		return -1;
	}
	paletteEditorWin = new PaletteEditorDialog_t(parent);

	paletteEditorWin->show();

	return 0;
}
//----------------------------------------------------------------------------
PaletteEditorDialog_t::PaletteEditorDialog_t(QWidget *parent)
	: QDialog( parent )
{
	QSettings    settings;
	QVBoxLayout *mainLayout;
	QMenuBar *menuBar;
	QMenu *fileMenu, *editMenu, *memMenu, *subMenu;
	QAction *act;
	int useNativeMenuBar;

	setWindowTitle("Palette Editor");
	//resize( 512, 512 );

	menuBar = new QMenuBar(this);

	// This is needed for menu bar to show up on MacOS
	g_config->getOption( "SDL.UseNativeMenuBar", &useNativeMenuBar );

	menuBar->setNativeMenuBar( useNativeMenuBar ? true : false );

	//-----------------------------------------------------------------------
	// Menu 
	//-----------------------------------------------------------------------
	// File
	fileMenu = menuBar->addMenu(tr("&File"));

	// File -> Open
	act = new QAction(tr("&Open"), this);
	act->setShortcut(QKeySequence::Open);
	act->setStatusTip(tr("Open Palette From File"));
	connect(act, SIGNAL(triggered()), this, SLOT(openPaletteFileDialog(void)) );
	
	fileMenu->addAction(act);

	// File -> Save
	act = new QAction(tr("&Save"), this);
	act->setShortcut( QKeySequence::Save );
	act->setStatusTip(tr("Save Palette To File"));
	connect(act, SIGNAL(triggered()), this, SLOT(savePaletteFileDialog(void)) );
	
	fileMenu->addAction(act);

	fileMenu->addSeparator();

	// File -> Export
	subMenu = fileMenu->addMenu( tr("E&xport As") );

	act = new QAction(tr("&Adobe Color Table"), this);
	//act->setShortcut( QKeySequence::Save );
	act->setStatusTip(tr("Export Palette in ACT Format"));
	connect(act, SIGNAL(triggered()), this, SLOT(exportPaletteFileDialog(void)) );

	subMenu->addAction(act);

	fileMenu->addSeparator();

	// File -> Close
	act = new QAction(tr("&Close"), this);
	act->setShortcut( QKeySequence::Close );
	act->setStatusTip(tr("Close Window"));
	connect(act, SIGNAL(triggered()), this, SLOT(closeWindow(void)) );
	
	fileMenu->addAction(act);

	// Edit
	editMenu = menuBar->addMenu(tr("&Edit"));

	// Edit -> Undo
	undoAct = new QAction(tr("&Undo"), this);
	undoAct->setShortcut(QKeySequence::Undo);
	undoAct->setStatusTip(tr("Undo Last Operation"));
	connect(undoAct, SIGNAL(triggered()), this, SLOT(undoLastOperation(void)) );
	
	editMenu->addAction(undoAct);

	// Edit -> Redo
	redoAct = new QAction(tr("&Redo"), this);
	redoAct->setShortcut(QKeySequence::Redo);
	redoAct->setStatusTip(tr("Redo Last Operation"));
	connect(redoAct, SIGNAL(triggered()), this, SLOT(redoLastOperation(void)) );
	
	editMenu->addAction(redoAct);

	editMenu->addSeparator();

	// Edit -> Reorder for Vs. PPU
	subMenu = editMenu->addMenu( tr("Reorder for &Vs. PPU") );
	subMenu->setStatusTip(tr("Reorder a Standard NES Palette for an RP2C04 Vs. System PPU"));

	for (int i=0; i<4; i++)
	{
		act = new QAction(tr(vsPpuTables[i].name), this);
		act->setStatusTip(tr("Reorder Standard Palette to %1 Order").arg(vsPpuTables[i].name));
		connect(act, &QAction::triggered, this, [this, i]{ reorderToVsPpu(i); } );

		subMenu->addAction(act);
	}

	// Edit -> Restore Standard Order From
	subMenu = editMenu->addMenu( tr("Restore &Standard Order From") );
	subMenu->setStatusTip(tr("Convert an RP2C04 Vs. System Palette Back to Standard NES Order"));

	for (int i=0; i<4; i++)
	{
		act = new QAction(tr(vsPpuTables[i].name), this);
		act->setStatusTip(tr("Convert %1 Order Palette to Standard Order").arg(vsPpuTables[i].name));
		connect(act, &QAction::triggered, this, [this, i]{ reorderFromVsPpu(i); } );

		subMenu->addAction(act);
	}

	// Memory
	memMenu = menuBar->addMenu(tr("&Memory"));

	// Memory -> Read From
	act = new QAction(tr("&Read From"), this);
	act->setStatusTip(tr("Read the Active Color Palette"));
	connect(act, &QAction::triggered, this, &PaletteEditorDialog_t::syncActivePalette);

	memMenu->addAction(act);

	// Emulator -> Write To
	act = new QAction(tr("&Write To"), this);
	act->setShortcut( QKeySequence(QStringLiteral("F5")));
	act->setStatusTip(tr("Write to Active Color Palette"));
	connect(act, SIGNAL(triggered()), this, SLOT(setActivePalette(void)) );
	
	memMenu->addAction(act);

	//-----------------------------------------------------------------------
	// End Menu 
	//-----------------------------------------------------------------------

	undoAct->setEnabled( undoColorHistory.size() > 0 );
	redoAct->setEnabled( redoColorHistory.size() > 0 );

	mainLayout = new QVBoxLayout();

	mainLayout->setMenuBar( menuBar );

	setLayout( mainLayout );

	palView = new nesPaletteView(this);

	mainLayout->addWidget( palView );

	palView->loadActivePalette();
	recordSyncedPalette();

	updateTimer = new QTimer(this);

	connect(updateTimer, &QTimer::timeout, this, &PaletteEditorDialog_t::updatePeriodic);

	updateTimer->start(500); // 2hz

	WindowLayoutManager *layoutMgr = WindowLayoutManager::instance();

	layoutMgr->registerWindow( this, "PaletteEditor" );

	if ( !layoutMgr->restorePendingLayout( this ) )
	{
		restoreGeometry(settings.value("paletteEditor/geometry").toByteArray());
	}

	connect( this, SIGNAL(rejected(void)), this, SLOT(deleteLater(void)));
}
//----------------------------------------------------------------------------
PaletteEditorDialog_t::~PaletteEditorDialog_t(void)
{
	QSettings settings;

	WindowLayoutManager::instance()->unregisterWindow( this );

	if ( paletteEditorWin == this )
	{
		paletteEditorWin = nullptr;
	}
	//printf("Destroy Palette Editor Config Window\n");

	updateTimer->stop();

	undoColorHistory.clear();
	redoColorHistory.clear();

	settings.setValue("paletteEditor/geometry", saveGeometry());
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::closeEvent(QCloseEvent *event)
{
	QSettings settings;
	//printf("Palette Editor Close Window Event\n");
	settings.setValue("paletteEditor/geometry", saveGeometry());
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::closeWindow(void)
{
	QSettings settings;
	//printf("Close Window\n");
	settings.setValue("paletteEditor/geometry", saveGeometry());
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::setActivePalette(void)
{
	palView->setActivePalette();
}
//----------------------------------------------------------------------------
bool PaletteEditorDialog_t::hasEditorChanges(void) const
{
	for (int i=0; i<nesPaletteView::NUM_COLORS; i++)
	{
		if (palView->color[i] != syncedPalette[i])
		{
			return true;
		}
	}
	return false;
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::recordSyncedPalette(void)
{
	for (int i=0; i<nesPaletteView::NUM_COLORS; i++)
	{
		syncedPalette[i] = palView->color[i];
	}
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::syncActivePalette(void)
{
	if (hasEditorChanges())
	{
		QMessageBox messageBox(this);
		messageBox.setIcon(QMessageBox::Question);
		messageBox.setWindowTitle(tr("Active Palette Changed"));
		messageBox.setText(tr("The active palette has changed. Replace the palette in the editor?"));
		messageBox.setInformativeText(tr("Reloading clears the undo and redo history."));
		QPushButton *reloadButton = messageBox.addButton(tr("Reload Active Palette"), QMessageBox::AcceptRole);
		QPushButton *keepButton = messageBox.addButton(tr("Keep Editor Palette"), QMessageBox::RejectRole);
		messageBox.setDefaultButton(keepButton);
		messageBox.exec();

		if (messageBox.clickedButton() != reloadButton)
		{
			return;
		}
	}

	palView->loadActivePalette();
	recordSyncedPalette();
	updatePeriodic();
	update();
}
//----------------------------------------------------------------------------
void notifyPaletteEditorPaletteChanged(void)
{
	if (paletteEditorWin != nullptr)
	{
		paletteEditorWin->syncActivePalette();
	}
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::updatePeriodic(void)
{
	undoAct->setEnabled( undoColorHistory.size() > 0 );
	redoAct->setEnabled( redoColorHistory.size() > 0 );

	undoAct->setText( undoAct->isEnabled() ?
			tr("&Undo %1").arg( colorEditOpText( undoColorHistory.back() ) ) : tr("&Undo") );

	redoAct->setText( redoAct->isEnabled() ?
			tr("&Redo %1").arg( colorEditOpText( redoColorHistory.back() ) ) : tr("&Redo") );
}
//----------------------------------------------------------------------------
static QString colorEditOpText( const colorEditOp_t &op )
{
	if ( !op.desc.isEmpty() || (op.changes.size() != 1) )
	{
		return op.desc;
	}
	const colorChangeData_t &chg = op.changes[0];
	char stmp[64];

	snprintf( stmp, sizeof(stmp), "$%02X = rgb(%3i,%3i,%3i)", chg.palIdx,
			chg.newColor.red(), chg.newColor.green(), chg.newColor.blue() );

	return QString(stmp);
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::applyReorder( const QString &desc, const int *srcIdx )
{
	colorEditOp_t op;
	QColor newColor[64];

	op.desc = desc;

	for (int i=0; i<64; i++)
	{
		newColor[i] = (srcIdx[i] >= 0) ? palView->color[ srcIdx[i] ] : palView->color[i];
	}
	for (int i=0; i<64; i++)
	{
		if ( newColor[i] != palView->color[i] )
		{
			colorChangeData_t chg;

			chg.palIdx   = i;
			chg.oldColor = palView->color[i];
			chg.newColor = newColor[i];

			op.changes.push_back(chg);

			palView->color[i] = newColor[i];
		}
	}
	if ( op.changes.size() == 0 )
	{
		return;
	}
	undoColorHistory.push_back(op);
	redoColorHistory.clear();

	palView->setActivePalette();

	updatePeriodic();

	update();
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::reorderToVsPpu( int ppuIdx )
{
	int srcIdx[64];

	if ( (ppuIdx < 0) || (ppuIdx >= 4) )
	{
		return;
	}
	for (int i=0; i<64; i++)
	{
		srcIdx[i] = vsPpuTables[ppuIdx].lut[i];
	}
	applyReorder( tr("Reorder for %1").arg(vsPpuTables[ppuIdx].name), srcIdx );
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::reorderFromVsPpu( int ppuIdx )
{
	int srcIdx[64];

	if ( (ppuIdx < 0) || (ppuIdx >= 4) )
	{
		return;
	}
	// The tables map several Vs. entries to the same standard entry, and some
	// standard entries have no source. Those entries keep their current color.
	for (int i=0; i<64; i++)
	{
		srcIdx[i] = -1;
	}
	for (int i=0; i<64; i++)
	{
		int stdIdx = vsPpuTables[ppuIdx].lut[i];

		if ( srcIdx[stdIdx] < 0 )
		{
			srcIdx[stdIdx] = i;
		}
	}
	applyReorder( tr("Restore Standard Order from %1").arg(vsPpuTables[ppuIdx].name), srcIdx );
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::undoLastOperation(void)
{
	if ( undoColorHistory.size() == 0 )
	{
		undoAct->setEnabled(false);
		return;
	}
	colorEditOp_t op = undoColorHistory.back();

	redoColorHistory.push_back(op);
	undoColorHistory.pop_back();

	for (auto it = op.changes.rbegin(); it != op.changes.rend(); it++)
	{
		palView->color[ it->palIdx ] = it->oldColor;
	}

	palView->setActivePalette();

	undoAct->setEnabled( undoColorHistory.size() > 0 );
	redoAct->setEnabled( redoColorHistory.size() > 0 );

	update();
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::redoLastOperation(void)
{
	if ( redoColorHistory.size() == 0 )
	{
		redoAct->setEnabled(false);
		return;
	}
	colorEditOp_t op = redoColorHistory.back();

	undoColorHistory.push_back(op);
	redoColorHistory.pop_back();

	for (const colorChangeData_t &chg : op.changes)
	{
		palView->color[ chg.palIdx ] = chg.newColor;
	}

	palView->setActivePalette();

	undoAct->setEnabled( undoColorHistory.size() > 0 );
	redoAct->setEnabled( redoColorHistory.size() > 0 );

	update();
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::openPaletteFileDialog(void)
{
	int ret, useNativeFileDialogVal;
	QString filename;
	std::string dir;
	const char *exePath = nullptr;
	std::string  last, iniPath;
	QFileDialog  dialog(this, tr("Open Palette From File") );
	QList<QUrl> urls;
	QDir  d;

	exePath = fceuExecutablePath();

	//urls = dialog.sidebarUrls();
	urls << QUrl::fromLocalFile( QDir::rootPath() );
	urls << QUrl::fromLocalFile(QStandardPaths::standardLocations(QStandardPaths::HomeLocation).first());
	urls << QUrl::fromLocalFile( QDir( FCEUI_GetBaseDirectory() ).absolutePath() );

	if ( exePath[0] != 0 )
	{
		d.setPath( QString(exePath) + "/../palettes" );

		if ( d.exists() )
		{
			urls << QUrl::fromLocalFile( d.absolutePath() );
			iniPath = d.absolutePath().toLocal8Bit().constData();
		}

		#ifdef __APPLE__
		// Search for MacOSX DragNDrop Resources
		d.setPath(QString(exePath) + "/../Resources/palettes");

		//printf("Looking for: '%s'\n", d.path().toLocal8Bit().constData());

		if (d.exists())
		{
			urls << QUrl::fromLocalFile(d.absolutePath());
			iniPath = d.absolutePath().toLocal8Bit().constData();
		}
		#endif
	}
#ifdef WIN32

#else
	// Linux and MacOSX (homebrew) expect shared data folder to be relative to bin/fceux executable.
	if (exePath[0] != 0)
	{
		d.setPath(QString(exePath) + "/../share/fceux/palettes");
	}
	else
	{
		d.setPath(QString("/usr/local/share/fceux/palettes"));
	}
	if (!d.exists())
	{
		d.setPath(QString("/usr/local/share/fceux/palettes"));
	}
	if (!d.exists())
	{
		d.setPath(QString("/usr/share/fceux/palettes"));
	}

	//printf("Looking for: '%s'\n", d.path().toLocal8Bit().constData());

	if (d.exists())
	{
		urls << QUrl::fromLocalFile(d.absolutePath());
		iniPath = d.absolutePath().toLocal8Bit().constData();
	}
#endif

	const QStringList filters(
	{ 
		"Palette Files (*.pal *.Pal)",
		"Any files (*)"
         });

	dialog.setFileMode(QFileDialog::ExistingFile);

	dialog.setNameFilters( filters );

	dialog.setViewMode(QFileDialog::List);
	dialog.setFilter( QDir::AllEntries | QDir::AllDirs | QDir::Hidden );
	dialog.setLabelText( QFileDialog::Accept, tr("Open") );

	g_config->getOption ("SDL.Palette", &last );

	if ( last.size() == 0 )
	{
	   last.assign( iniPath );
	}
	getDirFromFile( last.c_str(), dir );

	dialog.setDirectory( tr(dir.c_str()) );

	// Check config option to use native file dialog or not
	g_config->getOption ("SDL.UseNativeFileDialog", &useNativeFileDialogVal);

	dialog.setOption(QFileDialog::DontUseNativeDialog, !useNativeFileDialogVal);
	dialog.setSidebarUrls(urls);

	ret = dialog.exec();

	if ( ret )
	{
		QStringList fileList;
		fileList = dialog.selectedFiles();

		if ( fileList.size() > 0 )
		{
			filename = fileList[0];
		}
	}

	if ( filename.isNull() )
	{
	   return;
	}
	qDebug() << "selected file path : " << filename.toLocal8Bit();

	palView->loadFromFile( filename.toLocal8Bit().constData() );
	g_config->setOption ("SDL.Palette", filename.toLocal8Bit().constData() );

	if ( consoleWindow != nullptr )
	{
		emit consoleWindow->paletteFileChanged();
	}

   return;
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::savePaletteFileDialog(void)
{
	int ret, useNativeFileDialogVal;
	QString filename;
	QFileDialog  dialog(this, tr("Save Palette To File") );
	const char *home;

	dialog.setFileMode(QFileDialog::AnyFile);

	dialog.setNameFilter(tr("Pal Files (*.pal *.PAL) ;; All files (*)"));

	dialog.setViewMode(QFileDialog::List);
	dialog.setFilter( QDir::AllEntries | QDir::AllDirs | QDir::Hidden );
	dialog.setLabelText( QFileDialog::Accept, tr("Save") );
	dialog.setDefaultSuffix( QStringLiteral(".pal") );

	home = ::getenv("HOME");

	if ( home )
	{
		dialog.setDirectory( tr(home) );
	}

	// Check config option to use native file dialog or not
	g_config->getOption ("SDL.UseNativeFileDialog", &useNativeFileDialogVal);

	dialog.setOption(QFileDialog::DontUseNativeDialog, !useNativeFileDialogVal);

	ret = dialog.exec();

	if ( ret )
	{
		QStringList fileList;
		fileList = dialog.selectedFiles();

		if ( fileList.size() > 0 )
		{
			filename = fileList[0];
		}
	}

	if ( filename.isNull() )
	{
	   return;
	}
	qDebug() << "selected file path : " << filename.toLocal8Bit();

	palView->saveToFile( filename.toLocal8Bit().constData() );
}
//----------------------------------------------------------------------------
void PaletteEditorDialog_t::exportPaletteFileDialog(void)
{
	int ret, useNativeFileDialogVal;
	QString filename;
	QFileDialog  dialog(this, tr("Export Palette To File") );
	const char *home;

	dialog.setFileMode(QFileDialog::AnyFile);

	dialog.setNameFilter(tr("Adobe Color Table Files (*.act *.ACT) ;; All files (*)"));

	dialog.setViewMode(QFileDialog::List);
	dialog.setFilter( QDir::AllEntries | QDir::AllDirs | QDir::Hidden );
	dialog.setLabelText( QFileDialog::Accept, tr("Export") );
	dialog.setDefaultSuffix( QStringLiteral(".act") );

	home = ::getenv("HOME");

	if ( home )
	{
		dialog.setDirectory( tr(home) );
	}

	// Check config option to use native file dialog or not
	g_config->getOption ("SDL.UseNativeFileDialog", &useNativeFileDialogVal);

	dialog.setOption(QFileDialog::DontUseNativeDialog, !useNativeFileDialogVal);

	ret = dialog.exec();

	if ( ret )
	{
		QStringList fileList;
		fileList = dialog.selectedFiles();

		if ( fileList.size() > 0 )
		{
			filename = fileList[0];
		}
	}

	if ( filename.isNull() )
	{
	   return;
	}
	qDebug() << "selected file path : " << filename.toLocal8Bit();

	palView->exportToFileACT( filename.toLocal8Bit().constData() );
}
//----------------------------------------------------------------------------
//---NES Color Palette Viewer
//----------------------------------------------------------------------------
nesPaletteView::nesPaletteView( QWidget *parent)
	: QWidget(parent)
{
	this->setFocusPolicy(Qt::StrongFocus);
	this->setMouseTracking(true);

	font.setFamily("Courier New");
	font.setStyle( QFont::StyleNormal );
	font.setStyleHint( QFont::Monospace );
	//font.setPixelSize( boxPixSize / 3 );
	QFontMetrics fm(font);

	#if QT_VERSION > QT_VERSION_CHECK(5, 11, 0)
	pxCharWidth = fm.horizontalAdvance(QLatin1Char('2'));
	#else
	pxCharWidth = fm.width(QLatin1Char('2'));
	#endif
	pxCharHeight = fm.height();

	boxWidth  = pxCharWidth  * 4;
  	boxHeight = pxCharHeight * 2;

	viewWidth = boxWidth * 16;
	viewHeight = boxHeight * 4;
	setMinimumWidth( viewWidth );
	setMinimumHeight( viewHeight );
}
//----------------------------------------------------------------------------
nesPaletteView::~nesPaletteView(void)
{

}
//----------------------------------------------------------------------------
void nesPaletteView::loadActivePalette(void)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	if ( palo == NULL )
	{
		return;
	}

	for (int p=0; p<NUM_COLORS; p++)
	{
		color[p].setBlue( palo[p].b );
		color[p].setGreen( palo[p].g );
		color[p].setRed( palo[p].r );
	}
	undoColorHistory.clear();
	redoColorHistory.clear();
}
//----------------------------------------------------------------------------
void nesPaletteView::setActivePalette(void)
{
	int i;
	uint8_t pal[256];

	if ( palo == NULL )
	{
		return;
	}

	i=0;

	for (int p=0; p<NUM_COLORS; p++)
	{
		palo[p].b = color[p].blue();
		palo[p].g = color[p].green();
		palo[p].r = color[p].red();

		pal[i] = palo[p].r; i++;
		pal[i] = palo[p].g; i++;
		pal[i] = palo[p].b; i++;

		//FCEUD_SetPalette( p, palo[p].r, palo[p].g, palo[p].b );

		//printf("%i  %i,%i,%i \n", p, palo[p].r, palo[p].g, palo[p].b );
	}

	FCEU_WRAPPER_SCOPED_LOCK();
	FCEUI_SetUserPalette( pal, NUM_COLORS );
}
//----------------------------------------------------------------------------
int  nesPaletteView::loadFromFile( const char *filepath )
{
	FILE *fp;
	int   i, j, numBytes;
	unsigned char buf[512];

	fp = ::fopen( filepath, "rb");

	if ( fp == NULL )
	{
		return -1;
	}

	numBytes = ::fread( buf, 1, 3 * 0x40, fp );

	j=0;

	if ( numBytes >= (3*0x40) )
	{

		for (i=0; i<NUM_COLORS; i++)
		{
			color[i].setRed( buf[j] ); j++;
			color[i].setGreen( buf[j] ); j++;
			color[i].setBlue( buf[j] ); j++;
		}
	}

	::fclose(fp);

	undoColorHistory.clear();
	redoColorHistory.clear();

	return 0;
}

//----------------------------------------------------------------------------
int  nesPaletteView::saveToFile( const char *filepath )
{
	FILE *fp;
	int   i=0, ret = 0, numBytes;
	unsigned char buf[256];

	fp = ::fopen( filepath, "wb");

	if ( fp == NULL )
	{
		return -1;
	}

	i = 0;

	for (int p=0; p<NUM_COLORS; p++)
	{
		buf[i] = color[p].red();  i++;
		buf[i] = color[p].green(); i++;
		buf[i] = color[p].blue(); i++;
	}
	numBytes = ::fwrite( buf, 1, 3 * NUM_COLORS, fp );

	if ( numBytes != (3*NUM_COLORS) )
	{
		printf("Error Failed to Save Palette\n");
		ret = -1;
	}

	::fclose(fp);

	return ret;
}
//----------------------------------------------------------------------------
int  nesPaletteView::exportToFileACT( const char *filepath )
{
	FILE *fp;
	int   i=0, ret = 0, numBytes;
	unsigned char buf[768];

	fp = ::fopen( filepath, "wb");

	if ( fp == NULL )
	{
		return -1;
	}
	memset( buf, 0, sizeof(buf) );

	i = 0;

	for (int p=0; p<NUM_COLORS; p++)
	{
		buf[i] = color[p].red();  i++;
		buf[i] = color[p].green(); i++;
		buf[i] = color[p].blue(); i++;
	}
	numBytes = ::fwrite( buf, 1, 768, fp );

	if ( numBytes != 768 )
	{
		printf("Error Failed to Export Palette\n");
		ret = -1;
	}

	::fclose(fp);

	return ret;
}
//----------------------------------------------------------------------------
void nesPaletteView::resizeEvent(QResizeEvent *event)
{
	//viewWidth  = event->size().width();
	//viewHeight = event->size().height();

	//boxWidth  = viewWidth / 16;
  	//boxHeight = viewHeight / 4;
}
//----------------------------------------------------
void nesPaletteView::keyPressEvent(QKeyEvent *event)
{
	//printf("NES Palette View Key Press: 0x%x \n", event->key() );

	if ( event->key() == Qt::Key_E )
	{
		openColorPicker();

		event->accept();
	}

	event->ignore();
}
//----------------------------------------------------
void nesPaletteView::mouseMoveEvent(QMouseEvent *event)
{
	QPoint cell = convPixToCell( event->pos() );

	//printf("Cell %X%X\n", cell.y(), cell.x() ); 

	if ( (cell.x() >= 0) && (cell.x() < 16) &&
	       (cell.y() >= 0) && (cell.y() < 4) )
	{
		selCell = cell;
		update();
	}
}
//----------------------------------------------------------------------------
void nesPaletteView::mousePressEvent(QMouseEvent * event)
{
	QPoint cell = convPixToCell( event->pos() );

	if ( event->button() == Qt::LeftButton )
	{
		if ( (cell.x() >= 0) && (cell.x() < 16) &&
		       (cell.y() >= 0) && (cell.y() < 4) )
		{
			selCell = cell;
			update();
			editSelColor();
		}
	}
}
//----------------------------------------------------------------------------
void nesPaletteView::contextMenuEvent(QContextMenuEvent *event)
{
	QAction *act;
	QMenu menu(this);
	//QMenu *subMenu;
	//QActionGroup *group;
	char stmp[64];

	QPoint cell = convPixToCell( event->pos() );

	//printf("Cell %X%X\n", cell.y(), cell.x() ); 

	if ( (cell.x() >= 0) && (cell.x() < 16) &&
	       (cell.y() >= 0) && (cell.y() < 4) )
	{
		selCell = cell;
		update();
	}

	snprintf( stmp, sizeof(stmp), "Edit Color %X%X", selCell.y(), selCell.x() );
	act = new QAction(tr(stmp), &menu);
	act->setShortcut( QKeySequence(QStringLiteral("E")));
	connect( act, SIGNAL(triggered(void)), this, SLOT(editSelColor(void)) );
	menu.addAction( act );

	menu.exec(event->globalPos());
}
//----------------------------------------------------------------------------
void nesPaletteView::editSelColor(void)
{
	openColorPicker();
}
//----------------------------------------------------------------------------
QPoint nesPaletteView::convPixToCell( QPoint p )
{
	int x,y;
	QPoint c;

	x = p.x();
	y = p.y();

	c.setX( x / boxWidth );
	c.setY( y / boxHeight);

	return c;
}
//----------------------------------------------------------------------------
void nesPaletteView::openColorPicker(void)
{
	int idx;
	QColor *c;

	idx = selCell.y()*16 + selCell.x();

	c = &color[idx];

	nesColorPickerDialog_t *dialog = new nesColorPickerDialog_t(idx, c, this);

	dialog->show();
}
//----------------------------------------------------------------------------
static int conv2hex( int i )
{
	int h = 0;
	if ( i >= 10 )
	{
		h = 'A' + i - 10;
	}
	else
	{
		h = '0' + i;
	}
	return h;
}
//----------------------------------------------------------------------------
void nesPaletteView::paintEvent(QPaintEvent *event)
{
	int x,y,w,h,xx,yy,ii,i,j;
	QPainter painter(this);
	QPen     pen;
	char     c[4];
	QColor   white(255,255,255), black(0,0,0);

	pen = painter.pen();

	viewWidth  = event->rect().width();
	viewHeight = event->rect().height();

	//printf("PPU nesPaletteView %ix%i \n", viewWidth, viewHeight );
	
	w = viewWidth / 16;
  	h = viewHeight / 4;

	boxWidth = w;
	boxHeight = h;

	xx = 0; yy = 0;

	if ( w < h )
	{
	   h = w;
	}
	else
	{
	   w = h;
	}

	i = w / 4;
	j = h / 4;

	ii=0;
	
	// Draw Tile Pixels as rectangles
	for (y=0; y < 4; y++)
	{
		xx = 0;
	
		for (x=0; x < 16; x++)
		{
			c[0] = conv2hex( (ii & 0xF0) >> 4 );
			c[1] = conv2hex(  ii & 0x0F);
			c[2] =  0;

			painter.fillRect( xx, yy, w, h, color[ ii ] ); 

			if ( qGray( color[ii].red(), color[ii].green(), color[ii].blue() ) > 128 )
	        	{
				painter.setPen( black );
			}
			else
			{
				painter.setPen( white );
	        	}
			painter.drawText( xx+i, yy+h-j, tr(c) );

			xx += w; ii++;
		}
		yy += h;
	}

	xx = selCell.x() * w;
	yy = selCell.y() * h;

	pen.setWidth( 5 );
	pen.setColor( white );
	painter.setPen( pen );
	painter.drawRect( xx, yy, w-1, h-1 );
	pen.setWidth( 3 );
	pen.setColor( black );
	painter.setPen( pen );
	painter.drawRect( xx+1, yy+1, w-3, h-3 );
}
//----------------------------------------------------------------------------
//----------------------------------------------------------------------------
//----------------------------------------------------------------------------
nesColorPickerDialog_t::nesColorPickerDialog_t( int palIndex, QColor *c, QWidget *parent )
	: QDialog( parent )
{
	QVBoxLayout *mainLayout;
	QHBoxLayout *hbox;
	QPushButton *okButton;
	QPushButton *cancelButton;
	QPushButton *resetButton;
	QStyle *style;
	char stmp[128];

	style = this->style();

	snprintf( stmp, sizeof(stmp), "Pick Palette Color $%02X", palIndex );

	setWindowTitle( stmp );

	palIdx = palIndex;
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
nesColorPickerDialog_t::~nesColorPickerDialog_t(void)
{
	//printf("nesColorPicker Destroyed\n");
}
//----------------------------------------------------------------------------
void nesColorPickerDialog_t::closeEvent(QCloseEvent *event)
{
	//printf("nesColorPicker Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------------------------------
void nesColorPickerDialog_t::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void nesColorPickerDialog_t::colorChanged( const QColor &color )
{
	//printf("Color Changed: R:%i  G%i  B%i \n", color.red(), color.green(), color.blue() );

	*colorPtr = color;

	( (nesPaletteView*)parent())->setActivePalette();
}
//----------------------------------------------------------------------------
void nesColorPickerDialog_t::colorAccepted(void)
{
	colorChangeData_t chg;
	colorEditOp_t op;

	chg.palIdx   =  palIdx;
	chg.oldColor =  origColor;
	chg.newColor = *colorPtr;

	op.changes.push_back( chg );

	undoColorHistory.push_back( op );
	redoColorHistory.clear();

	//printf("nesColorPicker Accepted: %zi\n", colorChangeHistory.size() );
	deleteLater();
}
//----------------------------------------------------------------------------
void nesColorPickerDialog_t::colorRejected(void)
{
	//printf("nesColorPicker Rejected\n");

	// Reset to original color
	*colorPtr = origColor;

	( (nesPaletteView*)parent())->setActivePalette();

	deleteLater();
}
//----------------------------------------------------------------------------
void nesColorPickerDialog_t::resetColor(void)
{
	// Reset to original color
	*colorPtr = origColor;

	colorDialog->setCurrentColor( origColor );

	( (nesPaletteView*)parent())->setActivePalette();
}
//----------------------------------------------------------------------------
//----------------------------------------------------------------------------
//---NES Color Palette Viewer
//----------------------------------------------------------------------------
static void PalettePoke(uint32 addr, uint8 data)
{
	data = data & 0x3F;
	addr = addr & 0x1F;
	if ((addr & 3) == 0)
	{
		addr = (addr & 0xC) >> 2;
		if (addr == 0)
		{
			PALRAM[0x00] = PALRAM[0x04] = PALRAM[0x08] = PALRAM[0x0C] = data;
		}
		else
		{
			UPALRAM[addr-1] = data;
		}
	}
	else
	{
		PALRAM[addr] = data;
	}
}
//----------------------------------------------------------------------------
nesPalettePickerView::nesPalettePickerView( QWidget *parent)
	: QWidget(parent)
{
	this->setFocusPolicy(Qt::StrongFocus);
	this->setMouseTracking(true);

	font.setFamily("Courier New");
	font.setStyle( QFont::StyleNormal );
	font.setStyleHint( QFont::Monospace );
	//font.setPixelSize( boxPixSize / 3 );
	QFontMetrics fm(font);

	#if QT_VERSION > QT_VERSION_CHECK(5, 11, 0)
	pxCharWidth = fm.horizontalAdvance(QLatin1Char('2'));
	#else
	pxCharWidth = fm.width(QLatin1Char('2'));
	#endif
	pxCharHeight = fm.height();

	boxWidth  = pxCharWidth  * 4;
  	boxHeight = pxCharHeight * 2;
	selBox    = 0;

	viewWidth = boxWidth * 16;
	viewHeight = boxHeight * 4;
	setMinimumWidth( viewWidth );
	setMinimumHeight( viewHeight );
}
//----------------------------------------------------------------------------
nesPalettePickerView::~nesPalettePickerView(void)
{

}
//----------------------------------------------------------------------------
void nesPalettePickerView::setSelBox( int val )
{
	if ( val != selBox )
	{

		{
			FCEU_WRAPPER_SCOPED_LOCK();
			PalettePoke( palAddr, val );
			FCEUD_UpdatePPUView( -1, 1 );
		}

		this->update();
	}
	selBox = val;
}
//----------------------------------------------------------------------------
void nesPalettePickerView::setSelBox( QPoint p )
{
	if ( (p.x() >= 0) && (p.x() < 16) &&
	       (p.y() >= 0) && (p.y() < 4) )
	{
		setSelBox( (p.y() * 16) + p.x() );
	}
}
//----------------------------------------------------------------------------
void  nesPalettePickerView::setPalAddr( int a )
{
	palAddr = a;
}
//----------------------------------------------------------------------------
void nesPalettePickerView::loadActivePalette(void)
{
	if ( palo == NULL )
	{
		return;
	}

	for (int p=0; p<NUM_COLORS; p++)
	{
		color[p].setBlue( palo[p].b );
		color[p].setGreen( palo[p].g );
		color[p].setRed( palo[p].r );
	}
}
//----------------------------------------------------------------------------
void nesPalettePickerView::resizeEvent(QResizeEvent *event)
{
	//viewWidth  = event->size().width();
	//viewHeight = event->size().height();

	//boxWidth  = viewWidth / 16;
  	//boxHeight = viewHeight / 4;
}
//----------------------------------------------------
void nesPalettePickerView::keyPressEvent(QKeyEvent *event)
{
	//printf("NES Palette View Key Press: 0x%x \n", event->key() );

	//if ( event->key() == Qt::Key_E )
	//{
	//	openColorPicker();

	//	event->accept();
	//}

	event->ignore();
}
//----------------------------------------------------
void nesPalettePickerView::mouseMoveEvent(QMouseEvent *event)
{
	QPoint cell = convPixToCell( event->pos() );

	//printf("Cell %X%X\n", cell.y(), cell.x() ); 

	if ( (cell.x() >= 0) && (cell.x() < 16) &&
	       (cell.y() >= 0) && (cell.y() < 4) )
	{
		selCell = cell;
	}
}
//----------------------------------------------------------------------------
void nesPalettePickerView::mousePressEvent(QMouseEvent * event)
{
	QPoint cell = convPixToCell( event->pos() );

	if ( event->button() == Qt::LeftButton )
	{
		//printf("Set
		// Set Cell
		setSelBox( cell );
	}
}
//----------------------------------------------------------------------------
void nesPalettePickerView::contextMenuEvent(QContextMenuEvent *event)
{
//	QAction *act;
//	QMenu menu(this);
//	//QMenu *subMenu;
//	//QActionGroup *group;
//	char stmp[64];
//
//	snprintf( stmp, sizeof(stmp), "Edit Color %X%X", selCell.y(), selCell.x() );
//	act = new QAction(tr(stmp), &menu);
//	act->setShortcut( QKeySequence(QStringLiteral("E")));
//	connect( act, SIGNAL(triggered(void)), this, SLOT(editSelColor(void)) );
//	menu.addAction( act );
//
//	menu.exec(event->globalPos());
}
//----------------------------------------------------------------------------
QPoint nesPalettePickerView::convPixToCell( QPoint p )
{
	int x,y;
	QPoint c;

	x = p.x();
	y = p.y();

	c.setX( x / boxWidth );
	c.setY( y / boxHeight);

	return c;
}
//----------------------------------------------------------------------------
void nesPalettePickerView::paintEvent(QPaintEvent *event)
{
	int x,y,w,h,xx,yy,ii,i,j;
	QPainter painter(this);
	QPen     pen;
	char     c[4];
	QColor   white(255,255,255), black(0,0,0);

	pen = painter.pen();

	viewWidth  = event->rect().width();
	viewHeight = event->rect().height();

	//printf("PPU nesPalettePickerView %ix%i \n", viewWidth, viewHeight );
	
	w = viewWidth / 16;
  	h = viewHeight / 4;

	boxWidth = w;
	boxHeight = h;

	xx = 0; yy = 0;

	if ( w < h )
	{
	   h = w;
	}
	else
	{
	   w = h;
	}

	i = w / 4;
	j = h / 4;

	ii=0;
	
	// Draw Tile Pixels as rectangles
	for (y=0; y < 4; y++)
	{
		xx = 0;
	
		for (x=0; x < 16; x++)
		{
			c[0] = conv2hex( (ii & 0xF0) >> 4 );
			c[1] = conv2hex(  ii & 0x0F);
			c[2] =  0;

			painter.fillRect( xx, yy, w, h, color[ ii ] ); 

			if ( qGray( color[ii].red(), color[ii].green(), color[ii].blue() ) > 128 )
	        	{
				painter.setPen( black );
			}
			else
			{
				painter.setPen( white );
	        	}
			painter.drawText( xx+i, yy+h-j, tr(c) );

			if ( ii == selBox )
			{
				painter.setPen( black );
				painter.drawRect( xx, yy, w-1, h-1 );
				painter.setPen( white );
				painter.drawRect( xx+1, yy+1, w-3, h-3 );
			}
			xx += w; ii++;
		}
		yy += h;
	}
}
//----------------------------------------------------------------------------
// NES Color Picker Dialog
//----------------------------------------------------------------------------
nesPalettePickerDialog::nesPalettePickerDialog( int idx, QWidget *parent)
	: QDialog( parent )
{
	char stmp[128];
	QVBoxLayout *mainLayout;
	QHBoxLayout *hbox;
	QPushButton *okButton, *cancelButton, *resetButton;

	mainLayout = new QVBoxLayout();

	//mainLayout->setMenuBar( menuBar );

	setLayout( mainLayout );

	palView = new nesPalettePickerView(this);

	mainLayout->addWidget( palView, 10 );

	palView->loadActivePalette();

	palIdx  = idx;
	palAddr = 0x3F00 + palIdx;

	snprintf( stmp, sizeof(stmp), "Pick Palette Color for Address $%04X", palAddr );
	setWindowTitle( tr(stmp) );

	palOrigVal = READPAL_MOTHEROFALL(palIdx & 0x1F);
	palView->setPalAddr( palAddr );
	palView->setSelBox( palOrigVal );

//	printf("Idx:%02X  Addr:%04X  OrigVal: %02X \n", palIdx, palAddr, palOrigVal );

	hbox = new QHBoxLayout();
	okButton     = new QPushButton( tr("Ok") );
	resetButton  = new QPushButton( tr("Reset") );
	cancelButton = new QPushButton( tr("Cancel") );

	hbox->addWidget( cancelButton, 1 );
	hbox->addWidget( resetButton , 1 );
	hbox->addStretch( 5 ); 
	hbox->addWidget( okButton    , 1 );

	mainLayout->addLayout( hbox, 1 );

	connect(     okButton, SIGNAL(clicked(void)), this, SLOT(    okButtonClicked(void)) );
	connect(  resetButton, SIGNAL(clicked(void)), this, SLOT( resetButtonClicked(void)) );
	connect( cancelButton, SIGNAL(clicked(void)), this, SLOT(cancelButtonClicked(void)) );
}
//----------------------------------------------------------------------------
nesPalettePickerDialog::~nesPalettePickerDialog(void)
{
	//printf("Destroy Palette Editor Config Window\n");
}
//----------------------------------------------------------------------------
void nesPalettePickerDialog::closeEvent(QCloseEvent *event)
{
	//printf("Palette Editor Close Window Event\n");
	done(0);
	deleteLater();
	event->accept();
}
//----------------------------------------------------------------------------
void nesPalettePickerDialog::closeWindow(void)
{
	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void nesPalettePickerDialog::resetButtonClicked(void)
{
	FCEU_WRAPPER_SCOPED_LOCK();
	palView->setSelBox( palOrigVal );
	PalettePoke( palAddr, palOrigVal );
	FCEUD_UpdatePPUView( -1, 1 );
}
//----------------------------------------------------------------------------
void nesPalettePickerDialog::cancelButtonClicked(void)
{	
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		PalettePoke( palAddr, palOrigVal );
		FCEUD_UpdatePPUView( -1, 1 );
	}

	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
void nesPalettePickerDialog::okButtonClicked(void)
{
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		PalettePoke( palAddr, palView->getSelBox() );
		FCEUD_UpdatePPUView( -1, 1 );
	}

	//printf("Close Window\n");
	done(0);
	deleteLater();
}
//----------------------------------------------------------------------------
