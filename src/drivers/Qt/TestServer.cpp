#include "Qt/TestServer.h"

#ifdef __FCEU_TEST_SERVER_ENABLE__

#include <cmath>
#include <atomic>
#include <vector>

#include <QBuffer>
#include <QDir>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScreen>
#include <QGuiApplication>
#include <QTcpSocket>
#include <QUuid>

#include "Qt/ConsoleWindow.h"
#include "Qt/fceuWrapper.h"
#include "Qt/input.h"
#include "Qt/throttle.h"
#include "Qt/ConsoleViewerInterface.h"
#include "Qt/ProfilerCapture.h"
#include "Qt/TasEditor/TasEditorWindow.h"
#include "../../profiler.h"
#include "../../utils/timeStamp.h"
#ifdef FCEUX_HAS_RETRO_ACHIEVEMENTS
#include "Qt/RetroAchievements/RetroAchievements.h"
#endif
#include "../../debug.h"
#include "../../driver.h"
#include "../../git.h"
#include "../../movie.h"
#include "../../video.h"

namespace
{
	constexpr int MaxRequestBytes = 64 * 1024;
	constexpr int MaxMemoryReadBytes = 4096;
	constexpr size_t MaxPresentationEvents = 200000;
	struct PresentationEvent
	{
		const char *kind;
		quint32 frameId;
		uint64_t counts;
	};
	std::atomic<bool> traceEnabled{false};
	std::mutex traceMutex;
	std::vector<PresentationEvent> traceEvents;
	bool traceOverflow = false;
	uint64_t traceStart = 0;

	uint64_t timestampCounts(void)
	{
		FCEU::timeStampRecord ts;
		ts.readNew();
		return ts.toCounts();
	}

	QJsonObject makeError(const QJsonValue &id, int code, const QString &message)
	{
		QJsonObject error;
		error.insert(QStringLiteral("code"), code);
		error.insert(QStringLiteral("message"), message);

		QJsonObject response;
		response.insert(QStringLiteral("id"), id);
		response.insert(QStringLiteral("error"), error);
		return response;
	}

	bool getInteger(const QJsonObject &object, const QString &key, int minimum, int maximum, int &value)
	{
		const QJsonValue jsonValue = object.value(key);
		if (!jsonValue.isDouble())
		{
			return false;
		}
		const double number = jsonValue.toDouble();
		if (!std::isfinite(number) || std::floor(number) != number || number < minimum || number > maximum)
		{
			return false;
		}
		value = static_cast<int>(number);
		return true;
	}

	bool parseButtons(const QJsonValue &value, quint8 &buttons)
	{
		if (!value.isArray())
		{
			return false;
		}

		static const QHash<QString, quint8> buttonMasks = {
			{QStringLiteral("A"), 0x01},
			{QStringLiteral("B"), 0x02},
			{QStringLiteral("Select"), 0x04},
			{QStringLiteral("Start"), 0x08},
			{QStringLiteral("Up"), 0x10},
			{QStringLiteral("Down"), 0x20},
			{QStringLiteral("Left"), 0x40},
			{QStringLiteral("Right"), 0x80},
		};

		buttons = 0;
		for (const QJsonValue &item : value.toArray())
		{
			if (!item.isString() || !buttonMasks.contains(item.toString()))
			{
				return false;
			}
			buttons |= buttonMasks.value(item.toString());
		}
		return true;
	}

	QJsonArray buttonNames(quint8 buttons)
	{
		static const std::array<std::pair<const char *, quint8>, 8> buttonsByMask = {{
			{"A", 0x01},
			{"B", 0x02},
			{"Select", 0x04},
			{"Start", 0x08},
			{"Up", 0x10},
			{"Down", 0x20},
			{"Left", 0x40},
			{"Right", 0x80},
		}};

		QJsonArray names;
		for (const auto &button : buttonsByMask)
		{
			if (buttons & button.second)
			{
				names.append(QString::fromLatin1(button.first));
			}
		}
		return names;
	}
}

