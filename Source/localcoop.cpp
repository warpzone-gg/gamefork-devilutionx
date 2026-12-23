#include "localcoop.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "utils/format.hpp"

#include "controls/axis_direction.h"
#include "controls/controller.h"
#include "controls/controller_buttons.h"
#ifndef USE_SDL1
#include "controls/devices/game_controller.h"
#endif
#include "control/control.hpp"
#include "controls/devices/joystick.h"
#include "cursor.h"
#include "diablo.h"
#include "engine/assets.hpp"
#include "engine/demomode.h"
#include "engine/point.hpp"
#include "engine/random.hpp"
#include "engine/render/clx_render.hpp"
#include "engine/render/primitive_render.hpp"
#include "engine/render/scrollrt.h"
#include "engine/render/text_render.hpp"
#include "engine/surface.hpp"
#include "effects.h"
#include "game_mode.hpp"
#include "gamemenu.h"
#include "inv.h"
#include "items.h"
#include "levels/dun_tile.hpp"
#include "levels/dun_tile_data.hpp"
#include "levels/gendung.h"
#include "levels/tile_properties.hpp"
#include "lighting.h"
#include "menu.h"
#include "minitext.h"
#include "monster.h"
#include "msg.h"
#include "multi.h"
#include "options.h"
#include "inv_iterators.hpp"
#include "panels/charpanel.hpp"
#include "panels/spell_book.hpp"
#include "pfile.h"
#include "player.h"
#include "plrmsg.h"
#include "spells.h"
#include "stores.h"
#include "tables/playerdat.hpp"
#include "tables/spelldat.h"
#include "tables/townerdat.hpp"
#include "towners.h"
#include "utils/endian_swap.hpp"
#include "utils/format_int.hpp"
#include "utils/language.h"
#include "utils/log.hpp"
#include "utils/sdl_compat.h"
#include "utils/str_cat.hpp"
#include "utils/ui_fwd.h"
#include "utils/utf8.hpp"
#include "warpmenu.hpp"
#include "warpzone/wzbase.hpp"
#include "warpzone/wzui.hpp"

namespace devilution {

namespace {

constexpr float StickDeadzone = 0.35F;

// The guest's panel (Back): its items, its character sheet and its spellbook;
// LB/RB turn the pages. A merchant's shop (A next to the merchant in town)
// takes the panel's place until it is left; LB/RB do not reach it.
enum class GuestPage : uint8_t {
	Items,
	Character,
	Spells,
	Shop,
};
constexpr int GuestPageCount = 3;

// What a guest's shop shows: the merchant's menu or one of its lists.
enum class ShopList : uint8_t {
	Menu,
	Buy,
	Premium,
	Sell,
	Repair,
	Recharge,
	Identify,
	// "Talk to ...": the quests this townsperson speaks about, and gossip.
	Talk,
};

// A spell or oil that works on one of the guest's own items: it went off (or the
// oil was used) and waits for A on an item in the guest's panel, as pad 1's item cursor.
enum class GuestItemTool : uint8_t {
	None,
	Identify,
	Repair,
	Recharge,
	Oil,
};

// Which item a pending purchase or service is for, so that A carries it out on
// that item even when another player's purchase moved the lists meanwhile.
struct ShopItemKey {
	int idx = -1;
	uint32_t seed = 0;
	uint16_t createInfo = 0;
	bool operator==(const ShopItemKey &) const = default;
};

struct Guest {
	uint8_t playerId;
	// -1 while the guest's pad is unplugged: the hero stays in the game,
	// standing, until Start on a free pad takes the seat back.
	SDL_JoystickID device;
	std::optional<uint32_t> saveNumber;
	// P2..P4 is seat 0..2. A seat is kept for as long as the guest plays, so
	// labels and panels never move when another guest leaves.
	size_t seat;
	// Start on the guest's pad asks "leave the game?"; A leaves, B stays.
	bool leaveConfirm = false;
	// The spell X casts, and where it comes from: a learned spell, the class
	// skill, the staff's charges or a scroll in the pack or belt.
	SpellID spell = SpellID::Invalid;
	SpellType spellType = SpellType::Spell;
	// The hero a Heal Other or Resurrect being cast is for (a player id), or -1.
	int spellTarget = -1;
	bool attackHeld = false;
	bool walking = false;
	// The guest's own inventory panel: its slot cursor (inv_xy_slot) and the
	// stick direction it is being steered with, for key-repeat.
	bool inventoryOpen = false;
	int slot = SLOTXY_INV_FIRST;
	// Identify, Repair, Recharge or an oil waiting for an item (B cancels; the
	// scroll, mana or oil is spent, as with pad 1's cursor).
	GuestItemTool itemTool = GuestItemTool::None;
	AxisDirection navDirection { AxisDirectionX_NONE, AxisDirectionY_NONE };
	int navTicks = 0;
	// LB/RB in the panel turn the pages. On the character sheet the stick picks
	// a stat (CharacterAttribute) and A spends a stat point on it; in the
	// spellbook up/down pick an entry, left/right the book's page, A readies it.
	GuestPage page = GuestPage::Items;
	int statRow = 0;
	size_t bookTab = 0;
	size_t bookEntry = 0;
	// The merchant's shop (page Shop): the merchant, the list shown, the selected
	// row and a purchase, sale or service waiting for a second A (B cancels it).
	_talker_id shopTowner = TOWN_SMITH;
	ShopList shopList = ShopList::Menu;
	int shopRow = 0;
	bool shopConfirm = false;
	ShopItemKey shopKey {};
	// Wirt shows his item for 50 gold, until the guest leaves him.
	bool wirtPaid = false;
	std::string shopMessage {};
	// What a townsperson says to the guest, in the guest's panel (pad 1's quest text
	// is not touched): the wrapped lines, the first line shown, and whether closing it
	// closes the panel (a quest talk) or goes back to the talk list.
	_speech_id speech = TEXT_NONE;
	std::vector<std::string> speechLines {};
	int speechTop = 0;
	bool speechClosesPanel = false;
	// The Warpzone account this player plays with (one controller, one account).
	std::string account {};
};

std::vector<Guest> Guests;
bool PadOneStartTap = false;
// The warp state and pad 1's account hero are written once a game runs.
bool GameStartRecorded = false;
// Pad 1's (and the keyboard's) account.
std::string Seat0Account;
// Seat 0's account choice on the pause screen, and the confirmed switch that
// waits for the game to end (the save data follows seat 0's account).
std::string Seat0PendingAccount;
std::string Seat0SwitchAccount;
SDL_JoystickID PrimaryDevice = -1;

// A hero a joining pad can pick: one of the user's saved heroes that is not
// in play yet, or a new level-1 hero of a class this game data allows.
struct HeroChoice {
	std::optional<uint32_t> saveNumber;
	HeroClass heroClass;
	std::string label;
	std::string heroName {};
	// A hero of the account that is only, or newer, in the cloud: picking it downloads it.
	std::string cloudBlob {};
};

// A pad that pressed Start and is choosing its hero. Its device is claimed
// from that moment, so its choosing never reaches pad 1.
struct Joiner {
	SDL_JoystickID device;
	std::vector<HeroChoice> choices {};
	int selected = 0;
	AxisDirection navDirection { AxisDirectionX_NONE, AxisDirectionY_NONE };
	int navTicks = 0;
	// The account row comes first (Warpzone builds): every account of this
	// machine that no other player uses, then "Enter link code", "New account".
	std::vector<wz::Account> accounts {};
	int account = 0;
	bool onAccountRow = false;
	std::optional<wz::TextEntry> entry {};
	bool entryIsCode = false;
	std::string status {};
	bool busy = false;
};
std::vector<Joiner> Joiners;

Joiner *FindJoiner(SDL_JoystickID device)
{
	for (Joiner &joiner : Joiners) {
		if (joiner.device == device)
			return &joiner;
	}
	return nullptr;
}

struct PendingCommand {
	uint8_t playerId;
	std::vector<std::byte> data;
};
std::vector<PendingCommand> PendingCommands;

Guest *FindGuest(SDL_JoystickID device)
{
	if (device == -1)
		return nullptr;
	for (Guest &guest : Guests) {
		if (guest.device == device)
			return &guest;
	}
	return nullptr;
}

template <typename T>
void Send(uint8_t playerId, const T &cmd)
{
	SendGuestCommand(playerId, reinterpret_cast<const std::byte *>(&cmd), sizeof(cmd));
}

void SendLoc(uint8_t playerId, _cmd_id id, Point position)
{
	TCmdLoc cmd;
	cmd.bCmd = id;
	cmd.x = static_cast<uint8_t>(position.x);
	cmd.y = static_cast<uint8_t>(position.y);
	Send(playerId, cmd);
}

void SendParam1(uint8_t playerId, _cmd_id id, uint16_t param)
{
	TCmdParam1 cmd;
	cmd.bCmd = id;
	cmd.wParam1 = Swap16LE(param);
	Send(playerId, cmd);
}

bool IsDeviceConnected(SDL_JoystickID device)
{
#ifndef USE_SDL1
	if (GameController::Get(device) != nullptr)
		return true;
#endif
	return Joystick::Get(device) != nullptr;
}

float NormalizedAxis(int16_t value)
{
	return std::clamp(static_cast<float>(value) / 32767.F, -1.F, 1.F);
}

// The guest's own left stick, read from its device only.
void ReadLeftStick(SDL_JoystickID device, float &x, float &y)
{
	x = 0;
	y = 0;
#ifdef USE_SDL3
	if (SDL_Gamepad *gamepad = SDL_GetGamepadFromID(device); gamepad != nullptr) {
		x = NormalizedAxis(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX));
		y = NormalizedAxis(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY));
		return;
	}
	if (SDL_Joystick *joystick = SDL_GetJoystickFromID(device); joystick != nullptr && SDL_GetNumJoystickAxes(joystick) >= 2) {
		x = NormalizedAxis(SDL_GetJoystickAxis(joystick, 0));
		y = NormalizedAxis(SDL_GetJoystickAxis(joystick, 1));
	}
#elif !defined(USE_SDL1)
	if (SDL_GameController *gamepad = SDL_GameControllerFromInstanceID(device); gamepad != nullptr) {
		x = NormalizedAxis(SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_LEFTX));
		y = NormalizedAxis(SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_LEFTY));
		return;
	}
	if (SDL_Joystick *joystick = SDL_JoystickFromInstanceID(device); joystick != nullptr && SDL_JoystickNumAxes(joystick) >= 2) {
		x = NormalizedAxis(SDL_JoystickGetAxis(joystick, 0));
		y = NormalizedAxis(SDL_JoystickGetAxis(joystick, 1));
	}
#else
	(void)device;
#endif
}

AxisDirection DeviceDirection(SDL_JoystickID device)
{
	AxisDirection dir { AxisDirectionX_NONE, AxisDirectionY_NONE };
	if (IsControllerButtonPressedOnDevice(device, ControllerButton_BUTTON_DPAD_LEFT))
		dir.x = AxisDirectionX_LEFT;
	else if (IsControllerButtonPressedOnDevice(device, ControllerButton_BUTTON_DPAD_RIGHT))
		dir.x = AxisDirectionX_RIGHT;
	if (IsControllerButtonPressedOnDevice(device, ControllerButton_BUTTON_DPAD_UP))
		dir.y = AxisDirectionY_UP;
	else if (IsControllerButtonPressedOnDevice(device, ControllerButton_BUTTON_DPAD_DOWN))
		dir.y = AxisDirectionY_DOWN;
	if (dir.x != AxisDirectionX_NONE || dir.y != AxisDirectionY_NONE)
		return dir;

	float x;
	float y;
	ReadLeftStick(device, x, y);
	if (x * x + y * y < StickDeadzone * StickDeadzone)
		return dir;
	// SDL's stick y grows downwards; 8-way sectors at 22.5°.
	constexpr float DiagonalCutoff = 0.41421356F;
	const float absX = std::abs(x);
	const float absY = std::abs(y);
	if (absX > 0 && absY / absX < 1.F / DiagonalCutoff)
		dir.x = x > 0 ? AxisDirectionX_RIGHT : AxisDirectionX_LEFT;
	if (absX == 0 || absY / absX > DiagonalCutoff)
		dir.y = y < 0 ? AxisDirectionY_UP : AxisDirectionY_DOWN;
	return dir;
}

AxisDirection GuestDirection(const Guest &guest)
{
	return DeviceDirection(guest.device);
}

Direction ToDirection(AxisDirection dir)
{
	static constexpr Direction FaceDir[3][3] = {
		{ Direction::South, Direction::North, Direction::South },
		{ Direction::West, Direction::NorthWest, Direction::SouthWest },
		{ Direction::East, Direction::NorthEast, Direction::SouthEast },
	};
	return FaceDir[static_cast<size_t>(dir.x)][static_cast<size_t>(dir.y)];
}

bool CanTarget(const Monster &monster)
{
	if ((monster.flags & MFLAG_HIDDEN) != 0 || monster.isPlayerMinion() || monster.hasNoLife())
		return false;
	if (monster.mode == MonsterMode::Death)
		return false;
	return IsTileLit(monster.position.tile) && dMonster[monster.position.tile.x][monster.position.tile.y] != 0;
}

std::optional<size_t> NearestMonster(const Player &player, int maxDistance, bool needLineOfSight)
{
	std::optional<size_t> best;
	int bestDistance = maxDistance + 1;
	for (size_t i = 0; i < ActiveMonsterCount; i++) {
		const size_t id = ActiveMonsters[i];
		const Monster &monster = Monsters[id];
		if (!CanTarget(monster))
			continue;
		const int distance = player.position.future.WalkingDistance(monster.position.future);
		if (distance >= bestDistance)
			continue;
		if (needLineOfSight && !LineClearMissile(player.position.tile, monster.position.tile))
			continue;
		best = id;
		bestDistance = distance;
	}
	return best;
}

std::optional<Point> NearestItem(const Player &player)
{
	std::optional<Point> best;
	int bestDistance = 3;
	for (int dx = -2; dx <= 2; dx++) {
		for (int dy = -2; dy <= 2; dy++) {
			const Point position = player.position.future + Displacement { dx, dy };
			if (!InDungeonBounds(position) || dItem[position.x][position.y] <= 0)
				continue;
			const int distance = player.position.future.WalkingDistance(position);
			if (distance < bestDistance) {
				best = position;
				bestDistance = distance;
			}
		}
	}
	return best;
}

// Spells a guest can aim with its own facing or nearest target; Heal Other and
// Resurrect go to the nearest hero who needs them; Identify, Repair and Recharge
// pick one of the guest's items in its panel. Spells aimed with pad 1's world
// cursor (telekinesis, trap disarm, ...) and town portal (still sent as pad 1)
// stay pad 1's.
bool IsAimableByGuest(SpellID spell)
{
	switch (spell) {
	case SpellID::TownPortal:
	case SpellID::TrapDisarm:
	case SpellID::Telekinesis:
	case SpellID::Search:
	case SpellID::Warp:
		return false;
	default:
		break;
	}
	return IsValidSpell(spell);
}

// Something X can cast: a spell with where it comes from.
struct GuestSpellChoice {
	SpellID spell;
	SpellType type;
};

bool HasGuestSpell(const Player &player, SpellID spell, SpellType type)
{
	if (!IsAimableByGuest(spell))
		return false;
	const uint64_t mask = GetSpellBitmask(spell);
	switch (type) {
	case SpellType::Skill:
		return (player._pAblSpells & mask) != 0;
	case SpellType::Spell:
		return (player._pMemSpells & mask) != 0 && player.GetSpellLevel(spell) > 0;
	case SpellType::Charges:
		{
		const Item &staff = player.InvBody[INVLOC_HAND_LEFT];
		return (player._pISpells & mask) != 0 && !staff.isEmpty() && staff._iSpell == spell && staff._iCharges > 0;
	}
	case SpellType::Scroll:
		return (player._pScrlSpells & mask) != 0;
	default:
		return false;
	}
}

// Everything the guest can ready, in the order Y cycles through it: the class
// skill, learned spells, the staff's charges, then scrolls (as pad 1's spell list).
std::vector<GuestSpellChoice> GuestSpellChoices(const Player &player)
{
	std::vector<GuestSpellChoice> choices;
	for (const SpellType type : { SpellType::Skill, SpellType::Spell, SpellType::Charges, SpellType::Scroll }) {
		for (int id = static_cast<int>(SpellID::Firebolt); id <= static_cast<int>(SpellID::LAST); id++) {
			if (HasGuestSpell(player, static_cast<SpellID>(id), type))
				choices.push_back({ static_cast<SpellID>(id), type });
		}
	}
	return choices;
}

bool IsItemSpell(SpellID spell)
{
	return IsAnyOf(spell, SpellID::Identify, SpellID::ItemRepair, SpellID::StaffRecharge);
}

// What X casts when nothing is readied yet: the first spell that fights (a
// sorcerer's Firebolt, not the Recharge skill), else the first of all.
GuestSpellChoice FirstGuestSpell(const Player &player)
{
	const std::vector<GuestSpellChoice> choices = GuestSpellChoices(player);
	if (choices.empty())
		return { SpellID::Invalid, SpellType::Spell };
	const auto it = std::find_if(choices.begin(), choices.end(), [](const GuestSpellChoice &c) { return !IsItemSpell(c.spell); });
	return it != choices.end() ? *it : choices.front();
}

GuestSpellChoice NextGuestSpell(const Player &player, SpellID current, SpellType currentType)
{
	const std::vector<GuestSpellChoice> choices = GuestSpellChoices(player);
	const auto it = std::find_if(choices.begin(), choices.end(), [&](const GuestSpellChoice &c) { return c.spell == current && c.type == currentType; });
	if (it == choices.end())
		return FirstGuestSpell(player);
	return std::next(it) == choices.end() ? choices.front() : *std::next(it);
}

void ReadyGuestSpell(Guest &guest, GuestSpellChoice choice)
{
	guest.spell = choice.spell;
	guest.spellType = choice.type;
}

Point AimPoint(const Player &player, int distance)
{
	Point target = player.position.tile;
	for (int i = 0; i < distance; i++) {
		const Point next = target + player._pdir;
		if (!InDungeonBounds(next))
			break;
		target = next;
	}
	return target;
}

Towner *NearbyTowner(const Player &player);
void GuestTalkToTowner(Guest &guest, Towner &towner);

bool IsFallen(const Player &player)
{
	return player.hasNoLife() || player._pmode == PM_DEATH;
}

// Whom a guest's Heal Other or Resurrect is for, as pad 1 would pick a hero with
// the spell's cursor: the nearest other hero on the level who is hurt (Heal
// Other) or fallen (Resurrect).
bool NeedsSpellFrom(const Player &caster, const Player &target, SpellID spell)
{
	if (&target == &caster || !target.plractive || !target.isOnActiveLevel())
		return false;
	if (spell == SpellID::Resurrect)
		return IsFallen(target);
	return !IsFallen(target) && target._pHitPoints < target._pMaxHP;
}

std::optional<uint8_t> HeroForSpell(const Player &caster, SpellID spell)
{
	std::optional<uint8_t> best;
	int bestDistance = INT_MAX;
	for (const Player &target : Players) {
		if (!NeedsSpellFrom(caster, target, spell))
			continue;
		const int distance = caster.position.tile.WalkingDistance(target.position.tile);
		if (distance < bestDistance) {
			best = static_cast<uint8_t>(target.getId());
			bestDistance = distance;
		}
	}
	return best;
}

