// RetroAchievements.cpp
//
// RetroAchievements (rcheevos rc_client) service for the Qt GUI.
//
#ifdef FCEUX_HAS_RETRO_ACHIEVEMENTS

#include <cstdio>
#include <cstring>
#include <memory>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QSysInfo>
#include <QUrl>

#include <rc_consoles.h>

#include "../../../types.h"
#include "../../../fceu.h"
#include "../../../cheat.h"
#include "../../../driver.h"
#include "../../../version.h"

#include "Qt/config.h"
#include "Qt/fceuWrapper.h"
#include "Qt/RetroAchievements/RetroAchievements.h"
#include "Qt/RetroAchievements/RetroAchievementsImages.h"
#include "Qt/RetroAchievements/RetroAchievementsOverlay.h"

static RetroAchievements *raInstance = nullptr;

// Declared in rcheevos' internal rc_version.h, whose location differs between rcheevos releases.
RC_BEGIN_C_DECLS
RC_EXPORT const char* rc_version_string(void);
RC_END_C_DECLS

static const char *cfgEnable = "SDL.RetroAchEnable";
static const char *cfgUser   = "SDL.RetroAchUser";
static const char *cfgToken  = "SDL.RetroAchToken";
static const char *cfgDebug  = "SDL.RetroAchDebug";
static const char *cfgHardcore = "SDL.RetroAchHardcore";
static const char *cfgEncore = "SDL.RetroAchEncore";
static const char *cfgShowChallengeIndicators = "SDL.RetroAchShowChallengeIndicators";
static const char *cfgShowProgressIndicators = "SDL.RetroAchShowProgressIndicators";
static const char *cfgShowLeaderboardTrackers = "SDL.RetroAchShowLeaderboardTrackers";
static const char *cfgShowLeaderboardNotifications = "SDL.RetroAchShowLeaderboardNotifications";
static const char *cfgShowAchievementNotifications = "SDL.RetroAchShowAchievementNotifications";
static const char *resultsFileName = "retroachievements_leaderboards";
static const QString gameGroupPrefix = QStringLiteral("Game_");

// Leaderboard results live in their own ini file, next to the other settings of the application.
static std::unique_ptr<QSettings> openResultsSettings(void)
{
	return std::unique_ptr<QSettings>(new QSettings(QSettings::IniFormat, QSettings::UserScope,
		QCoreApplication::organizationName(), resultsFileName));
}

// Parses a displayed leaderboard value, such as "1,234", "00123" or "1:23.45", into a number.
static bool parseBoardValue(const QString &text, double &value)
{
	static const QRegularExpression re(QStringLiteral("^\\s*(-?)(\\d+(?::\\d+)*)(?:\\.(\\d+))?"));
	QString clean = text;
	const QRegularExpressionMatch m = re.match(clean.remove(','));

	if (!m.hasMatch())
	{
		return false;
	}
	value = 0.0;

	for (const QString &part : m.captured(2).split(':'))
	{
		value = value * 60.0 + part.toDouble();
	}
	if (!m.captured(3).isEmpty())
	{
		value += QString("0.%1").arg(m.captured(3)).toDouble();
	}
	if (!m.captured(1).isEmpty())
	{
		value = -value;
	}
	return true;
}

// Whether a newly submitted value beats the saved best one. Unreadable values never replace a saved best.
static bool isNewBest(const QString &saved, const QString &submitted, bool lowerIsBetter)
{
	double savedValue = 0.0;
	double submittedValue = 0.0;

	if (saved.isEmpty())
	{
		return true;
	}
	if (!parseBoardValue(saved, savedValue) || !parseBoardValue(submitted, submittedValue))
	{
		return false;
	}
	return lowerIsBetter ? (submittedValue < savedValue) : (submittedValue > savedValue);
}