void testPresentationMark(const char *kind, quint32 frameId)
{
	if (!traceEnabled.load(std::memory_order_relaxed))
		return;
	std::lock_guard<std::mutex> lock(traceMutex);
	if (!traceEnabled.load(std::memory_order_relaxed))
		return;
	if (traceEvents.size() >= MaxPresentationEvents)
		traceOverflow = true;
	else
		traceEvents.push_back({kind, frameId, timestampCounts()});
}

TestServer::TestServer(QObject *parent)
	: QObject(parent)
	, server(this)
	, token(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
	connect(&server, &QTcpServer::newConnection, this, [this]() { acceptConnections(); });
}

TestServer::~TestServer(void)
{
	traceEnabled.store(false);
#ifdef __FCEU_PROFILER_ENABLE__
	if (capture)
	{
		capture->stopCapture();
		capture->wait();
		delete capture;
	}
#endif
}

bool TestServer::listen(quint16 port, QString *errorMessage)
{
	if (!server.listen(QHostAddress::LocalHost, port))
	{
		if (errorMessage != nullptr)
		{
			*errorMessage = server.errorString();
		}
		return false;
	}
	return true;
}

quint16 TestServer::serverPort(void) const
{
	return server.serverPort();
}

QString TestServer::authenticationToken(void) const
{
	return token;
}

void TestServer::acceptConnections(void)
{
	while (server.hasPendingConnections())
	{
		QTcpSocket *socket = server.nextPendingConnection();
		if (socket == nullptr)
		{
			continue;
		}
		clientBuffers.insert(socket, QByteArray());
		connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { readClient(socket); });
		connect(socket, &QTcpSocket::disconnected, this, [this, socket]()
		{
			clientBuffers.remove(socket);
			socket->deleteLater();
		});
	}
}

void TestServer::readClient(QTcpSocket *socket)
{
	QByteArray &buffer = clientBuffers[socket];
	buffer.append(socket->readAll());
	if (buffer.size() > MaxRequestBytes && !buffer.contains('\n'))
	{
		socket->disconnectFromHost();
		return;
	}

	int newline = -1;
	while ((newline = buffer.indexOf('\n')) >= 0)
	{
		const QByteArray line = buffer.left(newline).trimmed();
		buffer.remove(0, newline + 1);
		if (line.size() > MaxRequestBytes)
		{
			socket->disconnectFromHost();
			return;
		}
		handleRequest(socket, line);
	}
}