void GuestPrimaryAction(Guest &guest)
{
	Player &player = Players[guest.playerId];
	if (leveltype == DTYPE_TOWN) {
		if (Towner *towner = NearbyTowner(player); towner != nullptr) {
			GuestTalkToTowner(guest, *towner);
			return;
		}
	}
	if (leveltype != DTYPE_TOWN) {
		const bool ranged = player.UsesRangedWeapon();
		if (const std::optional<size_t> monster = NearestMonster(player, ranged ? 10 : 3, ranged); monster) {
			SendParam1(guest.playerId, ranged ? CMD_RATTACKID : CMD_ATTACKID, static_cast<uint16_t>(*monster));
			return;
		}
	}
	if (const std::optional<Point> item = NearestItem(player); item) {
		TCmdLocParam1 cmd;
		cmd.bCmd = CMD_GOTOAGETITEM;
		cmd.x = static_cast<uint8_t>(item->x);
		cmd.y = static_cast<uint8_t>(item->y);
		cmd.wParam1 = Swap16LE(static_cast<uint16_t>(dItem[item->x][item->y] - 1));
		Send(guest.playerId, cmd);
		return;
	}
	if (leveltype != DTYPE_TOWN)
		SendLoc(guest.playerId, player.UsesRangedWeapon() ? CMD_RATTACKXY : CMD_SATTACKXY, AimPoint(player, player.UsesRangedWeapon() ? 5 : 1));
}

// Casts a spell (or reads a scroll: type Scroll, from its inv_item slot) at
// the nearest monster or straight ahead.
void GuestCast(Guest &guest, SpellID spell, SpellType type, int spellFrom)
{
	Player &player = Players[guest.playerId];
	if (leveltype == DTYPE_TOWN && !GetSpellData(spell).isAllowedInTown()) {
		player.Say(HeroSpeech::ICantCastThatHere);
		return;
	}
	std::optional<uint8_t> hero;
	if (IsAnyOf(spell, SpellID::HealOther, SpellID::Resurrect)) {
		hero = HeroForSpell(player, spell);
		if (!hero) {
			player.Say(HeroSpeech::IDontNeedToDoThat);
			return;
		}
	}
	// As pad 1's casting checks it, per source, but never pad 1's mouse cursor
	// (CheckSpell's busy check): the guest has none.
	switch (type) {
	case SpellType::Skill:
	case SpellType::Spell: {
		const SpellCheckResult check = CheckSpell(player, spell, type, true);
		if (check == SpellCheckResult::Fail_NoMana) {
			player.Say(HeroSpeech::NotEnoughMana);
			return;
		}
		if (check != SpellCheckResult::Success)
			return;
	} break;
	case SpellType::Scroll:
		if (!CanUseScroll(player, spell))
			return;
		break;
	case SpellType::Charges:
		if (!CanUseStaff(player, spell))
			return;
		break;
	default:
		return;
	}

	const auto spellParam = static_cast<uint16_t>(static_cast<int8_t>(spell));
	const auto typeParam = static_cast<uint16_t>(static_cast<uint8_t>(type));
	const auto fromParam = static_cast<uint16_t>(spellFrom);
	// Identify, Repair and Recharge are cast where the hero faces: nothing to turn to.
	const bool onItem = IsItemSpell(spell);
	const std::optional<size_t> monster = leveltype != DTYPE_TOWN && !hero && !onItem ? NearestMonster(player, 10, true) : std::nullopt;
	guest.spellTarget = hero ? *hero : -1;
	if (hero) {
		// Cast towards the hero; when the spell goes off, LocalGuestSpellReachesHero
		// sends what pad 1's click on that hero would send.
		const Point target = Players[*hero].position.tile;
		TCmdLocParam3 cmd;
		cmd.bCmd = CMD_SPELLXY;
		cmd.x = static_cast<uint8_t>(target.x);
		cmd.y = static_cast<uint8_t>(target.y);
		cmd.wParam1 = Swap16LE(spellParam);
		cmd.wParam2 = Swap16LE(typeParam);
		cmd.wParam3 = Swap16LE(fromParam);
		Send(guest.playerId, cmd);
	} else if (IsWallSpell(spell)) {
		const Point target = monster ? static_cast<Point>(Monsters[*monster].position.tile) : AimPoint(player, 3);
		TCmdLocParam4 cmd;
		cmd.bCmd = CMD_SPELLXYD;
		cmd.x = static_cast<uint8_t>(target.x);
		cmd.y = static_cast<uint8_t>(target.y);
		cmd.wParam1 = Swap16LE(spellParam);
		cmd.wParam2 = Swap16LE(typeParam);
		cmd.wParam3 = Swap16LE(static_cast<uint16_t>(GetDirection(player.position.tile, target)));
		cmd.wParam4 = Swap16LE(fromParam);
		Send(guest.playerId, cmd);
	} else if (monster) {
		TCmdParam4 cmd;
		cmd.bCmd = CMD_SPELLID;
		cmd.wParam1 = Swap16LE(static_cast<uint16_t>(*monster));
		cmd.wParam2 = Swap16LE(spellParam);
		cmd.wParam3 = Swap16LE(typeParam);
		cmd.wParam4 = Swap16LE(fromParam);
		Send(guest.playerId, cmd);
	} else {
		const Point target = AimPoint(player, 4);
		TCmdLocParam3 cmd;
		cmd.bCmd = CMD_SPELLXY;
		cmd.x = static_cast<uint8_t>(target.x);
		cmd.y = static_cast<uint8_t>(target.y);
		cmd.wParam1 = Swap16LE(spellParam);
		cmd.wParam2 = Swap16LE(typeParam);
		cmd.wParam3 = Swap16LE(fromParam);
		Send(guest.playerId, cmd);
	}
}

void GuestCastSpell(Guest &guest)
{
	Player &player = Players[guest.playerId];
	if (!HasGuestSpell(player, guest.spell, guest.spellType)) {
		// The last scroll was read or the staff ran dry: the next thing X can cast.
		if (IsAnyOf(guest.spellType, SpellType::Scroll, SpellType::Charges))
			ReadyGuestSpell(guest, NextGuestSpell(player, guest.spell, guest.spellType));
		player.Say(HeroSpeech::IDontHaveASpellReady);
		return;
	}
	// A scroll is taken from the pack or belt when the spell goes off (slot 0: the first one found).
	GuestCast(guest, guest.spell, guest.spellType, 0);
}

void GuestDrinkPotion(Guest &guest)
{
	Player &player = Players[guest.playerId];
	if (player._pInvincible || player.hasNoLife())
		return;
	const bool wantsLife = player._pHitPoints < player._pMaxHP;
	const bool wantsMana = player._pMana < player._pMaxMana;
	int best = -1;
	int bestScore = 0;
	for (int i = 0; i < MaxBeltItems; i++) {
		const Item &item = player.SpdList[i];
		if (item.isEmpty())
			continue;
		int score = 0;
		switch (item._iMiscId) {
		case IMISC_HEAL:
		case IMISC_FULLHEAL:
			score = wantsLife ? 3 : 0;
			break;
		case IMISC_MANA:
		case IMISC_FULLMANA:
			score = wantsMana ? 2 : 0;
			break;
		case IMISC_REJUV:
		case IMISC_FULLREJUV:
			score = (wantsLife || wantsMana) ? 1 : 0;
			break;
		default:
			break;
		}
		if (score > bestScore) {
			best = i;
			bestScore = score;
		}
	}
	if (best < 0)
		return;
	const Item &potion = player.SpdList[best];
	UseItem(player, potion._iMiscId, potion._iSpell, INVITEM_BELT_FIRST + best);
	player.RemoveSpdBarItem(best);
}

bool IsPathBlockedFor(const Player &player, Point position, Direction dir)
{
	if (IsNoneOf(dir, Direction::North, Direction::East, Direction::South, Direction::West))
		return false;
	const Point leftStep = position + Left(dir);
	const Point rightStep = position + Right(dir);
	if (IsTileNotSolid(leftStep) && IsTileNotSolid(rightStep))
		return false;
	return !PosOkPlayer(player, leftStep) && !PosOkPlayer(player, rightStep);
}

void WalkGuest(Guest &guest, AxisDirection axis)
{
	Player &player = Players[guest.playerId];
	const Direction dir = ToDirection(axis);
	const Point step = player.position.future + dir;

	if (!player.isWalking() && player.CanChangeAction())
		player._pdir = dir;

	if (!SharedCameraAllowsStep(player, step) || (PosOkPlayer(player, step) && IsPathBlockedFor(player, player.position.future, dir))) {
		if (player._pmode == PM_STAND)
			StartStand(player, dir);
		return;
	}
	SendLoc(guest.playerId, CMD_WALKXY, step);
	guest.walking = true;
}

bool IsSaveInPlay(uint32_t saveNum)
{
	return saveNum == gSaveNumber
	    || std::any_of(Guests.begin(), Guests.end(), [saveNum](const Guest &g) { return g.saveNumber == saveNum; });
}

// The same classes the hero menu offers for this game data.
bool IsClassPlayable(HeroClass heroClass)
{
	if (heroClass == HeroClass::Monk && !gbIsHellfire)
		return false;
	if (heroClass == HeroClass::Bard && !HaveBardAssets() && !*GetOptions().Gameplay.testBard)
		return false;
	if (heroClass == HeroClass::Barbarian && !HaveBarbarianAssets() && !*GetOptions().Gameplay.testBarbarian)
		return false;
	if (gbIsSpawn && (heroClass == HeroClass::Rogue || heroClass == HeroClass::Sorcerer || (heroClass == HeroClass::Bard && !HaveBardAssets())))
		return false;
	return true;
}

// Every hero name in a local save slot, in play or not.
std::optional<uint32_t> SaveSlotOfHero(std::string_view heroName)
{
	for (uint32_t saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
		char name[PlayerNameLength];
		HeroClass heroClass;
		uint8_t level;
		if (pfile_read_hero_summary(saveNum, name, heroClass, level) && heroName == name)
			return saveNum;
	}
	return std::nullopt;
}

std::vector<HeroChoice> HeroChoices(std::string_view account = {})
{
	std::vector<HeroChoice> choices;
	// The account's heroes from other machines: new ones, and newer saves of
	// heroes this machine has too (the local copy is backed up when replaced).
	std::vector<wz::CloudHero> cloud;
	if (!account.empty())
		cloud = wz::CloudHeroes(account);
	for (const wz::CloudHero &hero : cloud) {
		const std::optional<uint32_t> local = SaveSlotOfHero(hero.heroName);
		if (local && IsSaveInPlay(*local))
			continue;
		const std::string label = hero.state == "cloud_newer"
		    ? FormatRuntime(_("{:s} (newer save from your account)"), hero.title)
		    : FormatRuntime(_("{:s} (from your account)"), hero.title);
		choices.push_back({ local, HeroClass::Warrior, label, hero.heroName, hero.blob });
	}
	for (uint32_t saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
		if (IsSaveInPlay(saveNum))
			continue;
		char name[PlayerNameLength];
		HeroClass heroClass;
		uint8_t level;
		if (!pfile_read_hero_summary(saveNum, name, heroClass, level) || !IsClassPlayable(heroClass))
			continue;
		if (std::any_of(choices.begin(), choices.end(), [&](const HeroChoice &c) { return !c.cloudBlob.empty() && c.heroName == name; }))
			continue; // listed above with its newer cloud save
		choices.push_back({ saveNum, heroClass,
		    FormatRuntime(_("{:s}, level {:d} {:s}"), std::string_view(name), level, _(GetPlayerDataForClass(heroClass).className)), name });
	}
	for (size_t i = 0; i < GetNumPlayerClasses(); i++) {
		const auto heroClass = static_cast<HeroClass>(i);
		if (IsClassPlayable(heroClass))
			choices.push_back({ std::nullopt, heroClass, FormatRuntime(_("New {:s}"), _(GetPlayerDataForClass(heroClass).className)) });
	}
	return choices;
}

size_t FreeSeat()
{
	for (size_t seat = 0; seat < MaxLocalGuests; seat++) {
		if (std::none_of(Guests.begin(), Guests.end(), [seat](const Guest &g) { return g.seat == seat; }))
			return seat;
	}
	return MaxLocalGuests;
}

// A free save slot for a new guest hero: none of the user's heroes is in it.
std::optional<uint32_t> FreeSaveSlot()
{
	for (uint32_t saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
		if (IsSaveInPlay(saveNum))
			continue;
		// Any archive in the slot, even one that does not read as a hero, is kept.
		if (!OpenSaveArchive(saveNum))
			return saveNum;
	}
	return std::nullopt;
}

// "Player 2", or "Player 2 (2)" and so on if a saved hero already has that
// name, so the join list never shows two heroes with one name.
std::string NewGuestName(size_t seat)
{
	std::vector<std::string> taken;
	for (uint32_t saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
		char name[PlayerNameLength];
		HeroClass heroClass;
		uint8_t level;
		if (pfile_read_hero_summary(saveNum, name, heroClass, level))
			taken.emplace_back(name);
	}
	const std::string base = StrCat("Player ", seat + 2);
	std::string candidate = base;
	for (int n = 2; std::find(taken.begin(), taken.end(), candidate) != taken.end(); n++)
		candidate = StrCat(base, " (", n, ")");
	return candidate;
}

// A guest plays one of the user's saved heroes and is written back to that
// save, at the same moments as pad 1's hero and when it leaves. A new hero is
// given a free slot of its own; with all slots full it plays unsaved.
void LoadGuestHero(Player &player, HeroChoice &choice, size_t seat)
{
	if (choice.saveNumber) {
		const bool validSaveFile = gbValidSaveFile;
		pfile_read_player_from_save(*choice.saveNumber, player);
		gbValidSaveFile = validSaveFile;
		return;
	}
	// Creating starting items loads and frees the cursor sprites itself, which
	// would otherwise drop the ones pad 1's cursor is using right now.
	const bool cursorLoaded = IsCursorLoaded();
	if (cursorLoaded)
		FreeCursor();
	CreatePlayer(player, choice.heroClass);
	if (cursorLoaded)
		InitCursor();
	CopyUtf8(player._pName, NewGuestName(seat), PlayerNameLength);
	choice.saveNumber = FreeSaveSlot();
	if (choice.saveNumber)
		pfile_write_player(*choice.saveNumber, player);
	else
		EventPlrMsg(_("No free save slot: this hero will not be saved"));
}

std::string HeroTitle(const Player &player)
{
	return FormatRuntime(_("{:s}, level {:d} {:s}"), std::string_view(player._pName), player.getCharacterLevel(), _(GetPlayerDataForClass(player._pClass).className));
}

// The save follows the player's account: registered with its sync store at
// every save, uploaded when the player agrees (or always).
void RegisterSeatHero(const std::string &account, const Player &player, std::optional<uint32_t> saveNumber)
{
	if (!wz::Linked() || account.empty() || !saveNumber || player._pName[0] == '\0')
		return;
	wz::RegisterHeroSave(account, player._pName, pfile_save_path(*saveNumber), HeroTitle(player));
}

void SaveGuest(const Guest &guest)
{
	if (guest.saveNumber) {
		pfile_write_player(*guest.saveNumber, Players[guest.playerId]);
		RegisterSeatHero(guest.account, Players[guest.playerId], guest.saveNumber);
	}
}

const std::string &PrimaryAccount()
{
	if (Seat0Account.empty())
		Seat0Account = wz::PrimarySeatAccount();
	return Seat0Account;
}

std::string JoinerAccount(const Joiner &joiner);

// Accounts that a player in the game, or another joining pad, already uses.
std::vector<std::string> TakenAccounts(const Joiner *except)
{
	std::vector<std::string> taken { PrimaryAccount() };
	for (const Guest &guest : Guests)
		taken.push_back(guest.account);
	for (const Joiner &joiner : Joiners) {
		if (&joiner != except)
			taken.push_back(JoinerAccount(joiner));
	}
	return taken;
}

// The warp state of the current player set: who plays which hero, so warp
// mode can resume it, on any machine of these players.
void SaveWarpStateNow()
{
	if (!wz::Linked() || MyPlayer == nullptr)
		return;
	std::vector<std::string> accounts { PrimaryAccount() };
	wz::WarpState state;
	state.hellfire = gbIsHellfire;
	state.difficulty = WarpNextDifficulty();
	state.heroes.emplace_back(MyPlayer->_pName);
	for (size_t seat = 0; seat < MaxLocalGuests; seat++) {
		for (const Guest &guest : Guests) {
			if (guest.seat == seat && !guest.account.empty()) {
				accounts.push_back(guest.account);
				state.heroes.emplace_back(Players[guest.playerId]._pName);
			}
		}
	}
	wz::SaveWarpState(accounts, state);
}

void ClearGuestFromLevel(Player &player)
{
	if (!player.isOnActiveLevel())
		return;
	FixPlrWalkTags(player);
	RemoveEnemyReferences(player);
	RemovePlrMissiles(player);
	if (player.lightId != NO_LIGHT) {
		AddUnLight(player.lightId);
		player.lightId = NO_LIGHT;
	}
	VisionActive[player.getId()] = false;
}

void ReviveGuest(Player &player)
{
	if (!player.hasNoLife() && player._pmode != PM_DEATH)
		return;
	player._pInvincible = false;
	player._pHitPoints = player._pMaxHP;
	player._pHPBase = player._pMaxHPBase;
	player._pmode = PM_STAND;
	CalcPlrInv(player, false);
}

// ---- The guest's personal inventory panel --------------------------------
//
// Each guest has its own panel, its own slot cursor and its own buttons; none
// of it touches pad 1's globals (invflag, pcurs, pcursinvitem, HoldItem), so
// any number of panels can be open at once while the world keeps running.
// Items are moved directly on the guest's Player, as a remote client would do
// to its own hero; nothing here sends a network message as MyPlayer.

constexpr int BeltSlotCount = SLOTXY_BELT_LAST - SLOTXY_BELT_FIRST + 1;
constexpr int GuestBeltTop = SidePanelSize.height + 4;
constexpr int GuestInfoTop = GuestBeltTop + INV_SLOT_SIZE_PX + 6;
constexpr int GuestInfoLineHeight = 16;
constexpr int GuestPanelHeight = GuestInfoTop + 2 * GuestInfoLineHeight + 4;
// A townsperson's speech in the guest's panel: lines of 16 px between the title
// (two lines on top) and the hint at the bottom.
constexpr int GuestSpeechY = 46;
constexpr int GuestSpeechLineHeight = 16;
constexpr int GuestSpeechLines = (GuestPanelHeight - 4 - 2 * 18 - GuestSpeechY) / GuestSpeechLineHeight;
constexpr int NavRepeatDelay = 6;
constexpr int NavRepeatInterval = 3;

// One step when a direction is first held, then key-repeat while it stays held.
bool NavStep(AxisDirection dir, AxisDirection &held, int &ticks)
{
	if (dir.x == AxisDirectionX_NONE && dir.y == AxisDirectionY_NONE) {
		held = dir;
		ticks = 0;
		return false;
	}
	if (dir.x != held.x || dir.y != held.y) {
		held = dir;
		ticks = 0;
		return true;
	}
	ticks++;
	return ticks >= NavRepeatDelay && (ticks - NavRepeatDelay) % NavRepeatInterval == 0;
}

