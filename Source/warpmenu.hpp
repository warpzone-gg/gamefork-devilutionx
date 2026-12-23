#pragma once

// Warp mode and the warp menu (Warpzone baseline, docs/warpzone-game.md §8),
// which is also the pause screen of resilient local play: when a controller
// disconnects the game pauses here, and any controller can take a seat,
// change its account or remove it.

#include <cstdint>
#include <optional>
#include <string>

#ifdef USE_SDL3
#include <SDL3/SDL_events.h>
#else
#include <SDL.h>
#ifdef USE_SDL1
#include "utils/sdl2_to_1_2_backports.h"
#endif
#endif

namespace devilution {

struct Surface;

// ---- warp start ----------------------------------------------------------

/** @brief Loads the warp state of the launch players (after options and archives). */
void PrepareWarpStart();
/** @brief Warp mode decides Diablo or Hellfire itself (no question at start). */
bool WarpDecidesEdition(bool *hellfire);
/** @brief Go straight into a game instead of the main menu (once, at start). */
bool TakeWarpQuickStart();
/** @brief The game being started is the warp start (no provider or game dialogs). */
bool IsWarpQuickStartActive();
/** @brief Pad 1's hero for the warp start, resolved in the multiplayer saves. */
std::optional<uint32_t> WarpHeroSlot();
void EndWarpQuickStart();
/** @brief Difficulty of the next warp start (the change-mode page sets it). */
int WarpNextDifficulty();

// ---- the warp menu / pause screen --------------------------------------------

void OpenWarpMenu(std::string reason);
/** @brief The pause screen on its players page (seats and accounts), from the game menu. */
void OpenWarpPlayersPage();
/** @brief The game ended: nothing of the menu stays for the next one. */
void CloseWarpMenu();
bool IsWarpMenuOpen();
/** @brief Nothing advances while the pause screen or end-of-game questions are up. */
bool IsGamePausedByWarpzone();
/** @brief Takes every key and controller event while the menu is open. */
bool HandleWarpMenuEvent(const SDL_Event &event);
void DrawWarpMenu(const Surface &out);
/** @brief The switch picked in the menu, once the uploads are answered. */
void WarpSwitchAfterUploads();
/** @brief Leave without asking again (the questions were answered). */
void LeaveGameNow(bool quit);

} // namespace devilution