//----------------------------------------------------------------------------
RetroAchievements::RetroAchievements(void)
	: QObject(nullptr)
	, client(nullptr)
	, netMgr(new QNetworkAccessManager(this))
	, imageCache(new RaImageCache(this))
	, idleTimer(this)
	, loginState(LOGGED_OUT)
	, gameActive(false)
	, gameUnknown(false)
	, debugLog(false)
	, hardcoreSetting(true)
	, encoreSetting(false)
	, showChallengeIndicators(true)
	, showProgressIndicators(true)
	, showLeaderboardTrackers(true)
	, showLeaderboardNotifications(true)
	, showAchievementNotifications(true)
	, leaderboardNotificationGeneration(0)
	, achievementNotificationGeneration(0)
	, hardcoreActive(false)
	, configSavePending(false)
	, generation(0)
	, inFlight(0)
	, shuttingDown(false)
{
	bool enable = false;

	qRegisterMetaType<RaLeaderboardEntry>();
	qRegisterMetaType<QList<RaLeaderboardEntry> >();

	connect(&idleTimer, &QTimer::timeout, this, &RetroAchievements::idle);

	// Last resort when a request does not finish in time.
	shutdownTimer.setSingleShot(true);
	connect(&shutdownTimer, &QTimer::timeout, this, &RetroAchievements::finishShutdown);

	idleTimer.setInterval(250);

	g_config->getOption(cfgEnable, &enable);
	g_config->getOption(cfgDebug, &debugLog);
	g_config->getOption(cfgHardcore, &hardcoreSetting);
	g_config->getOption(cfgEncore, &encoreSetting);
	g_config->getOption(cfgShowChallengeIndicators, &showChallengeIndicators);
	g_config->getOption(cfgShowProgressIndicators, &showProgressIndicators);
	g_config->getOption(cfgShowLeaderboardTrackers, &showLeaderboardTrackers);
	g_config->getOption(cfgShowLeaderboardNotifications, &showLeaderboardNotifications);
	g_config->getOption(cfgShowAchievementNotifications, &showAchievementNotifications);

	loadResults();

	if (enable)
	{
		initClient();
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::loadResults(void)
{
	std::unique_ptr<QSettings> results = openResultsSettings();

	FCEUD_Message(QString("RetroAchievements results settings: %1\n")
		.arg(QDir::toNativeSeparators(results->fileName())).toUtf8().constData());

	// One section per game, so a game is easy to find in the file by its id.
	for (const QString &game : results->childGroups())
	{
		if (!game.startsWith(gameGroupPrefix))
		{
			continue;
		}
		results->beginGroup(game);

		for (const QString &key : results->childGroups())
		{
			lastResults.insert(key.toUInt(), results->value(key + "/last").toString());
			bestResults.insert(key.toUInt(), results->value(key + "/best").toString());
		}
		results->endGroup();
	}
}
//----------------------------------------------------------------------------
RetroAchievements::~RetroAchievements(void)
{
	finishShutdown();
}
//----------------------------------------------------------------------------
void RetroAchievements::create(void)
{
	if (raInstance == nullptr)
	{
		raInstance = new RetroAchievements();
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::destroy(void)
{
	if (raInstance != nullptr)
	{
		// Gives an unlock that was just submitted the time to reach the server.
		raInstance->drainBlocking(3000);
	}
	delete raInstance;
	raInstance = nullptr;
}
//----------------------------------------------------------------------------
RetroAchievements *RetroAchievements::instance(void)
{
	return raInstance;
}
//----------------------------------------------------------------------------
const char *RetroAchievements::libraryVersion(void)
{
	return rc_version_string();
}
//----------------------------------------------------------------------------
void RetroAchievements::initClient(void)
{
	char clause[64];
	std::string user, token;

	if (client != nullptr)
	{
		return;
	}
	client = rc_client_create(&RetroAchievements::readMemory, &RetroAchievements::serverCall);

	rc_client_set_userdata(client, this);
	rc_client_enable_logging(client, RC_CLIENT_LOG_LEVEL_INFO, &RetroAchievements::logMessage);
	rc_client_set_event_handler(client, &RetroAchievements::eventHandler);

	// rc_client needs the mode before a game is loaded. When a game is already running (RetroAchievements
	// was just enabled), this resets it.
	rc_client_set_encore_mode_enabled(client, encoreSetting ? 1 : 0);
	// Sync the client even if refreshHardcore sees no emulator-side change.
	rc_client_set_hardcore_enabled(client, hardcoreSetting ? 1 : 0);
	refreshHardcore();

	clause[0] = 0;
	rc_client_get_user_agent_clause(client, clause, sizeof(clause));

#if defined(Q_OS_WIN)
	const QString OS_STRING = "Windows";
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
	const QString OS_STRING = "macOS";
#elif defined(Q_OS_LINUX)
	const QString OS_STRING = "Linux";
#elif defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
	const QString OS_STRING = "BSD";
#else
	const QString OS_STRING = "Unknown-OS";
#endif

	// The server needs a numeric version here, so FCEU_VERSION_STRING with its suffixes is not used.
	userAgent = QString("FCEUX-Qt/%1.%2.%3 (%4) %5")
		.arg(FCEU_VERSION_MAJOR).arg(FCEU_VERSION_MINOR).arg(FCEU_VERSION_PATCH)
		.arg(OS_STRING)
		.arg(QString::fromLatin1(clause)).toUtf8();

	FCEU_printf("RetroAchievements: user agent: %s\n", userAgent.constData());

	imageCache->setUserAgent(userAgent);
	indicators.reset(new RaOverlayIndicators(showLeaderboardTrackers, showChallengeIndicators,
		showProgressIndicators));

	idleTimer.start();

	g_config->getOption(cfgUser, &user);
	g_config->getOption(cfgToken, &token);

	if (!user.empty() && !token.empty())
	{
		loginWithToken(user, token);
	}
	else
	{
		FCEU_printf("RetroAchievements: enabled, but not logged in.\n");
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::beginShutdown(void)
{
	if ((client == nullptr) || shuttingDown)
	{
		return;
	}
	if (inFlight == 0)
	{
		finishShutdown();
		return;
	}
	FCEU_printf("RetroAchievements: waiting for %i pending request(s) to finish.\n", inFlight);

	// Frames are no longer evaluated, and nothing new is scheduled, but the requests in flight
	// (and what they trigger) are still answered.
	shuttingDown = true;
	gameActive = false;
	idleTimer.stop();
	refreshHardcore();

	if (indicators)
	{
		indicators->clear();
	}
	shutdownTimer.start(3000);
}
//----------------------------------------------------------------------------
void RetroAchievements::drainBlocking(int timeoutMs)
{
	if ((client == nullptr) || (inFlight == 0))
	{
		return;
	}
	QEventLoop loop;
	QTimer timeout;

	FCEU_printf("RetroAchievements: waiting for %i pending request(s) to finish.\n", inFlight);

	// Same as beginShutdown: no frames, nothing new scheduled, and no game identification after a login.
	shuttingDown = true;
	gameActive = false;
	idleTimer.stop();

	timeout.setSingleShot(true);
	connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
	connect(this, &RetroAchievements::requestsDrained, &loop, &QEventLoop::quit);

	timeout.start(timeoutMs);

	// The replies are processed here with the emulator lock already held by this thread.
	loop.exec(QEventLoop::ExcludeUserInputEvents);
}
//----------------------------------------------------------------------------
void RetroAchievements::finishShutdown(void)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	if (client == nullptr)
	{
		shuttingDown = false;
		return;
	}
	shutdownTimer.stop();
	idleTimer.stop();

	// Drop requests that are still in flight so none of them calls back into the destroyed client.
	++generation;

	const QList<QNetworkReply*> replies = netMgr->findChildren<QNetworkReply*>();

	for (QNetworkReply *reply : replies)
	{
		reply->disconnect(this);
		reply->abort();
		reply->deleteLater();
	}

	rc_client_destroy(client);
	client = nullptr;

	// rc_client does not call back for these once it is destroyed.
	for (LeaderboardFetch *fetch : leaderboardFetches)
	{
		delete fetch;
	}
	leaderboardFetches.clear();

	inFlight = 0;
	shuttingDown = false;
	indicators.reset();
	gameActive = false;
	releaseRomImage();

	refreshHardcore();
	setLoginState(LOGGED_OUT);
}
//----------------------------------------------------------------------------
void RetroAchievements::refreshHardcore(void)
{
	const bool active = hardcoreSetting && (client != nullptr) && !shuttingDown;

	if (active == hardcoreActive)
	{
		return;
	}
	// Set first, so the core already enforces the rules when it resets the game below.
	hardcoreActive = active;

	// With a game loaded this raises RC_CLIENT_EVENT_RESET, which needs no handler: the reset it asks for
	// is done by FCEU_HardcoreModeChanged below (and also covers a game rc_client has not identified yet).
	if (client != nullptr)
	{
		rc_client_set_hardcore_enabled(client, active ? 1 : 0);
	}
	// Listeners (the main window closes the tools) run before the core resets the game.
	emit hardcoreChanged(active);

	FCEU_HardcoreModeChanged();

	FCEU_printf("RetroAchievements: hardcore mode %s.\n", active ? "enabled" : "disabled");

	if (GameInfo != nullptr)
	{
		announceMode();
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::announceMode(void)
{
	if ((client == nullptr) || shuttingDown)
	{
		return;
	}
	const QString encore = encoreSetting ? tr(" Encore mode is on.") : QString();

	if (hardcoreActive)
	{
		emit notification(tr("Hardcore Mode"),
			tr("Cheats, rewind, slow motion, frame advance, save state loads, scripts and the debugging tools are disabled.") + encore,
			QString());
	}
	else
	{
		emit notification(tr("Casual Mode"), tr("Hardcore mode is off.") + encore, QString());
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setEncore(bool enable)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	g_config->setOption(cfgEncore, enable ? 1 : 0);
	saveConfigLater();

	encoreSetting = enable;

	if (client == nullptr)
	{
		return;
	}
	rc_client_set_encore_mode_enabled(client, enable ? 1 : 0);

	// Only evaluated when a game is loaded, so the game's achievements have to be loaded again.
	if (gameActive || gameUnknown)
	{
		gameActive = false;
		gameUnknown = false;

		if (indicators)
		{
			indicators->clear();
		}
		identifyGame();
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setHardcore(bool enable)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	g_config->setOption(cfgHardcore, enable ? 1 : 0);
	saveConfigLater();

	hardcoreSetting = enable;

	refreshHardcore();
}
//----------------------------------------------------------------------------
void RetroAchievements::setShowChallengeIndicators(bool show)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	showChallengeIndicators = show;
	g_config->setOption(cfgShowChallengeIndicators, show ? 1 : 0);
	saveConfigLater();

	if (indicators)
	{
		indicators->setChallengesVisible(show);
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setShowProgressIndicators(bool show)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	showProgressIndicators = show;
	g_config->setOption(cfgShowProgressIndicators, show ? 1 : 0);
	saveConfigLater();

	if (indicators)
	{
		indicators->setProgressVisible(show);
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setShowLeaderboardTrackers(bool show)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	showLeaderboardTrackers = show;
	g_config->setOption(cfgShowLeaderboardTrackers, show ? 1 : 0);
	saveConfigLater();

	if (indicators)
	{
		indicators->setTrackersVisible(show);
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setShowLeaderboardNotifications(bool show)
{
	{
		FCEU_WRAPPER_SCOPED_LOCK();

		showLeaderboardNotifications = show;
		if (!show)
		{
			// Invalidate notifications already queued to the GUI, even if they arrive after re-enabling.
			++leaderboardNotificationGeneration;
		}
		g_config->setOption(cfgShowLeaderboardNotifications, show ? 1 : 0);
		saveConfigLater();
	}
	emit leaderboardNotificationsChanged(show);
}
//----------------------------------------------------------------------------
void RetroAchievements::setShowAchievementNotifications(bool show)
{
	{
		FCEU_WRAPPER_SCOPED_LOCK();

		showAchievementNotifications = show;
		if (!show)
		{
			++achievementNotificationGeneration;
		}
		g_config->setOption(cfgShowAchievementNotifications, show ? 1 : 0);
		saveConfigLater();
	}
	emit achievementNotificationsChanged(show);
}
//----------------------------------------------------------------------------
void RetroAchievements::requestAnswered(void)
{
	if (inFlight > 0)
	{
		--inFlight;
	}
	if (inFlight == 0)
	{
		emit requestsDrained();

		if (shuttingDown)
		{
			// Not from inside the reply handler.
			QMetaObject::invokeMethod(this, &RetroAchievements::finishShutdown, Qt::QueuedConnection);
		}
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setEnabled(bool enable)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	g_config->setOption(cfgEnable, enable ? 1 : 0);
	saveConfigLater();

	if (enable)
	{
		if (shuttingDown)
		{
			finishShutdown();
		}
		initClient();
	}
	else
	{
		beginShutdown();
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::setLoginState(LoginState state)
{
	QString userName;
	QString avatar;

	loginState = state;

	if (client != nullptr)
	{
		const rc_client_user_t *user = rc_client_get_user_info(client);

		if ((state == LOGGED_IN) && (user != nullptr))
		{
			userName = QString::fromUtf8(user->display_name);
			avatar = QString::fromUtf8(user->avatar_url ? user->avatar_url : "");
		}
	}
	loggedInUser = userName;
	avatarUrl = avatar;

	emit loginStateChanged(static_cast<int>(state), userName);
}
//----------------------------------------------------------------------------
QPixmap RetroAchievements::getAvatar(void)
{
	return imageCache->get(avatarUrl);
}
//----------------------------------------------------------------------------
void RetroAchievements::loginWithToken(const std::string &user, const std::string &token)
{
	setLoginState(LOGIN_IN_PROGRESS);

	rc_client_begin_login_with_token(client, user.c_str(), token.c_str(), &RetroAchievements::loginCallback, this);
}
//----------------------------------------------------------------------------
void RetroAchievements::loginWithPassword(const QString &user, const QString &password)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	if (client == nullptr)
	{
		FCEU_printf("RetroAchievements: not enabled.\n");
		return;
	}
	setLoginState(LOGIN_IN_PROGRESS);

	const QByteArray userUtf8 = user.toUtf8();
	const QByteArray passUtf8 = password.toUtf8();

	rc_client_begin_login_with_password(client, userUtf8.constData(), passUtf8.constData(),
		&RetroAchievements::loginCallback, this);
}
//----------------------------------------------------------------------------
void RetroAchievements::logout(void)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	g_config->setOption(cfgToken, "");
	saveConfigLater();

	if (client != nullptr)
	{
		rc_client_logout(client);
		gameActive = false;
		gameUnknown = false;
		releaseRomImage();
		setLoginState(LOGGED_OUT);
	}
}
//----------------------------------------------------------------------------
void RC_CCONV RetroAchievements::loginCallback(int result, const char *errorMessage, rc_client_t *client, void *userdata)
{
	RetroAchievements *self = static_cast<RetroAchievements*>(userdata);

	if (result != RC_OK)
	{
		const QString message = QString::fromUtf8(errorMessage ? errorMessage : "unknown error");

		if (result == RC_INVALID_CREDENTIALS)
		{
			// The stored token was rejected; forget it so it is not retried on every start.
			g_config->setOption(cfgToken, "");
			self->saveConfigLater();
		}
		self->setLoginState(LOGGED_OUT);

		emit self->loginFailed(message);
		return;
	}
	const rc_client_user_t *user = rc_client_get_user_info(client);

	FCEU_printf("RetroAchievements: logged in as %s (%u points)\n", user->display_name, user->score);

	std::string storedUser, storedToken;

	g_config->getOption(cfgUser, &storedUser);
	g_config->getOption(cfgToken, &storedToken);

	if ((storedUser != user->username) || (storedToken != user->token))
	{
		g_config->setOption(cfgUser, user->username);
		g_config->setOption(cfgToken, user->token);
		self->saveConfigLater();
	}
	self->setLoginState(LOGGED_IN);

	// Always fetched again, so a changed avatar is picked up on the next login.
	self->imageCache->refresh(self->avatarUrl);

	// A game may have been loaded while the login was still in progress.
	self->identifyGame();
}
//----------------------------------------------------------------------------
void RetroAchievements::identifyGame(void)
{
	std::vector<uint8_t> image;

	if ((client == nullptr) || shuttingDown || (loginState != LOGGED_IN) || (GameInfo == nullptr))
	{
		return;
	}
	if (!FCEU_ReadLoadedRomImage(image))
	{
		FCEU_printf("RetroAchievements: could not read the game file again to identify it.\n");
		return;
	}
	// A load that is still running is aborted inside the call below. Keeping its buffer alive until
	// the call returns (swapping a vector does not move the data) means nothing can see it freed.
	std::vector<uint8_t> previous;

	previous.swap(romImage);
	romImage.swap(image);
	romName = GameInfo->filename ? GameInfo->filename : "";

	rc_client_begin_identify_and_load_game(client, RC_CONSOLE_UNKNOWN, romName.c_str(),
		romImage.data(), romImage.size(), &RetroAchievements::loadGameCallback, this);
}
//----------------------------------------------------------------------------
void RetroAchievements::releaseRomImage(void)
{
	romImage.clear();
	romImage.shrink_to_fit();
	romName.clear();
}
//----------------------------------------------------------------------------
void RC_CCONV RetroAchievements::loadGameCallback(int result, const char *errorMessage, rc_client_t *client, void *userdata)
{
	RetroAchievements *self = static_cast<RetroAchievements*>(userdata);

	if (result == RC_ABORTED)
	{
		return;
	}
	// Identification is over, rc_client no longer reads the ROM.
	self->releaseRomImage();

	if (result != RC_OK)
	{
		self->gameActive = false;
		FCEU_printf("RetroAchievements: game not loaded: %s\n", errorMessage ? errorMessage : "unknown error");

		if (result == RC_NO_GAME_LOADED)
		{
			self->gameUnknown = true;
			emit self->gameUnrecognized();
			// Nothing is tracked, but the hardcore restrictions still apply.
			self->announceMode();
		}
		return;
	}
	const rc_client_game_t *game = rc_client_get_game_info(client);
	rc_client_user_game_summary_t summary;

	rc_client_get_user_game_summary(client, &summary);

	self->gameActive = true;

	FCEU_printf("RetroAchievements: loaded '%s': %u of %u achievements unlocked, %u of %u points\n",
		game->title, summary.num_unlocked_achievements, summary.num_core_achievements,
		summary.points_unlocked, summary.points_core);

	emit self->gameIdentified(game->id, QString::fromUtf8(game->title));

	self->announceMode();
}
//----------------------------------------------------------------------------
void RetroAchievements::gameLoaded(void)
{
	// Identified now when logged in, otherwise by the login callback.
	gameActive = false;
	gameUnknown = false;

	identifyGame();
}
//----------------------------------------------------------------------------
void RetroAchievements::gameClosed(void)
{
	releaseRomImage();

	if (client == nullptr)
	{
		return;
	}
	rc_client_unload_game(client);

	indicators->clear();

	gameActive = false;
	gameUnknown = false;

	emit gameUnloaded();
}
//----------------------------------------------------------------------------
void RetroAchievements::frame(void)
{
	if ((client != nullptr) && gameActive)
	{
		rc_client_do_frame(client);
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::reset(void)
{
	if ((client != nullptr) && gameActive)
	{
		rc_client_reset(client);
	}
}
//----------------------------------------------------------------------------
bool RetroAchievements::serializeProgress(std::vector<uint8_t> &data)
{
	if ((client == nullptr) || !gameActive)
	{
		return false;
	}
	const size_t size = rc_client_progress_size(client);

	if (size == 0)
	{
		return false;
	}
	data.resize(size);

	if (rc_client_serialize_progress_sized(client, data.data(), size) != RC_OK)
	{
		data.clear();
		return false;
	}
	if (debugLog)
	{
		FCEU_printf("RetroAchievements: savestate: stored %zu bytes of progress\n", size);
	}
	return true;
}
//----------------------------------------------------------------------------
void RetroAchievements::deserializeProgress(const uint8_t *data, size_t size)
{
	if ((client != nullptr) && gameActive)
	{
		const int result = rc_client_deserialize_progress_sized(client, data, size);

		if (debugLog)
		{
			if (data == nullptr)
			{
				FCEU_printf("RetroAchievements: savestate: no progress data, tracking restarted\n");
			}
			else
			{
				FCEU_printf("RetroAchievements: savestate: restored %zu bytes of progress (%s)\n",
					size, (result == RC_OK) ? "ok" : "failed, tracking restarted");
			}
		}
	}
}
//----------------------------------------------------------------------------
void RetroAchievements::idle(void)
{
	// rc_client_do_frame already runs this work while frames are emulated, so it only matters while
	// paused. Do not make the emulator wait for it, and just try again at the next tick when it is busy.
	if (!FCEU_WRAPPER_TRYLOCK(2))
	{
		return;
	}
	if (client != nullptr)
	{
		rc_client_idle(client);
	}
	FCEU_WRAPPER_UNLOCK();
}
//----------------------------------------------------------------------------
void RetroAchievements::saveConfigLater(void)
{
	if (configSavePending.exchange(true))
	{
		return;
	}
	QMetaObject::invokeMethod(this, [this]()
	{
		configSavePending = false;
		g_config->save();
	}, Qt::QueuedConnection);
}
//----------------------------------------------------------------------------
void RC_CCONV RetroAchievements::serverCall(const rc_api_request_t *request,
	rc_client_server_callback_t callback, void *callbackData, rc_client_t *client)
{
	RetroAchievements *self = static_cast<RetroAchievements*>(rc_client_get_userdata(client));

	// Called with the emulator lock held from either thread. The network manager
	// lives on the GUI thread, so the request is always queued over to it.
	const QByteArray url         = QByteArray(request->url);
	const QByteArray postData    = request->post_data    ? QByteArray(request->post_data)    : QByteArray();
	const QByteArray contentType = request->content_type ? QByteArray(request->content_type) : QByteArray();
	const unsigned int gen       = self->generation;

	++self->inFlight;

	QMetaObject::invokeMethod(self, [=]()
	{
		if (gen == self->generation)
		{
			self->startRequest(url, postData, contentType, callback, callbackData);
		}
	}, Qt::QueuedConnection);
}
//----------------------------------------------------------------------------
void RetroAchievements::startRequest(const QByteArray &url, const QByteArray &postData,
	const QByteArray &contentType, rc_client_server_callback_t callback, void *callbackData)
{
	QNetworkRequest req{ QUrl::fromEncoded(url) };
	QNetworkReply *reply;

	req.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
	req.setTransferTimeout(30000);
#endif

	if (postData.isNull())
	{
		reply = netMgr->get(req);
	}
	else
	{
		req.setHeader(QNetworkRequest::ContentTypeHeader,
			contentType.isEmpty() ? QByteArray("application/x-www-form-urlencoded") : contentType);
		reply = netMgr->post(req, postData);
	}

	connect(reply, &QNetworkReply::finished, this, [this, reply, callback, callbackData]()
	{
		const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const QByteArray body = reply->readAll();
		const QByteArray error = reply->errorString().toUtf8();
		rc_api_server_response_t response;

		memset(&response, 0, sizeof(response));

		if (status == 0)
		{
			// No HTTP response at all (timeout, no connection, ...). Let rc_client retry.
			response.body = error.constData();
			response.body_length = static_cast<size_t>(error.size());
			response.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
		}
		else
		{
			response.body = body.constData();
			response.body_length = static_cast<size_t>(body.size());
			response.http_status_code = status;
		}
		reply->deleteLater();

		FCEU_WRAPPER_SCOPED_LOCK();

		callback(&response, callbackData);

		requestAnswered();
	});
}
//----------------------------------------------------------------------------
uint32_t RC_CCONV RetroAchievements::readMemory(uint32_t address, uint8_t *buffer, uint32_t numBytes, rc_client_t *)
{
	// Always called with the emulator lock held, inside the frame hook or a load/login callback.
	if ((GameInfo == nullptr) || (RAM == nullptr))
	{
		return 0;
	}

	for (uint32_t i = 0; i < numBytes; i++)
	{
		const uint32_t addr = address + i;

		if (addr < 0x2000)
		{
			buffer[i] = RAM[addr & 0x7FF];
		}
		else if ((addr >= 0x6000) && (addr <= 0xFFFF))
		{
			// Debugger style read, safe from mapper side effects.
			buffer[i] = static_cast<uint8_t>(FCEU_CheatGetByte(addr));
		}
		else
		{
			// PPU/APU registers and mapper registers can not be read without side effects.
			return 0;
		}
	}
	return numBytes;
}
//----------------------------------------------------------------------------
void RC_CCONV RetroAchievements::logMessage(const char *message, const rc_client_t *)
{
	FCEU_printf("RetroAchievements: %s\n", message);
}
//----------------------------------------------------------------------------
//----------------------------------------------------------------------------
static QString shortText(const char *text)
{
	QString s = QString::fromUtf8(text ? text : "");

	if (s.size() > 32)
	{
		s = s.left(29) + "...";
	}
	return s;
}
//----------------------------------------------------------------------------
RaGameSummary RetroAchievements::getGameSummary(void)
{
	RaGameSummary summary;

	FCEU_WRAPPER_SCOPED_LOCK();

	if ((client == nullptr) || !gameActive)
	{
		summary.unrecognized = (client != nullptr) && gameUnknown;
		return summary;
	}
	const rc_client_game_t *game = rc_client_get_game_info(client);
	rc_client_user_game_summary_t stats;
	char presence[256];

	rc_client_get_user_game_summary(client, &stats);

	summary.loaded = true;
	summary.gameId = game->id;
	summary.title = QString::fromUtf8(game->title);
	summary.badgeUrl = QString::fromUtf8(game->badge_url ? game->badge_url : "");
	summary.numAchievements = stats.num_core_achievements;
	summary.numUnlocked = stats.num_unlocked_achievements;
	summary.pointsTotal = stats.points_core;
	summary.pointsUnlocked = stats.points_unlocked;

	if (rc_client_has_rich_presence(client))
	{
		presence[0] = 0;
		rc_client_get_rich_presence_message(client, presence, sizeof(presence));
		summary.richPresence = QString::fromUtf8(presence);
	}
	return summary;
}
//----------------------------------------------------------------------------
QList<RaAchievementBucket> RetroAchievements::getAchievements(void)
{
	QList<RaAchievementBucket> result;

	FCEU_WRAPPER_SCOPED_LOCK();

	if ((client == nullptr) || !gameActive)
	{
		return result;
	}
	rc_client_achievement_list_t *list = rc_client_create_achievement_list(client,
		RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);

	if (list == nullptr)
	{
		return result;
	}
	for (uint32_t b = 0; b < list->num_buckets; b++)
	{
		const rc_client_achievement_bucket_t &src = list->buckets[b];
		RaAchievementBucket bucket;

		if (src.num_achievements == 0)
		{
			continue;
		}
		bucket.label = QString::fromUtf8(src.label ? src.label : "");

		for (uint32_t a = 0; a < src.num_achievements; a++)
		{
			const rc_client_achievement_t *ach = src.achievements[a];
			RaAchievementInfo info;
			const bool unlocked = (ach->state == RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED);
			const char *url = unlocked ? ach->badge_url : ach->badge_locked_url;

			info.id = ach->id;
			info.title = QString::fromUtf8(ach->title ? ach->title : "");
			info.description = QString::fromUtf8(ach->description ? ach->description : "");
			info.badgeUrl = QString::fromUtf8(url ? url : "");
			info.measuredProgress = QString::fromUtf8(ach->measured_progress);
			info.points = ach->points;
			info.unlocked = unlocked;

			bucket.achievements.append(info);
		}
		result.append(bucket);
	}
	rc_client_destroy_achievement_list(list);

	return result;
}
//----------------------------------------------------------------------------
QList<RaLeaderboardInfo> RetroAchievements::getLeaderboards(void)
{
	QList<RaLeaderboardInfo> result;

	FCEU_WRAPPER_SCOPED_LOCK();

	if ((client == nullptr) || !gameActive || !rc_client_has_leaderboards(client))
	{
		return result;
	}
	rc_client_leaderboard_list_t *list = rc_client_create_leaderboard_list(client, RC_CLIENT_LEADERBOARD_LIST_GROUPING_NONE);

	if (list == nullptr)
	{
		return result;
	}
	for (uint32_t b = 0; b < list->num_buckets; b++)
	{
		const rc_client_leaderboard_bucket_t &bucket = list->buckets[b];

		for (uint32_t i = 0; i < bucket.num_leaderboards; i++)
		{
			const rc_client_leaderboard_t *src = bucket.leaderboards[i];
			RaLeaderboardInfo info;

			if (src->state == RC_CLIENT_LEADERBOARD_STATE_DISABLED)
			{
				continue;
			}
			info.id = src->id;
			info.title = QString::fromUtf8(src->title ? src->title : "");
			info.description = QString::fromUtf8(src->description ? src->description : "");
			info.lowerIsBetter = (src->lower_is_better != 0);
			info.state = src->state;
			info.lastResult = lastResults.value(src->id);
			info.bestResult = bestResults.value(src->id);

			result.append(info);
		}
	}
	rc_client_destroy_leaderboard_list(list);

	return result;
}
//----------------------------------------------------------------------------
void RC_CCONV RetroAchievements::leaderboardEntriesCallback(int result, const char *, rc_client_leaderboard_entry_list_t *list,
	rc_client_t *, void *userdata)
{
	LeaderboardFetch *fetch = static_cast<LeaderboardFetch*>(userdata);
	QList<RaLeaderboardEntry> entries;

	if ((result == RC_OK) && (list != nullptr))
	{
		for (uint32_t i = 0; i < list->num_entries; i++)
		{
			const rc_client_leaderboard_entry_t &src = list->entries[i];
			RaLeaderboardEntry entry;
			char avatarUrl[256];

			entry.rank = src.rank;
			entry.user = QString::fromUtf8(src.user ? src.user : "");

			if (rc_client_leaderboard_entry_get_user_image_url(&src, avatarUrl, sizeof(avatarUrl)) == RC_OK)
			{
				entry.avatarUrl = QString::fromUtf8(avatarUrl);
			}
			entry.score = QString::fromUtf8(src.display);
			entry.submitted = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(src.submitted));

			entries.append(entry);
		}
	}
	if (list != nullptr)
	{
		rc_client_destroy_leaderboard_entry_list(list);
	}
	fetch->service->leaderboardFetches.erase(fetch);

	emit fetch->service->leaderboardEntriesReady(fetch->id, fetch->aroundUser, fetch->count, entries);

	delete fetch;
}
//----------------------------------------------------------------------------
unsigned int RetroAchievements::projectRank(const QList<RaLeaderboardEntry> &entries, const QString &score,
	bool lowerIsBetter, int &position)
{
	double value = 0.0;
	unsigned int better = 0;

	position = 0;

	if (!parseBoardValue(score, value))
	{
		return 0;
	}
	for (const RaLeaderboardEntry &entry : entries)
	{
		double other = 0.0;

		if (!parseBoardValue(entry.score, other))
		{
			return 0;
		}
		// A tie ranks the same, but the earlier submission is listed first.
		if (lowerIsBetter ? (other <= value) : (other >= value))
		{
			position++;

			if (other != value)
			{
				better++;
			}
		}
	}
	return better + 1;
}
//----------------------------------------------------------------------------
void RetroAchievements::fetchLeaderboardEntries(uint32_t leaderboardId, bool aroundUser, uint32_t count)
{
	FCEU_WRAPPER_SCOPED_LOCK();

	if ((client == nullptr) || !gameActive)
	{
		emit leaderboardEntriesReady(leaderboardId, aroundUser, count, QList<RaLeaderboardEntry>());
		return;
	}
	LeaderboardFetch *fetch = new LeaderboardFetch{ this, leaderboardId, aroundUser, count };

	// Registered first, because rc_client can call back before the function returns.
	leaderboardFetches.insert(fetch);

	if (aroundUser)
	{
		rc_client_begin_fetch_leaderboard_entries_around_user(client, leaderboardId, count,
			&RetroAchievements::leaderboardEntriesCallback, fetch);
	}
	else
	{
		rc_client_begin_fetch_leaderboard_entries(client, leaderboardId, 1, count,
			&RetroAchievements::leaderboardEntriesCallback, fetch);
	}
}
//----------------------------------------------------------------------------
void RC_CCONV RetroAchievements::eventHandler(const rc_client_event_t *event, rc_client_t *client)
{
	RetroAchievements *self = static_cast<RetroAchievements*>(rc_client_get_userdata(client));

	switch (event->type)
	{
		case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
		{
			const rc_client_achievement_t *ach = event->achievement;

			FCEU_printf("RetroAchievements: unlocked '%s' (%u points): %s\n",
				ach->title, ach->points, ach->description);

			emit self->achievementUnlocked(QString::fromUtf8(ach->title), QString::fromUtf8(ach->description),
				ach->points, QString::fromUtf8(ach->badge_url ? ach->badge_url : ""),
				self->achievementNotificationGeneration);
		}
		break;
		case RC_CLIENT_EVENT_GAME_COMPLETED:
		{
			const rc_client_game_t *game = rc_client_get_game_info(client);

			FCEU_printf("RetroAchievements: all achievements for '%s' have been earned.\n", game->title);

			emit self->gameCompleted(QString::fromUtf8(game->title), self->achievementNotificationGeneration);
		}
		break;
		case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_SHOW:
			self->indicators->showChallenge(event->achievement->id, shortText(event->achievement->title));
		break;
		case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_HIDE:
			self->indicators->hideChallenge(event->achievement->id);
		break;
		case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW:
		case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_UPDATE:
			self->indicators->showProgress(QString("%1: %2")
				.arg(shortText(event->achievement->title), QString::fromUtf8(event->achievement->measured_progress)));
		break;
		case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_HIDE:
			self->indicators->hideProgress();
		break;
		case RC_CLIENT_EVENT_LEADERBOARD_TRACKER_SHOW:
		case RC_CLIENT_EVENT_LEADERBOARD_TRACKER_UPDATE:
			self->indicators->showTracker(event->leaderboard_tracker->id,
				QString::fromUtf8(event->leaderboard_tracker->display));
		break;
		case RC_CLIENT_EVENT_LEADERBOARD_TRACKER_HIDE:
			self->indicators->hideTracker(event->leaderboard_tracker->id);
		break;
		case RC_CLIENT_EVENT_LEADERBOARD_STARTED:
			FCEU_printf("RetroAchievements: leaderboard attempt started: %s\n", event->leaderboard->title);

			if (self->showLeaderboardNotifications)
			{
				emit self->leaderboardNotification(tr("Leaderboard Attempt Started"),
					QString::fromUtf8(event->leaderboard->title), self->leaderboardNotificationGeneration);
			}
			emit self->leaderboardStateChanged();
		break;
		case RC_CLIENT_EVENT_LEADERBOARD_FAILED:
			FCEU_printf("RetroAchievements: leaderboard attempt failed: %s\n", event->leaderboard->title);

			if (self->showLeaderboardNotifications)
			{
				emit self->leaderboardNotification(tr("Leaderboard Attempt Failed"),
					QString::fromUtf8(event->leaderboard->title), self->leaderboardNotificationGeneration);
			}
			emit self->leaderboardStateChanged();
		break;
		case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
			FCEU_printf("RetroAchievements: leaderboard score submitted: %s\n", event->leaderboard->title);

			{
				// Remembered locally, so the result can be shown even if the server does not list it.
				const uint32_t id = event->leaderboard->id;
				const QString result = QString::fromUtf8(event->leaderboard->tracker_value);
				const rc_client_game_t *game = rc_client_get_game_info(client);
				std::unique_ptr<QSettings> results = openResultsSettings();

				results->beginGroup(gameGroupPrefix + QString::number(game ? game->id : 0));
				results->setValue("name", QString::fromUtf8(game && game->title ? game->title : ""));

				self->lastResults.insert(id, result);
				results->setValue(QString("%1/name").arg(id), QString::fromUtf8(event->leaderboard->title));
				results->setValue(QString("%1/last").arg(id), result);

				if (isNewBest(self->bestResults.value(id), result, event->leaderboard->lower_is_better != 0))
				{
					self->bestResults.insert(id, result);
					results->setValue(QString("%1/best").arg(id), result);
				}
			}
			emit self->leaderboardStateChanged();
		break;
		case RC_CLIENT_EVENT_LEADERBOARD_SCOREBOARD:
		{
			const rc_client_leaderboard_scoreboard_t *board = event->leaderboard_scoreboard;

			if (self->showLeaderboardNotifications)
			{
				const rc_client_leaderboard_t *info = rc_client_get_leaderboard_info(client, board->leaderboard_id);

				emit self->leaderboardNotification(tr("Leaderboard Score Submitted"),
					tr("%1\nScore: %2, rank %3 of %4")
						.arg(info ? QString::fromUtf8(info->title) : QString())
						.arg(QString::fromUtf8(board->submitted_score)).arg(board->new_rank).arg(board->num_entries),
					self->leaderboardNotificationGeneration);
			}

			emit self->leaderboardSubmitted(board->leaderboard_id);
		}
		break;
		case RC_CLIENT_EVENT_SERVER_ERROR:
			FCEU_printf("RetroAchievements: server error in %s: %s\n",
				event->server_error->api, event->server_error->error_message);

			emit self->notification(tr("RetroAchievements Server Error"),
				QString::fromUtf8(event->server_error->error_message), QString());
		break;
		case RC_CLIENT_EVENT_DISCONNECTED:
			FCEU_printf("RetroAchievements: unable to reach the server, unlocks are pending.\n");

			emit self->notification(tr("RetroAchievements Disconnected"),
				tr("Unable to reach the server. Unlocks are kept and will be sent when it is back."), QString());
		break;
		case RC_CLIENT_EVENT_RECONNECTED:
			FCEU_printf("RetroAchievements: reconnected, pending unlocks were submitted.\n");

			emit self->notification(tr("RetroAchievements Reconnected"),
				tr("Pending unlocks were submitted."), QString());
		break;
		default:
		break;
	}
}
//----------------------------------------------------------------------------
// Entry points used by the emulator core. See driver.h.
//----------------------------------------------------------------------------
bool FCEUD_RetroAchievementsIsHardcore(void)
{
	const RetroAchievements *ra = RetroAchievements::instance();

	return (ra != nullptr) && ra->isHardcore();
}
//----------------------------------------------------------------------------
void FCEUD_RetroAchievementsGameLoaded(void)
{
	RetroAchievements *ra = RetroAchievements::instance();

	if (ra != nullptr)
	{
		ra->gameLoaded();
	}
}
//----------------------------------------------------------------------------
void FCEUD_RetroAchievementsGameClosed(void)
{
	RetroAchievements *ra = RetroAchievements::instance();

	if (ra != nullptr)
	{
		ra->gameClosed();
	}
}
//----------------------------------------------------------------------------
void FCEUD_RetroAchievementsFrame(void)
{
	RetroAchievements *ra = RetroAchievements::instance();

	if (ra != nullptr)
	{
		ra->frame();
	}
}
//----------------------------------------------------------------------------
void FCEUD_RetroAchievementsReset(void)
{
	RetroAchievements *ra = RetroAchievements::instance();

	if (ra != nullptr)
	{
		ra->reset();
	}
}
//----------------------------------------------------------------------------
bool FCEUD_RetroAchievementsSerialize(std::vector<uint8> &data)
{
	RetroAchievements *ra = RetroAchievements::instance();

	return (ra != nullptr) && ra->serializeProgress(data);
}
//----------------------------------------------------------------------------
void FCEUD_RetroAchievementsDeserialize(const uint8 *data, size_t size)
{
	RetroAchievements *ra = RetroAchievements::instance();

	if (ra != nullptr)
	{
		ra->deserializeProgress(data, size);
	}
}
//----------------------------------------------------------------------------

#endif // FCEUX_HAS_RETRO_ACHIEVEMENTS