// Panel-relative rectangle of a slot; the belt is a row under the panel.
Rectangle GuestSlotRect(int slot)
{
	if (slot >= SLOTXY_BELT_FIRST) {
		const int i = slot - SLOTXY_BELT_FIRST;
		return { { 17 + i * (INV_SLOT_SIZE_PX + 1), GuestBeltTop }, { INV_SLOT_SIZE_PX + 1, INV_SLOT_SIZE_PX + 1 } };
	}
	return InvRect[slot];
}

// The guest's item under a slot as an inv_item index, or -1 when empty.
int GuestItemAt(const Player &player, int slot)
{
	if (slot <= SLOTXY_EQUIPPED_LAST) {
		if (!player.InvBody[slot].isEmpty())
			return slot;
		// A two-handed weapon also fills the other hand.
		if (slot == SLOTXY_HAND_RIGHT && player.GetItemLocation(player.InvBody[INVLOC_HAND_LEFT]) == ILOC_TWOHAND)
			return INVITEM_HAND_LEFT;
		return -1;
	}
	if (slot <= SLOTXY_INV_LAST) {
		const int8_t cell = player.InvGrid[slot - SLOTXY_INV_FIRST];
		return cell == 0 ? -1 : INVITEM_INV_FIRST + std::abs(cell) - 1;
	}
	const int i = slot - SLOTXY_BELT_FIRST;
	return player.SpdList[i].isEmpty() ? -1 : INVITEM_BELT_FIRST + i;
}

const Item *GuestItem(const Player &player, int invItem)
{
	if (invItem < 0)
		return nullptr;
	if (invItem < INVITEM_INV_FIRST)
		return &player.InvBody[invItem];
	if (invItem <= INVITEM_INV_LAST)
		return &player.InvList[invItem - INVITEM_INV_FIRST];
	return &player.SpdList[invItem - INVITEM_BELT_FIRST];
}

// Steps the slot cursor to the nearest slot in a direction; a multi-cell item
// counts as one stop, so a stick push always lands on something new.
void MoveGuestSlot(Guest &guest, AxisDirection dir)
{
	const Player &player = Players[guest.playerId];
	const int dx = dir.x == AxisDirectionX_LEFT ? -1 : (dir.x == AxisDirectionX_RIGHT ? 1 : 0);
	const int dy = dir.y == AxisDirectionY_UP ? -1 : (dir.y == AxisDirectionY_DOWN ? 1 : 0);
	if (dx == 0 && dy == 0)
		return;
	const Point from = GuestSlotRect(guest.slot).Center();
	const int fromItem = GuestItemAt(player, guest.slot);
	int best = -1;
	int bestScore = 0;
	for (int slot = 0; slot < NUM_XY_SLOTS; slot++) {
		if (slot == guest.slot)
			continue;
		const int item = GuestItemAt(player, slot);
		if (item != -1 && item == fromItem)
			continue;
		const Displacement delta = GuestSlotRect(slot).Center() - from;
		const int along = delta.deltaX * dx + delta.deltaY * dy;
		if (along <= 0)
			continue;
		const int across = std::abs(delta.deltaX * dy - delta.deltaY * dx);
		if (dx != 0 && dy != 0 ? across > along : across > 2 * along)
			continue;
		const int score = along + 2 * across;
		if (best == -1 || score < bestScore) {
			best = slot;
			bestScore = score;
		}
	}
	if (best != -1)
		guest.slot = best;
}

struct InventorySnapshot {
	std::array<Item, NUM_INVLOC> body;
	std::array<Item, InventoryGridCells> list;
	std::array<int8_t, InventoryGridCells> grid;
	std::array<Item, MaxBeltItems> belt;
	int numInv;
	int gold;

	explicit InventorySnapshot(const Player &player)
	    : numInv(player._pNumInv)
	    , gold(player._pGold)
	{
		std::copy(std::begin(player.InvBody), std::end(player.InvBody), body.begin());
		std::copy(std::begin(player.InvList), std::end(player.InvList), list.begin());
		std::copy(std::begin(player.InvGrid), std::end(player.InvGrid), grid.begin());
		std::copy(std::begin(player.SpdList), std::end(player.SpdList), belt.begin());
	}

	void Restore(Player &player) const
	{
		std::copy(body.begin(), body.end(), std::begin(player.InvBody));
		std::copy(list.begin(), list.end(), std::begin(player.InvList));
		std::copy(grid.begin(), grid.end(), std::begin(player.InvGrid));
		std::copy(belt.begin(), belt.end(), std::begin(player.SpdList));
		player._pNumInv = numInv;
		player._pGold = gold;
	}
};

// Which worn items must come off before this item can go on.
std::vector<inv_body_loc> SlotsToFree(const Player &player, const Item &item)
{
	switch (player.GetItemLocation(item)) {
	case ILOC_HELM:
		return { INVLOC_HEAD };
	case ILOC_ARMOR:
		return { INVLOC_CHEST };
	case ILOC_AMULET:
		return { INVLOC_AMULET };
	case ILOC_RING:
		return { INVLOC_RING_LEFT };
	case ILOC_TWOHAND:
		return { INVLOC_HAND_LEFT, INVLOC_HAND_RIGHT };
	case ILOC_ONEHAND: {
		const Item &left = player.InvBody[INVLOC_HAND_LEFT];
		if (player.GetItemLocation(left) == ILOC_TWOHAND)
			return { INVLOC_HAND_LEFT };
		// Replace the hand that holds the same kind of thing: weapon for weapon, shield for shield.
		for (const inv_body_loc hand : { INVLOC_HAND_LEFT, INVLOC_HAND_RIGHT }) {
			const Item &held = player.InvBody[hand];
			if (!held.isEmpty() && held.isShield() == item.isShield())
				return { hand };
		}
		return { item.isShield() ? INVLOC_HAND_RIGHT : INVLOC_HAND_LEFT };
	}
	default:
		return {};
	}
}

void GuestInventoryChanged(Player &player)
{
	// Refreshes the stats, then which pack/belt items (scrolls) the hero can use.
	CalcPlrInv(player, true);
}

// Wears an inventory item, swapping out whatever it replaces; all or nothing.
void GuestEquip(Player &player, int invIndex)
{
	const InventorySnapshot before(player);
	Item item = player.InvList[invIndex];
	item.updateRequiredStatsCacheForPlayer(player);
	if (!item._iStatFlag) {
		player.Say(HeroSpeech::ICantUseThisYet);
		return;
	}
	if (player._pmode > PM_WALK_SIDEWAYS)
		return; // mid-attack or mid-spell; try again in a moment
	player.RemoveInvItem(invIndex, false);
	if (!AutoEquip(player, item, true, false)) {
		for (const inv_body_loc location : SlotsToFree(player, item)) {
			if (player.InvBody[location].isEmpty())
				continue;
			const Item worn = player.InvBody[location];
			RemoveEquipment(player, location, false);
			if (!AutoPlaceItemInInventory(player, worn)) {
				before.Restore(player);
				player.Say(HeroSpeech::IHaveNoRoom);
				return;
			}
		}
		if (!AutoEquip(player, item, true, false)) {
			before.Restore(player);
			player.Say(HeroSpeech::ICantDoThat);
			return;
		}
	}
	GuestInventoryChanged(player);
}

void GuestUnequip(Player &player, int bodyLocation)
{
	const auto location = static_cast<inv_body_loc>(bodyLocation);
	const Item worn = player.InvBody[location];
	RemoveEquipment(player, location, false);
	if (!AutoPlaceItemInInventory(player, worn)) {
		player.InvBody[location] = worn;
		player.Say(HeroSpeech::IHaveNoRoom);
		return;
	}
	GuestInventoryChanged(player);
}

void RemoveGuestItem(Player &player, int invItem)
{
	if (invItem >= INVITEM_BELT_FIRST)
		player.RemoveSpdBarItem(invItem - INVITEM_BELT_FIRST);
	else if (invItem >= INVITEM_INV_FIRST)
		player.RemoveInvItem(invItem - INVITEM_INV_FIRST);
	else
		RemoveEquipment(player, static_cast<inv_body_loc>(invItem), false);
}

// Uses a carried item the way pad 1's right-click would, for the items that
// need no cursor: potions, elixirs, books and the scrolls a guest can aim.
void GuestUseItem(Guest &guest, int invItem)
{
	Player &player = Players[guest.playerId];
	const Item &item = *GuestItem(player, invItem);
	if (!item.isUsable())
		return;
	if (!player.CanUseItem(item)) {
		player.Say(HeroSpeech::ICantUseThisYet);
		return;
	}
	const item_misc_id misc = item._iMiscId;
	const SpellID spell = item._iSpell;
	switch (misc) {
	case IMISC_HEAL:
	case IMISC_FULLHEAL:
	case IMISC_MANA:
	case IMISC_FULLMANA:
	case IMISC_REJUV:
	case IMISC_FULLREJUV:
	case IMISC_ELIXSTR:
	case IMISC_ELIXMAG:
	case IMISC_ELIXDEX:
	case IMISC_ELIXVIT:
	case IMISC_SPECELIX:
		UseItem(player, misc, spell, invItem);
		RemoveGuestItem(player, invItem);
		GuestInventoryChanged(player);
		return;
	case IMISC_OILACC:
	case IMISC_OILMAST:
	case IMISC_OILSHARP:
	case IMISC_OILDEATH:
	case IMISC_OILSKILL:
	case IMISC_OILBSMTH:
	case IMISC_OILFORT:
	case IMISC_OILPERM:
	case IMISC_OILHARD:
	case IMISC_OILIMP:
		// UseItem keeps the oil's kind on the hero; A on an item applies it.
		UseItem(player, misc, spell, invItem);
		RemoveGuestItem(player, invItem);
		GuestInventoryChanged(player);
		guest.itemTool = GuestItemTool::Oil;
		return;
	case IMISC_BOOK: {
		// UseItem would announce the new spell level as MyPlayer.
		const int8_t id = static_cast<int8_t>(spell);
		if (player._pSplLvl[id] < MaxSpellLevel)
			player._pSplLvl[id]++;
		player._pMemSpells |= GetSpellBitmask(spell);
		if (HasNoneOf(player._pIFlags, ItemSpecialEffect::NoMana)) {
			const Fixed26_6 cost = Fixed26_6::fromInt(GetSpellData(spell).sManaCost);
			player._pMana = std::min(player._pMana + cost, player._pMaxMana);
			player._pManaBase = std::min(player._pManaBase + cost, player._pMaxManaBase);
		}
		RemoveGuestItem(player, invItem);
		GuestInventoryChanged(player);
		if (guest.spell == SpellID::Invalid || !HasGuestSpell(player, guest.spell, guest.spellType))
			ReadyGuestSpell(guest, HasGuestSpell(player, spell, SpellType::Spell) ? GuestSpellChoice { spell, SpellType::Spell } : FirstGuestSpell(player));
		return;
	}
	case IMISC_SCROLL:
	case IMISC_SCROLLT:
		if (!IsAimableByGuest(spell)) {
			player.Say(HeroSpeech::ICantDoThat);
			return;
		}
		// The scroll is used up when the spell actually goes off.
		GuestCast(guest, spell, SpellType::Scroll, invItem);
		return;
	default:
		player.Say(HeroSpeech::ICantDoThat);
		return;
	}
}

// A while Identify, Repair, Recharge or an oil waits: it works on the worn or
// carried item under the slot cursor, as pad 1's item cursor does.
void GuestApplyItemTool(Guest &guest)
{
	Player &player = Players[guest.playerId];
	const int invItem = GuestItemAt(player, guest.slot);
	if (invItem < 0)
		return;
	if (invItem > INVITEM_INV_LAST) {
		// Upstream's cursor does not reach the belt either (potions and scrolls only).
		player.Say(HeroSpeech::ICantDoThat);
		return;
	}
	switch (guest.itemTool) {
	case GuestItemTool::Identify:
		CheckIdentify(player, invItem);
		break;
	case GuestItemTool::Repair:
		DoRepair(player, invItem);
		break;
	case GuestItemTool::Recharge:
		DoRecharge(player, invItem);
		break;
	case GuestItemTool::Oil:
		// An item the oil does not suit: the oil stays ready for another one.
		if (!DoOil(player, invItem))
			return;
		break;
	case GuestItemTool::None:
		return;
	}
	guest.itemTool = GuestItemTool::None;
	GuestInventoryChanged(player);
}

// A: wear, take off or use the item under the guest's slot cursor.
void GuestInventoryPrimary(Guest &guest)
{
	Player &player = Players[guest.playerId];
	const int invItem = GuestItemAt(player, guest.slot);
	if (invItem < 0)
		return;
	if (invItem < INVITEM_INV_FIRST) {
		GuestUnequip(player, invItem);
		return;
	}
	const Item &item = *GuestItem(player, invItem);
	if (invItem <= INVITEM_INV_LAST && item.isEquipment()) {
		GuestEquip(player, invItem - INVITEM_INV_FIRST);
		return;
	}
	GuestUseItem(guest, invItem);
}

// Y: move between the inventory and the belt.
void GuestInventoryBelt(Guest &guest)
{
	Player &player = Players[guest.playerId];
	const int invItem = GuestItemAt(player, guest.slot);
	if (invItem < INVITEM_INV_FIRST)
		return;
	const Item item = *GuestItem(player, invItem);
	if (invItem >= INVITEM_BELT_FIRST) {
		if (!AutoPlaceItemInInventory(player, item)) {
			player.Say(HeroSpeech::IHaveNoRoom);
			return;
		}
		player.RemoveSpdBarItem(invItem - INVITEM_BELT_FIRST);
	} else {
		if (!AutoPlaceItemInBelt(player, item, true, false)) {
			player.Say(CanBePlacedOnBelt(player, item) ? HeroSpeech::IHaveNoRoom : HeroSpeech::ICantDoThat);
			return;
		}
		player.RemoveInvItem(invItem - INVITEM_INV_FIRST);
	}
	GuestInventoryChanged(player);
}

// X: drop the item on the ground in front of the guest, through the same
// command a remote player's drop arrives as.
void GuestInventoryDrop(Guest &guest)
{
	Player &player = Players[guest.playerId];
	const int invItem = GuestItemAt(player, guest.slot);
	if (invItem < 0)
		return;
	const Item &item = *GuestItem(player, invItem);
	if (item.IDidx == IDI_EAR)
		return; // ears come from PvP, which an offline couch game has none of
	const std::optional<Point> tile = FindAdjacentPositionForItem(player.position.tile, player._pdir);
	if (!tile) {
		player.Say(HeroSpeech::WhereWouldIPutThis);
		return;
	}
	TCmdPItem cmd {};
	cmd.bCmd = CMD_PUTITEM;
	cmd.x = static_cast<uint8_t>(tile->x);
	cmd.y = static_cast<uint8_t>(tile->y);
	cmd.def.wIndx = static_cast<_item_indexes>(Swap16LE(item.IDidx));
	cmd.def.wCI = Swap16LE(item._iCreateInfo);
	cmd.def.dwSeed = Swap32LE(item._iSeed);
	PrepareItemForNetwork(item, cmd.item);
	Send(guest.playerId, cmd);
	RemoveGuestItem(player, invItem);
	GuestInventoryChanged(player);
}

void StopGuest(Guest &guest)
{
	Player &player = Players[guest.playerId];
	guest.attackHeld = false;
	if (guest.walking) {
		guest.walking = false;
		if (player.walkpath[0] != WALK_NONE && player.destAction == ACTION_NONE)
			SendLoc(guest.playerId, CMD_WALKXY, player.position.future);
	}
}

void CloseGuestSpeech(Guest &guest)
{
	if (guest.speech == TEXT_NONE)
		return;
	// Its voice stops with it, unless another speech has taken the stream since.
	const SfxID sfx = SpeechSfx(guest.speech, Players[guest.playerId]);
	if (Speeches[guest.speech].scrlltxt && effect_is_playing(sfx))
		stream_stop();
	guest.speech = TEXT_NONE;
	guest.speechLines.clear();
	guest.speechTop = 0;
}

void SetGuestInventoryOpen(Guest &guest, bool open)
{
	if (guest.inventoryOpen == open)
		return;
	guest.inventoryOpen = open;
	if (!open)
		guest.itemTool = GuestItemTool::None;
	if (!open && guest.page == GuestPage::Shop) {
		// Leaving the merchant: nothing pending stays behind.
		guest.page = GuestPage::Items;
		guest.shopConfirm = false;
		guest.wirtPaid = false;
		CloseGuestSpeech(guest);
	}
	guest.navDirection = { AxisDirectionX_NONE, AxisDirectionY_NONE };
	guest.navTicks = 0;
	if (open)
		StopGuest(guest);
}

// The pad is gone: release everything it held and keep the hero standing.
void DisconnectGuest(Guest &guest)
{
	SetGuestInventoryOpen(guest, false);
	StopGuest(guest);
	guest.leaveConfirm = false;
	SetControllerDeviceClaimed(guest.device, false);
	guest.device = -1;
}

// The guest waiting longest for a pad gets the lowest seat first.
Guest *GuestWaitingForPad()
{
	Guest *waiting = nullptr;
	for (Guest &guest : Guests) {
		if (guest.device == -1 && (waiting == nullptr || guest.seat < waiting->seat))
			waiting = &guest;
	}
	return waiting;
}

// Stick or d-pad: one step at once, then key-repeat while held.
void UpdateGuestInventoryCursor(Guest &guest)
{
	const AxisDirection dir = GuestDirection(guest);
	if (NavStep(dir, guest.navDirection, guest.navTicks))
		MoveGuestSlot(guest, dir);
}

constexpr int StatCount = 4;
constexpr std::array<_cmd_id, StatCount> AddStatCommands { CMD_ADDSTR, CMD_ADDMAG, CMD_ADDDEX, CMD_ADDVIT };
// Bottom-left corners of the stat buttons on the character sheet (as DrawStatButtons).
constexpr std::array<int, StatCount> StatButtonBottom { 157, 185, 214, 242 };

bool CanRaiseStat(const Player &player, int row)
{
	const auto attribute = static_cast<CharacterAttribute>(row);
	return player._pStatPts > 0 && player.GetBaseAttributeValue(attribute) < player.GetMaximumAttributeValue(attribute);
}

// A on a stat: one point, sent with the guest as sender like pad 1's stat button.
void GuestAddStatPoint(Guest &guest)
{
	Player &player = Players[guest.playerId];
	if (!CanRaiseStat(player, guest.statRow))
		return;
	SendParam1(guest.playerId, AddStatCommands[guest.statRow], 1);
	player._pStatPts -= 1;
}

void UpdateGuestStatCursor(Guest &guest)
{
	const AxisDirection dir = GuestDirection(guest);
	if (!NavStep(dir, guest.navDirection, guest.navTicks) || dir.y == AxisDirectionY_NONE)
		return;
	guest.statRow = (guest.statRow + (dir.y == AxisDirectionY_DOWN ? 1 : StatCount - 1)) % StatCount;
}

// LB/RB: the previous or next page of the guest's panel.
void TurnGuestPage(Guest &guest, int dir)
{
	const int page = (static_cast<int>(guest.page) + dir + GuestPageCount) % GuestPageCount;
	guest.page = static_cast<GuestPage>(page);
	guest.navDirection = { AxisDirectionX_NONE, AxisDirectionY_NONE };
	guest.navTicks = 0;
}

