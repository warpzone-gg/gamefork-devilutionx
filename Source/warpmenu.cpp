#include "warpmenu.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "controls/controller.h"
#include "controls/controller_buttons.h"
#include "diablo.h"
#include "engine/assets.hpp"
#include "engine/render/primitive_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/surface.hpp"
#include "game_mode.hpp"
#include "gamemenu.h"
#include "gmenu.h"
#include "levels/gendung_defs.hpp"
#include "localcoop.hpp"
#include "multi.h"
#include "options.h"
#include "pfile.h"
#include "player.h"
#include "utils/format.hpp"
#include "utils/language.h"
#include "utils/log.hpp"
#include "utils/sdl_compat.h"
#include "utils/str_cat.hpp"
#include "warpzone/wzbase.hpp"
#include "warpzone/wzui.hpp"

namespace devilution {

namespace {

// ---- warp start -----------------------------------------------------------

std::vector<std::string> WarpAccounts;
std::optional<wz::WarpState> StartState;
bool QuickStartPending = false;
bool QuickStartActive = false;
int NextDifficulty = DIFF_NORMAL;
bool NextHellfire = false;

std::string_view DifficultyName(int difficulty)
{
	switch (difficulty) {
	case DIFF_NIGHTMARE: return _("Nightmare");
	case DIFF_HELL: return _("Hell");
	default: return _("Normal");
	}
}

// ---- the menu -----------------------------------------------------------------

enum class Page : uint8_t { Main,
	Mode,
	Players,
	Switch };

struct Menu {
	bool open = false;
	std::string reason;
	Page page = Page::Main;
	int selected = 0;
	uint32_t holdStart = 0;
	std::string message;
	bool loadingGames = false;
	std::vector<wz::SwitchableGame> games;
	std::string switchTo;
};
Menu State;

void Close()
{
	DiscardPrimaryAccountChoice();
	State.open = false;
	State.reason.clear();
	State.page = Page::Main;
	State.holdStart = 0;
	State.message.clear();
}

std::string AccountLabel(const std::string &id)
{
	if (id.empty())
		return std::string(_("no account"));
	const std::string name = wz::AccountName(id);
	if (!name.empty())
		return name;
	return id == "primary" ? std::string(_("this device")) : id;
}

void QuitToMenu()
{
	Close();
	if (!BeginLeaveGame(false))
		LeaveGameNow(false);
}

void OpenSwitchList()
{
	State.page = Page::Switch;
	State.selected = 0;
	State.message.clear();
	if (State.loadingGames)
		return;
	State.loadingGames = true;
	State.games.clear();
	// Scanning for every game's files takes a moment: off the frame loop.
	auto games = std::make_shared<std::vector<wz::SwitchableGame>>();
	wz::RunInBackground([games]() {
		*games = wz::SwitchableGamesBlocking();
		return std::string(); },
	    [games](const std::string &) {
		    State.loadingGames = false;
		    State.games = *games;
	    });
}

void PickSwitch()
{
	if (State.selected < 0 || State.selected >= static_cast<int>(State.games.size()))
		return;
	State.switchTo = State.games[State.selected].id;
	Close();
	if (!BeginLeaveGame(true, true))
		WarpSwitchAfterUploads();
}

void Activate(std::string_view action)
{
	if (action == "resume") {
		Close();
	} else if (action == "change_mode") {
		State.page = Page::Mode;
		State.selected = 0;
	} else if (action == "switch_game") {
		if (wz::Linked())
			OpenSwitchList();
	} else if (action == "players") {
		State.page = Page::Players;
		State.selected = 0;
	} else if (action == "options") {
		Close();
		gamemenu_on();
	}
}

int SeatCount()
{
	return static_cast<int>(LocalSeatViews().size());
}

void PageMove(int dx, int dy)
{
	switch (State.page) {
	case Page::Mode: {
		const int items = HaveHellfire() ? 2 : 1;
		if (dy != 0)
			State.selected = (State.selected + dy + items) % items;
		if (dx != 0 && State.selected == 0)
			NextDifficulty = (NextDifficulty + dx + 3) % 3;
		if (dx != 0 && State.selected == 1)
			NextHellfire = !NextHellfire;
		if (dx != 0 && MyPlayer != nullptr) {
			// Stored for the next warp start of these players.
			std::vector<std::string> accounts;
			std::vector<std::string> heroes;
			for (const LocalSeatView &seat : LocalSeatViews()) {
				if (!seat.account.empty()) {
					accounts.push_back(seat.account);
					heroes.push_back(seat.hero);
				}
			}
			wz::WarpState state;
			state.hellfire = NextHellfire;
			state.difficulty = NextDifficulty;
			state.heroes = heroes;
			wz::SaveWarpState(accounts, state);
		}
		break;
	}
	case Page::Players: {
		const int count = SeatCount();
		if (dy != 0 && count > 0)
			State.selected = (State.selected + dy + count) % count;
		if (dx != 0) {
			const std::vector<LocalSeatView> seats = LocalSeatViews();
			if (State.selected < static_cast<int>(seats.size()))
				CycleLocalSeatAccount(seats[State.selected].seat, dx);
		}
		break;
	}
	case Page::Switch: {
		const int count = static_cast<int>(State.games.size());
		if (dy != 0 && count > 0)
			State.selected = (State.selected + dy + count) % count;
		break;
	}
	default: break;
	}
}

void RemoveSelectedSeat()
{
	const std::vector<LocalSeatView> seats = LocalSeatViews();
	if (State.selected <= 0 || State.selected >= static_cast<int>(seats.size()))
		return;
	RemoveLocalSeat(seats[State.selected].seat);
	State.selected = std::min(State.selected, SeatCount() - 1);
}

// A button or key, by its glyph name: the same layout in every Warpzone game.
void Press(std::string_view glyph)
{
	if (State.page != Page::Main) {
		if (glyph == "south" || glyph == "key:enter") {
			if (State.page == Page::Switch)
				PickSwitch();
			else if (State.page == Page::Players && ConfirmPrimaryAccountSwitch())
				QuitToMenu(); // saved to the old account, then its heroes and options
			else
				State.page = Page::Main;
		} else if (glyph == "east" || glyph == "key:esc" || glyph == "menu") {
			DiscardPrimaryAccountChoice();
			State.page = Page::Main;
		} else if ((glyph == "west" || glyph == "key:R") && State.page == Page::Players) {
			RemoveSelectedSeat();
		}
		return;
	}
	if (glyph == "menu" || glyph == "key:enter") {
		Close();
		return;
	}
	if (glyph == "view" || glyph == "key:O") {
		Activate("options");
		return;
	}
	for (const wz::MenuBinding &binding : wz::WarpMenuBindings()) {
		if (binding.button != glyph && binding.key != glyph)
			continue;
		if (binding.hold) {
			if (State.holdStart == 0)
				State.holdStart = SDL_GetTicks();
			return;
		}
		Activate(binding.action);
		return;
	}
}

void Release(std::string_view glyph)
{
	for (const wz::MenuBinding &binding : wz::WarpMenuBindings()) {
		if (binding.hold && (binding.button == glyph || binding.key == glyph))
			State.holdStart = 0;
	}
}

std::string_view ButtonGlyph(ControllerButton button)
{
	switch (button) {
	case ControllerButton_BUTTON_A: return "south";
	case ControllerButton_BUTTON_B: return "east";
	case ControllerButton_BUTTON_X: return "west";
	case ControllerButton_BUTTON_Y: return "north";
	case ControllerButton_BUTTON_START: return "menu";
	case ControllerButton_BUTTON_BACK: return "view";
	case ControllerButton_BUTTON_RIGHTSHOULDER: return "rb";
	case ControllerButton_BUTTON_LEFTSHOULDER: return "lb";
	default: return {};
	}
}

std::string KeyGlyph(SDL_Keycode key)
{
	switch (key) {
	case SDLK_ESCAPE: return "key:esc";
	case SDLK_RETURN:
	case SDLK_KP_ENTER: return "key:enter";
	case SDLK_m: return "key:M";
	case SDLK_g: return "key:G";
	case SDLK_p: return "key:P";
	case SDLK_q: return "key:Q";
	case SDLK_o: return "key:O";
	case SDLK_r: return "key:R";
	default: return {};
	}
}

} // namespace

// ---- warp start ----------------------------------------------------------------

void PrepareWarpStart()
{
	if (!wz::WarpMode())
		return;
	WarpAccounts = wz::LaunchPlayers();
	if (WarpAccounts.empty())
		WarpAccounts.push_back(wz::PrimarySeatAccount());
	StartState = wz::LoadWarpState(WarpAccounts);
	if (StartState) {
		NextDifficulty = StartState->difficulty;
		NextHellfire = StartState->hellfire;
	}
	QuickStartPending = true;
	LogInfo("Warp start: {} player(s), {}", WarpAccounts.size(), StartState ? "resuming their last game" : "no earlier game");
}

bool WarpDecidesEdition(bool *hellfire)
{
	if (!StartState)
		return false;
	*hellfire = StartState->hellfire && HaveHellfire();
	return true;
}

bool TakeWarpQuickStart()
{
	if (!QuickStartPending)
		return false;
	QuickStartPending = false;
	QuickStartActive = true;
	NextHellfire = gbIsHellfire;
	std::vector<std::string> heroes;
	if (StartState)
		heroes = StartState->heroes;
	SetWarpSeats(WarpAccounts, heroes);
	return true;
}

bool IsWarpQuickStartActive()
{
	return QuickStartActive;
}

void EndWarpQuickStart()
{
	QuickStartActive = false;
}

std::optional<uint32_t> WarpHeroSlot()
{
	const std::string account = WarpAccounts.empty() ? wz::PrimarySeatAccount() : WarpAccounts.front();
	std::string hero = StartState && !StartState->heroes.empty() ? StartState->heroes.front() : std::string();
	if (hero.empty())
		hero = wz::AccountHero(account);
	if (hero.empty())
		return std::nullopt;
	const auto find = [&hero]() -> std::optional<uint32_t> {
		for (uint32_t saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
			char name[PlayerNameLength];
			HeroClass heroClass;
			uint8_t level;
			if (pfile_read_hero_summary(saveNum, name, heroClass, level) && hero == name)
				return saveNum;
		}
		return std::nullopt;
	};
	if (std::optional<uint32_t> slot = find(); slot)
		return slot;
	// Played on another machine: fetch it from the account (a short wait at start).
	for (const wz::CloudHero &cloud : wz::CloudHeroes(account)) {
		if (cloud.heroName != hero)
			continue;
		for (uint32_t saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
			if (OpenSaveArchive(saveNum))
				continue;
			std::string error;
			if (wz::DownloadHeroBlocking(account, cloud.blob, pfile_save_path(saveNum), &error))
				return find();
			LogError("Warp start: {} could not be downloaded: {}", hero, error);
			break;
		}
	}
	return std::nullopt;
}

int WarpNextDifficulty()
{
	return NextDifficulty;
}

// ---- the menu ---------------------------------------------------------------------

void OpenWarpMenu(std::string reason)
{
	if (State.open) {
		if (!reason.empty())
			State.reason = std::move(reason);
		return;
	}
	State = {};
	State.open = true;
	State.reason = std::move(reason);
	if (gmenu_is_active())
		gamemenu_off();
}

void OpenWarpPlayersPage()
{
	OpenWarpMenu({});
	State.page = Page::Players;
	State.selected = 0;
}

void CloseWarpMenu()
{
	Close();
	State.switchTo.clear();
}

bool IsWarpMenuOpen()
{
	return State.open;
}

bool IsGamePausedByWarpzone()
{
	return State.open || IsLeavingForUploads();
}

bool HandleWarpMenuEvent(const SDL_Event &event)
{
	if (!State.open)
		return false;
	switch (event.type) {
	case SDL_EVENT_KEY_DOWN: {
		const SDL_Keycode key = SDLC_EventKey(event);
		if (key == SDLK_UP || key == SDLK_DOWN)
			PageMove(0, key == SDLK_UP ? -1 : 1);
		else if (key == SDLK_LEFT || key == SDLK_RIGHT)
			PageMove(key == SDLK_LEFT ? -1 : 1, 0);
		else if (const std::string glyph = KeyGlyph(key); !glyph.empty())
			Press(glyph);
		return true;
	}
	case SDL_EVENT_KEY_UP: {
		if (const std::string glyph = KeyGlyph(SDLC_EventKey(event)); !glyph.empty())
			Release(glyph);
		return true;
	}
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP:
	case SDL_EVENT_MOUSE_MOTION:
		return true;
	default: break;
	}
	const SDL_JoystickID device = ControllerEventDevice(event);
	for (const ControllerButtonEvent ctrlEvent : ToControllerButtonEvents(event)) {
		if (ctrlEvent.button == ControllerButton_NONE || ctrlEvent.button == ControllerButton_IGNORE)
			continue;
		if (ctrlEvent.up) {
			Release(ButtonGlyph(ctrlEvent.button));
			continue;
		}
		// A controller that plays no seat takes one whose pad is gone.
		if (ctrlEvent.button == ControllerButton_BUTTON_START && ClaimWaitingSeat(device)) {
			State.reason.clear();
			continue;
		}
		switch (ctrlEvent.button) {
		case ControllerButton_BUTTON_DPAD_UP: PageMove(0, -1); break;
		case ControllerButton_BUTTON_DPAD_DOWN: PageMove(0, 1); break;
		case ControllerButton_BUTTON_DPAD_LEFT: PageMove(-1, 0); break;
		case ControllerButton_BUTTON_DPAD_RIGHT: PageMove(1, 0); break;
		default:
			if (const std::string_view glyph = ButtonGlyph(ctrlEvent.button); !glyph.empty())
				Press(glyph);
			break;
		}
	}
	return true;
}

void WarpSwitchAfterUploads()
{
	const std::string to = State.switchTo;
	State.switchTo.clear();
	if (to.empty())
		return;
	// Give uploads the players agreed to a moment to finish before the hand-off.
	wz::FinishBackground(5000);
	std::string error;
	if (!wz::SwitchGame(to, LocalSwitchPlayers(), &error)) {
		OpenWarpMenu({});
		State.message = FormatRuntime(_("Could not switch: {:s}"), error);
		return;
	}
	LogInfo("Warp: switching to {}", to);
	LeaveGameNow(true);
}

void DrawWarpMenu(const Surface &out)
{
	if (!State.open)
		return;
	if (State.holdStart != 0 && SDL_GetTicks() - State.holdStart >= wz::WarpMenuHoldMs()) {
		QuitToMenu();
		return;
	}
	constexpr int LineHeight = 18;
	const int width = std::min(out.w() - 16, 620);
	const int x = (out.w() - width) / 2;
	const std::vector<LocalSeatView> seats = LocalSeatViews();
	const int tileLines = 5;
	const int height = LineHeight * (6 + tileLines) + 16;
	const int y0 = std::max(4, (out.h() - 128 - height) / 2);
	DrawHalfTransparentRectTo(out, x, y0, width, height);
	DrawHalfTransparentRectTo(out, x, y0, width, height);
	int y = y0 + 6;
	const auto line = [&](std::string_view text, UiFlags color, int lx = -1, int lw = -1) {
		DrawString(out, text, { { lx < 0 ? x : lx, y }, { lw < 0 ? width : lw, LineHeight } },
		    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | color });
	};
	// The game-mode summary on top; (Y) changes it.
	const std::string summary = FormatRuntime(_("{:s} - local co-op, {:d} of 4 players - {:s}"),
	    gbIsHellfire ? std::string_view("Hellfire") : std::string_view("Diablo"), static_cast<int>(seats.size()), DifficultyName(sgGameInitInfo.nDifficulty));
	line(summary, UiFlags::ColorWhitegold);
	y += LineHeight;
	if (!State.reason.empty())
		line(State.reason, UiFlags::ColorRed);
	else if (!State.message.empty())
		line(State.message, UiFlags::ColorRed);
	else
		line(wz::WarpMode() ? _("Warp menu") : _("Paused"), UiFlags::ColorWhite);
	y += LineHeight + 4;

