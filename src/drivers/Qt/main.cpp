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
#include <stdio.h>
#include <stdlib.h>
#include <cstring>
#include <QApplication>
#include <QAbstractEventDispatcher>
#include <QElapsedTimer>
#include <QEvent>
#include <QMetaObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <map>
#include <vector>
#include <algorithm>
#include <QSplashScreen>
#include <QSettings>
#include <QDir>
#include <QInputDialog>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <QtGlobal>
//#include <QProxyStyle>

#include "Qt/ConsoleWindow.h"
#include "Qt/fceuWrapper.h"
#include "Qt/config.h"
#include "Qt/SplashScreen.h"
#include "Qt/QtScriptManager.h"
#ifdef __FCEU_TEST_SERVER_ENABLE__
#include "Qt/TestServer.h"
#endif
#include "profiler.h"

#if defined(WIN32) 
#include <windows.h>
#if (QT_VERSION_MAJOR < 6)
#include <QtPlatformHeaders/QWindowsWindowFunctions>
#endif
#endif

consoleWin_t *consoleWindow = NULL;

static void MessageOutput(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    QByteArray localMsg = msg.toLocal8Bit();
    const char *file = context.file ? context.file : "";
    const char *function = context.function ? context.function : "";
    char cmsg[2048];
    switch (type) 
    {
       case QtDebugMsg:
           snprintf( cmsg, sizeof(cmsg), "Qt Debug: %s (%s:%u, %s)\n", localMsg.constData(), file, context.line, function);
	   FCEUD_Message(cmsg);
           break;
       case QtInfoMsg:
           snprintf( cmsg, sizeof(cmsg), "Qt Info: %s (%s:%u, %s)\n", localMsg.constData(), file, context.line, function);
	   FCEUD_Message(cmsg);
           break;
       case QtWarningMsg:
           snprintf( cmsg, sizeof(cmsg), "Qt Warning: %s (%s:%u, %s)\n", localMsg.constData(), file, context.line, function);
	   FCEUD_Message(cmsg);
           break;
       case QtCriticalMsg:
           snprintf( cmsg, sizeof(cmsg), "Qt Critical: %s (%s:%u, %s)\n", localMsg.constData(), file, context.line, function);
	   FCEUD_PrintError(cmsg);
           break;
       case QtFatalMsg:
           snprintf( cmsg, sizeof(cmsg), "Qt Fatal: %s (%s:%u, %s)\n", localMsg.constData(), file, context.line, function);
	   FCEUD_PrintError(cmsg);
           break;
    }
    cmsg[sizeof(cmsg)-1] = 0;
    fprintf(stderr, "%s", cmsg );

#ifdef  __FCEU_QSCRIPT_ENABLE__
    QtScriptManager::logMessageQt(type, msg);
#endif
}


// This custom menu style wrapper used to prevent the menu bar from permanently stealing window focus when the ALT key is pressed.
//class MenuStyle : public QProxyStyle
//{
//public:
//    int styleHint(StyleHint stylehint, const QStyleOption *opt, const QWidget *widget, QStyleHintReturn *returnData) const
//    {
//        if (stylehint == QStyle::SH_MenuBar_AltKeyNavigation)
//            return 0;
//
//        return QProxyStyle::styleHint(stylehint, opt, widget, returnData);
//    }
//};


#undef main   // undef main in case SDL_Main

static bool showSplashScreen(void)
{
	bool show = false;
	QSettings  settings;

	show = settings.value("mainWindow/showSplashScreen", false).toBool();

	return show;
}
#ifdef __FCEU_PROFILER_ENABLE__
// Marks the time the GUI thread spends busy: from the event loop waking up until it
// is about to block again, rather than one marker per widget event.
class GuiBusyProfiler : public QObject
{
public:
	GuiBusyProfiler(QObject *parent = nullptr) : QObject(parent)
	{
		QAbstractEventDispatcher *disp = QAbstractEventDispatcher::instance();

		connect(disp, &QAbstractEventDispatcher::awake, this, [this](){ beginBusy(); });
		connect(disp, &QAbstractEventDispatcher::aboutToBlock, this, [this](){
			delete busy;
			busy = nullptr;
		});
	}
	~GuiBusyProfiler(void)
	{
		delete busy;
	}

protected:
	// Sees events (including timer events) before their handlers run, which can be
	// earlier than the dispatcher's awake signal.
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		beginBusy();
		if (tallyEnabled)
		{
			tallyEvent(watched, event);
		}
		return QObject::eventFilter(watched, event);
	}