// The guest's spellbook: up/down pick an entry, left/right turn the book's page.
void UpdateGuestBookCursor(Guest &guest)
{
	const AxisDirection dir = GuestDirection(guest);
	if (!NavStep(dir, guest.navDirection, guest.navTicks))
		return;
	constexpr size_t Entries = 7;
	const size_t tabs = SpellBookTabCount();
	if (dir.y != AxisDirectionY_NONE)
		guest.bookEntry = (guest.bookEntry + (dir.y == AxisDirectionY_DOWN ? 1 : Entries - 1)) % Entries;
	else if (dir.x != AxisDirectionX_NONE)
		guest.bookTab = (guest.bookTab + (dir.x == AxisDirectionX_RIGHT ? 1 : tabs - 1)) % tabs;
}

// A in the spellbook: X casts the selected entry from now on (as a click in
// pad 1's spellbook readies it). Cursor spells stay pad 1's.
void GuestReadyBookEntry(Guest &guest)
{
	Player &player = Players[guest.playerId];
	const SpellID spell = SpellBookEntry(player, guest.bookTab, guest.bookEntry);
	if (!IsValidSpell(spell))
		return;
	const SpellType type = SpellBookEntryType(player, spell);
	if (type == SpellType::Invalid)
		return;
	if (!HasGuestSpell(player, spell, type)) {
		player.Say(HeroSpeech::ICantDoThat);
		return;
	}
	ReadyGuestSpell(guest, { spell, type });
}

// Guest shops. A guest next to Griswold, Adria, Pepin, Wirt or Cain presses A:
// that merchant's shop opens in the guest's own panel (Ogden, Gillian and Farnham
// offer only talk). The stock is the town's, shared with pad 1; gold, items and
// pending confirmations are the guest's own, and the world, pad 1 and the other
// guests keep going meanwhile.

// Talking (A next to a townsperson): the towner's own talk function runs for the
// guest, so quests advance and quest items are handed in exactly as for pad 1
// (TalkToTownerFor). What the towner says shows in the guest's panel; when the
// towner would open their store, the guest gets the shop or talk menu instead.
Towner *NearbyTowner(const Player &player)
{
	Towner *nearest = nullptr;
	int best = INT_MAX;
	for (Towner &towner : Towners) {
		const int distance = player.position.tile.WalkingDistance(towner.position);
		if (distance <= 2 && distance < best) {
			best = distance;
			nearest = &towner;
		}
	}
	return nearest;
}

void ShowGuestSpeech(Guest &guest, _speech_id speech, bool closesPanel)
{
	constexpr int TextWidth = SidePanelSize.width - 20;
	CloseGuestSpeech(guest);
	const Player &player = Players[guest.playerId];
	PlaySFX(SpeechSfx(speech, player));
	if (!Speeches[speech].scrlltxt) {
		if (closesPanel)
			SetGuestInventoryOpen(guest, false);
		return;
	}
	guest.speech = speech;
	guest.speechClosesPanel = closesPanel;
	guest.speechTop = 0;
	const std::string text = WordWrapString(_(Speeches[speech].txtstr), TextWidth, GameFont12);
	size_t previous = 0;
	while (true) {
		const size_t next = text.find('\n', previous);
		guest.speechLines.emplace_back(text.substr(previous, next - previous));
		if (next == std::string::npos)
			break;
		previous = next + 1;
	}
}

void OpenGuestShop(Guest &guest, _talker_id towner);

void GuestTalkToTowner(Guest &guest, Towner &towner)
{
	Player &player = Players[guest.playerId];
	const TownerTalkResult talk = TalkToTownerFor(player, towner);
	if (talk.opensStore) {
		if (talk.speech != TEXT_NONE)
			PlaySFX(SpeechSfx(talk.speech, player)); // the greeting
		OpenGuestShop(guest, towner._ttype);
		return;
	}
	if (talk.speech != TEXT_NONE) {
		SetGuestInventoryOpen(guest, true);
		guest.page = GuestPage::Shop;
		guest.shopTowner = towner._ttype;
		guest.shopList = ShopList::Menu;
		guest.shopRow = 0;
		guest.shopConfirm = false;
		guest.shopMessage.clear();
		ShowGuestSpeech(guest, talk.speech, true);
	}
}

void OpenGuestShop(Guest &guest, _talker_id towner)
{
	Player &player = Players[guest.playerId];
	SetGuestInventoryOpen(guest, true);
	guest.page = GuestPage::Shop;
	guest.shopTowner = towner;
	guest.shopList = ShopList::Menu;
	guest.shopRow = 0;
	guest.shopConfirm = false;
	guest.wirtPaid = false;
	guest.shopMessage.clear();
	CloseGuestSpeech(guest);
	if (towner == TOWN_HEALER && player._pHitPoints != player._pMaxHP) {
		// Pepin heals whoever visits him, as he heals pad 1.
		player._pHitPoints = player._pMaxHP;
		player._pHPBase = player._pMaxHPBase;
		PlaySFX(SfxID::CastHealing);
	}
}

struct ShopRow {
	std::string label;
	int price = 0;
	// Menu rows: the list the row opens; leave rows close the shop.
	ShopList opens = ShopList::Menu;
	bool leave = false;
	// List rows: the item, its stock index or the guest's inv_item.
	const Item *item = nullptr;
	int index = -1;
	// Talk rows: what the towner says.
	_speech_id speech = TEXT_NONE;
};

ShopItemKey KeyOf(const Item &item)
{
	return { item.IDidx, item._iSeed, item._iCreateInfo };
}

std::span<Item> ShopStock(_talker_id towner, ShopList list)
{
	switch (towner) {
	case TOWN_SMITH:
		if (list == ShopList::Premium)
			return { PremiumItems.data(), PremiumItems.size() };
		return { SmithItems.data(), SmithItems.size() };
	case TOWN_WITCH:
		return { WitchItems.data(), WitchItems.size() };
	case TOWN_HEALER:
		return { HealerItems.data(), HealerItems.size() };
	case TOWN_PEGBOY:
		if (BoyItem.isEmpty())
			return {};
		return { &BoyItem, 1 };
	default:
		return {};
	}
}

TalkID StockTalkID(_talker_id towner, ShopList list)
{
	switch (towner) {
	case TOWN_SMITH:
		return list == ShopList::Premium ? TalkID::SmithPremiumBuy : TalkID::SmithBuy;
	case TOWN_WITCH:
		return TalkID::WitchBuy;
	case TOWN_HEALER:
		return TalkID::HealerBuy;
	case TOWN_PEGBOY:
		return TalkID::BoyBuy;
	default:
		return TalkID::None;
	}
}

// The first items of Adria's and Pepin's stock never run out (as upstream).
int PinnedStockItems(_talker_id towner)
{
	if (towner == TOWN_WITCH)
		return 3;
	if (towner == TOWN_HEALER)
		return gbIsMultiplayer ? 3 : 2;
	return 0;
}

int BuyPrice(_talker_id towner, const Item &item)
{
	if (towner != TOWN_PEGBOY)
		return item._iIvalue;
	return gbIsHellfire ? item._iIvalue - item._iIvalue / 4 : item._iIvalue + item._iIvalue / 2;
}

// Prices as upstream's text store computes them for pad 1.
int SellPrice(const Item &item)
{
	const int value = item._iMagical != ITEM_QUALITY_NORMAL && item._iIdentified ? item._iIvalue : item._ivalue;
	return std::max(value / 4, 1);
}

int RepairPrice(const Item &item)
{
	const int due = item._iMaxDur - item._iDurability;
	if (item._iMagical != ITEM_QUALITY_NORMAL && item._iIdentified)
		return 30 * item._iIvalue * due / (item._iMaxDur * 100 * 2);
	return std::max(item._ivalue * due / (item._iMaxDur * 2), 1);
}

int RechargePrice(const Item &item)
{
	const int value = item._ivalue + GetSpellData(item._iSpell).staffCost();
	return value * (item._iMaxCharges - item._iCharges) / (item._iMaxCharges * 2);
}

constexpr int IdentifyPrice = 100;

bool NeedsRepair(const Item &item)
{
	return !item.isEmpty() && item._itype != ItemType::Misc && item._itype != ItemType::Gold
	    && item._iDurability != item._iMaxDur && item._iMaxDur != DUR_INDESTRUCTIBLE;
}

bool NeedsRecharge(const Item &item, bool worn)
{
	if (worn)
		return (item._itype == ItemType::Staff || item._iMiscId == IMISC_UNIQUE) && item._iCharges != item._iMaxCharges;
	return (item._itype == ItemType::Staff && item._iCharges != item._iMaxCharges)
	    || ((item._iMiscId == IMISC_UNIQUE || item._iMiscId == IMISC_STAFF) && item._iCharges < item._iMaxCharges);
}

bool NeedsIdentify(const Item &item)
{
	return !item.isEmpty() && item._iMagical != ITEM_QUALITY_NORMAL && !item._iIdentified;
}

std::vector<ShopRow> ShopRows(const Guest &guest)
{
	const Player &player = Players[guest.playerId];
	std::vector<ShopRow> rows;
	const auto menu = [&](std::string_view label, ShopList opens, int price = 0) {
		rows.push_back({ .label = std::string(label), .price = price, .opens = opens });
	};
	const auto own = [&](int invItem, int price) {
		const Item *item = GuestItem(player, invItem);
		rows.push_back({ .label = std::string(item->getName()), .price = price, .item = item, .index = invItem });
	};
	switch (guest.shopList) {
	case ShopList::Menu:
		switch (guest.shopTowner) {
		case TOWN_SMITH:
			menu(_("Buy basic items"), ShopList::Buy);
			menu(_("Buy premium items"), ShopList::Premium);
			menu(_("Sell items"), ShopList::Sell);
			menu(_("Repair items"), ShopList::Repair);
			break;
		case TOWN_WITCH:
			menu(_("Buy items"), ShopList::Buy);
			menu(_("Sell items"), ShopList::Sell);
			menu(_("Recharge staves"), ShopList::Recharge);
			break;
		case TOWN_HEALER:
			menu(_("Buy items"), ShopList::Buy);
			break;
		case TOWN_PEGBOY:
			if (!BoyItem.isEmpty())
				menu(guest.wirtPaid ? _("What have you got?") : _("What have you got? (50 gold)"), ShopList::Buy, guest.wirtPaid ? 0 : 50);
			break;
		case TOWN_STORY:
			menu(_("Identify an item"), ShopList::Identify);
			break;
		default:
			break;
		}
		if (!gbIsSpawn) // as upstream's store: no talking in the shareware
			menu(FormatRuntime(_("Talk to {:s}"), GetTownerShortName(guest.shopTowner)), ShopList::Talk);
		rows.push_back({ .label = std::string(_("Leave")), .leave = true });
		break;
	case ShopList::Talk:
		// Upstream's StartTalk: the logged active quests this towner speaks about, then gossip.
		for (const Quest &quest : Quests) {
			if (quest._qactive != QUEST_ACTIVE || !quest._qlog)
				continue;
			const _speech_id dialog = GetTownerQuestDialog(guest.shopTowner, quest._qidx);
			if (dialog != TEXT_NONE)
				rows.push_back({ .label = std::string(_(QuestsData[quest._qidx]._qlstr)), .speech = dialog });
		}
		if (const Towner *towner = GetTowner(guest.shopTowner); towner != nullptr && towner->gossip != TEXT_NONE)
			rows.push_back({ .label = std::string(_("Gossip")), .speech = towner->gossip });
		break;
	case ShopList::Buy:
	case ShopList::Premium: {
		const std::span<Item> stock = ShopStock(guest.shopTowner, guest.shopList);
		for (size_t i = 0; i < stock.size(); i++) {
			if (stock[i].isEmpty())
				continue;
			rows.push_back({ .label = std::string(stock[i].getName()), .price = BuyPrice(guest.shopTowner, stock[i]), .item = &stock[i], .index = static_cast<int>(i) });
		}
		break;
	}
	case ShopList::Sell:
		for (int i = 0; i < player._pNumInv; i++) {
			const Item &item = player.InvList[i];
			if (guest.shopTowner == TOWN_SMITH ? SmithWillBuy(item) : WitchWillBuy(item))
				own(INVITEM_INV_FIRST + i, SellPrice(item));
		}
		for (int i = 0; i < MaxBeltItems; i++) {
			const Item &item = player.SpdList[i];
			if (guest.shopTowner == TOWN_SMITH ? SmithWillBuy(item) : WitchWillBuy(item))
				own(INVITEM_BELT_FIRST + i, SellPrice(item));
		}
		break;
	case ShopList::Repair:
		for (const inv_body_loc location : { INVLOC_HEAD, INVLOC_CHEST, INVLOC_HAND_LEFT, INVLOC_HAND_RIGHT }) {
			const Item &item = player.InvBody[location];
			if (NeedsRepair(item) && RepairPrice(item) > 0)
				own(location, RepairPrice(item));
		}
		for (int i = 0; i < player._pNumInv; i++) {
			const Item &item = player.InvList[i];
			if (NeedsRepair(item) && RepairPrice(item) > 0)
				own(INVITEM_INV_FIRST + i, RepairPrice(item));
		}
		break;
	case ShopList::Recharge:
		if (NeedsRecharge(player.InvBody[INVLOC_HAND_LEFT], true))
			own(INVLOC_HAND_LEFT, RechargePrice(player.InvBody[INVLOC_HAND_LEFT]));
		for (int i = 0; i < player._pNumInv; i++) {
			if (NeedsRecharge(player.InvList[i], false))
				own(INVITEM_INV_FIRST + i, RechargePrice(player.InvList[i]));
		}
		break;
	case ShopList::Identify:
		for (const inv_body_loc location : { INVLOC_HEAD, INVLOC_CHEST, INVLOC_HAND_LEFT, INVLOC_HAND_RIGHT, INVLOC_RING_LEFT, INVLOC_RING_RIGHT, INVLOC_AMULET }) {
			if (NeedsIdentify(player.InvBody[location]))
				own(location, IdentifyPrice);
		}
		for (int i = 0; i < player._pNumInv; i++) {
			if (NeedsIdentify(player.InvList[i]))
				own(INVITEM_INV_FIRST + i, IdentifyPrice);
		}
		break;
	}
	return rows;
}

// Where a bought item goes, as upstream's StoreAutoPlace does it for pad 1:
// worn if it can be, else the belt, else the pack. No network message: the
// guest's own hero changes directly, as every guest inventory change does.
bool GuestStorePlace(Player &player, const Item &item, bool persist)
{
	if (AutoEquipEnabled(player, item) && AutoEquip(player, item, persist, false))
		return true;
	if (AutoPlaceItemInBelt(player, item, persist, false))
		return true;
	return persist ? AutoPlaceItemInInventory(player, item) : CanFitItemInInventory(player, item);
}

void ShopBack(Guest &guest)
{
	if (guest.speech != TEXT_NONE) {
		const bool closesPanel = guest.speechClosesPanel;
		CloseGuestSpeech(guest);
		if (closesPanel)
			SetGuestInventoryOpen(guest, false);
		return;
	}
	if (guest.shopConfirm) {
		guest.shopConfirm = false;
		return;
	}
	if (guest.shopList == ShopList::Menu) {
		SetGuestInventoryOpen(guest, false);
		return;
	}
	// Back on the menu, on the row that opened this list.
	const ShopList from = guest.shopList;
	guest.shopList = ShopList::Menu;
	guest.shopRow = 0;
	const std::vector<ShopRow> rows = ShopRows(guest);
	for (size_t i = 0; i < rows.size(); i++) {
		if (!rows[i].leave && rows[i].opens == from)
			guest.shopRow = static_cast<int>(i);
	}
}

std::optional<size_t> FindShopRow(const std::vector<ShopRow> &rows, const ShopItemKey &key)
{
	for (size_t i = 0; i < rows.size(); i++) {
		if (rows[i].item != nullptr && KeyOf(*rows[i].item) == key)
			return i;
	}
	return std::nullopt;
}

void BuyFromStock(Guest &guest, const ShopRow &row)
{
	Player &player = Players[guest.playerId];
	const _talker_id towner = guest.shopTowner;
	Item item = *row.item;
	const bool pinned = guest.shopList == ShopList::Buy && row.index < PinnedStockItems(towner);
	if (pinned)
		item._iSeed = AdvanceRndSeed(); // a fresh copy of an item that never runs out
	if (IsAnyOf(towner, TOWN_SMITH, TOWN_HEALER) && item._iMagical == ITEM_QUALITY_NORMAL)
		item._iIdentified = false;
	TakePlayerInventoryGold(player, row.price);
	GuestStorePlace(player, item, true);
	if (towner == TOWN_PEGBOY) {
		BoyItem.clear();
		guest.wirtPaid = false;
		guest.shopList = ShopList::Menu;
		guest.shopRow = 0;
	} else if (guest.shopList == ShopList::Premium) {
		// The town's stock follows pad 1's hero, as SetupTownStores does.
		ReplacePremium(*MyPlayer, row.index);
	} else if (!pinned) {
		switch (towner) {
		case TOWN_SMITH:
			SmithItems.erase(SmithItems.begin() + row.index);
			break;
		case TOWN_WITCH:
			WitchItems.erase(WitchItems.begin() + row.index);
			break;
		case TOWN_HEALER:
			HealerItems.erase(HealerItems.begin() + row.index);
			break;
		default:
			break;
		}
	}
	GuestInventoryChanged(player);
	if (!pinned)
		RefreshStoreAfterStockChange(StockTalkID(towner, guest.shopList == ShopList::Premium ? ShopList::Premium : ShopList::Buy));
}

bool SellToMerchant(Guest &guest, const ShopRow &row)
{
	Player &player = Players[guest.playerId];
	const InventorySnapshot before(player);
	RemoveGuestItem(player, row.index);
	if (AddGoldToInventory(player, row.price) != 0) {
		before.Restore(player);
		return false;
	}
	player._pGold += row.price;
	GuestInventoryChanged(player);
	return true;
}

Item &GuestItemMut(Player &player, int invItem)
{
	return const_cast<Item &>(*GuestItem(player, invItem));
}