void TestServer::handleRequest(QTcpSocket *socket, const QByteArray &line)
{
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
	if (parseError.error != QJsonParseError::NoError || !document.isObject())
	{
		socket->write(QJsonDocument(makeError(QJsonValue(), -32700,
			QStringLiteral("Invalid JSON request"))).toJson(QJsonDocument::Compact) + '\n');
		return;
	}

	const QJsonObject request = document.object();
	const QJsonValue id = request.value(QStringLiteral("id"));
	if ((!id.isString() && !id.isDouble()) ||
		request.value(QStringLiteral("token")).toString() != token)
	{
		socket->write(QJsonDocument(makeError(id, -32001,
			QStringLiteral("Missing or invalid request id or authentication token")))
			.toJson(QJsonDocument::Compact) + '\n');
		return;
	}

	const QString method = request.value(QStringLiteral("method")).toString();
	const QJsonObject params = request.value(QStringLiteral("params")).toObject();
	QJsonValue result;
	QString errorMessage;
	int errorCode = -32602;
	bool quitRequested = false;

	if (method == QStringLiteral("presentation.status"))
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		QJsonObject status;
		status.insert("realtime", realtime);
		status.insert("paused", FCEUI_EmulationPaused() != 0);
		status.insert("emulatedFrames", currFrameCounter);
		status.insert("emulationIterations", static_cast<double>(emulatorCycleCount));
		status.insert("driver", consoleWindow && consoleWindow->viewport_Interface
			? consoleWindow->viewport_Interface->driver() : -1);
		status.insert("driverInfo", consoleWindow && consoleWindow->viewport_Interface
			? consoleWindow->viewport_Interface->driverInfo() : QString());
		status.insert("timing", getTimingMode());
		status.insert("pacing", getFramePacingState());
		status.insert("refreshPeriodSeconds", videoVsyncRefreshPeriod());
		status.insert("emulationFps", getFrameRate());
		status.insert("integerFrameRate", useIntFrameRate);
		for (const auto &option : {
			std::make_pair("videoVsync", "SDL.VideoVsync"),
			std::make_pair("fpsOverlay", "SDL.TextOverlay.ShowFPS"),
			std::make_pair("frameOutcomesOverlay", "SDL.TextOverlay.ShowFrameOutcomes")})
		{
			int enabled = 0;
			if (g_config->getOption(option.second, &enabled) != 0)
				errorMessage = QStringLiteral("Cannot read presentation option: ") + QString::fromLatin1(option.second);
			status.insert(QString::fromLatin1(option.first), enabled != 0);
		}
		QScreen *screen = consoleWindow ? consoleWindow->screen() : QGuiApplication::primaryScreen();
		status.insert("screen", screen ? screen->name() : QString());
		status.insert("screenRefreshHz", screen ? screen->refreshRate() : 0.0);
		result = status;
	}
	else if (method == QStringLiteral("emu.setExecution"))
	{
		const QString mode = params.value("mode").toString();
		if ((mode != "realtime" && mode != "deterministic") || !params.value("paused").isBool())
			errorMessage = QStringLiteral("mode must be realtime or deterministic and paused must be boolean");
		else if (!fceuWrapperGameLoaded())
			errorMessage = QStringLiteral("No ROM is loaded");
		else if (mode == "deterministic" && !params.value("paused").toBool())
			errorMessage = QStringLiteral("Deterministic mode must remain paused; use emu.frameAdvance");
		else
		{
			realtime = mode == "realtime";
			fceuWrapperTestSetRealtime(realtime, params.value("paused").toBool());
			result = QJsonObject{{"realtime", realtime}, {"paused", params.value("paused")}};
		}
	}
#ifdef __FCEU_PROFILER_ENABLE__
	else if (method == QStringLiteral("profile.start"))
	{
		const QString path = params.value("path").toString();
		if (capture || (FCEU::profilerManager::getInstance() && FCEU::profilerManager::getInstance()->isEnabled()))
			errorMessage = QStringLiteral("A profiler capture is already active");
		else if (!QFileInfo(path).isAbsolute() || !QFileInfo(path).dir().exists())
			errorMessage = QStringLiteral("path must be absolute with an existing parent directory");
		else
		{
			capturePath = path;
			{
				std::lock_guard<std::mutex> lock(captureFailureMutex);
				captureFailure.clear();
			}
			{
				std::lock_guard<std::mutex> lock(traceMutex);
				traceEvents.clear();
				traceEvents.reserve(8192);
				traceOverflow = false;
				traceStart = timestampCounts();
				traceEnabled.store(true);
			}
			capture = new ProfilerCaptureThread_t();
			capture->setFilePath(path);
			connect(capture, &ProfilerCaptureThread_t::captureError, this, [this](const QString &message)
			{
				std::lock_guard<std::mutex> lock(captureFailureMutex);
				captureFailure = message;
			}, Qt::DirectConnection);
			capture->start();
			result = QJsonObject{{"starting", true}};
		}
	}
	else if (method == QStringLiteral("profile.status"))
	{
		std::lock_guard<std::mutex> lock(captureFailureMutex);
		if (!captureFailure.isEmpty())
			errorMessage = captureFailure;
		else
			result = QJsonObject{{"ready", capture && capture->isReady()}, {"running", capture && capture->isRunning()}};
	}
	else if (method == QStringLiteral("profile.stop"))
	{
		if (!capture)
			errorMessage = QStringLiteral("No test profiler capture is active");
		else
		{
			uint64_t end;
			{
				std::lock_guard<std::mutex> lock(traceMutex);
				traceEnabled.store(false);
				end = timestampCounts();
			}
			capture->stopCapture();
			if (!capture->wait(10000))
				errorMessage = QStringLiteral("Timed out finalizing capture");
			else
			{
				delete capture;
				capture = nullptr;
				{
					std::lock_guard<std::mutex> lock(captureFailureMutex);
					errorMessage = captureFailure;
				}
				QJsonObject trace;
				QJsonArray events;
				{
					std::lock_guard<std::mutex> lock(traceMutex);
					for (const auto &event : traceEvents)
						events.append(QJsonArray{QString::fromLatin1(event.kind), static_cast<double>(event.frameId),
							static_cast<double>(event.counts - traceStart) / FCEU::timeStampRecord::countFreq()});
					trace.insert("overflow", traceOverflow);
				}
				trace.insert("version", 1);
				trace.insert("durationSeconds", static_cast<double>(end - traceStart) / FCEU::timeStampRecord::countFreq());
				trace.insert("events", events);
				const QString tracePath = capturePath + QStringLiteral(".frames.json");
				QSaveFile file(tracePath);
				const QByteArray data = QJsonDocument(trace).toJson(QJsonDocument::Compact);
				if (errorMessage.isEmpty() && (!file.open(QIODevice::WriteOnly) ||
					file.write(data) != data.size() || !file.commit()))
					errorMessage = QStringLiteral("Cannot save presentation trace: ") + file.errorString();
				result = QJsonObject{{"capture", capturePath}, {"frames", tracePath}};
			}
		}
	}