private:
	// Diagnostic: with FCEU_EVENT_TALLY set in the environment, the number of events
	// delivered to each receiver class by event type is printed to stderr every 5 seconds.
	void tallyEvent(QObject *watched, QEvent *event)
	{
		if (!tallyTimer.isValid())
		{
			tallyTimer.start();
		}
		tally[ std::make_pair( std::string(watched->metaObject()->className()), static_cast<int>(event->type()) ) ]++;

		if (tallyTimer.elapsed() >= 5000)
		{
			std::vector< std::pair<unsigned int, std::pair<std::string,int> > > sorted;

			for (const auto &kv : tally)
			{
				sorted.push_back( std::make_pair( kv.second, kv.first ) );
			}
			std::sort( sorted.begin(), sorted.end(), [](const auto &a, const auto &b){ return a.first > b.first; } );

			fprintf( stderr, "EVENT TALLY (%.1fs)  total=%zu\n", tallyTimer.elapsed() / 1000.0, tally.size() );

			for (size_t i = 0; (i < sorted.size()) && (i < 15); i++)
			{
				fprintf( stderr, "  %6u  %-28s type=%d\n", sorted[i].first, sorted[i].second.first.c_str(), sorted[i].second.second );
			}
			tally.clear();
			tallyTimer.restart();
		}
	}
	bool tallyEnabled = qEnvironmentVariableIsSet("FCEU_EVENT_TALLY");
	QElapsedTimer tallyTimer;
	std::map< std::pair<std::string,int>, unsigned int > tally;

	void beginBusy(void)
	{
		if (!busy)
		{
			static constexpr FCEU::profileSite site = { __LINE__, __FILE__, "GuiBusyProfiler", "GUI Event Loop Busy" };
			busy = new FCEU::profileFuncScoped(&site);
		}
	}
	FCEU::profileFuncScoped *busy = nullptr;
};
#endif

#define orgName    QStringLiteral("TasEmulators")
#define orgDomain  QStringLiteral("TasEmulators.org")
#define appName    QStringLiteral("fceux")

static bool InitQtSettings()
{
	QCoreApplication::setOrganizationName(orgName);
	QCoreApplication::setOrganizationDomain(orgDomain);
	QCoreApplication::setApplicationName(appName);

	QSettings legacy;
	legacy.setFallbacksEnabled(false);
	QSettings::setDefaultFormat(QSettings::IniFormat);
	QSettings settings;
	settings.setFallbacksEnabled(false);
	const QString migrationKey = QStringLiteral("Application/NativeSettingsMigrated");
	if (!settings.value(migrationKey, false).toBool())
	{
		const QStringList keys = legacy.allKeys();
		if (legacy.status() != QSettings::NoError)
		{
			fprintf(stderr, "Could not read legacy Qt settings: %s\n",
				legacy.fileName().toUtf8().constData());
			return false;
		}
		for (const QString &key : keys)
		{
			if (!settings.contains(key))
			{
				settings.setValue(key, legacy.value(key));
			}
		}
		settings.setValue(migrationKey, true);
	}
	settings.sync();
	if (settings.status() != QSettings::NoError)
	{
		fprintf(stderr, "Could not read or write Qt settings INI file: %s\n",
			QDir::toNativeSeparators(settings.fileName()).toUtf8().constData());
		return false;
	}
	return true;
}

// Locale names (such as "de" or "pt_BR") of the translations embedded in the executable.
static QStringList AvailableTranslations()
{
	QStringList codes;
	const QStringList files = QDir(QStringLiteral(":/i18n")).entryList(
		QStringList() << QStringLiteral("fceux_*.qm"), QDir::Files, QDir::Name);

	for (const QString &file : files)
	{
		codes << file.mid(6, file.length() - 6 - 3); // strip "fceux_" and ".qm"
	}
	return codes;
}

static QString LanguageDisplayName(const QString &code)
{
	const QLocale locale(code);
	QString name = locale.nativeLanguageName();

	if (name.isEmpty())
	{
		return code;
	}
	name[0] = name[0].toUpper();

	if (code.contains('_'))
	{
#if (QT_VERSION >= QT_VERSION_CHECK(6, 2, 0))
		const QString territory = locale.nativeTerritoryName();
#else
		const QString territory = locale.nativeCountryName();
#endif
		if (!territory.isEmpty())
		{
			name += QStringLiteral(" (") + territory + QStringLiteral(")");
		}
	}
	return name;
}