// A on a row: open a menu entry, or ask to confirm; A again carries it out.
void GuestShopPrimary(Guest &guest)
{
	Player &player = Players[guest.playerId];
	if (guest.speech != TEXT_NONE) {
		ShopBack(guest);
		return;
	}
	std::vector<ShopRow> rows = ShopRows(guest);
	if (rows.empty()) {
		ShopBack(guest);
		return;
	}
	guest.shopRow = std::clamp(guest.shopRow, 0, static_cast<int>(rows.size()) - 1);
	guest.shopMessage.clear();
	if (guest.shopList == ShopList::Menu) {
		const ShopRow &row = rows[guest.shopRow];
		if (row.leave) {
			SetGuestInventoryOpen(guest, false);
			return;
		}
		if (row.price > 0) { // Wirt's 50 gold for a look
			if (player._pGold < row.price) {
				guest.shopMessage = _("You do not have enough gold");
				return;
			}
			TakePlayerInventoryGold(player, row.price);
			guest.wirtPaid = true;
		}
		guest.shopList = row.opens;
		guest.shopRow = 0;
		return;
	}
	if (guest.shopList == ShopList::Talk) {
		ShowGuestSpeech(guest, rows[guest.shopRow].speech, false);
		return;
	}

	if (!guest.shopConfirm) {
		const ShopRow &row = rows[guest.shopRow];
		const bool buying = IsAnyOf(guest.shopList, ShopList::Buy, ShopList::Premium);
		if (guest.shopList != ShopList::Sell && player._pGold < row.price) {
			guest.shopMessage = _("You do not have enough gold");
			return;
		}
		if (buying && !GuestStorePlace(player, *row.item, false)) {
			guest.shopMessage = _("You do not have enough room in inventory");
			return;
		}
		guest.shopConfirm = true;
		guest.shopKey = KeyOf(*row.item);
		return;
	}

	// The confirmed item, wherever the lists have moved it meanwhile.
	guest.shopConfirm = false;
	const std::optional<size_t> found = FindShopRow(rows, guest.shopKey);
	if (!found) {
		guest.shopMessage = _("That item is gone");
		return;
	}
	guest.shopRow = static_cast<int>(*found);
	const ShopRow &row = rows[*found];
	if (guest.shopList != ShopList::Sell && player._pGold < row.price) {
		guest.shopMessage = _("You do not have enough gold");
		return;
	}
	switch (guest.shopList) {
	case ShopList::Buy:
	case ShopList::Premium:
		if (!GuestStorePlace(player, *row.item, false)) {
			guest.shopMessage = _("You do not have enough room in inventory");
			return;
		}
		BuyFromStock(guest, row);
		break;
	case ShopList::Sell:
		if (!SellToMerchant(guest, row)) {
			guest.shopMessage = _("You do not have enough room in inventory");
			return;
		}
		break;
	case ShopList::Repair: {
		Item &item = GuestItemMut(player, row.index);
		item._iDurability = item._iMaxDur;
		TakePlayerInventoryGold(player, row.price);
		GuestInventoryChanged(player);
		break;
	}
	case ShopList::Recharge: {
		Item &item = GuestItemMut(player, row.index);
		item._iCharges = item._iMaxCharges;
		TakePlayerInventoryGold(player, row.price);
		GuestInventoryChanged(player);
		break;
	}
	case ShopList::Identify:
		GuestItemMut(player, row.index)._iIdentified = true;
		TakePlayerInventoryGold(player, row.price);
		GuestInventoryChanged(player);
		break;
	default:
		break;
	}
	PlaySFX(SfxID::ItemGold);
	const int count = static_cast<int>(ShopRows(guest).size());
	guest.shopRow = std::clamp(guest.shopRow, 0, std::max(0, count - 1));
}

void UpdateGuestShop(Guest &guest)
{
	if (leveltype != DTYPE_TOWN) {
		SetGuestInventoryOpen(guest, false);
		return;
	}
	if (guest.speech != TEXT_NONE) {
		const AxisDirection dir = GuestDirection(guest);
		if (!NavStep(dir, guest.navDirection, guest.navTicks) || dir.y == AxisDirectionY_NONE)
			return;
		const int last = std::max(0, static_cast<int>(guest.speechLines.size()) - GuestSpeechLines);
		guest.speechTop = std::clamp(guest.speechTop + (dir.y == AxisDirectionY_DOWN ? 1 : -1), 0, last);
		return;
	}
	const std::vector<ShopRow> rows = ShopRows(guest);
	if (guest.shopConfirm) {
		// The selection follows the confirmed item; it may also be gone.
		if (const std::optional<size_t> found = FindShopRow(rows, guest.shopKey); found) {
			guest.shopRow = static_cast<int>(*found);
		} else {
			guest.shopConfirm = false;
			guest.shopMessage = _("That item is gone");
		}
		return;
	}
	const int count = static_cast<int>(rows.size());
	guest.shopRow = std::clamp(guest.shopRow, 0, std::max(0, count - 1));
	const AxisDirection dir = GuestDirection(guest);
	if (!NavStep(dir, guest.navDirection, guest.navTicks) || dir.y == AxisDirectionY_NONE || count == 0)
		return;
	guest.shopRow = (guest.shopRow + (dir.y == AxisDirectionY_DOWN ? 1 : count - 1)) % count;
}

// Guests' panels sit side by side from the left edge, by seat, so a panel
// never moves when another guest opens or closes theirs. Pad 1's own panel
// stays on the right.
Point GuestPanelOrigin(const Surface &out, size_t seat)
{
	const Point left = GetLeftPanel().position;
	const int x = std::clamp(left.x + static_cast<int>(seat) * SidePanelSize.width, 0, std::max(0, out.w() - SidePanelSize.width));
	const int y = std::clamp(left.y, 0, std::max(0, out.h() - GuestPanelHeight));
	return { x, y };
}

void DrawSlotFrame(const Surface &out, Rectangle rect, uint8_t color)
{
	for (int i = 0; i < 2; i++) {
		DrawHorizontalLine(out, rect.position + Displacement { 0, i }, rect.size.width, color);
		DrawHorizontalLine(out, rect.position + Displacement { 0, rect.size.height - 1 - i }, rect.size.width, color);
		DrawVerticalLine(out, rect.position + Displacement { i, 0 }, rect.size.height, color);
		DrawVerticalLine(out, rect.position + Displacement { rect.size.width - 1 - i, 0 }, rect.size.height, color);
	}
}

UiFlags ItemNameColor(const Item &item)
{
	switch (item._iMagical) {
	case ITEM_QUALITY_MAGIC:
		return UiFlags::ColorBlue;
	case ITEM_QUALITY_UNIQUE:
		return UiFlags::ColorWhitegold;
	default:
		return UiFlags::ColorWhite;
	}
}

void DrawGuestInventory(const Surface &out, const Guest &guest, size_t seat)
{
	const Player &player = Players[guest.playerId];
	const Point origin = GuestPanelOrigin(out, seat);
	const int highlight = GuestItemAt(player, guest.slot);
	DrawInvPanel(out, player, origin, highlight < INVITEM_BELT_FIRST ? highlight : -1);

	DrawHalfTransparentRectTo(out, origin.x, origin.y + SidePanelSize.height, SidePanelSize.width, GuestPanelHeight - SidePanelSize.height);
	for (int i = 0; i < BeltSlotCount; i++) {
		const Rectangle rect = GuestSlotRect(SLOTXY_BELT_FIRST + i);
		const Point position = origin + Displacement { rect.position.x, rect.position.y + INV_SLOT_SIZE_PX };
		const Item &item = player.SpdList[i];
		if (item.isEmpty())
			continue;
		InvDrawSlotBack(out, position, InventorySlotSizeInPixels, item._iMagical);
		const ClxSprite sprite = GetInvItemSprite(item._iCurs + CURSOR_FIRSTITEM);
		if (highlight == INVITEM_BELT_FIRST + i)
			ClxDrawOutline(out, GetOutlineColor(item, true), position, sprite);
		DrawItem(item, out, position, sprite);
	}

	const Rectangle slotRect = GuestSlotRect(guest.slot);
	DrawSlotFrame(out, { origin + Displacement { slotRect.position.x, slotRect.position.y }, slotRect.size }, PAL16_YELLOW + 2);

	const Item *item = GuestItem(player, highlight);
	const std::string title = item != nullptr && !item->isEmpty()
	    ? FormatRuntime("P{:d} {:s}: {:s}", seat + 2, player._pName, std::string_view(item->getName()))
	    : FormatRuntime("P{:d} {:s}", seat + 2, player._pName);
	const Point info = origin + Displacement { 0, GuestInfoTop };
	DrawString(out, title, { info, { SidePanelSize.width, GuestInfoLineHeight } },
	    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | (item != nullptr && !item->isEmpty() ? ItemNameColor(*item) : UiFlags::ColorWhite) });
	std::string_view hint = _("A use  X drop  Y belt  LB/RB  B close");
	switch (guest.itemTool) {
	case GuestItemTool::Identify:
		hint = _("Identify: A on an item  B cancel");
		break;
	case GuestItemTool::Repair:
		hint = _("Repair: A on an item  B cancel");
		break;
	case GuestItemTool::Recharge:
		hint = _("Recharge: A on a staff  B cancel");
		break;
	case GuestItemTool::Oil:
		hint = _("Oil: A on an item  B cancel");
		break;
	case GuestItemTool::None:
		break;
	}
	DrawString(out, hint, { info + Displacement { 0, GuestInfoLineHeight }, { SidePanelSize.width, GuestInfoLineHeight } },
	    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhite });
}

void DrawGuestCharacter(const Surface &out, const Guest &guest, size_t seat)
{
	Player &player = Players[guest.playerId];
	const Point origin = GuestPanelOrigin(out, seat);
	// The sheet's fields read InspectPlayer; it shows the guest only while drawn.
	Player *const inspected = InspectPlayer;
	InspectPlayer = &player;
	DrawChrPanel(out, origin);
	InspectPlayer = inspected;

	if (player._pStatPts > 0) {
		for (int row = 0; row < StatCount; row++) {
			if (CanRaiseStat(player, row))
				ClxDraw(out, origin + Displacement { 137, StatButtonBottom[row] }, (*pChrButtons)[1 + 2 * row]);
		}
		const Rectangle button = CharPanelButtonRect[guest.statRow];
		DrawSlotFrame(out, { origin + Displacement { button.position.x - 2, button.position.y - 2 }, { button.size.width + 4, button.size.height + 4 } }, PAL16_YELLOW + 2);
	}

	DrawHalfTransparentRectTo(out, origin.x, origin.y + SidePanelSize.height, SidePanelSize.width, GuestPanelHeight - SidePanelSize.height);
	const std::string title = player._pStatPts > 0
	    ? FormatRuntime(ngettext("P{:d} {:s}: {:d} stat point to spend", "P{:d} {:s}: {:d} stat points to spend", player._pStatPts), seat + 2, player._pName, player._pStatPts)
	    : FormatRuntime("P{:d} {:s}", seat + 2, player._pName);
	const Point info = origin + Displacement { 0, GuestInfoTop };
	DrawString(out, title, { info, { SidePanelSize.width, GuestInfoLineHeight } },
	    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | (player._pStatPts > 0 ? UiFlags::ColorGold : UiFlags::ColorWhite) });
	DrawString(out, player._pStatPts > 0 ? _("Up/Down stat  A add  LB/RB  B close") : _("LB/RB pages  B close"),
	    { info + Displacement { 0, GuestInfoLineHeight }, { SidePanelSize.width, GuestInfoLineHeight } },
	    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhite });
}

std::string GuestSpellLabel(const Player &player, SpellID spell, SpellType type)
{
	if (spell == SpellID::Invalid)
		return std::string(_("no spell"));
	std::string name(pgettext("spell", GetSpellData(spell).sNameText));
	if (type == SpellType::Charges) {
		const int charges = player.InvBody[INVLOC_HAND_LEFT]._iCharges;
		return FormatRuntime(ngettext("{:s} (staff, {:d} charge)", "{:s} (staff, {:d} charges)", charges), name, charges);
	}
	if (type == SpellType::Scroll) {
		int scrolls = 0;
		for (const Item &item : InventoryAndBeltPlayerItemsRange { player }) {
			if (item.isScrollOf(spell) || item.isRuneOf(spell))
				scrolls++;
		}
		return FormatRuntime(ngettext("{:s} ({:d} scroll)", "{:s} ({:d} scrolls)", scrolls), name, scrolls);
	}
	return name;
}

void DrawGuestSpellbook(const Surface &out, const Guest &guest, size_t seat)
{
	constexpr int SmallSpellIconHeight = 38;
	Player &player = Players[guest.playerId];
	const Point origin = GuestPanelOrigin(out, seat);
	// The book's entries read InspectPlayer; it shows the guest only while drawn.
	Player *const inspected = InspectPlayer;
	InspectPlayer = &player;
	DrawSpellBookPanel(out, origin, guest.bookTab, guest.spell, guest.spellType);
	InspectPlayer = inspected;

	// The guest's own selection: a gold frame around the entry's icon and text.
	const Point icon = SpellBookIconPosition(guest.bookEntry);
	DrawSlotFrame(out, { origin + Displacement { icon.x - 3, icon.y - SmallSpellIconHeight - 2 }, { SidePanelSize.width - 2 * (icon.x - 3), SmallSpellIconHeight + 4 } }, PAL16_YELLOW + 2);

	DrawHalfTransparentRectTo(out, origin.x, origin.y + SidePanelSize.height, SidePanelSize.width, GuestPanelHeight - SidePanelSize.height);
	// What X casts is on the HUD line and framed in the book.
	const std::string title = FormatRuntime(_("P{:d} {:s}: spellbook"), seat + 2, player._pName);
	const Point info = origin + Displacement { 0, GuestInfoTop };
	DrawString(out, title, { info, { SidePanelSize.width, GuestInfoLineHeight } },
	    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhite });
	DrawString(out, _("D-pad pick  A ready  LB/RB  B close"), { info + Displacement { 0, GuestInfoLineHeight }, { SidePanelSize.width, GuestInfoLineHeight } },
	    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhite });
}

std::string_view ShopListTitle(ShopList list)
{
	switch (list) {
	case ShopList::Buy:
		return _("Buy");
	case ShopList::Premium:
		return _("Premium items");
	case ShopList::Sell:
		return _("Sell");
	case ShopList::Repair:
		return _("Repair");
	case ShopList::Recharge:
		return _("Recharge");
	case ShopList::Identify:
		return _("Identify");
	case ShopList::Talk:
		return _("Talk");
	default:
		return {};
	}
}

std::string_view EmptyShopListText(ShopList list)
{
	switch (list) {
	case ShopList::Sell:
		return _("You have nothing I want.");
	case ShopList::Repair:
		return _("You have nothing to repair.");
	case ShopList::Recharge:
		return _("You have nothing to recharge.");
	case ShopList::Identify:
		return _("You have nothing to identify.");
	default:
		return _("Nothing left to sell.");
	}
}

// One line about the selected item: what keeps the guest from using it, or its numbers.
std::string ShopItemDetail(const Player &player, const Item &item)
{
	if (!player.CanUseItem(item)) {
		return FormatRuntime(_("Needs Str {:d}, Mag {:d}, Dex {:d}"), item._iMinStr, item._iMinMag, item._iMinDex);
	}
	std::string text;
	if (item._iClass == ICLASS_WEAPON)
		text = FormatRuntime(_("Damage: {:d}-{:d}"), item._iMinDam, item._iMaxDam);
	else if (item._iClass == ICLASS_ARMOR)
		text = FormatRuntime(_("Armor: {:d}"), item._iAC);
	if (item._iMaxDur != 0 && item._iMaxDur != DUR_INDESTRUCTIBLE)
		text = StrCat(text, text.empty() ? "" : "  ", FormatRuntime(_("Dur: {:d}/{:d}"), item._iDurability, item._iMaxDur));
	if (item._iMaxCharges != 0)
		text = StrCat(text, text.empty() ? "" : "  ", FormatRuntime(_("Charges: {:d}/{:d}"), item._iCharges, item._iMaxCharges));
	if (item._iMagical != ITEM_QUALITY_NORMAL && !item._iIdentified)
		text = StrCat(text, text.empty() ? "" : "  ", _("Not identified"));
	return text;
}

void DrawGuestShop(const Surface &out, const Guest &guest, size_t seat)
{
	constexpr int Line = 18;
	constexpr int Margin = 10;
	constexpr int PriceWidth = 64;
	constexpr int VisibleRows = 12;
	const Player &player = Players[guest.playerId];
	const Point origin = GuestPanelOrigin(out, seat);
	const int width = SidePanelSize.width;
	DrawHalfTransparentRectTo(out, origin.x, origin.y, width, GuestPanelHeight);
	DrawHalfTransparentRectTo(out, origin.x, origin.y, width, GuestPanelHeight);
	const auto textAt = [&](int y, std::string_view s, UiFlags flags, int x, int w) {
		DrawString(out, s, { origin + Displacement { x, y }, { w, Line } }, { .flags = UiFlags::FontSize12 | flags });
	};
	const auto text = [&](int y, std::string_view s, UiFlags flags) {
		textAt(y, s, flags, Margin, width - 2 * Margin);
	};

	int y = 6;
	text(y, FormatRuntime("P{:d} {:s}: {:s}", seat + 2, player._pName, GetTownerFullName(guest.shopTowner)), UiFlags::AlignCenter | UiFlags::ColorWhitegold);
	y += Line;
	if (guest.speech != TEXT_NONE) {
		// What the towner says, scrolled by the guest's stick.
		const int count = static_cast<int>(guest.speechLines.size());
		for (int i = 0; i < GuestSpeechLines && guest.speechTop + i < count; i++) {
			textAt(GuestSpeechY + i * GuestSpeechLineHeight, guest.speechLines[guest.speechTop + i], UiFlags::ColorGold, Margin, width - 2 * Margin);
		}
		const int bottom = GuestPanelHeight - 4 - 2 * Line;
		if (count > GuestSpeechLines)
			text(bottom, FormatRuntime(_("Lines {:d}-{:d} of {:d}"), guest.speechTop + 1, std::min(count, guest.speechTop + GuestSpeechLines), count), UiFlags::AlignCenter | UiFlags::ColorWhite);
		text(bottom + Line, count > GuestSpeechLines ? _("Up/Down scroll  A/B close") : _("A/B close"), UiFlags::AlignCenter | UiFlags::ColorWhite);
		return;
	}
	text(y, ShopListTitle(guest.shopList), UiFlags::ColorWhitegold);
	text(y, FormatRuntime(_("Your gold: {:s}"), FormatInteger(player._pGold)), UiFlags::AlignRight | UiFlags::ColorWhitegold);
	y += Line + 4;

	const std::vector<ShopRow> rows = ShopRows(guest);
	const int count = static_cast<int>(rows.size());
	const int selected = std::clamp(guest.shopRow, 0, std::max(0, count - 1));
	if (rows.empty()) {
		text(y, EmptyShopListText(guest.shopList), UiFlags::ColorWhite);
	}
	const int first = std::clamp(selected - VisibleRows / 2, 0, std::max(0, count - VisibleRows));
	for (int i = first; i < std::min(count, first + VisibleRows); i++) {
		const ShopRow &row = rows[i];
		const int rowY = y + (i - first) * Line;
		const bool isSelected = i == selected;
		UiFlags color = UiFlags::ColorWhite;
		if (row.item != nullptr) {
			color = !player.CanUseItem(*row.item) ? UiFlags::ColorRed : ItemNameColor(*row.item);
		}
		if (isSelected) {
			DrawSlotFrame(out, { origin + Displacement { Margin - 4, rowY - 1 }, { width - 2 * Margin + 8, Line } }, guest.shopConfirm ? PAL16_RED + 2 : PAL16_YELLOW + 2);
			if (row.item == nullptr)
				color = UiFlags::ColorGold;
		}
		textAt(rowY, row.label, color, Margin, width - 2 * Margin - (row.price > 0 ? PriceWidth : 0));
		if (row.price > 0)
			text(rowY, FormatInteger(row.price), UiFlags::AlignRight | UiFlags::ColorWhitegold);
	}
	if (count > VisibleRows) {
		text(y + VisibleRows * Line, FormatRuntime(_("{:d} of {:d}"), selected + 1, count), UiFlags::AlignCenter | UiFlags::ColorWhite);
	}

	int bottom = GuestPanelHeight - 4 - 3 * Line;
	if (count > 0 && rows[selected].item != nullptr)
		text(bottom, ShopItemDetail(player, *rows[selected].item), UiFlags::AlignCenter | (player.CanUseItem(*rows[selected].item) ? UiFlags::ColorWhite : UiFlags::ColorRed));
	bottom += Line;
	if (guest.shopConfirm && count > 0) {
		std::string_view question;
		switch (guest.shopList) {
		case ShopList::Sell:
			question = _("Sell it for {:s} gold? A yes, B no");
			break;
		case ShopList::Repair:
			question = _("Repair it for {:s} gold? A yes, B no");
			break;
		case ShopList::Recharge:
			question = _("Recharge it for {:s} gold? A yes, B no");
			break;
		case ShopList::Identify:
			question = _("Identify it for {:s} gold? A yes, B no");
			break;
		default:
			question = _("Buy it for {:s} gold? A yes, B no");
			break;
		}
		text(bottom, FormatRuntime(question, FormatInteger(rows[selected].price)), UiFlags::AlignCenter | UiFlags::ColorGold);
	} else if (!guest.shopMessage.empty()) {
		text(bottom, guest.shopMessage, UiFlags::AlignCenter | UiFlags::ColorRed);
	}
	bottom += Line;
	text(bottom, guest.shopList == ShopList::Menu ? _("Up/Down pick  A choose  B leave") : _("Up/Down pick  A choose  B back"), UiFlags::AlignCenter | UiFlags::ColorWhite);
}

