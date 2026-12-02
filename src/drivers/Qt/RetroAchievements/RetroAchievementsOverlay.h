// RetroAchievementsOverlay.h
//
// Challenge, progress and leaderboard tracker indicators, drawn on the shared video overlay.
// The overlay items can be changed from any thread, so these are called straight from the
// rc_client event handler on the emulator thread. The service serializes these calls with
// the emulator lock.
#pragma once

#ifdef FCEUX_HAS_RETRO_ACHIEVEMENTS

#include <cstdint>
#include <map>

#include <QString>

#include "Qt/ConsoleTextOverlay.h"

class RaOverlayIndicators
{
	public:
		explicit RaOverlayIndicators(bool showTrackers = true, bool showChallenges = true,
			bool showProgress = true);
		~RaOverlayIndicators(void);

		void showChallenge(uint32_t achievementId, const QString &title);
		void hideChallenge(uint32_t achievementId);
		void setChallengesVisible(bool visible);

		void showProgress(const QString &text);
		void hideProgress(void);
		void setProgressVisible(bool visible);

		void showTracker(uint32_t leaderboardId, const QString &display);
		void hideTracker(uint32_t leaderboardId);
		void setTrackersVisible(bool visible);

		// Removes everything, for when the game is closed.
		void clear(void);

	private:
		ConsoleTextOverlay::Handle createItem(ConsoleTextOverlay::Anchor anchor, const QColor &color);

		std::map<uint32_t, ConsoleTextOverlay::Handle> challenges;
		std::map<uint32_t, ConsoleTextOverlay::Handle> trackers;
		bool trackersVisible;
		bool challengesVisible;
		bool progressVisible;
		bool progressActive;
		ConsoleTextOverlay::Handle progressItem;
};

#endif // FCEUX_HAS_RETRO_ACHIEVEMENTS