// Best entry in choices for the system's preferred UI languages; falls back to English.
static QString SystemLanguageChoice(const QStringList &choices)
{
	const QStringList uiLanguages = QLocale::system().uiLanguages();

	for (QString ui : uiLanguages)
	{
		ui.replace('-', '_');
		if (choices.contains(ui))
		{
			return ui;
		}
		const QString base = ui.section('_', 0, 0);
		if (choices.contains(base))
		{
			return base;
		}
	}
	return QStringLiteral("en");
}

// The language is stored in the Qt settings under "Application/Language" as a locale
// name such as "en", "de" or "pt_BR". English is built in; any other language needs a
// translation embedded in the executable. If translations are available and no valid
// language has been stored (or forcePrompt is set), the user is asked to choose one.
static void InstallTranslators(QApplication &app, bool forcePrompt)
{
	const QStringList translations = AvailableTranslations();
	if (translations.isEmpty())
	{
		return;
	}

	QStringList choices;
	choices << QStringLiteral("en") << translations;

	QSettings settings;
	QString language = settings.value("Application/Language", QString()).toString().trimmed();
	const bool validLanguage = choices.contains(language);

	if (forcePrompt || !validLanguage)
	{
		const QString current = validLanguage ? language : SystemLanguageChoice(choices);

		QStringList names;
		for (const QString &code : choices)
		{
			QString name = LanguageDisplayName(code);
			if (names.contains(name))
			{
				name += QStringLiteral(" [") + code + QStringLiteral("]");
			}
			names << name;
		}

		bool accepted = false;
		const QString picked = QInputDialog::getItem(nullptr, QStringLiteral("Language"),
			QStringLiteral("Select language:"), names, choices.indexOf(current), false, &accepted);

		if (accepted)
		{
			language = choices.at(names.indexOf(picked));
			settings.setValue("Application/Language", language);
			settings.sync();
		}
		else
		{
			// Not stored, so the question is asked again on the next launch.
			language = current;
		}
	}

	if (language == QStringLiteral("en"))
	{
		return;
	}

	const QLocale locale(language);
	QLocale::setDefault(locale);

#if (QT_VERSION_MAJOR < 6)
	const QString qtTranslationsPath = QLibraryInfo::location(QLibraryInfo::TranslationsPath);
#else
	const QString qtTranslationsPath = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
#endif

	QTranslator *qtTranslator = new QTranslator(&app);
	if (qtTranslator->load(locale, QStringLiteral("qtbase"), QStringLiteral("_"), qtTranslationsPath))
	{
		app.installTranslator(qtTranslator);
	}
	else
	{
		delete qtTranslator;
	}

	QTranslator *appTranslator = new QTranslator(&app);
	if (appTranslator->load(locale, QStringLiteral("fceux"), QStringLiteral("_"), QStringLiteral(":/i18n")))
	{
		app.installTranslator(appTranslator);
		fprintf(stderr, "%s", QString("Loaded translation: %1\n").arg(appTranslator->language()).toUtf8().constData());
	}
	else
	{
		delete appTranslator;
	}
}