// Shared camera. Positions are world pixels of a hero's feet, the way the
// renderer places tiles: x grows with (tile.x - tile.y), y with (tile.x + tile.y).
Point TilePixel(Point tile)
{
	return { (tile.x - tile.y) * TILE_WIDTH / 2, (tile.x + tile.y) * TILE_HEIGHT / 2 };
}

bool IsOnSharedScreen(const Player &player)
{
	return player.plractive && player.isOnActiveLevel() && !player.hasNoLife() && player._pmode != PM_DEATH;
}

// Every hero the camera keeps in view: MyPlayer and the guests, alive and on this level.
std::vector<const Player *> ScreenHeroes()
{
	std::vector<const Player *> heroes;
	if (IsOnSharedScreen(*MyPlayer))
		heroes.push_back(MyPlayer);
	for (const Guest &guest : Guests) {
		const Player &player = Players[guest.playerId];
		if (IsOnSharedScreen(player))
			heroes.push_back(&player);
	}
	return heroes;
}

struct PixelBox {
	Point min;
	Point max;
	void add(Point p)
	{
		min = { std::min(min.x, p.x), std::min(min.y, p.y) };
		max = { std::max(max.x, p.x), std::max(max.y, p.y) };
	}
	int width() const { return max.x - min.x; }
	int height() const { return max.y - min.y; }
};

// How far apart the party's feet may be, in world pixels. The party's middle
// is the screen's middle; every hero keeps a sprite's width from the sides, a
// sprite's height (about 100 px) from the top and clears the control panel at
// the bottom.
Size SharedCameraRoom()
{
	const int zoom = *GetOptions().Graphics.zoom ? 2 : 1;
	const int width = gnScreenWidth > 0 ? gnScreenWidth : 640;
	const int height = gnScreenHeight > 0 ? gnScreenHeight : 480;
	const int vertical = std::max(100, GetMainPanel().size.height + TILE_HEIGHT / 2);
	return { std::max(width - 2 * TILE_WIDTH, TILE_WIDTH) / zoom,
		std::max(height - 2 * vertical, TILE_HEIGHT) / zoom };
}

// The camera's centre in world pixels, set once per frame by UpdateSharedCamera.
Point CameraFocus;

} // namespace

bool IsLocalCoopAvailable()
{
	return gbIsMultiplayer && IsLoopback && MyPlayer != nullptr;
}

size_t LocalGuestCount()
{
	return Guests.size();
}

bool IsLocalGuestWaitingForPad(const Player &player)
{
	return std::any_of(Guests.begin(), Guests.end(), [&player](const Guest &g) { return g.playerId == player.getId() && g.device == -1; });
}

bool IsLocalGuest(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return true;
	}
	return false;
}

bool IsLocalPlayer(const Player &player)
{
	return &player == MyPlayer || (!Guests.empty() && IsLocalGuest(player));
}

void LocalGuestSpellReachesHero(const Player &caster, SpellID spell)
{
	for (Guest &guest : Guests) {
		if (&Players[guest.playerId] != &caster)
			continue;
		const int id = std::exchange(guest.spellTarget, -1);
		if (id < 0)
			return;
		const Player &target = Players[id];
		// Whoever got up or fell meanwhile: the mana is spent, as with pad 1's cursor.
		if (!target.plractive || !target.isOnActiveLevel() || IsFallen(target) != (spell == SpellID::Resurrect))
			return;
		SendParam1(guest.playerId, spell == SpellID::Resurrect ? CMD_RESURRECT : CMD_HEALOTHER, static_cast<uint16_t>(id));
		return;
	}
}

void LocalGuestItemSpell(const Player &caster, SpellID spell)
{
	for (Guest &guest : Guests) {
		if (&Players[guest.playerId] != &caster)
			continue;
		// The guest's panel opens on its items (a merchant it went to meanwhile is left).
		if (guest.page != GuestPage::Items)
			SetGuestInventoryOpen(guest, false);
		guest.page = GuestPage::Items;
		SetGuestInventoryOpen(guest, true);
		guest.itemTool = spell == SpellID::Identify ? GuestItemTool::Identify
		    : spell == SpellID::ItemRepair          ? GuestItemTool::Repair
		                                            : GuestItemTool::Recharge;
		return;
	}
}

int LocalGuestOnDevice(SDL_JoystickID device)
{
	const Guest *guest = FindGuest(device);
	return guest != nullptr ? guest->playerId : -1;
}

void SendGuestCommand(uint8_t playerId, const std::byte *data, size_t size)
{
	PendingCommands.push_back({ playerId, std::vector<std::byte>(data, data + size) });
}

void ProcessGuestCommands()
{
	std::vector<PendingCommand> commands;
	commands.swap(PendingCommands);
	for (const PendingCommand &command : commands) {
		if (!IsLocalGuest(Players[command.playerId]))
			continue; // the guest left after queuing it
		for (size_t offset = 0; offset < command.data.size();) {
			const size_t parsed = ParseCmd(command.playerId, reinterpret_cast<const TCmd *>(&command.data[offset]), command.data.size() - offset);
			if (parsed == 0)
				break;
			offset += parsed;
		}
	}
}

namespace {

bool JoinWithHero(SDL_JoystickID device, HeroChoice choice, const std::string &account)
{
	const size_t seat = FreeSeat();
	if (!IsLocalCoopAvailable() || device == -1 || FindGuest(device) != nullptr || seat >= MaxLocalGuests)
		return false;
	if (choice.saveNumber && IsSaveInPlay(*choice.saveNumber))
		return false; // another pad joined with this hero meanwhile

	std::optional<uint8_t> freeId;
	for (size_t i = 0; i < Players.size(); i++) {
		if (i != MyPlayerId && !Players[i].plractive) {
			freeId = static_cast<uint8_t>(i);
			break;
		}
	}
	if (!freeId)
		return false;

	Player &player = Players[*freeId];
	const Player &myPlayer = *MyPlayer;
	player = {};
	LoadGuestHero(player, choice, seat);

	player.plrlevel = myPlayer.plrlevel;
	player.plrIsOnSetLevel = myPlayer.plrIsOnSetLevel;
	player.position.tile = myPlayer.position.tile;
	player.position.future = myPlayer.position.tile;
	player.position.old = myPlayer.position.tile;
	player._pLvlChanging = false;
	player.plractive = true;
	gbActivePlayers++;

	Guests.push_back({ *freeId, device, choice.saveNumber, seat });
	SetControllerDeviceClaimed(device, true);
	Guest &guest = Guests.back();
	guest.account = account;
	if (!account.empty()) {
		wz::TouchAccount(account);
		wz::SetAccountHero(account, player._pName);
		RegisterSeatHero(account, player, choice.saveNumber);
	}

	if (player.isOnActiveLevel()) {
		InitPlayerGFX(player);
		InitPlayer(player, true);
		SyncInitPlrPos(player);
		ChangeLightXY(player.lightId, player.position.tile);
		ChangeVisionXY(player.getId(), player.position.tile);
		StartStand(player, Direction::South);
	}
	ReadyGuestSpell(guest, FirstGuestSpell(player));

	EventPlrMsg(FormatRuntime(_("{:s} joined as player {:d}"), player._pName, seat + 2));
	SaveWarpStateNow();
	return true;
}

void RemoveJoiner(SDL_JoystickID device, bool releaseDevice)
{
	const auto it = std::find_if(Joiners.begin(), Joiners.end(), [device](const Joiner &j) { return j.device == device; });
	if (it == Joiners.end())
		return;
	Joiners.erase(it);
	if (releaseDevice)
		SetControllerDeviceClaimed(device, false);
}

std::string JoinerAccount(const Joiner &joiner)
{
	if (joiner.account >= 0 && joiner.account < static_cast<int>(joiner.accounts.size()))
		return joiner.accounts[joiner.account].id;
	return {};
}

// The hero list of the joiner's account, the account's last hero selected
// (its settings apply at once while cycling accounts).
void RefreshJoinerChoices(Joiner &joiner)
{
	const std::string account = JoinerAccount(joiner);
	joiner.choices = HeroChoices(account);
	joiner.selected = 0;
	if (account.empty())
		return;
	const std::string preferred = wz::AccountHero(account);
	for (size_t i = 0; i < joiner.choices.size(); i++) {
		if (!preferred.empty() && joiner.choices[i].heroName == preferred) {
			joiner.selected = static_cast<int>(i);
			break;
		}
	}
}

void RefreshJoinerAccounts(Joiner &joiner, std::string_view keep = {})
{
	if (!wz::Linked())
		return;
	const std::string current = keep.empty() ? JoinerAccount(joiner) : std::string(keep);
	const std::vector<std::string> taken = TakenAccounts(&joiner);
	joiner.accounts.clear();
	for (wz::Account &a : wz::Accounts()) {
		if (std::find(taken.begin(), taken.end(), a.id) == taken.end())
			joiner.accounts.push_back(std::move(a));
	}
	joiner.account = 0;
	for (size_t i = 0; i < joiner.accounts.size(); i++) {
		if (joiner.accounts[i].id == current)
			joiner.account = static_cast<int>(i);
	}
	// With every account in use, the row starts on "No account".
	if (joiner.accounts.empty())
		joiner.account = 0;
}

// Start on a free pad: open its join panel, if a seat is left for it.
bool OpenJoinPanel(SDL_JoystickID device, std::string_view account = {})
{
	if (Guests.size() + Joiners.size() >= MaxLocalGuests)
		return false;
	Joiners.push_back({ device });
	Joiner &joiner = Joiners.back();
	RefreshJoinerAccounts(joiner, account);
	// The account row sits above the heroes, set to the most recently used
	// free account; up from the first hero changes it.
	joiner.onAccountRow = false;
	RefreshJoinerChoices(joiner);
	SetControllerDeviceClaimed(device, true);
	return true;
}

void CycleJoinerAccount(Joiner &joiner, int dir)
{
	// accounts..., "No account", "Enter link code", "New account"
	const int count = static_cast<int>(joiner.accounts.size()) + 3;
	joiner.account = (joiner.account + dir + count) % count;
	joiner.status.clear();
	RefreshJoinerChoices(joiner);
}

void OpenJoinerEntry(Joiner &joiner)
{
	const bool code = joiner.account == static_cast<int>(joiner.accounts.size()) + 1;
	joiner.entryIsCode = code;
	joiner.entry = wz::TextEntry {};
	joiner.entry->codeAlphabet = code;
	joiner.entry->maxLength = code ? 12 : 16;
	joiner.entry->title = code ? std::string(_("Enter the link code from your other device"))
	                           : std::string(_("New Warpzone account: your name"));
	joiner.status.clear();
}

void SelectJoinerAccount(SDL_JoystickID device, const wz::Account &account)
{
	Joiner *joiner = FindJoiner(device);
	if (joiner == nullptr)
		return;
	joiner->entry.reset();
	joiner->busy = false;
	wz::InvalidateAccounts();
	RefreshJoinerAccounts(*joiner, account.id);
	RefreshJoinerChoices(*joiner);
	joiner->onAccountRow = false;
	wz::StartSessionSync({ account.id });
}

void FinishJoinerEntry(Joiner &joiner)
{
	const std::string text = joiner.entry->text;
	if (!joiner.entryIsCode) {
		if (!wz::IsValidAccountName(text)) {
			joiner.entry->message = std::string(_("3 to 16 letters, digits, _ or -"));
			return;
		}
		std::string error;
		const std::optional<wz::Account> account = wz::CreateAccount(text, &error);
		if (!account) {
			joiner.entry->message = error;
			return;
		}
		SelectJoinerAccount(joiner.device, *account);
		return;
	}
	if (text.size() < 4) {
		joiner.entry->message = std::string(_("The code is too short"));
		return;
	}
	joiner.busy = true;
	joiner.entry->message = std::string(_("Linking..."));
	const SDL_JoystickID device = joiner.device;
	wz::RunInBackground([text]() {
		std::string error;
		const std::optional<wz::Account> account = wz::LinkAccountBlocking(text, &error);
		return account ? "ok:" + account->id : "error:" + error; },
	    [device](const std::string &result) {
		    Joiner *joiner = FindJoiner(device);
		    if (joiner == nullptr)
			    return;
		    joiner->busy = false;
		    if (result.rfind("ok:", 0) == 0) {
			    SelectJoinerAccount(device, { result.substr(3) });
			    return;
		    }
		    if (joiner->entry)
			    joiner->entry->message = result.substr(6);
	    });
}

void ConfirmJoin(Joiner &joiner)
{
	const SDL_JoystickID device = joiner.device;
	if (joiner.choices.empty() || joiner.busy)
		return;
	const HeroChoice choice = joiner.choices[joiner.selected];
	const std::string account = JoinerAccount(joiner);
	if (!choice.cloudBlob.empty()) {
		// Fetch the hero from the account first: into its own slot when this
		// machine has an older save of it (kept as a backup), else a free one.
		const std::optional<uint32_t> slot = choice.saveNumber ? choice.saveNumber : FreeSaveSlot();
		if (!slot) {
			joiner.status = std::string(_("No free save slot for this hero"));
			return;
		}
		joiner.busy = true;
		joiner.status = FormatRuntime(_("Downloading {:s}..."), choice.heroName);
		const std::string path = pfile_save_path(*slot);
		wz::RunInBackground([account, blob = choice.cloudBlob, path]() {
			std::string error;
			return wz::DownloadHeroBlocking(account, blob, path, &error) ? std::string() : error; },
		    [device, heroName = choice.heroName](const std::string &error) {
			    Joiner *joiner = FindJoiner(device);
			    if (joiner == nullptr)
				    return;
			    joiner->busy = false;
			    if (!error.empty()) {
				    joiner->status = FormatRuntime(_("Download failed: {:s}"), error);
				    return;
			    }
			    RefreshJoinerChoices(*joiner);
			    for (size_t i = 0; i < joiner->choices.size(); i++) {
				    if (joiner->choices[i].cloudBlob.empty() && joiner->choices[i].heroName == heroName) {
					    joiner->selected = static_cast<int>(i);
					    ConfirmJoin(*joiner);
					    return;
				    }
			    }
			    joiner->status = std::string(_("The downloaded hero could not be read"));
		    });
		return;
	}
	RemoveJoiner(device, /*releaseDevice=*/false);
	if (!JoinWithHero(device, choice, account)) {
		// The hero was taken by another pad a moment ago: choose again.
		OpenJoinPanel(device, account);
	}
}

// ---- hero uploads ----------------------------------------------------------
//
// After playing, a hero's save is offered for upload to its player's account:
// A uploads, B not now, Y always (from then on, on every machine of that
// player, without asking). A guest who leaves answers on their own pad, which
// stays claimed until then; at the end of the game anyone answers, in turn.

struct UploadPrompt {
	SDL_JoystickID device; // -1: anyone (the game is ending)
	std::string account;
	std::string blob;
	std::string heroName;
};
std::vector<UploadPrompt> UploadPrompts;
// What to do once every end-of-game prompt is answered.
enum class LeaveAction : uint8_t { None, ExitToMenu, Quit, SwitchGame };
LeaveAction PendingLeave = LeaveAction::None;
bool LeavingNow = false;

void OfferHeroUpload(SDL_JoystickID device, const std::string &account, const Player &player)
{
	if (!wz::Linked() || account.empty() || player._pName[0] == '\0')
		return;
	const std::string blob = wz::HeroBlobName(player._pName);
	if (wz::AlwaysUpload(account)) {
		wz::UploadHeroesInBackground(account, { blob });
		return;
	}
	if (!wz::HeroNeedsUpload(account, blob))
		return;
	UploadPrompts.push_back({ device, account, blob, player._pName });
}

void FinishLeaving();

void AnswerUploadPrompt(size_t index, char answer)
{
	const UploadPrompt prompt = UploadPrompts[index];
	UploadPrompts.erase(UploadPrompts.begin() + static_cast<std::ptrdiff_t>(index));
	if (answer == 'Y')
		wz::SetAlwaysUpload(prompt.account);
	if (answer == 'A' || answer == 'Y')
		wz::UploadHeroesInBackground(prompt.account, { prompt.blob });
	if (prompt.device != -1 && FindGuest(prompt.device) == nullptr && FindJoiner(prompt.device) == nullptr)
		SetControllerDeviceClaimed(prompt.device, false);
	if (PendingLeave != LeaveAction::None && std::none_of(UploadPrompts.begin(), UploadPrompts.end(), [](const UploadPrompt &p) { return p.device == -1; }))
		FinishLeaving();
}

int PromptForDevice(SDL_JoystickID device)
{
	for (size_t i = 0; i < UploadPrompts.size(); i++) {
		if (UploadPrompts[i].device == device)
			return static_cast<int>(i);
	}
	// End-of-game prompts take any controller, one after another.
	for (size_t i = 0; i < UploadPrompts.size(); i++) {
		if (UploadPrompts[i].device == -1)
			return static_cast<int>(i);
	}
	return -1;
}

bool HandleUploadPromptEvent(SDL_JoystickID device, const SDL_Event &event)
{
	const int index = PromptForDevice(device);
	if (index < 0)
		return false;
	for (const ControllerButtonEvent ctrlEvent : ToControllerButtonEvents(event)) {
		if (!ctrlEvent.up)
			continue;
		switch (ctrlEvent.button) {
		case ControllerButton_BUTTON_A: AnswerUploadPrompt(index, 'A'); return true;
		case ControllerButton_BUTTON_B: AnswerUploadPrompt(index, 'B'); return true;
		case ControllerButton_BUTTON_Y: AnswerUploadPrompt(index, 'Y'); return true;
		default: break;
		}
	}
	return true;
}

// ---- warp seats ------------------------------------------------------------
//
// Warp mode starts with the players of the last game: pad 1's hero is loaded
// at once, every other player of the set joins with their account and hero as
// soon as their controller presses Start (or at once, on the controller the
// hand-off named).

struct PendingWarpSeat {
	std::string account;
	std::string heroName;
	std::string device;
};
std::vector<PendingWarpSeat> PendingWarpSeats;

bool JoinPendingWarpSeat(SDL_JoystickID device, bool requireDeviceMatch = false)
{
	if (PendingWarpSeats.empty())
		return false;
	const std::string name = wz::DeviceString(device);
	// Instance numbers differ between processes: the pad's GUID decides, the
	// exact name first (two pads of one model then go in their old order).
	const auto guid = [](std::string_view device) { return device.substr(0, device.find('#')); };
	auto it = std::find_if(PendingWarpSeats.begin(), PendingWarpSeats.end(), [&](const PendingWarpSeat &p) { return !p.device.empty() && p.device == name; });
	if (it == PendingWarpSeats.end())
		it = std::find_if(PendingWarpSeats.begin(), PendingWarpSeats.end(), [&](const PendingWarpSeat &p) { return !p.device.empty() && guid(p.device) == guid(name); });
	if (it == PendingWarpSeats.end() && !requireDeviceMatch)
		it = PendingWarpSeats.begin();
	if (it == PendingWarpSeats.end())
		return false;
	const PendingWarpSeat seat = *it;
	PendingWarpSeats.erase(it);
	const std::optional<uint32_t> slot = SaveSlotOfHero(seat.heroName);
	if (slot && !IsSaveInPlay(*slot)) {
		char heroName[PlayerNameLength];
		HeroClass heroClass;
		uint8_t level;
		if (pfile_read_hero_summary(*slot, heroName, heroClass, level) && JoinWithHero(device, { slot, heroClass, {}, seat.heroName }, seat.account))
			return true;
	}
	// The hero is not on this machine (or taken): choose, with the account set.
	return OpenJoinPanel(device, seat.account);
}

} // namespace

