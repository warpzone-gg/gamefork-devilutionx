#pragma once

// Warpzone baseline (docs/warpzone-game.md of the platform) on top of libwarpzone:
// launch arguments and warp mode, common settings, input mode and glyph
// hints, accounts per seat, synced settings, warp state and hero saves.
// Built without libwarpzone (DEVILUTIONX_WARPZONE off) every call is a
// harmless no-op: one account ("primary"), no warp mode, nothing synced.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifdef USE_SDL3
#include <SDL3/SDL_events.h>
#else
#include <SDL.h>
#ifdef USE_SDL1
#include "utils/sdl2_to_1_2_backports.h"
#endif
#endif

namespace devilution::wz {

constexpr std::string_view GameId = "diablo-splitscreen";

/** @brief libwarpzone is linked into this build. */
bool Linked();

// ---- launch -------------------------------------------------------------

/**
 * @brief True for a `--warpzone-*` argument; *takesValue for those followed
 * by a value (players, handoff, join, code).
 */
bool IsLaunchArgument(std::string_view arg, bool *takesValue);
/** @brief Reads the launch arguments (call before the game's own parsing). */
void ReadLaunch(int argc, char **argv);
/** @brief Started in warp mode: straight into a game, START/ESC opens the warp menu. */
bool WarpMode();
/** @brief Local account ids in seat order from the launch, may be empty. */
const std::vector<std::string> &LaunchPlayers();
/** @brief The device string a hand-off gave a seat ("pad:<guid>#<n>", "keyboard"), or empty. */
std::string HandoffDevice(size_t seat);

// ---- common settings ----------------------------------------------------

/** @brief Display mode, vsync, volumes and language from the launcher's settings. */
void ApplyCommonSettings();
/** @brief SDL volume option value (VOLUME_MIN..VOLUME_MAX) for a linear gain. */
int VolumeFromGain(float gain);

// ---- input mode ---------------------------------------------------------

enum class Hints : uint8_t {
	None, // mouse: no hints
	Keys, // keyboard keycaps
	Pad,  // controller glyphs
};
void TrackInputEvent(const SDL_Event &event);
Hints CurrentHints();
/** @brief WZ_PAD_* family of the last used controller (0 Xbox). */
uint32_t CurrentPadFamily();
uint32_t PadFamilyOfDevice(SDL_JoystickID device);
/** @brief "pad:<sdl guid>#<index>" of a connected device, as the hand-off names pads. */
std::string DeviceString(SDL_JoystickID device);

// ---- accounts -----------------------------------------------------------

struct Account {
	std::string id;
	std::string name {}; // username, pending name, or a placeholder for the primary
	bool pending = false;
	bool conflict = false;
	int64_t lastUsed = 0;
};
/** @brief Every account on this machine, most recently used first. */
std::vector<Account> Accounts();
/** @brief Read the account list again (main thread; after a link code added one). */
void InvalidateAccounts();
std::string AccountName(std::string_view id);
/** @brief The account seat 0 (pad 1, keyboard) starts with: the launch's first player, else the machine's current player. */
std::string PrimarySeatAccount();

// ---- save data per account (Warpzone 0.3.24) ----------------------------------

/** @brief The account's save folder for this game (created, trailing separator); empty without libwarpzone or on error. */
std::string AccountSaveDir(std::string_view id);
/** @brief Seat 1 picked this account: the launcher and the next game follow it. */
void SetActiveAccount(std::string_view id);
/**
 * @brief Saves of a version before per-account folders (hero saves, stash and
 * diablo.ini in the shared folders): the first account that asks gets a copy,
 * once. The originals stay where they are.
 */
void AdoptLegacySaves(std::string_view id, const std::string &prefPath, const std::string &configPath);
/** @brief A new account (works offline); nullopt with an error text. */
std::optional<Account> CreateAccount(std::string_view name, std::string *error);
void TouchAccount(std::string_view id);
/** @brief The hero the account played last in this game, or empty. */
std::string AccountHero(std::string_view id);
void SetAccountHero(std::string_view id, std::string_view heroName);
/** @brief Names: 3-16 of A-Z a-z 0-9 _ - (the server's rule). */
bool IsValidAccountName(std::string_view name);

// ---- background work ----------------------------------------------------

/** @brief Run blocking library work off the frame loop; done runs on the main thread. */
void RunInBackground(std::function<std::string()> work, std::function<void(const std::string &)> done);
/** @brief Deliver finished background work; call once per frame. */
void PollBackground();
bool BackgroundBusy();
/** @brief Wait (bounded) for queued uploads before the process exits. */
void FinishBackground(uint32_t maxMs);

/** @brief Add the account of a link code (BLOCKS: run in background). JSON account or error text. */
std::optional<Account> LinkAccountBlocking(std::string_view code, std::string *error);
/** @brief Claim pending account names and fetch every seated account's sync data. */
void StartSessionSync(const std::vector<std::string> &accounts);

// ---- hero saves ----------------------------------------------------------

/** @brief Blob name of a hero save in the cloud, for this game data (spawn, Hellfire). */
std::string HeroBlobName(std::string_view heroName);
struct CloudHero {
	std::string blob;
	std::string title; // "Ada, level 12 Rogue"
	std::string state; // cloud, cloud_newer, local, synced, local_newer, conflict
	std::string heroName;
};
/** @brief The account's saves that are only, or newer, in the cloud. */
std::vector<CloudHero> CloudHeroes(std::string_view account);
/** @brief Download a cloud hero to a save file, keeping a backup of what it replaces. BLOCKS. */
bool DownloadHeroBlocking(std::string_view account, std::string_view blob, const std::string &savePath, std::string *error);
/** @brief Register a hero save with the account's sync store (local only). */
void RegisterHeroSave(std::string_view account, std::string_view heroName, const std::string &savePath, std::string_view title);
/** @brief "always" when the player chose to always upload, else "ask". */
bool AlwaysUpload(std::string_view account);
void SetAlwaysUpload(std::string_view account);
/** @brief Upload the hero saves registered for the account (background). */
void UploadHeroesInBackground(std::string_view account, std::vector<std::string> blobs);
/** @brief The registered save has changes the cloud does not have. */
bool HeroNeedsUpload(std::string_view account, std::string_view blob);

// ---- warp state ------------------------------------------------------------

struct WarpState {
	bool hellfire = false;
	int difficulty = 0;
	std::vector<std::string> heroes; // hero name per seat
};
/** @brief The warp state of this player set, from the first account that has one. */
std::optional<WarpState> LoadWarpState(const std::vector<std::string> &accounts);
void SaveWarpState(const std::vector<std::string> &accounts, const WarpState &state);

// ---- switching games -------------------------------------------------------

struct SwitchableGame {
	std::string id;
	std::string name;
	bool installed = false;
};
/** @brief Games every current player can play (scans: BLOCKS). */
std::vector<SwitchableGame> SwitchableGamesBlocking();
struct SwitchPlayer {
	std::string account;
	std::string device;
	int seat;
};
/** @brief Hand off to another game; true: it was started, exit now. */
bool SwitchGame(std::string_view to, const std::vector<SwitchPlayer> &players, std::string *error);

// ---- warp menu bindings ----------------------------------------------------

struct MenuBinding {
	std::string action; // resume, change_mode, switch_game, players, quit_to_menu
	std::string label;
	std::string button; // glyph name
	std::string key;    // glyph name
	bool hold = false;
};
const std::vector<MenuBinding> &WarpMenuBindings();
uint32_t WarpMenuHoldMs();

// ---- glyphs ---------------------------------------------------------------

/** @brief RGBA8 image of a glyph, cached; nullptr if unknown or not linked. */
struct GlyphImage {
	uint32_t width = 0;
	uint32_t height = 0;
	std::vector<uint8_t> rgba;
};
const GlyphImage *Glyph(std::string_view name, uint32_t height, uint32_t family);

} // namespace devilution::wz