#if defined(Q_OS_LINUX)
static void WaylandWindowFix()
{
	QSettings settings(QSettings::IniFormat, QSettings::UserScope, orgName, appName);

	const bool isWayland = qgetenv("XDG_SESSION_TYPE") == "wayland" ||
	                      !qgetenv("WAYLAND_DISPLAY").isEmpty();

	const bool waylandOverride = settings.value("Application/WaylandPlatformOverride", false).toBool();
	if (isWayland && waylandOverride && !qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
	{
		if (!qputenv("QT_QPA_PLATFORM", "xcb"))
		{
			qWarning("Failed to set QT_QPA_PLATFORM=xcb for the Wayland platform override.");
		}
	}
}
#endif

static void QtPreInit()
{
#if defined(Q_OS_LINUX)
	WaylandWindowFix();
#endif
}

int main( int argc, char *argv[] )
{
	int retval = 0;

	#ifdef WIN32
	const DWORD stdoutType = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
	const DWORD stderrType = GetFileType(GetStdHandle(STD_ERROR_HANDLE));
	if (AttachConsole(ATTACH_PARENT_PROCESS))
	{
		if (stdoutType != FILE_TYPE_PIPE && stdoutType != FILE_TYPE_DISK)
			freopen("CONOUT$", "w", stdout);
		if (stderrType != FILE_TYPE_PIPE && stderrType != FILE_TYPE_DISK)
			freopen("CONOUT$", "w", stderr);
	}
	#endif

	fceuWrapperPreInit(argc, argv);
	bool forceConfigSelection = false;
	bool forceLanguageSelection = false;
	QString configDirectoryOverride;
#ifdef __FCEU_TEST_SERVER_ENABLE__
	int testServerPort = -1;
	bool testDiscover = false;
#endif
	for (int i = 1; i < argc; )
	{
		int removeCount = 0;
		if (strcmp(argv[i], "--choose-config-location") == 0)
		{
			forceConfigSelection = true;
			removeCount = 1;
		}
		else if (strcmp(argv[i], "--choose-language") == 0)
		{
			forceLanguageSelection = true;
			removeCount = 1;
		}
		else if (strcmp(argv[i], "--config-dir") == 0)
		{
			if (i + 1 >= argc || argv[i + 1][0] == '\0' || strncmp(argv[i + 1], "--", 2) == 0)
			{
				fprintf(stderr, "Error: --config-dir requires a non-empty folder path.\n");
				return 1;
			}
			if (!configDirectoryOverride.isEmpty())
			{
				fprintf(stderr, "Error: --config-dir may only be specified once.\n");
				return 1;
			}
			configDirectoryOverride = QString::fromLocal8Bit(argv[i + 1]);
			removeCount = 2;
		}
#ifdef __FCEU_TEST_SERVER_ENABLE__
		else if (strcmp(argv[i], "--test-discover") == 0)
		{
			testDiscover = true;
			removeCount = 1;
		}
		else if (strcmp(argv[i], "--test-server-port") == 0)
		{
			if (i + 1 >= argc || argv[i + 1][0] == '\0' ||
				strncmp(argv[i + 1], "--", 2) == 0)
			{
				fprintf(stderr, "Error: --test-server-port requires a port from 0 to 65535.\n");
				return 1;
			}
			bool validPort = false;
			const int requestedPort = QString::fromLocal8Bit(argv[i + 1]).toInt(&validPort);
			if (!validPort || requestedPort < 0 || requestedPort > 65535 || testServerPort >= 0)
			{
				fprintf(stderr, "Error: --test-server-port must be specified once with a port from 0 to 65535.\n");
				return 1;
			}
			testServerPort = requestedPort;
			removeCount = 2;
		}
#endif
		if (removeCount == 0)
		{
			i++;
			continue;
		}
		for (int j = i; j <= argc - removeCount; j++)
		{
			argv[j] = argv[j + removeCount];
		}
		argc -= removeCount;
	}
	if (forceConfigSelection && !configDirectoryOverride.isEmpty())
	{
		fprintf(stderr, "Error: --config-dir cannot be combined with --choose-config-location.\n");
		return 1;
	}
#ifdef __FCEU_TEST_SERVER_ENABLE__
	if (testDiscover)
	{
		QCoreApplication app(argc, argv);
		QCoreApplication::setOrganizationName(orgName);
		QCoreApplication::setApplicationName(appName);
		QJsonObject info;
		QJsonObject build;
		build.insert("configuration", QStringLiteral(FCEUX_BUILD_CONFIG));
		build.insert("compiler", QStringLiteral(FCEUX_BUILD_COMPILER));
		build.insert("qtVersion", QString::fromLatin1(qVersion()));
		build.insert("pointerBits", static_cast<int>(sizeof(void *) * 8));
#ifdef NDEBUG
		build.insert("assertionsEnabled", false);
#else
		build.insert("assertionsEnabled", true);
#endif
		info.insert("build", build);
		info.insert("configDirectory", configDirectoryOverride.isEmpty()
			? FindExistingConfigDirectory() : configDirectoryOverride);
		QJsonArray drivers{0, 1, 2};
#ifdef FCEUX_HAS_QT_VULKAN
		drivers.append(3);
#endif
#ifdef FCEUX_HAS_QT_RHI
		drivers.append(4);
#endif
		info.insert("drivers", drivers);
		QJsonArray timings{0, 3, 2};
#ifdef __linux__
		timings.append(1);
#endif
		info.insert("timings", timings);
#ifdef WIN32
		info.insert("windowsVsync", true);
#else
		info.insert("windowsVsync", false);
#endif
#ifdef __FCEU_PROFILER_ENABLE__
		info.insert("profiler", true);
#else
		info.insert("profiler", false);
#endif
		printf("FCEUX_TEST_DISCOVERY %s\n", QJsonDocument(info).toJson(QJsonDocument::Compact).constData());
		return 0;
	}
#endif
	if (!InitQtSettings())
	{
		return 1;
	}
	QtPreInit();

	qInstallMessageHandler(MessageOutput);
	QApplication app(argc, argv);
#ifdef __FCEU_PROFILER_ENABLE__
	GuiBusyProfiler *guiBusyProfiler = new GuiBusyProfiler();
	app.installEventFilter(guiBusyProfiler);
#endif

	QSettings settings;
	QString settingsLocation = QDir::toNativeSeparators(settings.fileName());
	FCEUD_Message(QString("Qt settings: %1\n").arg(settingsLocation).toUtf8().constData());

	InstallTranslators(app, forceLanguageSelection);

	if (!InitConfigLocation(forceConfigSelection, configDirectoryOverride))
	{
		return 1;
	}

	fceuSplashScreen *splash = NULL;
	
	if ( showSplashScreen() )
	{
		splash = new fceuSplashScreen();
		splash->show();
		app.processEvents();
	}

	//app.setStyle( new MenuStyle() );

	//styleSheetEnv = ::getenv("FCEUX_QT_STYLESHEET");
	//
	//if ( styleSheetEnv != NULL )
	//{
	//   QFile File(styleSheetEnv);
	//
	//   if ( File.open(QFile::ReadOnly) )
	//   {
	//      QString StyleSheet = QLatin1String(File.readAll());
	//
	//      app.setStyleSheet(StyleSheet);
	//
	//      printf("Using Qt Stylesheet file '%s'\n", styleSheetEnv );
	//   }
	//   else
	//   {
	//      printf("Warning: Could not open Qt Stylesheet file '%s'\n", styleSheetEnv );
	//   }
	//}

	fceuWrapperInit( argc, argv );

#ifdef __FCEU_TEST_SERVER_ENABLE__
	if (testServerPort >= 0)
	{
		fceuWrapperTestModeEnable();
	}
#endif

	consoleWindow = new consoleWin_t();

	consoleWindow->show();

	// Need to wait for window to initialize before video init can be called.
	//consoleWindow->videoInit();

#if defined(WIN32) && (QT_VERSION_MAJOR < 6)
	// This function is needed to fix the issue referenced below. It adds a 1-pixel border
	// around the fullscreen window due to some limitation in windows.
	// https://doc.qt.io/qt-5/windows-issues.html#fullscreen-opengl-based-windows
	bool fullScreenBorderOpt = false;
	g_config->getOption("SDL.winFullScreenBorder", &fullScreenBorderOpt );
	QWindowsWindowFunctions::setHasBorderInFullScreen( consoleWindow->windowHandle(), fullScreenBorderOpt);
#endif

	if ( splash )
	{
		splash->finish( consoleWindow );
		//delete splash; this is handled by Qt event loop
	}

#ifdef __FCEU_TEST_SERVER_ENABLE__
	if (testServerPort >= 0)
	{
		TestServer *testServer = new TestServer(&app);
		QString listenError;
		if (!testServer->listen(static_cast<quint16>(testServerPort), &listenError))
		{
			fprintf(stderr, "Error: Could not start Qt test server: %s\n",
				listenError.toLocal8Bit().constData());
			retval = 1;
		}
		else
		{
			fprintf(stderr, "FCEUX_TEST_SERVER_READY {\"port\":%u,\"token\":\"%s\"}\n",
				static_cast<unsigned int>(testServer->serverPort()),
				testServer->authenticationToken().toLocal8Bit().constData());
			retval = app.exec();
		}
		delete testServer;
		fceuWrapperTestModeDisable();
	}
	else
	{
		retval = app.exec();
	}
#else
	retval = app.exec();
#endif

	//printf("App Return: %i \n", retval );

	delete consoleWindow;

#ifdef __FCEU_PROFILER_ENABLE__
	app.removeEventFilter(guiBusyProfiler);
	delete guiBusyProfiler;
#endif

	fceuWrapperMemoryCleanup();

	return retval;
}