void SetWarpSeats(const std::vector<std::string> &accounts, const std::vector<std::string> &heroes)
{
	PendingWarpSeats.clear();
	if (!accounts.empty())
		Seat0Account = accounts.front();
	for (size_t i = 1; i < accounts.size(); i++) {
		const std::string hero = i < heroes.size() ? heroes[i] : wz::AccountHero(accounts[i]);
		PendingWarpSeats.push_back({ accounts[i], hero, wz::HandoffDevice(i) });
	}
}

void JoinHandedOffSeats()
{
#ifndef USE_SDL1
	if (!IsLocalCoopAvailable() || PendingWarpSeats.empty())
		return;
	for (const GameController &controller : GameController::All()) {
		const SDL_JoystickID device = controller.instance_id();
		if (device == PrimaryDevice || FindGuest(device) != nullptr || FindJoiner(device) != nullptr)
			continue;
		JoinPendingWarpSeat(device, /*requireDeviceMatch=*/true);
	}
#endif
}

bool BeginLeaveGame(bool quit, bool switchGame)
{
	// A demo replays recorded input only: no question may wait for an answer it does not have.
	if (LeavingNow || !wz::Linked() || MyPlayer == nullptr || demo::IsRunning() || demo::IsRecording())
		return false;
	pfile_write_hero(); // pad 1's hero and every guest's, registered with their accounts
	OfferHeroUpload(-1, PrimaryAccount(), *MyPlayer);
	for (const Guest &guest : Guests)
		OfferHeroUpload(-1, guest.account, Players[guest.playerId]);
	SaveWarpStateNow();
	if (std::none_of(UploadPrompts.begin(), UploadPrompts.end(), [](const UploadPrompt &p) { return p.device == -1; }))
		return false;
	PendingLeave = switchGame ? LeaveAction::SwitchGame : (quit ? LeaveAction::Quit : LeaveAction::ExitToMenu);
	return true;
}

bool IsLeavingForUploads()
{
	return PendingLeave != LeaveAction::None;
}

namespace {

void FinishLeaving()
{
	const LeaveAction action = PendingLeave;
	PendingLeave = LeaveAction::None;
	LeavingNow = true;
	switch (action) {
	case LeaveAction::ExitToMenu: gamemenu_exit_game(false); break;
	case LeaveAction::Quit: gamemenu_quit_game(false); break;
	// WarpSwitchAfterUploads leaves through LeaveGameNow itself.
	case LeaveAction::SwitchGame: WarpSwitchAfterUploads(); break;
	default: break;
	}
	LeavingNow = false;
}

} // namespace

void LeaveGameNow(bool quit)
{
	LeavingNow = true;
	if (quit)
		gamemenu_quit_game(false);
	else
		gamemenu_exit_game(false);
	LeavingNow = false;
}

std::vector<LocalSeatView> LocalSeatViews()
{
	std::vector<LocalSeatView> seats;
	if (MyPlayer == nullptr)
		return seats;
	const auto detail = [](const Player &p) { return FormatRuntime(_("level {:d} {:s}"), p.getCharacterLevel(), _(GetPlayerDataForClass(p._pClass).className)); };
	LocalSeatView first;
	first.seat = 0;
	first.hero = MyPlayer->_pName;
	first.detail = detail(*MyPlayer);
	first.account = PrimaryAccount();
	first.pendingAccount = Seat0PendingAccount;
	first.device = PrimaryDevice;
	first.connected = true;
	first.waiting = false;
	seats.push_back(first);
	for (size_t seat = 0; seat < MaxLocalGuests; seat++) {
		for (const Guest &guest : Guests) {
			if (guest.seat != seat)
				continue;
			const Player &player = Players[guest.playerId];
			LocalSeatView view;
			view.seat = static_cast<int>(seat + 1);
			view.hero = player._pName;
			view.detail = detail(player);
			view.account = guest.account;
			view.device = guest.device;
			view.connected = guest.device != -1;
			view.waiting = guest.device == -1;
			seats.push_back(view);
		}
	}
	return seats;
}

void CycleLocalSeatAccount(int seat, int dir)
{
	if (!wz::Linked())
		return;
	std::string *account = seat == 0 ? &Seat0Account : nullptr;
	for (Guest &guest : Guests) {
		if (static_cast<int>(guest.seat) + 1 == seat)
			account = &guest.account;
	}
	if (account == nullptr)
		return;
	PrimaryAccount();
	const std::vector<std::string> taken = TakenAccounts(nullptr);
	std::vector<wz::Account> all = wz::Accounts();
	std::vector<std::string> ids;
	for (const wz::Account &a : all) {
		if (a.id == *account || std::find(taken.begin(), taken.end(), a.id) == taken.end())
			ids.push_back(a.id);
	}
	if (ids.size() < 2)
		return;
	if (seat == 0) {
		// Seat 0's account owns the save data: its heroes, stash and options.
		// The switch is only chosen here and happens after leaving the game.
		const std::string &current = Seat0PendingAccount.empty() ? *account : Seat0PendingAccount;
		auto it = std::find(ids.begin(), ids.end(), current);
		const int index = it == ids.end() ? 0 : static_cast<int>(it - ids.begin());
		Seat0PendingAccount = ids[(index + dir + static_cast<int>(ids.size())) % ids.size()];
		if (Seat0PendingAccount == *account)
			Seat0PendingAccount.clear();
		return;
	}
	auto it = std::find(ids.begin(), ids.end(), *account);
	const int index = it == ids.end() ? 0 : static_cast<int>(it - ids.begin());
	*account = ids[(index + dir + static_cast<int>(ids.size())) % ids.size()];
	wz::TouchAccount(*account);
	SaveWarpStateNow();
}

bool ConfirmPrimaryAccountSwitch()
{
	if (Seat0PendingAccount.empty())
		return false;
	Seat0SwitchAccount = std::move(Seat0PendingAccount);
	Seat0PendingAccount.clear();
	LogInfo("Seat 1 switches to account {} after this game", Seat0SwitchAccount);
	return true;
}

void DiscardPrimaryAccountChoice()
{
	Seat0PendingAccount.clear();
}

bool ApplyPrimaryAccountSwitch()
{
	if (Seat0SwitchAccount.empty())
		return false;
	const std::string account = std::move(Seat0SwitchAccount);
	Seat0SwitchAccount.clear();
	const std::string dir = wz::AccountSaveDir(account);
	if (dir.empty())
		return false;
	// The old account's options are saved to its folder; heroes were saved on leaving.
	SwitchAccountOptions(dir);
	Seat0Account = account;
	wz::SetActiveAccount(account);
	wz::TouchAccount(account);
	wz::StartSessionSync({ account });
	LogInfo("Seat 1 plays as account {}: saves and options from {}", account, dir);
	return true;
}

void RemoveLocalSeat(int seat)
{
	for (const Guest &guest : Guests) {
		if (static_cast<int>(guest.seat) + 1 != seat)
			continue;
		if (guest.device != -1) {
			RemoveLocalGuest(guest.device);
			return;
		}
		// A seat without a pad: give it a moment's device of -1 handling.
		const auto it = std::find_if(Guests.begin(), Guests.end(), [seat](const Guest &g) { return static_cast<int>(g.seat) + 1 == seat; });
		Player &player = Players[it->playerId];
		SaveGuest(*it);
		OfferHeroUpload(-1, it->account, player);
		Guests.erase(it);
		ClearGuestFromLevel(player);
		EventPlrMsg(FormatRuntime(_("{:s} left the game"), player._pName));
		player.plractive = false;
		player._pName[0] = '\0';
		ResetPlayerGFX(player);
		if (gbActivePlayers > 0)
			gbActivePlayers--;
		SaveWarpStateNow();
		return;
	}
}

bool ClaimWaitingSeat(SDL_JoystickID device)
{
	if (device == -1 || FindGuest(device) != nullptr || FindJoiner(device) != nullptr)
		return false;
	if (PrimaryDevice == -1 || !IsDeviceConnected(PrimaryDevice)) {
		PrimaryDevice = device;
		return true;
	}
	if (device == PrimaryDevice)
		return false;
	if (Guest *waiting = GuestWaitingForPad(); waiting != nullptr) {
		waiting->device = device;
		SetControllerDeviceClaimed(device, true);
		return true;
	}
	return false;
}

bool AnySeatWaitingForPad()
{
	return GuestWaitingForPad() != nullptr;
}

std::vector<wz::SwitchPlayer> LocalSwitchPlayers()
{
	std::vector<wz::SwitchPlayer> players;
	for (const LocalSeatView &view : LocalSeatViews()) {
		if (view.account.empty())
			continue;
		std::string device = view.device != -1 ? wz::DeviceString(view.device) : std::string();
		if (device.empty())
			device = view.seat == 0 ? "keyboard" : "";
		players.push_back({ view.account, device, view.seat });
	}
	return players;
}

namespace {
} // namespace

bool JoinLocalGuest(SDL_JoystickID device)
{
	const std::vector<HeroChoice> choices = HeroChoices();
	return !choices.empty() && FindJoiner(device) == nullptr && Guests.size() + Joiners.size() < MaxLocalGuests && JoinWithHero(device, choices.front(), {});
}

bool IsLocalJoinPending(SDL_JoystickID device)
{
	return FindJoiner(device) != nullptr;
}

std::vector<std::string> LocalJoinChoices(SDL_JoystickID device)
{
	std::vector<std::string> labels;
	if (const Joiner *joiner = FindJoiner(device); joiner != nullptr) {
		for (const HeroChoice &choice : joiner->choices)
			labels.push_back(choice.label);
	}
	return labels;
}

int LocalJoinSelection(SDL_JoystickID device)
{
	const Joiner *joiner = FindJoiner(device);
	return joiner != nullptr ? joiner->selected : -1;
}

bool IsLocalGuestLeaveMenuOpen(SDL_JoystickID device)
{
	const Guest *guest = FindGuest(device);
	return guest != nullptr && guest->leaveConfirm;
}

void RemoveLocalGuest(SDL_JoystickID device)
{
	const auto it = std::find_if(Guests.begin(), Guests.end(), [device](const Guest &g) { return g.device == device; });
	if (it == Guests.end())
		return;
	Player &player = Players[it->playerId];
	SaveGuest(*it);
	OfferHeroUpload(device, it->account, player);
	// A pending upload question keeps the pad until it is answered.
	if (PromptForDevice(device) < 0 || UploadPrompts[PromptForDevice(device)].device != device)
		SetControllerDeviceClaimed(device, false);
	Guests.erase(it);

	ClearGuestFromLevel(player);
	EventPlrMsg(FormatRuntime(_("{:s} left the game"), player._pName));
	player.plractive = false;
	player._pName[0] = '\0';
	ResetPlayerGFX(player);
	if (gbActivePlayers > 0)
		gbActivePlayers--;
	SaveWarpStateNow();
}

void SaveLocalGuests()
{
	if (MyPlayer != nullptr && MyPlayer->plractive)
		RegisterSeatHero(PrimaryAccount(), *MyPlayer, gSaveNumber);
	for (const Guest &guest : Guests)
		SaveGuest(guest);
}

void ResetLocalGuests()
{
	for (const Guest &guest : Guests)
		SetControllerDeviceClaimed(guest.device, false);
	for (const Joiner &joiner : Joiners)
		SetControllerDeviceClaimed(joiner.device, false);
	for (const UploadPrompt &prompt : UploadPrompts) {
		if (prompt.device != -1)
			SetControllerDeviceClaimed(prompt.device, false);
	}
	UploadPrompts.clear();
	PendingLeave = LeaveAction::None;
	PadOneStartTap = false;
	GameStartRecorded = false;
	CloseWarpMenu();
	PendingWarpSeats.clear();
	Guests.clear();
	Joiners.clear();
	PendingCommands.clear();
	PrimaryDevice = -1;
}

bool HandleLocalCoopEvent(const SDL_Event &event)
{
#ifndef USE_SDL1
	if (!IsLocalCoopAvailable())
		return false;
	// End-of-game upload questions take the keyboard too: Enter uploads,
	// Esc is "not now", the A key "always" (the same keys in every game).
	if (event.type == SDL_EVENT_KEY_DOWN && PromptForDevice(-1) >= 0 && UploadPrompts[PromptForDevice(-1)].device == -1) {
		const SDL_Keycode key = SDLC_EventKey(event);
		const int index = PromptForDevice(-1);
		if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
			AnswerUploadPrompt(index, 'A');
		else if (key == SDLK_ESCAPE)
			AnswerUploadPrompt(index, 'B');
		else if (key == SDLK_a)
			AnswerUploadPrompt(index, 'Y');
		return true;
	}
	if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && IsLeavingForUploads())
		return true;
	const SDL_JoystickID device = ControllerEventDevice(event);
	if (device == -1)
		return false;

	// The join panel acts when a button is released, so nothing is still held
	// when the pad changes hands (to a guest, or back to the shared path).
	if (HandleUploadPromptEvent(device, event))
		return true;

	if (Joiner *joiner = FindJoiner(device); joiner != nullptr) {
		for (const ControllerButtonEvent ctrlEvent : ToControllerButtonEvents(event)) {
			if (joiner->busy)
				break;
			if (joiner->entry) {
				// The on-screen keyboard acts on presses, like typing.
				// Stick and d-pad steps come from UpdateLocalGuests, with key-repeat.
				if (ctrlEvent.up || IsDPadButton(ctrlEvent.button))
					continue;
				switch (wz::EntryButton(*joiner->entry, ctrlEvent.button)) {
				case wz::EntryResult::Done: FinishJoinerEntry(*joiner); break;
				case wz::EntryResult::Cancel: joiner->entry.reset(); break;
				default: break;
				}
				break;
			}
			if (!ctrlEvent.up)
				continue;
			// LB/RB cycle the account (the row above the heroes), so the
			// stick keeps steering the hero list alone.
			if (wz::Linked() && (ctrlEvent.button == ControllerButton_BUTTON_LEFTSHOULDER || ctrlEvent.button == ControllerButton_BUTTON_RIGHTSHOULDER)) {
				CycleJoinerAccount(*joiner, ctrlEvent.button == ControllerButton_BUTTON_LEFTSHOULDER ? -1 : 1);
				break;
			}
			if (ctrlEvent.button == ControllerButton_BUTTON_A) {
				if (joiner->account > static_cast<int>(joiner->accounts.size()))
					OpenJoinerEntry(*joiner); // "Enter link code", "New account"
				else
					ConfirmJoin(*joiner);
				break;
			}
			if (ctrlEvent.button == ControllerButton_BUTTON_B || ctrlEvent.button == ControllerButton_BUTTON_BACK) {
				RemoveJoiner(device, /*releaseDevice=*/true);
				break;
			}
		}
		return true;
	}

	Guest *guest = FindGuest(device);
	if (guest == nullptr) {
		for (const ControllerButtonEvent ctrlEvent : ToControllerButtonEvents(event)) {
			// Warp mode: a tap of Start on pad 1 opens the warp menu (holding
			// Start with another button stays upstream's menu navigation).
			if (device == PrimaryDevice && wz::WarpMode() && ctrlEvent.button != ControllerButton_NONE && ctrlEvent.button != ControllerButton_IGNORE) {
				if (ctrlEvent.button == ControllerButton_BUTTON_START) {
					if (!ctrlEvent.up) {
						PadOneStartTap = true;
					} else if (PadOneStartTap) {
						PadOneStartTap = false;
						OpenWarpMenu({});
					}
				} else if (!ctrlEvent.up) {
					PadOneStartTap = false;
				}
			}
			if (ctrlEvent.button == ControllerButton_NONE || ctrlEvent.button == ControllerButton_IGNORE || ctrlEvent.up)
				continue;
			// The first pad pressed in a game is pad 1. Any other pad joins
			// with Start; until then it still drives pad 1, as upstream.
			// Start on a free pad first gives a guest whose pad was unplugged
			// its seat back, even before pad 1 has pressed anything again.
			if (ctrlEvent.button == ControllerButton_BUTTON_START && device != PrimaryDevice) {
				if (Guest *waiting = GuestWaitingForPad(); waiting != nullptr) {
					waiting->device = device;
					SetControllerDeviceClaimed(device, true);
					return true;
				}
			}
			if (PrimaryDevice == -1 || !IsDeviceConnected(PrimaryDevice)) {
				PrimaryDevice = device;
				return false;
			}
			if (device != PrimaryDevice && ctrlEvent.button == ControllerButton_BUTTON_START) {
				if (JoinPendingWarpSeat(device))
					return true;
				return OpenJoinPanel(device);
			}
		}
		return false;
	}

	Player &player = Players[guest->playerId];
	for (const ControllerButtonEvent ctrlEvent : ToControllerButtonEvents(event)) {
		if (guest->leaveConfirm) {
			if (ctrlEvent.up && ctrlEvent.button == ControllerButton_BUTTON_A) {
				RemoveLocalGuest(device);
				return true;
			}
			if ((ctrlEvent.up && ctrlEvent.button == ControllerButton_BUTTON_B) || (!ctrlEvent.up && ctrlEvent.button == ControllerButton_BUTTON_START))
				guest->leaveConfirm = false;
			continue;
		}
		if (!ctrlEvent.up && ctrlEvent.button == ControllerButton_BUTTON_START) {
			SetGuestInventoryOpen(*guest, false);
			guest->attackHeld = false;
			guest->leaveConfirm = true;
			continue;
		}
		if (ctrlEvent.button == ControllerButton_BUTTON_A)
			guest->attackHeld = !ctrlEvent.up && !guest->inventoryOpen;
		if (ctrlEvent.up || !player.plractive || !player.isOnActiveLevel() || player.hasNoLife() || player._pmode == PM_DEATH)
			continue;
		if (ctrlEvent.button == ControllerButton_BUTTON_BACK) {
			SetGuestInventoryOpen(*guest, !guest->inventoryOpen);
			continue;
		}
		if (guest->inventoryOpen && guest->page == GuestPage::Shop) {
			if (ctrlEvent.button == ControllerButton_BUTTON_A)
				GuestShopPrimary(*guest);
			else if (ctrlEvent.button == ControllerButton_BUTTON_B)
				ShopBack(*guest);
			continue;
		}
		if (guest->inventoryOpen && guest->itemTool == GuestItemTool::None && (ctrlEvent.button == ControllerButton_BUTTON_LEFTSHOULDER || ctrlEvent.button == ControllerButton_BUTTON_RIGHTSHOULDER)) {
			TurnGuestPage(*guest, ctrlEvent.button == ControllerButton_BUTTON_RIGHTSHOULDER ? 1 : -1);
			continue;
		}
		if (guest->inventoryOpen && guest->page == GuestPage::Spells) {
			if (ctrlEvent.button == ControllerButton_BUTTON_A)
				GuestReadyBookEntry(*guest);
			else if (ctrlEvent.button == ControllerButton_BUTTON_B)
				SetGuestInventoryOpen(*guest, false);
			continue;
		}
		if (guest->inventoryOpen && guest->page == GuestPage::Character) {
			if (ctrlEvent.button == ControllerButton_BUTTON_A)
				GuestAddStatPoint(*guest);
			else if (ctrlEvent.button == ControllerButton_BUTTON_B)
				SetGuestInventoryOpen(*guest, false);
			continue;
		}
		if (guest->inventoryOpen && guest->itemTool != GuestItemTool::None) {
			if (ctrlEvent.button == ControllerButton_BUTTON_A)
				GuestApplyItemTool(*guest);
			else if (ctrlEvent.button == ControllerButton_BUTTON_B)
				guest->itemTool = GuestItemTool::None;
			continue;
		}
		if (guest->inventoryOpen) {
			switch (ctrlEvent.button) {
			case ControllerButton_BUTTON_A:
				GuestInventoryPrimary(*guest);
				break;
			case ControllerButton_BUTTON_X:
				GuestInventoryDrop(*guest);
				break;
			case ControllerButton_BUTTON_Y:
				GuestInventoryBelt(*guest);
				break;
			case ControllerButton_BUTTON_B:
				SetGuestInventoryOpen(*guest, false);
				break;
			default:
				break;
			}
			continue;
		}
		switch (ctrlEvent.button) {
		case ControllerButton_BUTTON_A:
			GuestPrimaryAction(*guest);
			break;
		case ControllerButton_BUTTON_X:
			GuestCastSpell(*guest);
			break;
		case ControllerButton_BUTTON_Y:
			ReadyGuestSpell(*guest, NextGuestSpell(player, guest->spell, guest->spellType));
			break;
		case ControllerButton_BUTTON_B:
			GuestDrinkPotion(*guest);
			break;
		default:
			break;
		}
	}
	return true;