#endif
	else if (method == QStringLiteral("app.quit"))
	{
		if (consoleWindow == nullptr)
		{
			errorCode = -32016;
			errorMessage = QStringLiteral("Main window is not available");
		}
		else
		{
			quitRequested = true;
			QJsonObject quitting;
			quitting.insert(QStringLiteral("quitting"), true);
			result = quitting;
		}
	}
	else if (method == QStringLiteral("rom.load"))
	{
		const QString requestedPath = params.value(QStringLiteral("path")).toString();
		const QFileInfo fileInfo(requestedPath);
		if (requestedPath.isEmpty() || !fileInfo.exists() || !fileInfo.isFile())
		{
			errorMessage = QStringLiteral("ROM path does not name an existing file");
		}
		else if (LoadGame(fileInfo.canonicalFilePath().toLocal8Bit().constData(), true, false) != 1)
		{
			errorCode = -32010;
			errorMessage = QStringLiteral("ROM load failed");
		}
		else
		{
			padStates = {0, 0};
			FCEUI_SetTestPadState(0, 0);
			FCEUI_SetTestPadState(1, 0);
			fceuWrapperTestPause();
			QJsonObject loaded;
			loaded.insert(QStringLiteral("path"), fileInfo.canonicalFilePath());
			result = loaded;
		}
	}
	else if (method == QStringLiteral("pad.set") ||
		method == QStringLiteral("pad.press") ||
		method == QStringLiteral("pad.release"))
	{
		int port = 0;
		quint8 buttons = 0;
		if (!getInteger(params, QStringLiteral("port"), 1, 2, port) ||
			!parseButtons(params.value(QStringLiteral("buttons")), buttons))
		{
			errorMessage = QStringLiteral("port must be 1 or 2 and buttons must be an array of valid button names");
		}
		else if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else
		{
			int inputType = SI_UNSET;
			getInputSelection(port - 1, &inputType, nullptr);
			if (inputType != SI_GAMEPAD)
			{
				errorCode = -32014;
				errorMessage = QStringLiteral("Requested port is not configured as a gamepad");
			}
			else
			{
				quint8 &state = padStates[static_cast<size_t>(port - 1)];
				if (method == QStringLiteral("pad.set"))
				{
					state = buttons;
				}
				else if (method == QStringLiteral("pad.press"))
				{
					state |= buttons;
				}
				else
				{
					state &= static_cast<quint8>(~buttons);
				}
				FCEUI_SetTestPadState(port - 1, state);

				QJsonObject pad;
				pad.insert(QStringLiteral("port"), port);
				pad.insert(QStringLiteral("buttons"), buttonNames(state));
				result = pad;
			}
		}
	}
	else if (method == QStringLiteral("emu.frameAdvance"))
	{
		int frames = 0;
		int timeoutMs = 30000;
		if (realtime)
		{
			errorMessage = QStringLiteral("Switch to deterministic execution before advancing frames");
		}
		else if (!getInteger(params, QStringLiteral("frames"), 1, 100000, frames) ||
			(params.contains(QStringLiteral("timeoutMs")) &&
			 !getInteger(params, QStringLiteral("timeoutMs"), 1, 120000, timeoutMs)))
		{
			errorMessage = QStringLiteral("frames must be 1..100000 and timeoutMs must be 1..120000");
		}
		else
		{
			const int advanceResult = fceuWrapperTestFrameAdvance(frames, timeoutMs);
			if (advanceResult == 1)
			{
				QJsonObject advanced;
				advanced.insert(QStringLiteral("frames"), frames);
				result = advanced;
			}
			else
			{
				errorCode = advanceResult < 0 ? -32011 : -32012;
				errorMessage = advanceResult < 0
					? QStringLiteral("No ROM is loaded")
					: QStringLiteral("Timed out while advancing frames");
			}
		}
	}
	else if (method == QStringLiteral("emu.reset"))
	{
		if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else
		{
			FCEU_WRAPPER_SCOPED_LOCK();
			fceuWrapperSoftReset();
			QJsonObject reset;
			reset.insert(QStringLiteral("reset"), true);
			result = reset;
		}
	}
	else if (method == QStringLiteral("emu.setRegion"))
	{
		int region = 0;
		if (!getInteger(params, QStringLiteral("region"), 0, 2, region))
		{
			errorMessage = QStringLiteral("region must be 0 (NTSC), 1 (PAL), or 2 (Dendy)");
		}
		else if (consoleWindow == nullptr)
		{
			errorCode = -32016;
			errorMessage = QStringLiteral("Main window is not available");
		}
		else
		{
			const char *regionSlots[] = {"setRegionNTSC", "setRegionPAL", "setRegionDendy"};
			if (!QMetaObject::invokeMethod(consoleWindow, regionSlots[region], Qt::DirectConnection))
			{
				errorCode = -32016;
				errorMessage = QStringLiteral("Region action is not available");
			}
			else
			{
				QJsonObject selected;
				selected.insert(QStringLiteral("requested"), region);
				result = selected;
			}
		}
	}
	else if (method == QStringLiteral("emu.getRegion"))
	{
		if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else
		{
			int configuredRegion = 0;
			int autoDetect = 1;
			FCEU_WRAPPER_SCOPED_LOCK();
			if (g_config->getOption("SDL.PAL", &configuredRegion) != 0 ||
				g_config->getOption("SDL.AutoDetectPAL", &autoDetect) != 0)
			{
				errorCode = -32016;
				errorMessage = QStringLiteral("Could not read region settings");
			}
			else
			{
				QJsonObject region;
				region.insert(QStringLiteral("selected"), FCEUI_GetRegion());
				region.insert(QStringLiteral("pal"), FCEUI_GetCurrentVidSystem(nullptr, nullptr) != 0);
				region.insert(QStringLiteral("fps"), FCEUI_GetDesiredFPS() / 16777216.0);
				region.insert(QStringLiteral("configured"), configuredRegion);
				region.insert(QStringLiteral("autoDetect"), autoDetect != 0);
				region.insert(QStringLiteral("hardcore"), FCEU_HardcoreActive());
				result = region;
			}
		}
	}
	else if (method == QStringLiteral("emu.updateConfig"))
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		UpdateEMUCore(g_config);
		QJsonObject updated;
		updated.insert(QStringLiteral("updated"), true);
		result = updated;
	}