	if (State.page == Page::Main || State.page == Page::Players) {
		// A tile per player: hero, account, controller.
		const int tiles = 4;
		const int tileW = (width - 8) / tiles;
		for (int i = 0; i < tiles; i++) {
			const int tx = x + 4 + i * tileW;
			const bool selected = State.page == Page::Players && i == State.selected;
			if (selected)
				DrawHalfTransparentRectTo(out, tx, y - 2, tileW - 4, LineHeight * tileLines + 4);
			const int ty = y;
			const auto tline = [&](int n, std::string_view text, UiFlags color) {
				DrawString(out, text, { { tx, ty + n * LineHeight }, { tileW - 4, LineHeight } },
				    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | color });
			};
			tline(0, selected ? StrCat("> P", i + 1, " <") : StrCat("P", i + 1), selected ? UiFlags::ColorGold : UiFlags::ColorWhitegold);
			if (i >= static_cast<int>(seats.size())) {
				tline(1, _("free"), UiFlags::ColorWhite);
				tline(2, _("Start joins"), UiFlags::ColorWhite);
				continue;
			}
			const LocalSeatView &seat = seats[i];
			tline(1, seat.hero, UiFlags::ColorGold);
			tline(2, seat.detail, UiFlags::ColorWhite);
			if (!seat.pendingAccount.empty())
				tline(3, StrCat("> ", AccountLabel(seat.pendingAccount)), UiFlags::ColorGold);
			else
				tline(3, AccountLabel(seat.account), UiFlags::ColorBlue);
			if (seat.waiting)
				tline(4, _("no pad: Start"), UiFlags::ColorRed);
			else if (seat.device == -1)
				tline(4, _("keyboard"), UiFlags::ColorWhite);
			else
				tline(4, _("controller"), UiFlags::ColorWhite);
		}
		y += LineHeight * tileLines + 8;
	} else if (State.page == Page::Mode) {
		const auto item = [&](int index, std::string text) {
			const bool selected = index == State.selected;
			line(selected ? StrCat("> ", text, " <") : text, selected ? UiFlags::ColorGold : UiFlags::ColorWhite);
			y += LineHeight;
		};
		item(0, FormatRuntime(_("Difficulty: < {:s} >"), DifficultyName(NextDifficulty)));
		if (HaveHellfire())
			item(1, FormatRuntime(_("Game: < {:s} >"), NextHellfire ? std::string_view("Hellfire") : std::string_view("Diablo")));
		line(_("Applies the next time these players warp in."), UiFlags::ColorWhite);
		y += LineHeight * (tileLines + 1 - (HaveHellfire() ? 2 : 1)) + 8;
	} else if (State.page == Page::Switch) {
		if (State.loadingGames) {
			line(_("Looking for games every player can play..."), UiFlags::ColorWhite);
		} else if (State.games.empty()) {
			line(_("No other Warpzone game is ready on this machine."), UiFlags::ColorWhite);
		} else {
			const int first = std::clamp(State.selected - 2, 0, std::max(0, static_cast<int>(State.games.size()) - tileLines));
			for (int i = first; i < std::min<int>(first + tileLines, State.games.size()); i++) {
				const wz::SwitchableGame &game = State.games[i];
				const std::string text = game.installed ? game.name : FormatRuntime(_("{:s} (installs first)"), game.name);
				const bool selected = i == State.selected;
				line(selected ? StrCat("> ", text, " <") : text, selected ? UiFlags::ColorGold : UiFlags::ColorWhite);
				y += LineHeight;
			}
			y -= LineHeight;
		}
		y = y0 + 6 + LineHeight * (2 + tileLines + 1) + 12;
	}

	std::vector<wz::Hint> hints;
	if (State.page == Page::Main) {
		for (const wz::MenuBinding &binding : wz::WarpMenuBindings()) {
			if (binding.action == "switch_game" && !wz::Linked())
				continue;
			std::string label = binding.label;
			if (binding.hold && State.holdStart != 0) {
				const uint32_t held = SDL_GetTicks() - State.holdStart;
				label = StrCat(label, " ", std::min<uint32_t>(100, held * 100 / std::max<uint32_t>(1, wz::WarpMenuHoldMs())), "%");
			} else if (binding.hold) {
				label = FormatRuntime(_("{:s} (hold)"), label);
			}
			hints.push_back({ binding.button, binding.key, label });
		}
		y += 4;
		wz::DrawHints(out, hints, { { x, y }, { width, LineHeight } }, wz::HintStyle::Auto);
		y += LineHeight + 2;
		wz::DrawHints(out, { { "view", "key:O", std::string(_("Game options")) } }, { { x, y }, { width, LineHeight } }, wz::HintStyle::Auto);
		return;
	}
	if (State.page == Page::Players) {
		hints = { { "dpad-leftright", "key:left", std::string(_("Account")) }, { "west", "key:R", std::string(_("Remove player")) }, { "east", "key:esc", std::string(_("Back")) } };
		if (!seats.empty() && !seats.front().pendingAccount.empty()) {
			// Player 1's account owns the heroes, stash and options of this machine's game.
			hints = { { "south", "key:enter", std::string(_("Switch account (saves, back to the main menu)")) }, { "east", "key:esc", std::string(_("Back")) } };
		}
	} else if (State.page == Page::Mode) {
		hints = { { "dpad-leftright", "key:left", std::string(_("Change")) }, { "east", "key:esc", std::string(_("Back")) } };
	} else {
		hints = { { "dpad-updown", "key:up", std::string(_("Choose")) }, { "south", "key:enter", std::string(_("Switch")) }, { "east", "key:esc", std::string(_("Back")) } };
	}
	y += 4;
	wz::DrawHints(out, hints, { { x, y }, { width, LineHeight } }, wz::HintStyle::Auto);
}

} // namespace devilution