#else
	(void)event;
	return false;
#endif
}

void UpdateLocalGuests()
{
	for (size_t i = 0; i < Guests.size();) {
		if (Guests[i].device != -1 && !IsDeviceConnected(Guests[i].device)) {
			DisconnectGuest(Guests[i]);
			// Resilient play: everyone pauses on the pause screen, where any
			// controller can take the seat, or the seat can be removed.
			OpenWarpMenu(FormatRuntime(_("Player {:d}'s controller was disconnected"), Guests[i].seat + 2));
		}
		i++;
	}
	if (!GameStartRecorded && IsLocalCoopAvailable() && MyPlayer->plractive && MyPlayer->_pName[0] != '\0') {
		// Warp mode resumes this game next time: these players, this hero.
		GameStartRecorded = true;
		if (wz::Linked()) {
			wz::TouchAccount(PrimaryAccount());
			wz::SetAccountHero(PrimaryAccount(), MyPlayer->_pName);
			RegisterSeatHero(PrimaryAccount(), *MyPlayer, gSaveNumber);
			SaveWarpStateNow();
		}
	}
	if (PrimaryDevice != -1 && !IsDeviceConnected(PrimaryDevice)) {
		PrimaryDevice = -1;
		OpenWarpMenu(std::string(_("Player 1's controller was disconnected")));
	}
	JoinHandedOffSeats();
	for (size_t i = 0; i < Joiners.size();) {
		if (!IsDeviceConnected(Joiners[i].device)) {
			RemoveJoiner(Joiners[i].device, /*releaseDevice=*/true);
			continue;
		}
		i++;
	}
	for (Joiner &joiner : Joiners) {
		const AxisDirection dir = DeviceDirection(joiner.device);
		if (!NavStep(dir, joiner.navDirection, joiner.navTicks) || joiner.busy)
			continue;
		const int dx = dir.x == AxisDirectionX_LEFT ? -1 : (dir.x == AxisDirectionX_RIGHT ? 1 : 0);
		const int dy = dir.y == AxisDirectionY_UP ? -1 : (dir.y == AxisDirectionY_DOWN ? 1 : 0);
		if (joiner.entry) {
			wz::EntryMove(*joiner.entry, dx, dy);
			continue;
		}
		if (dy == 0 || joiner.choices.empty())
			continue;
		const int count = static_cast<int>(joiner.choices.size());
		joiner.selected = (joiner.selected + (dy > 0 ? 1 : count - 1)) % count;
	}

	for (Guest &guest : Guests) {
		Player &player = Players[guest.playerId];
		if (!player.plractive || !player.isOnActiveLevel() || player.hasNoLife() || player._pmode == PM_DEATH) {
			SetGuestInventoryOpen(guest, false);
			continue;
		}
		if (guest.leaveConfirm || guest.device == -1)
			continue;
		if (guest.inventoryOpen) {
			switch (guest.page) {
			case GuestPage::Character:
				UpdateGuestStatCursor(guest);
				break;
			case GuestPage::Spells:
				UpdateGuestBookCursor(guest);
				break;
			case GuestPage::Shop:
				UpdateGuestShop(guest);
				break;
			default:
				UpdateGuestInventoryCursor(guest);
				break;
			}
			continue;
		}
		if (player._pInvincible)
			continue;
		const AxisDirection dir = GuestDirection(guest);
		if (dir.x != AxisDirectionX_NONE || dir.y != AxisDirectionY_NONE) {
			WalkGuest(guest, dir);
			continue;
		}
		if (guest.walking) {
			guest.walking = false;
			if (player.walkpath[0] != WALK_NONE && player.destAction == ACTION_NONE)
				SendLoc(guest.playerId, CMD_WALKXY, player.position.future); // stop
		}
		if (guest.attackHeld && player._pmode == PM_STAND && player.destAction == ACTION_NONE && player.walkpath[0] == WALK_NONE)
			GuestPrimaryAction(guest);
	}
}

void MoveLocalGuestsToMyLevel()
{
	const Player &myPlayer = *MyPlayer;
	for (const Guest &guest : Guests) {
		Player &player = Players[guest.playerId];
		ClrPlrPath(player);
		player.destAction = ACTION_NONE;
		player.plrlevel = myPlayer.plrlevel;
		player.plrIsOnSetLevel = myPlayer.plrIsOnSetLevel;
		player._pLvlChanging = false;
		player._pLvlVisited[player.plrlevel] = true;
		player.lightId = NO_LIGHT;
		// A fallen guest gets back up when the party changes level.
		ReviveGuest(player);
	}
}

void PlaceLocalGuestsAfterLevelLoad(bool keepPositions)
{
	const Player &myPlayer = *MyPlayer;
	for (const Guest &guest : Guests) {
		Player &player = Players[guest.playerId];
		if (!player.plractive || !player.isOnActiveLevel())
			continue;
		if (!keepPositions) {
			player.position.tile = myPlayer.position.tile;
			player.position.future = myPlayer.position.tile;
			SyncInitPlrPos(player);
		}
		SetPlayerOld(player);
		ChangeLightXY(player.lightId, player.position.tile);
		ChangeVisionXY(player.getId(), player.position.tile);
		StartStand(player, player._pdir);
	}
}

bool IsGuestInventoryOpen(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen;
	}
	return false;
}

bool IsGuestCharacterPageOpen(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen && guest.page == GuestPage::Character;
	}
	return false;
}

bool IsGuestSpellbookOpen(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen && guest.page == GuestPage::Spells;
	}
	return false;
}

bool IsGuestPickingAnItem(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen && guest.itemTool != GuestItemTool::None;
	}
	return false;
}

std::pair<SpellID, SpellType> GuestReadiedSpell(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return { guest.spell, guest.spellType };
	}
	return { SpellID::Invalid, SpellType::Invalid };
}

std::pair<size_t, size_t> GuestSpellbookEntry(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return { guest.bookTab, guest.bookEntry };
	}
	return { 0, 0 };
}

bool IsGuestShopOpen(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen && guest.page == GuestPage::Shop;
	}
	return false;
}

bool IsGuestShopConfirming(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen && guest.page == GuestPage::Shop && guest.shopConfirm;
	}
	return false;
}

_speech_id GuestSpeech(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.inventoryOpen && guest.page == GuestPage::Shop ? guest.speech : TEXT_NONE;
	}
	return TEXT_NONE;
}

bool GuestSpeechScrolls(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return static_cast<int>(guest.speechLines.size()) > GuestSpeechLines;
	}
	return false;
}

int GuestSpeechTop(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.speechTop;
	}
	return 0;
}

int GuestStatRow(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.statRow;
	}
	return -1;
}

int GuestInventorySlot(const Player &player)
{
	for (const Guest &guest : Guests) {
		if (&Players[guest.playerId] == &player)
			return guest.slot;
	}
	return -1;
}

void DrawLocalGuestInventories(const Surface &out)
{
	for (const Guest &guest : Guests) {
		const Player &player = Players[guest.playerId];
		if (!guest.inventoryOpen || !player.plractive || !player.isOnActiveLevel())
			continue;
		switch (guest.page) {
		case GuestPage::Character:
			DrawGuestCharacter(out, guest, guest.seat);
			break;
		case GuestPage::Spells:
			DrawGuestSpellbook(out, guest, guest.seat);
			break;
		case GuestPage::Shop:
			DrawGuestShop(out, guest, guest.seat);
			break;
		default:
			DrawGuestInventory(out, guest, guest.seat);
			break;
		}
	}
}

namespace {

std::string AccountLabel(const std::string &id)
{
	const std::string name = wz::AccountName(id);
	if (!name.empty())
		return name;
	return id == "primary" ? std::string(_("this device")) : id;
}

// A joining pad's account and hero list: the account first (Warpzone builds),
// then saved heroes, the account's heroes from other machines, and a new hero
// per class. At most VisibleChoices rows show, scrolled to keep the selection in view.
int DrawJoinPanel(const Surface &out, const Joiner &joiner, int y)
{
	constexpr int LineHeight = 18;
	constexpr int Width = 420;
	constexpr int VisibleChoices = 8;
	const int x = (out.w() - Width) / 2;
	const uint32_t family = wz::PadFamilyOfDevice(joiner.device);
	if (joiner.entry)
		return wz::DrawTextEntry(out, *joiner.entry, { x, y }, Width, family) + 4;
	const bool accountRow = wz::Linked();
	const int count = static_cast<int>(joiner.choices.size());
	const int rows = std::min(count, VisibleChoices);
	const int first = std::clamp(joiner.selected - rows / 2, 0, std::max(0, count - rows));
	const int extra = (accountRow ? 1 : 0) + (joiner.status.empty() ? 0 : 1);
	const int height = (rows + 2 + extra) * LineHeight + 8;
	DrawHalfTransparentRectTo(out, x, y, Width, height);
	DrawHalfTransparentRectTo(out, x, y, Width, height);
	int row = 0;
	const auto line = [&](std::string_view text, UiFlags color) {
		DrawString(out, text, { { x, y + 4 + row * LineHeight }, { Width, LineHeight } },
		    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | color });
		row++;
	};
	line(_("New player: choose your account and hero"), UiFlags::ColorWhitegold);
	if (accountRow) {
		std::string account;
		if (joiner.account < static_cast<int>(joiner.accounts.size()))
			account = AccountLabel(joiner.accounts[joiner.account].id);
		else if (joiner.account == static_cast<int>(joiner.accounts.size()))
			account = std::string(_("No account (not synced)"));
		else if (joiner.account == static_cast<int>(joiner.accounts.size()) + 1)
			account = std::string(_("Enter link code"));
		else
			account = std::string(_("New account"));
		line(FormatRuntime(_("Account: < {:s} >"), account), UiFlags::ColorBlue);
	}
	for (int i = 0; i < rows; i++) {
		const int index = first + i;
		const bool selected = index == joiner.selected;
		const std::string text = selected ? StrCat("> ", joiner.choices[index].label, " <") : joiner.choices[index].label;
		line(text, selected ? UiFlags::ColorGold : UiFlags::ColorWhite);
	}
	if (!joiner.status.empty())
		line(joiner.status, UiFlags::ColorRed);
	std::vector<wz::Hint> hints;
	const bool entryOption = joiner.account > static_cast<int>(joiner.accounts.size());
	if (accountRow) {
		hints.push_back({ "lb", "", "" });
		hints.push_back({ "rb", "", std::string(_("Account")) });
	}
	if (!entryOption)
		hints.push_back({ "dpad-updown", "", std::string(_("Hero")) });
	hints.push_back({ "south", "", entryOption ? std::string(_("Enter")) : std::string(_("Join")) });
	hints.push_back({ "east", "", std::string(_("Cancel")) });
	wz::DrawHints(out, hints, { { x, y + 4 + row * LineHeight }, { Width, LineHeight } }, wz::HintStyle::PadOnly, family);
	return y + height + 4;
}

int DrawUploadPrompts(const Surface &out, int y)
{
	constexpr int LineHeight = 18;
	constexpr int Width = 460;
	const int x = (out.w() - Width) / 2;
	bool shownAnyone = false;
	for (const UploadPrompt &prompt : UploadPrompts) {
		if (prompt.device == -1) {
			if (shownAnyone)
				continue; // one at a time
			shownAnyone = true;
		}
		const int height = LineHeight * 3 + 8;
		DrawHalfTransparentRectTo(out, x, y, Width, height);
		DrawHalfTransparentRectTo(out, x, y, Width, height);
		DrawString(out, prompt.account == "primary" && wz::AccountName(prompt.account).empty()
		        ? FormatRuntime(_("Upload {:s} to this device's Warpzone account?"), prompt.heroName)
		        : FormatRuntime(_("Upload {:s} to the account {:s}?"), prompt.heroName, AccountLabel(prompt.account)),
		    { { x, y + 4 }, { Width, LineHeight } }, { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhitegold });
		DrawString(out, _("Then you can play this hero on your other devices."),
		    { { x, y + 4 + LineHeight }, { Width, LineHeight } }, { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhite });
		wz::DrawHints(out, { { "south", "key:enter", std::string(_("Upload")) }, { "east", "key:esc", std::string(_("Not now")) }, { "north", "key:A", std::string(_("Always")) } },
		    { { x, y + 4 + 2 * LineHeight }, { Width, LineHeight } }, prompt.device == -1 && wz::CurrentHints() == wz::Hints::Keys ? wz::HintStyle::Keys : wz::HintStyle::PadOnly,
		    prompt.device != -1 ? wz::PadFamilyOfDevice(prompt.device) : wz::CurrentPadFamily());
		y += height + 4;
	}
	return y;
}

} // namespace

void DrawLocalCoopHud(const Surface &out)
{
	wz::PollBackground();
	if (Guests.empty() && Joiners.empty() && UploadPrompts.empty())
		return;
	constexpr int LineHeight = 18;
	constexpr int Width = 560;
	const int x = (out.w() - Width) / 2;
	int y = 4;
	for (size_t seat = 0; seat < MaxLocalGuests; seat++) {
		const auto it = std::find_if(Guests.begin(), Guests.end(), [seat](const Guest &g) { return g.seat == seat; });
		if (it == Guests.end())
			continue;
		const Player &player = Players[it->playerId];
		const std::string spellName = GuestSpellLabel(player, it->spell, it->spellType);
		std::string text;
		UiFlags color = player.hasNoLife() ? UiFlags::ColorRed : UiFlags::ColorWhite;
		if (it->device == -1) {
			text = FormatRuntime(_("P{:d} {:s}: pad disconnected, Start on a free pad plays on"), seat + 2, player._pName);
			color = UiFlags::ColorGold;
		} else if (it->leaveConfirm) {
			text = FormatRuntime(_("P{:d} {:s}: leave the game?  A: leave  B: stay"), seat + 2, player._pName);
			color = UiFlags::ColorGold;
		} else if (player.hasNoLife() || player._pmode == PM_DEATH) {
			text = FormatRuntime(_("P{:d} {:s}: fallen, up again on the next level or by Resurrect"), seat + 2, player._pName);
		} else {
			text = FormatRuntime(_("P{:d} {:s}  Life {:d}/{:d}  Mana {:d}/{:d}  X: {:s}"),
			    seat + 2, player._pName, player._pHitPoints.whole(), player._pMaxHP.whole(),
			    player._pMana.whole(), player._pMaxMana.whole(), spellName);
			if (player._pStatPts > 0)
				text += FormatRuntime(_("  +{:d} stats (Back, RB)"), player._pStatPts);
		}
		DrawHalfTransparentRectTo(out, x, y, Width, LineHeight);
		DrawString(out, text, { { x, y + 2 }, { Width, LineHeight } },
		    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | color });
		y += LineHeight + 2;
	}
	for (const Joiner &joiner : Joiners)
		y = DrawJoinPanel(out, joiner, y + 4);
	DrawUploadPrompts(out, y + 4);
}

bool IsSharedCameraActive()
{
	// Diablo's death scene steers ViewPosition itself and stops the players.
	return !Guests.empty() && MyPlayer != nullptr && gbProcessPlayers;
}

void UpdateSharedCamera()
{
	if (!IsSharedCameraActive())
		return;
	const std::vector<const Player *> heroes = ScreenHeroes();
	if (heroes.empty())
		return;
	PixelBox box { { INT_MAX, INT_MAX }, { INT_MIN, INT_MIN } };
	for (const Player *player : heroes) {
		Point feet = TilePixel(player->position.tile);
		if (player->isWalking())
			feet += GetOffsetForWalking(player->AnimInfo, player->_pdir);
		box.add(feet);
	}
	CameraFocus = { (box.min.x + box.max.x) / 2, (box.min.y + box.max.y) / 2 };
	// The tile nearest to the focus; SharedCameraOffset covers the remainder.
	const auto nearest = [](int numerator) { return static_cast<int>(std::lround(numerator / 64.0)); };
	ViewPosition = { nearest(CameraFocus.x + 2 * CameraFocus.y), nearest(2 * CameraFocus.y - CameraFocus.x) };
}

Displacement SharedCameraOffset()
{
	return TilePixel(ViewPosition) - CameraFocus;
}

bool SharedCameraAllowsStep(const Player &player, Point to)
{
	if (!IsSharedCameraActive() || !IsLocalPlayer(player) || !IsOnSharedScreen(player))
		return true;
	PixelBox before { { INT_MAX, INT_MAX }, { INT_MIN, INT_MIN } };
	PixelBox after = before;
	for (const Player *hero : ScreenHeroes()) {
		before.add(TilePixel(hero->position.future));
		after.add(TilePixel(hero == &player ? to : Point { hero->position.future }));
	}
	// A party already wider than the screen (a smaller window, a level entry)
	// may still close up; it only may not spread any further.
	const Size room = SharedCameraRoom();
	return (after.width() <= room.width || after.width() <= before.width())
	    && (after.height() <= room.height || after.height() <= before.height());
}

} // namespace devilution