#ifdef FCEUX_HAS_RETRO_ACHIEVEMENTS
	else if (method == QStringLiteral("ra.setHardcore"))
	{
		const QJsonValue enabled = params.value(QStringLiteral("enabled"));
		RetroAchievements *ra = RetroAchievements::instance();
		if (!enabled.isBool())
		{
			errorMessage = QStringLiteral("enabled must be a boolean");
		}
		else if (ra == nullptr || !ra->isEnabled())
		{
			errorCode = -32016;
			errorMessage = QStringLiteral("RetroAchievements is not enabled");
		}
		else
		{
			ra->setHardcore(enabled.toBool());
			QJsonObject hardcore;
			hardcore.insert(QStringLiteral("enabled"), FCEU_HardcoreActive());
			result = hardcore;
		}
	}
#endif
	else if (method == QStringLiteral("tas.open"))
	{
		int frames = 0;
		if (params.contains(QStringLiteral("frames")) &&
			!getInteger(params, QStringLiteral("frames"), 1, 10000000, frames))
		{
			errorMessage = QStringLiteral("frames must be 1..10000000");
		}
		else if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else if (consoleWindow == nullptr)
		{
			errorCode = -32016;
			errorMessage = QStringLiteral("Main window is not available");
		}
		else
		{
			if (!tasWindowIsOpen())
			{
				QMetaObject::invokeMethod(consoleWindow, "openTasEditor", Qt::DirectConnection);
			}
			if (!tasWindowIsOpen())
			{
				errorCode = -32016;
				errorMessage = QStringLiteral("TAS Editor could not be opened");
			}
			else
			{
				FCEU_WRAPPER_SCOPED_LOCK();
				// A seek stops at the end of the movie, so give the movie the requested length.
				// Blank frames are appended the way the emulator does when it runs past the end.
				if (frames > currMovieData.getNumRecords())
				{
					currMovieData.insertEmpty(-1, frames - currMovieData.getNumRecords());
				}
				result = QJsonObject{{"open", true}, {"movieFrames", currMovieData.getNumRecords()}};
			}
		}
	}
	else if (method == QStringLiteral("tas.seek"))
	{
		int frame = 0;
		if (!getInteger(params, QStringLiteral("frame"), 0, 10000000, frame) ||
			!params.value(QStringLiteral("turbo")).isBool())
		{
			errorMessage = QStringLiteral("frame must be 0..10000000 and turbo must be boolean");
		}
		else if (!tasWindowIsOpen())
		{
			errorCode = -32017;
			errorMessage = QStringLiteral("TAS Editor is not open");
		}
		else
		{
			// Sends the Playback cursor to the frame, as a click in the Piano Roll does.
			// A frame past the Greenzone is reached by seeking, with or without turbo.
			FCEU_WRAPPER_SCOPED_LOCK();
			taseditorConfig->turboSeek = params.value(QStringLiteral("turbo")).toBool();
			playback->jump(frame);
			result = QJsonObject{{"target", frame}, {"frame", currFrameCounter}};
		}
	}
	else if (method == QStringLiteral("tas.status"))
	{
		if (!tasWindowIsOpen())
		{
			errorCode = -32017;
			errorMessage = QStringLiteral("TAS Editor is not open");
		}
		else
		{
			FCEU_WRAPPER_SCOPED_LOCK();
			QJsonObject status;
			status.insert("frame", currFrameCounter);
			// -1 while no seek is in progress
			status.insert("seekTarget", PLAYBACK::getPauseFrame());
			status.insert("paused", FCEUI_EmulationPaused() != 0);
			status.insert("movieFrames", currMovieData.getNumRecords());
			status.insert("greenzoneSize", greenzone->getSize());
			// whether the Piano Roll is scrolled to the Playback cursor, and to the seek target
			status.insert("cursorVisible", tasWin->pianoRoll->lineIsVisible(currFrameCounter));
			status.insert("seekTargetVisible", (PLAYBACK::getPauseFrame() >= 0) &&
				tasWin->pianoRoll->lineIsVisible(PLAYBACK::getPauseFrame()));
			// the recording state, and what the "Recording" checkbox shows
			status.insert("recording", !movie_readonly);
			const QList<QCheckBox*> checkBoxes = tasWin->findChildren<QCheckBox*>();
			for (const QCheckBox *checkBox : checkBoxes)
			{
				if (checkBox->text().startsWith(QStringLiteral("Recording")))
				{
					status.insert("recordingChecked", checkBox->isChecked());
				}
			}
			// which tab of the Bookmarks/Branches panel is showing: 0 Bookmarks, 1 Branches
			const QList<QTabWidget*> tabWidgets = tasWin->findChildren<QTabWidget*>();
			for (const QTabWidget *tabWidget : tabWidgets)
			{
				if ((tabWidget->count() > 0) && (tabWidget->tabText(0) == QStringLiteral("Bookmarks")))
				{
					status.insert("bookmarksTab", tabWidget->currentIndex());
				}
			}
			// 0 Bookmarks, 1 both, 2 Branches
			status.insert("bookmarksEditMode", bookmarks->editMode);
			// the seeking progressbar
			const QProgressBar *progressBar = tasWin->findChild<QProgressBar*>();
			if (progressBar != nullptr)
			{
				status.insert("progressValue", progressBar->value());
				status.insert("progressMaximum", progressBar->maximum());
			}
			result = status;
		}
	}
	else if (method == QStringLiteral("tas.setRecording"))
	{
		if (!params.value(QStringLiteral("on")).isBool())
		{
			errorMessage = QStringLiteral("on must be boolean");
		}
		else if (!tasWindowIsOpen())
		{
			errorCode = -32017;
			errorMessage = QStringLiteral("TAS Editor is not open");
		}
		else
		{
			// Changes the recording state without telling the editor, as loading a project
			// or a Lua script does. The editor has to notice the change by itself.
			FCEU_WRAPPER_SCOPED_LOCK();
			movie_readonly = !params.value(QStringLiteral("on")).toBool();
			result = QJsonObject{{"recording", !movie_readonly}};
		}
	}
	else if (method == QStringLiteral("tas.greenzone"))
	{
		int first = 0;
		int last = 0;
		if (!getInteger(params, QStringLiteral("first"), 0, 10000000, first) ||
			!getInteger(params, QStringLiteral("last"), first, 10000000, last))
		{
			errorMessage = QStringLiteral("first and last must be frame numbers with first <= last");
		}
		else if (!tasWindowIsOpen())
		{
			errorCode = -32017;
			errorMessage = QStringLiteral("TAS Editor is not open");
		}
		else
		{
			// What the Greenzone holds for the frames first..last. The lag of a frame is logged by
			// the editor update of the next frame, so "lagUnknown" counts the updates that did not run.
			// Savestates are thinned out by the Greenzone cleaning, lag info is not.
			FCEU_WRAPPER_SCOPED_LOCK();
			int lagUnknown = 0, lagYes = 0, lagNo = 0, savestates = 0;
			for (int frame = first; frame <= last; frame++)
			{
				switch (greenzone->lagLog.getLagInfoAtFrame(frame))
				{
					case LAGGED_YES: lagYes++; break;
					case LAGGED_NO:  lagNo++;  break;
					default:    lagUnknown++;  break;
				}
				if (!greenzone->isSavestateEmpty(frame))
				{
					savestates++;
				}
			}
			QJsonObject counts;
			counts.insert("first", first);
			counts.insert("last", last);
			counts.insert("lagUnknown", lagUnknown);
			counts.insert("lagYes", lagYes);
			counts.insert("lagNo", lagNo);
			counts.insert("savestates", savestates);
			result = counts;
		}
	}
	else if (method == QStringLiteral("mem.read"))
	{
		int address = 0;
		int length = 0;
		if (!getInteger(params, QStringLiteral("address"), 0, 0xFFFF, address) ||
			!getInteger(params, QStringLiteral("length"), 1, MaxMemoryReadBytes, length) ||
			address + length > 0x10000)
		{
			errorMessage = QStringLiteral("address or length is out of range");
		}
		else if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else
		{
			QByteArray bytes;
			bytes.resize(length);
			FCEU_WRAPPER_SCOPED_LOCK();
			for (int index = 0; index < length; index++)
			{
				bytes[index] = static_cast<char>(GetMem(static_cast<uint16>(address + index)));
			}
			QJsonObject memory;
			memory.insert(QStringLiteral("address"), address);
			memory.insert(QStringLiteral("bytes"), QString::fromLatin1(bytes.toHex()));
			result = memory;
		}
	}
	else if (method == QStringLiteral("frame.hash"))
	{
		if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else
		{
			FCEU_WRAPPER_SCOPED_LOCK();
			if (XBuf == nullptr)
			{
				errorCode = -32013;
				errorMessage = QStringLiteral("Video frame is not available");
			}
			else
			{
				const QByteArray frame(reinterpret_cast<const char *>(XBuf), 256 * 240);
				QJsonObject hash;
				hash.insert(QStringLiteral("algorithm"), QStringLiteral("sha256"));
				hash.insert(QStringLiteral("format"), QStringLiteral("palette-index-256x240"));
				hash.insert(QStringLiteral("value"),
					QString::fromLatin1(QCryptographicHash::hash(frame, QCryptographicHash::Sha256).toHex()));
				result = hash;
			}
		}
	}
	else if (method == QStringLiteral("frame.screenshot"))
	{
		if (!fceuWrapperGameLoaded())
		{
			errorCode = -32011;
			errorMessage = QStringLiteral("No ROM is loaded");
		}
		else
		{
			QImage image(256, 240, QImage::Format_RGB32);
			bool frameAvailable = false;
			{
				FCEU_WRAPPER_SCOPED_LOCK();
				if (XBuf != nullptr)
				{
					for (int y = 0; y < image.height(); y++)
					{
						auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
						for (int x = 0; x < image.width(); x++)
						{
							quint8 red = 0;
							quint8 green = 0;
							quint8 blue = 0;
							FCEUD_GetPalette(XBuf[y * image.width() + x], &red, &green, &blue);
							row[x] = qRgb(red, green, blue);
						}
					}
					frameAvailable = true;
				}
			}

			if (!frameAvailable)
			{
				errorCode = -32013;
				errorMessage = QStringLiteral("Video frame is not available");
			}
			else
			{
				QByteArray pngData;
				QBuffer pngBuffer(&pngData);
				if (!pngBuffer.open(QIODevice::WriteOnly) || !image.save(&pngBuffer, "PNG"))
				{
					errorCode = -32015;
					errorMessage = QStringLiteral("Could not encode screenshot as PNG");
				}
				else
				{
					QJsonObject screenshot;
					screenshot.insert(QStringLiteral("format"), QStringLiteral("png"));
					screenshot.insert(QStringLiteral("width"), image.width());
					screenshot.insert(QStringLiteral("height"), image.height());
					screenshot.insert(QStringLiteral("data"), QString::fromLatin1(pngData.toBase64()));
					result = screenshot;
				}
			}
		}
	}
	else
	{
		errorCode = -32601;
		errorMessage = QStringLiteral("Unknown method");
	}

	QJsonObject response;
	response.insert(QStringLiteral("id"), id);
	if (errorMessage.isEmpty())
	{
		response.insert(QStringLiteral("result"), result);
	}
	else
	{
		QJsonObject error;
		error.insert(QStringLiteral("code"), errorCode);
		error.insert(QStringLiteral("message"), errorMessage);
		response.insert(QStringLiteral("error"), error);
	}
	socket->write(QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n');

	if (quitRequested)
	{
		socket->flush();
		// Queued so the reply is sent before the normal File > Quit shutdown path runs.
		QMetaObject::invokeMethod(consoleWindow, "closeApp", Qt::QueuedConnection);
	}
}

#endif
