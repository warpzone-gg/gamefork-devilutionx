#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "warpzone/wzbase.hpp"

#include "engine/displacement.hpp"
#include "engine/point.hpp"
#include "tables/spelldat.h"
#include "tables/textdat.h"

#ifdef USE_SDL3
#include <SDL3/SDL_events.h>
#else
#include <SDL.h>

#ifdef USE_SDL1
#include "utils/sdl2_to_1_2_backports.h"
#endif
#endif

namespace devilution {

struct Player;
struct Surface;

// Local co-op: extra heroes ("guests") in the same offline multiplayer game,
// each played with one assigned controller on the shared screen. Pad 1, the
// keyboard and the mouse keep the ordinary MyPlayer path untouched; a guest's
// device is claimed so none of its input reaches that path.
//
// A guest's commands are parsed exactly like a remote player's, but with the
// guest as sender. Effects that a network client applies only to "its own"
// player (damage taken, experience, pickups) use IsLocalPlayer, so this process
// is authoritative for every local hero. Guests exist only in offline games:
// there is no remote client that could disagree.

constexpr size_t MaxLocalGuests = 3;

/** @brief An offline multiplayer game, the only kind that accepts guests. */
bool IsLocalCoopAvailable();
size_t LocalGuestCount();
bool IsLocalGuest(const Player &player);
/** @brief The guest's pad was unplugged; its hero stands until Start on a free pad. */
bool IsLocalGuestWaitingForPad(const Player &player);
/** @brief MyPlayer, or a guest played on this machine. */
bool IsLocalPlayer(const Player &player);
/**
 * @brief A guest's Heal Other or Resurrect went off: it reaches the hero the guest
 * aimed it at (pad 1 picks that hero with the spell's cursor instead).
 */
void LocalGuestSpellReachesHero(const Player &caster, SpellID spell);
/**
 * @brief A guest's Identify, Repair or Recharge went off: its panel opens on its
 * items and A picks the item (pad 1 gets the item cursor instead).
 */
void LocalGuestItemSpell(const Player &caster, SpellID spell);
/** @brief Player id of the guest on a device, or -1. */
int LocalGuestOnDevice(SDL_JoystickID device);

/** @brief Queue a command that will be parsed with the guest as sender. */
void SendGuestCommand(uint8_t playerId, const std::byte *data, size_t size);
void ProcessGuestCommands();

/**
 * @brief Join at once with the first hero the join panel would offer.
 * Start on a free pad opens the panel instead; this is for tests and tools.
 */
bool JoinLocalGuest(SDL_JoystickID device);
/** @brief A pad that pressed Start and is choosing its hero in the join panel. */
bool IsLocalJoinPending(SDL_JoystickID device);
/** @brief The join panel's entries for that pad, in order; empty if none. */
std::vector<std::string> LocalJoinChoices(SDL_JoystickID device);
/** @brief The entry the pad's join panel has selected, or -1. */
int LocalJoinSelection(SDL_JoystickID device);
/** @brief Start on a guest's pad asked "leave the game?" and it is waiting. */
bool IsLocalGuestLeaveMenuOpen(SDL_JoystickID device);
void RemoveLocalGuest(SDL_JoystickID device);
/** @brief Write every guest hero with a save slot back to it. */
void SaveLocalGuests();
/** @brief Forget every guest and claimed device (game end). */
void ResetLocalGuests();

/** @brief Returns true if the event belonged to a guest (or joined one). */
bool HandleLocalCoopEvent(const SDL_Event &event);
/** @brief Continuous guest input; call once per game tick. */
void UpdateLocalGuests();
/** @brief Guests follow MyPlayer to the level about to be loaded. */
void MoveLocalGuestsToMyLevel();
/** @brief Place guests beside MyPlayer after a level load. */
void PlaceLocalGuestsAfterLevelLoad(bool keepPositions);
void DrawLocalCoopHud(const Surface &out);

// Shared camera: while guests play, the view centres on the middle of every
// living hero on the level instead of on MyPlayer, and no hero may take a step
// that would push the party wider than the screen.
bool IsSharedCameraActive();
/** @brief Recentre on the party; call once per frame before drawing. Sets ViewPosition. */
void UpdateSharedCamera();
/**
 * @brief Screen offset from ViewPosition to the party centre, in the sign of a
 * walking camera offset; used in place of MyPlayer's walking offset.
 */
Displacement SharedCameraOffset();
/** @brief False if a local hero stepping to that tile would leave the shared screen. */
bool SharedCameraAllowsStep(const Player &player, Point to);

/** @brief Seats as the hand-off to another game names them. */
std::vector<wz::SwitchPlayer> LocalSwitchPlayers();

// A guest's own inventory panel: Back opens and closes it on the guest's pad.
bool IsGuestInventoryOpen(const Player &player);

// ---- Warpzone: accounts per seat, warp seats, the pause screen's seat view ----

/** @brief Warp mode: seat 0's account, and the players (account, hero) to join after it. */
void SetWarpSeats(const std::vector<std::string> &accounts, const std::vector<std::string> &heroes);
/** @brief Join warp players whose controller the hand-off named, as soon as it is there. */
void JoinHandedOffSeats();
/**
 * @brief Saves every hero, offers their uploads; true if the game must wait
 * for answers (it then exits, quits or switches by itself).
 */
bool BeginLeaveGame(bool quit, bool switchGame = false);
bool IsLeavingForUploads();

struct LocalSeatView {
	int seat;           // 0: pad 1 / keyboard, 1..3: guests
	std::string hero;   // the hero's name
	std::string detail; // "level 12 Rogue"
	std::string account;
	std::string pendingAccount; // seat 0: the account chosen to switch to, not yet confirmed
	SDL_JoystickID device;
	bool connected;
	bool waiting; // pad unplugged, the hero stands
};
std::vector<LocalSeatView> LocalSeatViews();
/** @brief Guests change their account at once; seat 0 picks one to switch to (ConfirmPrimaryAccountSwitch). */
void CycleLocalSeatAccount(int seat, int dir);
/**
 * @brief Seat 0's account decides whose save data is used: true if a switch
 * was chosen, which then happens once this game is left (saved first).
 */
bool ConfirmPrimaryAccountSwitch();
/** @brief The pause screen closed without confirming: forget seat 0's choice. */
void DiscardPrimaryAccountChoice();
/** @brief Back from a game: true if a confirmed switch loaded the new account's saves and options. */
bool ApplyPrimaryAccountSwitch();
void RemoveLocalSeat(int seat);
/** @brief Start on a pad that plays no seat: it takes a seat whose pad is gone. */
bool ClaimWaitingSeat(SDL_JoystickID device);
bool AnySeatWaitingForPad();
/** @brief The guest's slot cursor (an inv_xy_slot), or -1 for a non-guest. */
int GuestInventorySlot(const Player &player);
/** @brief LB/RB in a guest's panel: its own character sheet, where A spends stat points. */
bool IsGuestCharacterPageOpen(const Player &player);
/** @brief The stat the guest's sheet has selected (CharacterAttribute order), or -1. */
int GuestStatRow(const Player &player);
/** @brief The third page of a guest's panel: its own spellbook, where A readies a spell for X. */
bool IsGuestSpellbookOpen(const Player &player);
/** @brief The guest's Identify, Repair, Recharge or oil waits for A on one of its items. */
bool IsGuestPickingAnItem(const Player &player);
/** @brief What X casts for the guest: the spell and its source (Spell, Skill, Charges, Scroll). */
std::pair<SpellID, SpellType> GuestReadiedSpell(const Player &player);
/** @brief The guest's spellbook selection: book page and entry. */
std::pair<size_t, size_t> GuestSpellbookEntry(const Player &player);
/** @brief A next to a merchant in town: the guest's own shop in its panel. */
bool IsGuestShopOpen(const Player &player);
/** @brief The guest's shop waits for a second A to carry out a purchase, sale or service. */
bool IsGuestShopConfirming(const Player &player);
/** @brief What a townsperson is saying in the guest's own panel, or TEXT_NONE. */
_speech_id GuestSpeech(const Player &player);
/** @brief The first line of that speech the guest's panel shows (the stick scrolls it). */
int GuestSpeechTop(const Player &player);
/** @brief The speech has more lines than the guest's panel shows at once. */
bool GuestSpeechScrolls(const Player &player);
void DrawLocalGuestInventories(const Surface &out);

} // namespace devilution
