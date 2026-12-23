#include <gtest/gtest.h>

#include <SDL.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "capture.h"
#include "control/control.hpp"
#include "controls/controller.h"
#include "controls/devices/game_controller.h"
#include "controls/devices/joystick.h"
#include "cursor.h"
#include "diablo.h"
#include "engine/assets.hpp"
#include "engine/backbuffer_state.hpp"
#include "engine/events.hpp"
#include "engine/palette.h"
#include "engine/render/scrollrt.h"
#include "engine/sound.h"
#include "game_mode.hpp"
#include "gmenu.h"
#include "init.hpp"
#include "inv.h"
#include "items.h"
#include "levels/dun_tile_data.hpp"
#include "levels/gendung.h"
#include "levels/tile_properties.hpp"
#include "minitext.h"
#include "panels/info_box.hpp"
#include "engine/render/text_render.hpp"
#include "localcoop.hpp"
#include "warpmenu.hpp"
#include "warpzone/wzbase.hpp"
#include "lua/lua_global.hpp"
#include "missiles.h"
#include "monster.h"
#include "multi.h"
#include "options.h"
#include "pfile.h"
#include "player.h"
#include "qol/monhealthbar.h"
#include "qol/xpbar.h"
#include "spells.h"
#include "storm/storm_net.hpp"
#include "stores.h"
#include "tables/monstdat.h"
#include "tables/playerdat.hpp"
#include "tables/spelldat.h"
#include "towners.h"
#include "utils/display.h"
#include "utils/paths.h"
#include "utils/ui_fwd.h"
#include "utils/utf8.hpp"

namespace devilution {
void TestGameEventHandler(const SDL_Event &event, uint16_t modState);
void TestGameLogic();
} // namespace devilution

using namespace devilution;

namespace {

// Two SDL2 virtual gamepads drive a real offline multiplayer game through the
// production event path (FetchMessage -> GameEventHandler -> GameLogic) on
// spawn.mpq. Virtual pads say nothing about physical controllers or the Deck.
class VirtualPad {
public:
	VirtualPad()
	{
		const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
		EXPECT_GE(index, 0) << SDL_GetError();
		id_ = SDL_JoystickGetDeviceInstanceID(index);
		handle_ = SDL_JoystickOpen(index);
	}

	~VirtualPad()
	{
		Unplug();
	}

	void Unplug()
	{
		if (handle_ == nullptr)
			return;
		SDL_JoystickClose(handle_);
		handle_ = nullptr;
		for (int index = 0; index < SDL_NumJoysticks(); ++index) {
			if (SDL_JoystickGetDeviceInstanceID(index) == id_) {
				SDL_JoystickDetachVirtual(index);
				break;
			}
		}
	}

	void Button(SDL_GameControllerButton button, bool down)
	{
		SDL_JoystickSetVirtualButton(handle_, button, down ? 1 : 0);
	}

	void Axis(SDL_GameControllerAxis axis, int16_t value)
	{
		SDL_JoystickSetVirtualAxis(handle_, axis, value);
	}

	SDL_JoystickID id() const { return id_; }

private:
	SDL_JoystickID id_ = -1;
	SDL_Joystick *handle_ = nullptr;
};

void Pump()
{
	SDL_Event event;
	uint16_t modState;
	while (FetchMessage(&event, &modState)) {
		if (event.type != 0)
			TestGameEventHandler(event, modState);
	}
}

void Tick(int count = 1)
{
	for (int i = 0; i < count; i++) {
		Pump();
		ProcessGameMessagePackets();
		TestGameLogic();
	}
}

void Press(VirtualPad &pad, SDL_GameControllerButton button)
{
	pad.Button(button, true);
	Tick();
	pad.Button(button, false);
	Tick();
}

template <typename Predicate>
bool TickUntil(Predicate predicate, int maxTicks)
{
	for (int i = 0; i < maxTicks; i++) {
		if (predicate())
			return true;
		Tick();
	}
	return predicate();
}

// Pad 1 walks through the ordinary upstream path; some directions may be
// walled off at the stairs, so try each until pad 1's hero has moved.
bool WalkPadOne(VirtualPad &pad)
{
	const Point start = MyPlayer->position.tile;
	for (const auto [axis, value] : { std::pair { SDL_CONTROLLER_AXIS_LEFTX, 32767 }, std::pair { SDL_CONTROLLER_AXIS_LEFTY, 32767 },
	         std::pair { SDL_CONTROLLER_AXIS_LEFTX, -32767 }, std::pair { SDL_CONTROLLER_AXIS_LEFTY, -32767 } }) {
		pad.Axis(axis, static_cast<int16_t>(value));
		const bool moved = TickUntil([&] { return MyPlayer->position.tile != start; }, 40);
		pad.Axis(axis, 0);
		Tick(20);
		if (moved)
			return true;
	}
	return false;
}

// With LOCALCOOP_RENDER_DIR set, the same scenarios run through the real
// renderer (not HeadlessMode) and save screenshots there.
std::string RenderDir;

void Snapshot(const std::string &name)
{
	if (RenderDir.empty())
		return;
	const std::filesystem::path pref = paths::PrefPath();
	for (const auto &entry : std::filesystem::directory_iterator(pref)) {
		if (entry.path().filename().string().rfind("Screenshot", 0) == 0)
			std::filesystem::remove(entry.path());
	}
	gbRunGame = true; // DrawAndBlit only draws a running game
	RedrawEverything();
	CaptureScreen();
	gbRunGame = false;
	for (const auto &entry : std::filesystem::directory_iterator(pref)) {
		if (entry.path().filename().string().rfind("Screenshot", 0) == 0) {
			std::filesystem::copy_file(entry.path(), std::filesystem::path(RenderDir) / (name + ".png"), std::filesystem::copy_options::overwrite_existing);
			std::filesystem::remove(entry.path());
		}
	}
}

Player &Guest()
{
	for (Player &player : Players) {
		if (IsLocalGuest(player))
			return player;
	}
	ADD_FAILURE() << "no guest";
	return Players[1];
}

void LoadLevel(uint8_t level)
{
	FreeGameMem();
	setlevel = false;
	currlevel = level;
	leveltype = GetLevelType(level);
	MyPlayer->setLevel(level);
	ASSERT_TRUE(LoadGameLevel(level == 0, ENTRY_MAIN).has_value());
	if (!RenderDir.empty())
		UpdateSystemPalette(logical_palette);
}

// Moves an existing level monster onto a free tile next to the target.
Monster &MonsterNextTo(Point target, Point awayFrom)
{
	Monster *chosen = nullptr;
	for (size_t i = 0; i < ActiveMonsterCount; i++) {
		Monster &monster = Monsters[ActiveMonsters[i]];
		if (monster.getId() >= MAX_PLRS && !monster.isPlayerMinion() && !monster.hasNoLife() && monster.uniqueType == UniqueMonsterType::None && monster.exp(sgGameInitInfo.nDifficulty) > 0) {
			chosen = &monster;
			break;
		}
	}
	EXPECT_NE(chosen, nullptr);
	Monster &monster = *chosen;
	std::optional<Point> free;
	int bestDistance = 0;
	for (const Direction dir : { Direction::South, Direction::SouthWest, Direction::West, Direction::NorthWest, Direction::North, Direction::NorthEast, Direction::East, Direction::SouthEast }) {
		const Point p = target + dir;
		if (IsTileSolid(p) || dMonster[p.x][p.y] != 0 || dPlayer[p.x][p.y] != 0 || dObject[p.x][p.y] != 0)
			continue;
		const int distance = p.WalkingDistance(awayFrom);
		if (!free || distance > bestDistance) {
			free = p;
			bestDistance = distance;
		}
	}
	EXPECT_TRUE(free.has_value());
	dMonster[monster.position.tile.x][monster.position.tile.y] = 0;
	dMonster[monster.position.future.x][monster.position.future.y] = 0;
	monster.position.tile = *free;
	monster.position.future = *free;
	monster.position.old = *free;
	dMonster[free->x][free->y] = static_cast<int16_t>(monster.getId() + 1);
	M_StartStand(monster, GetDirection(*free, target));
	return monster;
}

class LocalCoopTest : public ::testing::Test {
public:
	static void SetUpTestSuite()
	{
		if (const char *dir = SDL_getenv("LOCALCOOP_RENDER_DIR"); dir != nullptr && *dir != '\0') {
			RenderDir = dir;
			HeadlessMode = false;
		}
		ASSERT_EQ(SDL_Init(SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER | (RenderDir.empty() ? 0 : SDL_INIT_VIDEO)), 0) << SDL_GetError();
		LoadCoreArchives();
		LoadGameArchives();
		HaveData = HaveMainData();
		if (!HaveData)
			return;

		SaveDir = (std::filesystem::temp_directory_path() / "devilutionx-localcoop-test/").string();
		std::filesystem::remove_all(SaveDir);
		std::filesystem::create_directories(SaveDir);
		ConfigDir = SaveDir + "config/";
		std::filesystem::create_directories(ConfigDir);
		paths::SetPrefPath(SaveDir);
		paths::SetConfigPath(ConfigDir);
		// Warpzone accounts of this test only (they persist across its cases).
		setenv("WARPZONE_HOME", (ConfigDir + "warpzone").c_str(), 1);
		setenv("DEVILUTIONX_WARPZONE_OFFLINE", "1", 1); // never reach a server from a test
		setenv("WARPZONE_SERVER", "http://127.0.0.1:9", 1);

		InitKeymapActions();
		InitPadmapActions();
		LoadOptions();
		// Headless there is no video for a hardware cursor (SDL 2.30 crashes creating one).
		if (RenderDir.empty())
			GetOptions().Graphics.hardwareCursor.SetValue(false);
		LuaInitialize();
		gbIsSpawn = true;
		gbIsHellfire = false;
		gbMusicOn = false;
		gbSoundOn = false;
		LoadSpellData();
		LoadPlayerDataFiles();
		LoadMissileData();
		LoadMonsterData();
		LoadItemData();
		LoadObjectData();
		if (!RenderDir.empty()) {
			forceResolution = { 1280, 800 };
			init_create_window();
			InitItemGFX();
			// What pad 1's text stores draw with (the game loads these at start).
			LoadSmallSelectionSpinner();
			InitInfoBoxGfx();
			InitQuestText();
		} else {
			AdjustToScreenGeometry({ 640, 480 }); // the camera needs a screen size
		}
	}

	// Guests now write saves, so every case starts from the same save
	// directory: one saved hero besides pad 1's (save 0), for the join panel
	// to offer; a multiplayer hero, the kind an offline multiplayer game lists.
	static void ResetSaves()
	{
		for (const auto &entry : std::filesystem::directory_iterator(SaveDir)) {
			if (entry.path().string() + "/" != ConfigDir)
				std::filesystem::remove_all(entry.path());
		}
		gbIsMultiplayer = true;
		Players.resize(1);
		_uiheroinfo saved {};
		saved.saveNumber = 1;
		CopyUtf8(saved.name, "Saved", sizeof(saved.name));
		saved.heroclass = HeroClass::Warrior;
		ASSERT_TRUE(pfile_ui_save_create(&saved));
		Players.clear();
		gbIsMultiplayer = false;
	}

	static void TearDownTestSuite()
	{
		if (HaveData) {
			LuaShutdown();
			std::filesystem::remove_all(SaveDir);
		}
		SDL_Quit();
	}

protected:
	void SetUp() override
	{
		if (!HaveData)
			GTEST_SKIP() << "MPQ assets (spawn.mpq or DIABDAT.MPQ) not found - skipping test";
		ResetSaves();
		StartOfflineMultiplayerGame();
	}

	void TearDown() override
	{
		if (!HaveData)
			return;
		padB_.reset();
		padA_.reset();
		Tick();
		FreeGameMem();
		FreeCursor();
		ResetLocalGuests();
		gbIsMultiplayer = false;
		SNetLeaveGame(leaveinfo_t::LEAVE_EXIT);
		Players.clear();
		MyPlayer = nullptr;
	}

	// What NetInit and SetupLocalPositions do for "Multi Player > Offline",
	// without the menus: a loopback provider, four player slots, pad 1's hero.
	void StartOfflineMultiplayerGame()
	{
		gbIsMultiplayer = true;
		InitGameInfo();
		GameData gameData {};
		gameData.size = sizeof(gameData);
		// Outside HeadlessMode this would open the hero selection menu.
		const bool headless = HeadlessMode;
		HeadlessMode = true;
		const bool provider = SNetInitializeProvider(SELCONN_LOOPBACK, &gameData);
		HeadlessMode = headless;
		ASSERT_TRUE(provider);
		int playerId = 0;
		ASSERT_TRUE(SNetCreateGame("local", "local", reinterpret_cast<char *>(&gameData), sizeof(gameData), &playerId));
		ASSERT_TRUE(IsLoopback);

		Players.clear();
		Players.resize(MAX_PLRS);
		MyPlayerId = 0;
		MyPlayer = &Players[0];
		InspectPlayer = MyPlayer;
		CreatePlayer(*MyPlayer, HeroClass::Warrior);
		CopyUtf8(MyPlayer->_pName, "PadOne", PlayerNameLength);
		MyPlayer->plractive = true;
		MyPlayer->position.tile = { 75, 68 };
		MyPlayer->position.future = MyPlayer->position.tile;
		for (uint32_t i = 0; i < NUMLEVELS; i++)
			DungeonSeeds[i] = 0x5eed0000 + i;

		CalcViewportGeometry();
		InitCursor(); // after CreatePlayer, which loads and frees it itself
		gmenu_init_menu();
		if (!RenderDir.empty()) {
			InitMonsterHealthBar();
			InitXPBar();
		}
		InitLevels(); // StartGame: registers Tristram (upstream's town registry), level 0
		LoadLevel(0);
		InitLevelCursor();
		gbProcessPlayers = true; // RunGameLoop: Diablo is alive
		Tick();

		padA_.emplace();
		padB_.emplace();
		Tick();
		ASSERT_NE(GameController::Get(padA_->id()), nullptr);
		ASSERT_NE(GameController::Get(padB_->id()), nullptr);
	}

	// Start opens the join panel; the guest is a new Warrior, so every case
	// starts from the same fresh hero.
	void JoinGuest()
	{
		Press(*padA_, SDL_CONTROLLER_BUTTON_BACK); // pad 1 is the first pad pressed; Back alone does nothing
		Press(*padB_, SDL_CONTROLLER_BUTTON_START);
		ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
		Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
		const std::vector<std::string> choices = LocalJoinChoices(padB_->id());
		ASSERT_EQ(LocalJoinSelection(padB_->id()), 1);
		ASSERT_EQ(choices[1], "New Warrior");
		Press(*padB_, SDL_CONTROLLER_BUTTON_A);
		ASSERT_EQ(LocalGuestCount(), 1u);
	}

	void EnterDungeon()
	{
		LoadLevel(1);
		Tick(3);
	}

	static inline bool HaveData = false;
	static inline std::string SaveDir;
	static inline std::string ConfigDir;
	std::optional<VirtualPad> padA_;
	std::optional<VirtualPad> padB_;
};

TEST_F(LocalCoopTest, StartOnASecondPadJoinsAGuestBesidePadOne)
{
	JoinGuest();
	const Player &guest = Guest();
	EXPECT_NE(&guest, MyPlayer);
	EXPECT_TRUE(guest.plractive);
	EXPECT_TRUE(guest.isOnActiveLevel());
	EXPECT_LE(guest.position.tile.WalkingDistance(MyPlayer->position.tile), 2);
	EXPECT_EQ(LocalGuestOnDevice(padB_->id()), guest.getId());
	EXPECT_TRUE(IsControllerDeviceClaimed(padB_->id()));
	EXPECT_FALSE(IsControllerDeviceClaimed(padA_->id()));
	// The guest's Start never reached pad 1's game menu.
	EXPECT_FALSE(gmenu_is_active());
	Snapshot("00-guest-joined-in-town");
}

TEST_F(LocalCoopTest, StartOnPadOneStillOpensItsMenuAndJoinsNobody)
{
	Press(*padA_, SDL_CONTROLLER_BUTTON_START);
	EXPECT_EQ(LocalGuestCount(), 0u);
	// Back+Start is pad 1's game menu, unchanged.
	padA_->Button(SDL_CONTROLLER_BUTTON_BACK, true);
	Tick();
	Press(*padA_, SDL_CONTROLLER_BUTTON_START);
	padA_->Button(SDL_CONTROLLER_BUTTON_BACK, false);
	Tick();
	EXPECT_EQ(LocalGuestCount(), 0u);
	EXPECT_TRUE(gmenu_is_active());
}

TEST_F(LocalCoopTest, EachPadMovesOnlyItsOwnHero)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	const Point guestStart = guest.position.tile;
	const Point myStart = MyPlayer->position.tile;

	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 32767);
	ASSERT_TRUE(TickUntil([&] { return guest.position.tile != guestStart; }, 60));
	Tick(20);
	EXPECT_EQ(MyPlayer->position.tile, myStart);
	EXPECT_EQ(MyPlayer->walkpath[0], WALK_NONE);
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
	Tick(20);
	const Point guestStop = guest.position.tile;

	ASSERT_TRUE(WalkPadOne(*padA_));
	EXPECT_EQ(guest.position.tile, guestStop);
}

// Where a hero's feet are drawn this frame, after the camera has recentred.
Point ScreenOf(const Player &player)
{
	UpdateSharedCamera();
	return GetScreenPosition(player.position.tile);
}

bool IsInView(Point screen)
{
	return screen.x >= 0 && screen.x < gnScreenWidth && screen.y >= 0 && screen.y < gnViewportHeight;
}

void HoldStick(VirtualPad &pad, int16_t x, int16_t y, int ticks)
{
	pad.Axis(SDL_CONTROLLER_AXIS_LEFTX, x);
	pad.Axis(SDL_CONTROLLER_AXIS_LEFTY, y);
	Tick(ticks);
	pad.Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
	pad.Axis(SDL_CONTROLLER_AXIS_LEFTY, 0);
	Tick(20);
}

TEST_F(LocalCoopTest, TheCameraCentresOnThePartyNotOnPadOne)
{
	const Point centre = ScreenOf(*MyPlayer); // upstream: pad 1's hero at the centre
	JoinGuest();
	ASSERT_TRUE(IsSharedCameraActive());
	Player &guest = Guest();
	const Point guestStart = guest.position.tile;
	HoldStick(*padB_, 32767, 0, 60);
	ASSERT_GE(guest.position.tile.WalkingDistance(guestStart), 2);

	const Point mine = ScreenOf(*MyPlayer);
	const Point theirs = ScreenOf(guest);
	const Point middle { (mine.x + theirs.x) / 2, (mine.y + theirs.y) / 2 };
	EXPECT_LE(std::abs(middle.x - centre.x), TILE_WIDTH / 2) << "party centre on screen x";
	EXPECT_LE(std::abs(middle.y - centre.y), TILE_HEIGHT / 2) << "party centre on screen y";
	EXPECT_GT(std::abs(mine.x - centre.x) + std::abs(mine.y - centre.y), TILE_WIDTH / 2) << "pad 1 is off centre";
	Snapshot("05-shared-camera-centres-on-both");
}

TEST_F(LocalCoopTest, NoHeroCanWalkOffTheSharedScreen)
{
	JoinGuest();
	Player &guest = Guest();
	// From the town start the open ground runs up-right and down-left: the
	// guest runs up-right as far as it can, then pad 1 runs down-left until the
	// screen (at 640x480, not a wall) holds it back.
	HoldStick(*padB_, 32767, -32767, 400);
	EXPECT_TRUE(IsInView(ScreenOf(guest)));
	EXPECT_TRUE(IsInView(ScreenOf(*MyPlayer)));
	const Point myStart = MyPlayer->position.tile;
	HoldStick(*padA_, -32767, 32767, 400);
	EXPECT_NE(MyPlayer->position.tile, myStart);
	const Point mine = ScreenOf(*MyPlayer);
	const Point theirs = ScreenOf(guest);
	EXPECT_TRUE(IsInView(mine)) << mine.x << "," << mine.y;
	EXPECT_TRUE(IsInView(theirs)) << theirs.x << "," << theirs.y;
	EXPECT_GE(theirs.x - mine.x, 8 * TILE_WIDTH / 2) << "further apart than the old 7-tile leash";
	if (RenderDir.empty()) {
		EXPECT_FALSE(SharedCameraAllowsStep(guest, guest.position.future + Direction::NorthEast));
		EXPECT_FALSE(SharedCameraAllowsStep(*MyPlayer, MyPlayer->position.future + Direction::SouthWest));
		EXPECT_TRUE(IsTileNotSolid(MyPlayer->position.future + Direction::SouthWest)) << "the screen stopped pad 1, not a wall";
	}
	Snapshot("06-shared-camera-party-spread-out");

	// Closing up is always allowed.
	const Point guestStop = guest.position.tile;
	HoldStick(*padB_, -32767, 32767, 40);
	EXPECT_NE(guest.position.tile, guestStop);
}

TEST_F(LocalCoopTest, WithoutGuestsTheCameraIsUpstreams)
{
	EXPECT_FALSE(IsSharedCameraActive());
	ASSERT_TRUE(WalkPadOne(*padA_));
	EXPECT_EQ(ViewPosition, MyPlayer->position.tile);
}

TEST_F(LocalCoopTest, HeldGuestButtonsNeverReachPadOne)
{
	JoinGuest();
	padB_->Button(SDL_CONTROLLER_BUTTON_X, true);
	padB_->Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
	Tick(2);
	EXPECT_FALSE(IsControllerButtonPressed(ControllerButton_BUTTON_X));
	EXPECT_FALSE(invflag); // pad 1's inventory trigger, held on the guest pad
	padA_->Button(SDL_CONTROLLER_BUTTON_X, true);
	Tick(2);
	EXPECT_TRUE(IsControllerButtonPressed(ControllerButton_BUTTON_X));
	padA_->Button(SDL_CONTROLLER_BUTTON_X, false);
	padB_->Button(SDL_CONTROLLER_BUTTON_X, false);
	padB_->Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0);
	Tick(2);
}

TEST_F(LocalCoopTest, GuestFightsAndGainsExperienceWhilePadOneInventoryIsOpen)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();

	padA_->Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
	Tick(2);
	padA_->Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0);
	Tick(2);
	ASSERT_TRUE(invflag);

	Monster &monster = MonsterNextTo(guest.position.tile, MyPlayer->position.tile);
	monster.hitPoints = Fixed26_6::fromInt(1);
	Tick(2);
	Snapshot("01-pad1-inventory-open-guest-next-to-monster");
	const uint32_t myExperience = MyPlayer->_pExperience;
	ASSERT_EQ(guest._pExperience, 0u);

	padB_->Button(SDL_CONTROLLER_BUTTON_A, true); // held: keeps attacking
	const bool killed = TickUntil([&] { return monster.hasNoLife() || monster.mode == MonsterMode::Death; }, 600);
	padB_->Button(SDL_CONTROLLER_BUTTON_A, false);
	Tick(2);
	ASSERT_TRUE(killed);
	Snapshot("02-guest-killed-monster-while-pad1-inventory-open");
	EXPECT_GT(guest._pExperience, 0u);
	EXPECT_EQ(MyPlayer->_pExperience, myExperience);
	EXPECT_TRUE(invflag) << "pad 1's inventory stayed open throughout";
}

TEST_F(LocalCoopTest, MonstersHurtTheGuestNotPadOne)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	// Keep pad 1 out of reach so the monster's only target is the guest.
	Monster &monster = MonsterNextTo(guest.position.tile, MyPlayer->position.tile);
	monster.hitPoints = monster.maxHitPoints = Fixed26_6::fromInt(500);
	const Fixed26_6 myLife = MyPlayer->_pHitPoints;
	const Fixed26_6 guestLife = guest._pHitPoints;
	ASSERT_TRUE(TickUntil([&] { return guest._pHitPoints < guestLife; }, 1500));
	Snapshot("04-monster-hurts-guest");
	EXPECT_EQ(MyPlayer->_pHitPoints, myLife);
}

TEST_F(LocalCoopTest, GuestCastsItsOwnSpellWithItsOwnMana)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	guest._pMemSpells |= GetSpellBitmask(SpellID::Firebolt);
	guest._pSplLvl[static_cast<int8_t>(SpellID::Firebolt)] = 1;
	guest._pMana = guest._pMaxMana = guest._pManaBase = guest._pMaxManaBase = Fixed26_6::fromInt(50);
	const Fixed26_6 myMana = MyPlayer->_pMana;

	Press(*padB_, SDL_CONTROLLER_BUTTON_Y); // select the newly learned spell
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	const auto guestFirebolt = [&] {
		for (Missile &missile : Missiles) {
			if (missile._mitype == MissileID::Firebolt && missile.sourcePlayer() == &guest)
				return true;
		}
		return false;
	};
	ASSERT_TRUE(TickUntil(guestFirebolt, 60));
	Tick(3);
	Snapshot("03-guest-casts-firebolt");
	EXPECT_LT(guest._pMana, Fixed26_6::fromInt(50));
	EXPECT_EQ(MyPlayer->_pMana, myMana);
}

void LearnSpell(Player &player, SpellID spell)
{
	player._pMemSpells |= GetSpellBitmask(spell);
	player._pSplLvl[static_cast<int8_t>(spell)] = 1;
	player._pMana = player._pMaxMana = player._pManaBase = player._pMaxManaBase = Fixed26_6::fromInt(200);
}

bool IsFallen(const Player &player)
{
	return player.hasNoLife() || player._pmode == PM_DEATH;
}

TEST_F(LocalCoopTest, AFallenGuestDropsItsGearAndPadOnesResurrectRaisesIt)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	int worn = 0;
	for (const Item &item : guest.InvBody)
		worn += item.isEmpty() ? 0 : 1;
	ASSERT_GT(worn, 0);
	const int itemsBefore = ActiveItemCount;

	StartPlayerKill(guest, DeathReason::MonsterOrTrap);
	Tick(30);
	ASSERT_TRUE(IsFallen(guest));
	// As pad 1's hero (upstream multiplayer): the worn gear falls to the ground.
	for (const Item &item : guest.InvBody)
		EXPECT_TRUE(item.isEmpty());
	EXPECT_GE(ActiveItemCount, itemsBefore + worn);
	EXPECT_FALSE(MyPlayerIsDead);

	// Pad 1's Resurrect: the spell's cursor on the fallen guest and a click.
	NewCursor(CURSOR_RESURRECT);
	PlayerUnderCursor = &guest;
	ASSERT_TRUE(TryIconCurs());
	PlayerUnderCursor = nullptr;
	ASSERT_TRUE(TickUntil([&] { return !IsFallen(guest); }, 60));
	Snapshot("05-pad1-resurrected-the-guest");
	EXPECT_EQ(guest._pHitPoints.whole(), 10);
	EXPECT_EQ(guest._pmode, PM_STAND);
	// The guest walks again with its own pad.
	const Point start = guest.position.tile;
	bool moved = false;
	for (const int16_t value : { 32767, -32767 }) {
		padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, value);
		moved = TickUntil([&] { return guest.position.tile != start; }, 40);
		padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
		Tick(10);
		if (moved)
			break;
	}
	EXPECT_TRUE(moved);
}

TEST_F(LocalCoopTest, AGuestHealsAndResurrectsTheNearestHeroWhoNeedsIt)
{
	JoinGuest(); // in town: no monster in the way
	Player &guest = Guest();
	LearnSpell(guest, SpellID::HealOther);
	Press(*padB_, SDL_CONTROLLER_BUTTON_Y); // ready Heal Other

	// Nobody is hurt: the guest says so and keeps its mana.
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	Tick(30);
	EXPECT_EQ(guest._pMana, Fixed26_6::fromInt(200));

	MyPlayer->_pHitPoints = Fixed26_6::fromInt(5);
	MyPlayer->_pHPBase = MyPlayer->_pHitPoints + (MyPlayer->_pMaxHPBase - MyPlayer->_pMaxHP);
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([&] { return MyPlayer->_pHitPoints > Fixed26_6::fromInt(5); }, 60));
	EXPECT_LT(guest._pMana, Fixed26_6::fromInt(200));
	EXPECT_EQ(pcurs, CURSOR_HAND) << "pad 1's cursor never became the spell's";

	StartPlayerKill(*MyPlayer, DeathReason::MonsterOrTrap);
	ASSERT_TRUE(TickUntil([] { return MyPlayerIsDead; }, 120));
	Snapshot("06-pad1-fallen");
	LearnSpell(guest, SpellID::Resurrect);
	// Y cycles the warrior's Repair skill, Resurrect and Heal Other: on to Resurrect.
	for (int i = 0; i < 3 && GuestReadiedSpell(guest).first != SpellID::Resurrect; i++)
		Press(*padB_, SDL_CONTROLLER_BUTTON_Y);
	ASSERT_EQ(GuestReadiedSpell(guest).first, SpellID::Resurrect);
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([] { return !IsFallen(*MyPlayer); }, 60));
	Snapshot("07-guest-resurrected-pad1");
	EXPECT_FALSE(MyPlayerIsDead);
	EXPECT_EQ(MyPlayer->_pHitPoints.whole(), 10);
	EXPECT_LT(guest._pMana, Fixed26_6::fromInt(200));
}

TEST_F(LocalCoopTest, AGuestsGolemIsItsOwn)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	LearnSpell(guest, SpellID::Golem);
	Press(*padB_, SDL_CONTROLLER_BUTTON_Y);
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([&] { return FindGolemForPlayer(guest) != nullptr; }, 60));
	Snapshot("08-guest-golem");
	EXPECT_EQ(FindGolemForPlayer(*MyPlayer), nullptr);
	EXPECT_LT(guest._pMana, Fixed26_6::fromInt(200));
}

int Possessions(const Player &player)
{
	int count = player._pNumInv + player._pGold;
	for (const Item &item : player.SpdList)
		count += item.isEmpty() ? 0 : 1;
	for (const Item &item : player.InvBody)
		count += item.isEmpty() ? 0 : 1;
	return count;
}

TEST_F(LocalCoopTest, GuestPicksUpAnItemIntoItsOwnInventory)
{
	JoinGuest(); // in town: no monster to attack first
	Player &guest = Guest();
	const int guestBefore = Possessions(guest);
	const int mineBefore = Possessions(*MyPlayer);
	CreateRndItem(guest.position.tile + Direction::SouthEast, /*onlygood=*/true, false, false); // town gold is worth 0
	Tick();
	padB_->Button(SDL_CONTROLLER_BUTTON_A, true);
	const bool picked = TickUntil([&] { return Possessions(guest) > guestBefore; }, 200);
	padB_->Button(SDL_CONTROLLER_BUTTON_A, false);
	Tick();
	EXPECT_TRUE(picked);
	EXPECT_EQ(Possessions(*MyPlayer), mineBefore);
}

TEST_F(LocalCoopTest, GuestFollowsPadOneToTheNextLevel)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	EXPECT_TRUE(guest.isOnLevel(1));
	EXPECT_LE(guest.position.tile.WalkingDistance(MyPlayer->position.tile), 2);
	EXPECT_EQ(dPlayer[guest.position.tile.x][guest.position.tile.y], guest.getId() + 1);
}

TEST_F(LocalCoopTest, AnUnpluggedGuestStandsAndStartOnAPadTakesItsSeatBack)
{
	JoinGuest();
	Player &guest = Guest();
	const uint8_t guestId = guest.getId();
	const Point guestStart = guest.position.tile;

	// Unplugged mid-walk with A held: the hero stays in the game and stands.
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 32767);
	padB_->Button(SDL_CONTROLLER_BUTTON_A, true);
	ASSERT_TRUE(TickUntil([&] { return guest.position.tile != guestStart; }, 60));
	const SDL_JoystickID oldPad = padB_->id();
	padB_->Unplug();
	Tick(30);
	EXPECT_EQ(LocalGuestCount(), 1u);
	EXPECT_TRUE(guest.plractive);
	EXPECT_TRUE(IsLocalGuestWaitingForPad(guest));
	EXPECT_FALSE(IsControllerDeviceClaimed(oldPad));
	// Resilient play: the whole game pauses on the pause screen.
	EXPECT_TRUE(IsWarpMenuOpen());
	EXPECT_TRUE(IsGamePausedByWarpzone());
	Snapshot("22-guest-pad-unplugged-paused");
	const Point frozen = guest.position.tile;
	const Point padOneFrozen = MyPlayer->position.tile;
	padA_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 32767);
	Tick(30);
	padA_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
	Tick();
	EXPECT_EQ(MyPlayer->position.tile, padOneFrozen);
	EXPECT_EQ(guest.position.tile, frozen);

	// The pad comes back with a new SDL instance id, like any free pad.
	// Start on the pause screen gives it the waiting seat, A resumes.
	padB_.emplace();
	Tick();
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	EXPECT_FALSE(IsLocalJoinPending(padB_->id()));
	EXPECT_EQ(LocalGuestOnDevice(padB_->id()), guestId);
	EXPECT_FALSE(IsLocalGuestWaitingForPad(guest));
	EXPECT_TRUE(IsControllerDeviceClaimed(padB_->id()));
	EXPECT_TRUE(IsWarpMenuOpen());
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_FALSE(IsWarpMenuOpen());
	EXPECT_FALSE(IsLocalGuestLeaveMenuOpen(padB_->id()));
	EXPECT_FALSE(gmenu_is_active());
	EXPECT_EQ(LocalGuestCount(), 1u);
	// Nothing the old pad held carries over: the hero finishes its step and stands.
	Tick(30);
	const Point standing = guest.position.tile;
	EXPECT_EQ(guest._pmode, PM_STAND);
	EXPECT_EQ(guest.walkpath[0], WALK_NONE);
	Tick(10);
	EXPECT_EQ(guest.position.tile, standing);

	// Pad 1 plays on.
	ASSERT_TRUE(WalkPadOne(*padA_));

	// The same hero walks with the new pad again.
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, -32767);
	EXPECT_TRUE(TickUntil([&] { return guest.position.tile != standing; }, 60));
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
	Tick(20);
}

// ---- Personal inventories ----------------------------------------------

void OpenPadOneInventory(VirtualPad &pad)
{
	pad.Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
	Tick(2);
	pad.Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0);
	Tick(2);
}

// Panel-relative centre of a guest slot; the guest's belt is a row under its panel.
Point GuestSlotCenter(int slot)
{
	if (slot >= SLOTXY_BELT_FIRST)
		return { 17 + (slot - SLOTXY_BELT_FIRST) * (INV_SLOT_SIZE_PX + 1) + 14, 352 + 4 + 14 };
	return InvRect[slot].Center();
}

int InventoryIndexAt(const Player &player, int slot)
{
	if (slot < SLOTXY_INV_FIRST || slot > SLOTXY_INV_LAST)
		return -1;
	return std::abs(player.InvGrid[slot - SLOTXY_INV_FIRST]) - 1;
}

std::optional<int> FindInventoryItem(const Player &player, _item_indexes id)
{
	for (int i = 0; i < player._pNumInv; i++) {
		if (player.InvList[i].IDidx == id)
			return i;
	}
	return std::nullopt;
}

// Steers the guest's slot cursor with its d-pad, the way a player would.
template <typename IsTarget>
bool SteerGuestCursor(VirtualPad &pad, const Player &guest, Point target, IsTarget isTarget)
{
	for (int step = 0; step < 30; step++) {
		const int slot = GuestInventorySlot(guest);
		if (isTarget(slot))
			return true;
		const Displacement d = target - GuestSlotCenter(slot);
		SDL_GameControllerButton button;
		if (std::abs(d.deltaX) >= std::abs(d.deltaY))
			button = d.deltaX > 0 ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_LEFT;
		else
			button = d.deltaY > 0 ? SDL_CONTROLLER_BUTTON_DPAD_DOWN : SDL_CONTROLLER_BUTTON_DPAD_UP;
		Press(pad, button);
	}
	return isTarget(GuestInventorySlot(guest));
}

bool SteerGuestToSlot(VirtualPad &pad, const Player &guest, int slot)
{
	return SteerGuestCursor(pad, guest, GuestSlotCenter(slot), [slot](int s) { return s == slot; });
}

bool SteerGuestToInventoryItem(VirtualPad &pad, const Player &guest, int index)
{
	for (int cell = 0; cell < InventoryGridCells; cell++) {
		if (std::abs(guest.InvGrid[cell]) - 1 == index) {
			return SteerGuestCursor(pad, guest, GuestSlotCenter(SLOTXY_INV_FIRST + cell),
			    [&guest, index](int s) { return InventoryIndexAt(guest, s) == index; });
		}
	}
	return false;
}

TEST_F(LocalCoopTest, BothInventoriesOpenWithIndependentCursorsWhileTheWorldRuns)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	OpenPadOneInventory(*padA_);
	ASSERT_TRUE(invflag);

	Press(*padB_, SDL_CONTROLLER_BUTTON_BACK);
	ASSERT_TRUE(IsGuestInventoryOpen(guest));
	EXPECT_TRUE(invflag) << "the guest's Back never reached pad 1";
	EXPECT_FALSE(gmenu_is_active());

	// The guest's d-pad moves only the guest's slot cursor...
	const Point mouse = MousePosition;
	const Point guestTile = guest.position.tile;
	const int startSlot = GuestInventorySlot(guest);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_UP);
	EXPECT_NE(GuestInventorySlot(guest), startSlot);
	EXPECT_EQ(MousePosition, mouse);
	EXPECT_EQ(guest.position.tile, guestTile);

	// ...and pad 1's d-pad and trigger never touch the guest's panel.
	const int guestSlot = GuestInventorySlot(guest);
	Press(*padA_, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
	Tick(5);
	EXPECT_EQ(GuestInventorySlot(guest), guestSlot);
	EXPECT_TRUE(invflag);
	EXPECT_TRUE(IsGuestInventoryOpen(guest));
	Snapshot("05-both-inventories-open");

	// Nothing is paused: a monster still walks up and hits the guest.
	Monster &monster = MonsterNextTo(guest.position.tile, MyPlayer->position.tile);
	monster.hitPoints = monster.maxHitPoints = Fixed26_6::fromInt(500);
	const Fixed26_6 guestLife = guest._pHitPoints;
	ASSERT_TRUE(TickUntil([&] { return guest._pHitPoints < guestLife; }, 1500));
	EXPECT_TRUE(invflag);
	EXPECT_TRUE(IsGuestInventoryOpen(guest));

	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestInventoryOpen(guest));
	EXPECT_TRUE(invflag);
}

TEST_F(LocalCoopTest, PadOneWalksWhileTheGuestSortsItsInventory)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	Press(*padB_, SDL_CONTROLLER_BUTTON_BACK);
	ASSERT_TRUE(IsGuestInventoryOpen(guest));

	// The guest's stick steers its cursor (with key-repeat), not its hero.
	const Point guestTile = guest.position.tile;
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 32767);
	Tick(20);
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
	Tick(2);
	EXPECT_GE(GuestInventorySlot(guest), SLOTXY_INV_FIRST + 3) << "held stick repeats";
	EXPECT_EQ(guest.position.tile, guestTile);

	EXPECT_TRUE(WalkPadOne(*padA_));
	EXPECT_FALSE(invflag);
	EXPECT_TRUE(IsGuestInventoryOpen(guest));
}

TEST_F(LocalCoopTest, GuestWearsUsesBeltsAndDropsItsOwnItems)
{
	JoinGuest(); // town: nothing attacks while it sorts
	Player &guest = Guest();
	ASSERT_EQ(guest._pClass, HeroClass::Warrior);
	const int mine = Possessions(*MyPlayer);
	const _item_indexes myWeapon = MyPlayer->InvBody[INVLOC_HAND_LEFT].IDidx;
	Press(*padB_, SDL_CONTROLLER_BUTTON_BACK);
	ASSERT_TRUE(IsGuestInventoryOpen(guest));

	// Wear the club from the pack: it swaps with the sword in the weapon hand.
	const std::optional<int> club = FindInventoryItem(guest, IDI_WARRCLUB);
	ASSERT_TRUE(club.has_value());
	ASSERT_EQ(guest.InvBody[INVLOC_HAND_LEFT].IDidx, IDI_WARRIOR);
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, *club));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(guest.InvBody[INVLOC_HAND_LEFT].IDidx, IDI_WARRCLUB);
	EXPECT_EQ(guest.InvBody[INVLOC_HAND_RIGHT].IDidx, IDI_WARRSHLD);
	EXPECT_TRUE(FindInventoryItem(guest, IDI_WARRIOR).has_value());
	EXPECT_FALSE(FindInventoryItem(guest, IDI_WARRCLUB).has_value());
	Snapshot("06-guest-wears-club");

	// Take the club off again from the equipment slot.
	ASSERT_TRUE(SteerGuestToSlot(*padB_, guest, SLOTXY_HAND_LEFT));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_TRUE(guest.InvBody[INVLOC_HAND_LEFT].isEmpty());
	EXPECT_TRUE(FindInventoryItem(guest, IDI_WARRCLUB).has_value());

	// Drink a belt potion.
	ASSERT_FALSE(guest.SpdList[0].isEmpty());
	guest._pHPBase -= guest._pHitPoints - Fixed26_6::fromInt(5);
	guest._pHitPoints = Fixed26_6::fromInt(5);
	const Fixed26_6 myLife = MyPlayer->_pHitPoints;
	ASSERT_TRUE(SteerGuestToSlot(*padB_, guest, SLOTXY_BELT_FIRST));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_GT(guest._pHitPoints, Fixed26_6::fromInt(5));
	EXPECT_TRUE(guest.SpdList[0].isEmpty());
	EXPECT_EQ(MyPlayer->_pHitPoints, myLife);

	// Y moves the other potion off the belt into the pack, and back.
	ASSERT_FALSE(guest.SpdList[1].isEmpty());
	ASSERT_TRUE(SteerGuestToSlot(*padB_, guest, SLOTXY_BELT_FIRST + 1));
	Press(*padB_, SDL_CONTROLLER_BUTTON_Y);
	EXPECT_TRUE(guest.SpdList[1].isEmpty());
	const std::optional<int> potion = FindInventoryItem(guest, IDI_HEAL);
	ASSERT_TRUE(potion.has_value());
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, *potion));
	Press(*padB_, SDL_CONTROLLER_BUTTON_Y);
	EXPECT_FALSE(FindInventoryItem(guest, IDI_HEAL).has_value());
	EXPECT_FALSE(guest.SpdList[0].isEmpty());

	// X drops the sword on the ground; the guest can pick it up again.
	const std::optional<int> sword = FindInventoryItem(guest, IDI_WARRIOR);
	ASSERT_TRUE(sword.has_value());
	const int carried = Possessions(guest);
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, *sword));
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	Tick(2);
	EXPECT_EQ(Possessions(guest), carried - 1);
	EXPECT_FALSE(FindInventoryItem(guest, IDI_WARRIOR).has_value());
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	padB_->Button(SDL_CONTROLLER_BUTTON_A, true);
	EXPECT_TRUE(TickUntil([&] { return Possessions(guest) == carried; }, 200)); // auto-equipped into the free hand
	padB_->Button(SDL_CONTROLLER_BUTTON_A, false);
	Tick();

	// Pad 1's hero was never touched.
	EXPECT_EQ(Possessions(*MyPlayer), mine);
	EXPECT_EQ(MyPlayer->InvBody[INVLOC_HAND_LEFT].IDidx, myWeapon);
	EXPECT_FALSE(invflag);
}

} // namespace

// ---- Controller lobby ------------------------------------------------------

TEST_F(LocalCoopTest, GuestSpendsItsOwnStatPointsOnItsCharacterSheet)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	guest._pStatPts = 2;
	MyPlayer->_pStatPts = 4;
	const int guestStr = guest._pBaseStr;
	const int guestVit = guest._pBaseVit;
	const int myStr = MyPlayer->_pBaseStr;
	const int myVit = MyPlayer->_pBaseVit;

	// Back opens the guest's panel, RB turns to its own character sheet.
	Press(*padB_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
	ASSERT_TRUE(IsGuestCharacterPageOpen(guest));
	EXPECT_FALSE(CharFlag) << "the guest's sheet is not pad 1's";
	EXPECT_EQ(GuestStatRow(guest), 0);

	// A raises strength by one point, through the guest's own command.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Tick(2);
	EXPECT_EQ(guest._pBaseStr, guestStr + 1);
	EXPECT_EQ(guest._pStatPts, 1);

	// The d-pad picks vitality (wrapping upwards); pad 1's d-pad does not.
	Press(*padA_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	EXPECT_EQ(GuestStatRow(guest), 0);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_UP);
	EXPECT_EQ(GuestStatRow(guest), 3);
	Snapshot("08-guest-character-sheet");
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Tick(2);
	EXPECT_EQ(guest._pBaseVit, guestVit + 1);
	EXPECT_EQ(guest._pStatPts, 0);

	// No points left: A changes nothing.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Tick(2);
	EXPECT_EQ(guest._pBaseVit, guestVit + 1);
	EXPECT_EQ(guest._pStatPts, 0);

	// Pad 1's hero and points are untouched, and pad 1 walks meanwhile.
	EXPECT_EQ(MyPlayer->_pBaseStr, myStr);
	EXPECT_EQ(MyPlayer->_pBaseVit, myVit);
	EXPECT_EQ(MyPlayer->_pStatPts, 4);
	EXPECT_TRUE(WalkPadOne(*padA_));
	EXPECT_TRUE(IsGuestCharacterPageOpen(guest));

	// LB (like RB) goes back to the items, B closes the panel.
	Press(*padB_, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
	EXPECT_FALSE(IsGuestCharacterPageOpen(guest));
	EXPECT_TRUE(IsGuestInventoryOpen(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestInventoryOpen(guest));
}

TEST_F(LocalCoopTest, GuestReadiesSpellsStaffChargesAndScrollsFromItsOwnSpellbook)
{
	JoinGuest();
	EnterDungeon();
	Player &guest = Guest();
	ASSERT_EQ(guest._pClass, HeroClass::Warrior);
	// A learned Firebolt, a staff of Charged Bolt in the weapon hand and a
	// scroll of Lightning (a spell the warrior never learned).
	guest._pMemSpells |= GetSpellBitmask(SpellID::Firebolt);
	guest._pSplLvl[static_cast<int8_t>(SpellID::Firebolt)] = 1;
	Item &staff = guest.InvBody[INVLOC_HAND_LEFT];
	staff._iMiscId = IMISC_STAFF;
	staff._iSpell = SpellID::ChargedBolt;
	staff._iCharges = staff._iMaxCharges = 5;
	int scrollIndex = -1;
	for (size_t i = 0; i < AllItemsList.size(); i++) {
		if (IsAnyOf(AllItemsList[i].iMiscId, IMISC_SCROLL, IMISC_SCROLLT) && AllItemsList[i].iSpell == SpellID::Lightning)
			scrollIndex = static_cast<int>(i);
	}
	ASSERT_GE(scrollIndex, 0);
	Item scroll;
	InitializeItem(scroll, static_cast<_item_indexes>(scrollIndex));
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, scroll));
	guest._pBaseMag = 50; // enough magic to read the scroll (warriors start with 10)
	CalcPlrInv(guest, true);
	guest._pMana = guest._pMaxMana = guest._pManaBase = guest._pMaxManaBase = Fixed26_6::fromInt(50);
	const SpellID mySpell = MyPlayer->_pRSpell;
	const SpellType myType = MyPlayer->_pRSplType;
	const int myCharges = MyPlayer->InvBody[INVLOC_HAND_LEFT]._iCharges;

	// Back, RB, RB: the guest's own spellbook, not pad 1's.
	Press(*padB_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
	Press(*padB_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
	ASSERT_TRUE(IsGuestSpellbookOpen(guest));
	EXPECT_FALSE(SpellbookFlag) << "the guest's book is not pad 1's";
	EXPECT_EQ(GuestSpellbookEntry(guest), std::make_pair(size_t { 0 }, size_t { 0 }));

	// The class skill first: A readies the warrior's Repair.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::ItemRepair, SpellType::Skill));

	// Down to Firebolt, A readies it; down to Charged Bolt, the staff's charges.
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::Firebolt, SpellType::Spell));
	Press(*padA_, SDL_CONTROLLER_BUTTON_DPAD_DOWN); // pad 1's d-pad does not move the guest's selection
	EXPECT_EQ(GuestSpellbookEntry(guest), std::make_pair(size_t { 0 }, size_t { 1 }));
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::ChargedBolt, SpellType::Charges));
	// Right turns the book's page, left back.
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
	EXPECT_EQ(GuestSpellbookEntry(guest).first, 1U);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
	EXPECT_EQ(GuestSpellbookEntry(guest).first, 0U);
	Snapshot("09-guest-spellbook");
	EXPECT_TRUE(WalkPadOne(*padA_)) << "pad 1 walks while the guest reads its book";
	EXPECT_EQ(MyPlayer->_pRSpell, mySpell);
	EXPECT_EQ(MyPlayer->_pRSplType, myType);

	// B closes; X casts from the staff: a charge goes, no mana.
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestInventoryOpen(guest));
	const auto guestMissiles = [&] {
		int count = 0;
		for (Missile &missile : Missiles) {
			if (missile.sourcePlayer() == &guest)
				count++;
		}
		return count;
	};
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([&] { return guestMissiles() > 0; }, 60));
	ASSERT_TRUE(TickUntil([&] { return guest._pmode == PM_STAND; }, 60));
	EXPECT_EQ(guest.InvBody[INVLOC_HAND_LEFT]._iCharges, 4);
	EXPECT_EQ(guest._pMana, Fixed26_6::fromInt(50));
	EXPECT_EQ(MyPlayer->InvBody[INVLOC_HAND_LEFT]._iCharges, myCharges);

	// Y: the next thing X can cast is the scroll. Reading it uses it up, even
	// though the warrior never learned Lightning, and even while pad 1's mouse
	// cursor is busy (an identify cursor): the guest has no cursor of its own.
	Press(*padB_, SDL_CONTROLLER_BUTTON_Y);
	EXPECT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::Lightning, SpellType::Scroll));
	const int cursor = pcurs;
	pcurs = CURSOR_IDENTIFY;
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	pcurs = cursor;
	ASSERT_TRUE(TickUntil([&] { return (guest._pScrlSpells & GetSpellBitmask(SpellID::Lightning)) == 0; }, 60));
	ASSERT_TRUE(TickUntil([&] { return guest._pmode == PM_STAND; }, 60));
	EXPECT_EQ(guest._pMana, Fixed26_6::fromInt(50));

	// No scroll left: X says so and readies the next thing it can cast.
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	EXPECT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::Firebolt, SpellType::Spell));
}

Item MakeItem(_item_indexes id)
{
	Item item;
	InitializeItem(item, id);
	return item;
}

_item_indexes FindItemIndex(item_misc_id misc, SpellID spell)
{
	for (size_t i = 0; i < AllItemsList.size(); i++) {
		if (AllItemsList[i].iMiscId == misc && AllItemsList[i].iSpell == spell)
			return static_cast<_item_indexes>(i);
	}
	return IDI_NONE;
}

std::optional<int> FindSameItem(const Player &player, const Item &item)
{
	for (int i = 0; i < player._pNumInv; i++) {
		if (player.InvList[i].IDidx == item.IDidx && player.InvList[i]._iSeed == item._iSeed)
			return i;
	}
	return std::nullopt;
}

TEST_F(LocalCoopTest, GuestIdentifiesRepairsRechargesAndOilsItsOwnItemsInItsPanel)
{
	JoinGuest(); // in town, where all four work
	Player &guest = Guest();
	ASSERT_EQ(guest._pClass, HeroClass::Warrior);
	const int myDurability = MyPlayer->InvBody[INVLOC_HAND_LEFT]._iDurability;

	// The warrior's Repair skill is what X casts; its panel opens on its items and A
	// repairs the worn sword. Pad 1's cursor, inventory and hero stay as they were.
	EXPECT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::ItemRepair, SpellType::Skill));
	Item &sword = guest.InvBody[INVLOC_HAND_LEFT];
	sword._iDurability = 1;
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([&] { return IsGuestPickingAnItem(guest); }, 60));
	EXPECT_TRUE(IsGuestInventoryOpen(guest));
	EXPECT_EQ(pcurs, CURSOR_HAND);
	EXPECT_FALSE(invflag);
	EXPECT_TRUE(WalkPadOne(*padA_)) << "pad 1 walks while the guest picks an item";
	ASSERT_TRUE(SteerGuestToSlot(*padB_, guest, SLOTXY_HAND_LEFT));
	Snapshot("10-guest-repair-pick");
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_GT(sword._iDurability, 1);
	EXPECT_FALSE(IsGuestPickingAnItem(guest));
	EXPECT_FALSE(sword.isEmpty()) << "A repaired the sword instead of taking it off";
	EXPECT_EQ(MyPlayer->InvBody[INVLOC_HAND_LEFT]._iDurability, myDurability);

	// B lets a pending Repair go (the skill is spent, as pad 1's right-click);
	// A then does what it always does in the panel.
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	ASSERT_FALSE(IsGuestInventoryOpen(guest));
	ASSERT_TRUE(TickUntil([&] { return guest._pmode == PM_STAND; }, 60));
	sword._iDurability = 1;
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([&] { return IsGuestPickingAnItem(guest); }, 60));
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestPickingAnItem(guest));
	EXPECT_TRUE(IsGuestInventoryOpen(guest));
	EXPECT_EQ(sword._iDurability, 1);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	ASSERT_TRUE(TickUntil([&] { return guest._pmode == PM_STAND; }, 60));

	// A scroll of Identify read from the pack names an unidentified magic item.
	if (PremiumItems.empty())
		SetupTownStores();
	Item magic;
	for (const Item &item : PremiumItems) {
		if (!item.isEmpty() && item._iMagical != ITEM_QUALITY_NORMAL)
			magic = item;
	}
	ASSERT_FALSE(magic.isEmpty());
	magic._iIdentified = false;
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, magic));
	const _item_indexes identifyScroll = FindItemIndex(IMISC_SCROLL, SpellID::Identify);
	ASSERT_NE(identifyScroll, IDI_NONE);
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, MakeItem(identifyScroll)));
	CalcPlrInv(guest, true);
	Press(*padB_, SDL_CONTROLLER_BUTTON_BACK);
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, *FindInventoryItem(guest, identifyScroll)));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(TickUntil([&] { return IsGuestPickingAnItem(guest); }, 60));
	EXPECT_FALSE(FindInventoryItem(guest, identifyScroll).has_value()) << "the scroll is read";
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, *FindSameItem(guest, magic)));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_TRUE(guest.InvList[*FindSameItem(guest, magic)]._iIdentified);
	EXPECT_FALSE(IsGuestPickingAnItem(guest));

	// Staff Recharge on a staff in the pack.
	LearnSpell(guest, SpellID::StaffRecharge);
	guest.setCharacterLevel(20);
	Item staffItem = MakeItem(IDI_SORCERER);
	staffItem._iSpell = SpellID::ChargedBolt;
	staffItem._iCharges = 1;
	staffItem._iMaxCharges = 40;
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, staffItem));
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	Press(*padB_, SDL_CONTROLLER_BUTTON_Y);
	ASSERT_EQ(GuestReadiedSpell(guest), std::make_pair(SpellID::StaffRecharge, SpellType::Spell));
	ASSERT_TRUE(TickUntil([&] { return guest._pmode == PM_STAND; }, 60));
	Press(*padB_, SDL_CONTROLLER_BUTTON_X);
	ASSERT_TRUE(TickUntil([&] { return IsGuestPickingAnItem(guest); }, 60));
	const int staffIndex = *FindSameItem(guest, staffItem);
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, staffIndex));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_GT(guest.InvList[staffIndex]._iCharges, 1);

	// An oil of Sharpness: the shield does not take it (it stays ready), the sword does.
	const _item_indexes oilIndex = FindItemIndex(IMISC_OILSHARP, SpellID::Null);
	ASSERT_NE(oilIndex, IDI_NONE);
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, MakeItem(oilIndex)));
	ASSERT_TRUE(SteerGuestToInventoryItem(*padB_, guest, *FindInventoryItem(guest, oilIndex)));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_TRUE(IsGuestPickingAnItem(guest));
	EXPECT_FALSE(FindInventoryItem(guest, oilIndex).has_value());
	const Item shield = guest.InvBody[INVLOC_HAND_RIGHT];
	ASSERT_TRUE(SteerGuestToSlot(*padB_, guest, SLOTXY_HAND_RIGHT));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_TRUE(IsGuestPickingAnItem(guest));
	EXPECT_EQ(guest.InvBody[INVLOC_HAND_RIGHT]._iAC, shield._iAC);
	const int maxDamage = sword._iMaxDam;
	ASSERT_TRUE(SteerGuestToSlot(*padB_, guest, SLOTXY_HAND_LEFT));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(sword._iMaxDam, maxDamage + 1);
	EXPECT_FALSE(IsGuestPickingAnItem(guest));
	EXPECT_EQ(pcurs, CURSOR_HAND);
}

// Places a hero on a free tile next to a town merchant, as if it had walked there.
void PlaceNextTo(Player &player, Point target)
{
	for (const Direction dir : { Direction::South, Direction::SouthWest, Direction::SouthEast, Direction::West, Direction::East, Direction::NorthWest, Direction::North, Direction::NorthEast }) {
		const Point p = target + dir;
		if (IsTileSolid(p) || dMonster[p.x][p.y] != 0 || dPlayer[p.x][p.y] != 0 || dObject[p.x][p.y] != 0)
			continue;
		bool towner = false;
		for (const Towner &other : Towners)
			towner = towner || other.position == p;
		if (towner)
			continue;
		if (dPlayer[player.position.tile.x][player.position.tile.y] == player.getId() + 1)
			dPlayer[player.position.tile.x][player.position.tile.y] = 0;
		player.position.tile = p;
		player.position.future = p;
		player.position.old = p;
		dPlayer[p.x][p.y] = static_cast<int8_t>(player.getId() + 1);
		StartStand(player, GetDirection(p, target));
		return;
	}
	ADD_FAILURE() << "no free tile next to the merchant";
}

void GiveGold(Player &player, int value)
{
	Item gold;
	MakeGoldStack(gold, value);
	ASSERT_TRUE(AutoPlaceItemInInventory(player, gold));
	player._pGold = CalculateGold(player);
}

bool SameItem(const Item &a, const Item &b)
{
	return a.IDidx == b.IDidx && a._iSeed == b._iSeed && a._iCreateInfo == b._iCreateInfo;
}

bool StockHas(const Item &item)
{
	for (const Item &stock : SmithItems) {
		if (SameItem(stock, item))
			return true;
	}
	return false;
}

int CountOwned(const Player &player, const Item &item)
{
	int count = 0;
	for (const Item &owned : player.InvBody)
		count += SameItem(owned, item) ? 1 : 0;
	for (int i = 0; i < player._pNumInv; i++)
		count += SameItem(player.InvList[i], item) ? 1 : 0;
	for (const Item &owned : player.SpdList)
		count += SameItem(owned, item) ? 1 : 0;
	return count;
}

// Pad 1 picks the n-th item of Griswold's basic stock in upstream's text store.
void PadOneSelectsSmithItem(int n)
{
	StartStore(TalkID::SmithBuy);
	for (int i = 0; i < n; i++)
		StoreDown();
}

TEST_F(LocalCoopTest, GuestBuysSellsAndRepairsAtGriswoldWhilePadOneShopsThere)
{
	JoinGuest();
	Player &guest = Guest();
	ASSERT_EQ(leveltype, DTYPE_TOWN);
	if (SmithItems.size() < 4)
		SetupTownStores();
	ASSERT_GE(SmithItems.size(), 4U);
	const Towner *smith = GetTowner(TOWN_SMITH);
	ASSERT_NE(smith, nullptr);
	PlaceNextTo(guest, smith->position);
	GiveGold(guest, 4000);
	GiveGold(*MyPlayer, 4000);
	const int guestGold = guest._pGold;
	const int myGold = MyPlayer->_pGold;
	const size_t stock = SmithItems.size();

	// Pad 1 is in Griswold's own list, asked to confirm his second item.
	PadOneSelectsSmithItem(1);
	StoreEnter();
	ASSERT_EQ(ActiveStore, TalkID::Confirm);
	ASSERT_TRUE(SameItem(TempItem, SmithItems[1]));

	// A next to Griswold: the guest's own shop, nothing of pad 1's changes.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopOpen(guest));
	EXPECT_EQ(ActiveStore, TalkID::Confirm);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // "Buy basic items"
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // the first item: confirm?
	ASSERT_TRUE(IsGuestShopConfirming(guest));
	const Item first = SmithItems[0];
	Snapshot("10-guest-shop-confirm");
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // yes
	EXPECT_FALSE(IsGuestShopConfirming(guest));
	EXPECT_EQ(CountOwned(guest, first), 1);
	EXPECT_EQ(guest._pGold, guestGold - first._iIvalue);
	EXPECT_EQ(SmithItems.size(), stock - 1);
	EXPECT_FALSE(StockHas(first));
	EXPECT_EQ(MyPlayer->_pGold, myGold);
	// Pad 1's pending prompt is dropped: its list again, nothing paid, the stock as it is now.
	EXPECT_EQ(ActiveStore, TalkID::SmithBuy);

	// Pad 1 buys whatever it now selects: that item and no other leaves the stock.
	StoreEnter();
	ASSERT_EQ(ActiveStore, TalkID::Confirm);
	const Item padOnes = TempItem;
	EXPECT_FALSE(SameItem(padOnes, first));
	CurrentTextLine = 18; // "Yes"
	StoreEnter();
	EXPECT_EQ(CountOwned(*MyPlayer, padOnes), 1);
	EXPECT_EQ(CountOwned(*MyPlayer, first), 0);
	EXPECT_FALSE(StockHas(padOnes));
	EXPECT_EQ(SmithItems.size(), stock - 2);
	EXPECT_EQ(MyPlayer->_pGold, myGold - padOnes._iIvalue);
	ActiveStore = TalkID::None;

	// Pad 1 walks while the guest stands in its shop; pad 1's d-pad never reaches it.
	EXPECT_TRUE(WalkPadOne(*padA_));
	EXPECT_TRUE(IsGuestShopOpen(guest));

	// Sell: an item of the smith's kind, the last thing in the pack (Up wraps to it).
	Item spare = SmithItems.back();
	spare._iSeed = 0x5a1e;
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, spare));
	const int value = spare._iMagical != ITEM_QUALITY_NORMAL && spare._iIdentified ? spare._iIvalue : spare._ivalue;
	const int sellPrice = std::max(value / 4, 1);
	const int beforeSale = guest._pGold;
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // back to the menu
	EXPECT_TRUE(IsGuestShopOpen(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN); // "Sell items"
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_UP);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopConfirming(guest));
	Snapshot("11-guest-shop-sell");
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(CountOwned(guest, spare), 0);
	EXPECT_EQ(guest._pGold, beforeSale + sellPrice);
	EXPECT_EQ(CalculateGold(guest), guest._pGold);

	// Repair: the worn sword, the first thing needing it.
	Item &sword = guest.InvBody[INVLOC_HAND_LEFT];
	ASSERT_FALSE(sword.isEmpty());
	ASSERT_NE(sword._iMaxDur, DUR_INDESTRUCTIBLE);
	sword._iDurability = 1;
	const int beforeRepair = guest._pGold;
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN); // "Repair items"
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // no: nothing happens
	EXPECT_EQ(sword._iDurability, 1);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(sword._iDurability, sword._iMaxDur);
	EXPECT_LT(guest._pGold, beforeRepair);
	EXPECT_EQ(CalculateGold(guest), guest._pGold);

	// B on the menu leaves the merchant; the panel is the guest's items again.
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestShopOpen(guest));
	EXPECT_FALSE(IsGuestInventoryOpen(guest));
	EXPECT_EQ(MyPlayer->_pGold, myGold - padOnes._iIvalue);
}

TEST_F(LocalCoopTest, AGuestsPendingPurchaseFollowsItsItemAndEndsWhenPadOneBuysIt)
{
	JoinGuest();
	Player &guest = Guest();
	if (SmithItems.size() < 4)
		SetupTownStores();
	ASSERT_GE(SmithItems.size(), 4U);
	PlaceNextTo(guest, GetTowner(TOWN_SMITH)->position);
	GiveGold(guest, 4000);
	GiveGold(*MyPlayer, 4000);

	// The guest confirms the second item; pad 1 buys the first meanwhile.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopConfirming(guest));
	const Item wanted = SmithItems[1];
	PadOneSelectsSmithItem(0);
	StoreEnter();
	CurrentTextLine = 18;
	StoreEnter();
	ActiveStore = TalkID::None;
	Tick();
	EXPECT_TRUE(IsGuestShopConfirming(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(CountOwned(guest, wanted), 1) << "the guest gets the item it confirmed, not the one now in its row";

	// Now pad 1 buys the very item the guest is confirming: the guest's prompt
	// ends, it pays nothing and gets nothing.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopConfirming(guest));
	// The guest's row is the first item now (its old row was bought); pad 1 takes that one.
	const Item contested = SmithItems[0];
	PadOneSelectsSmithItem(0);
	StoreEnter();
	CurrentTextLine = 18;
	StoreEnter();
	ActiveStore = TalkID::None;
	EXPECT_EQ(CountOwned(*MyPlayer, contested), 1);
	const int guestGold = guest._pGold;
	Tick();
	EXPECT_FALSE(IsGuestShopConfirming(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // asks about whatever is in the row now
	EXPECT_EQ(CountOwned(guest, contested), 0);
	EXPECT_EQ(guest._pGold, guestGold);
}

TEST_F(LocalCoopTest, PepinHealsAGuestAndCainIdentifiesItsItems)
{
	JoinGuest();
	Player &guest = Guest();
	if (PremiumItems.empty())
		SetupTownStores();
	GiveGold(guest, 1000);
	guest._pHitPoints = guest._pMaxHP / 2;
	guest._pHPBase = guest._pMaxHPBase - guest._pMaxHP / 2;
	const Towner *healer = GetTowner(TOWN_HEALER);
	ASSERT_NE(healer, nullptr);
	PlaceNextTo(guest, healer->position);
	const auto myLife = MyPlayer->_pHitPoints;
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopOpen(guest));
	EXPECT_EQ(guest._pHitPoints, guest._pMaxHP);
	EXPECT_EQ(MyPlayer->_pHitPoints, myLife);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // leave
	EXPECT_FALSE(IsGuestShopOpen(guest));

	// An unidentified magic item in the pack; Cain names it for 100 gold.
	Item magic;
	for (const Item &item : PremiumItems) {
		if (!item.isEmpty() && item._iMagical != ITEM_QUALITY_NORMAL)
			magic = item;
	}
	ASSERT_FALSE(magic.isEmpty());
	magic._iIdentified = false;
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, magic));
	const int gold = guest._pGold;
	const Towner *cain = GetTowner(TOWN_STORY);
	ASSERT_NE(cain, nullptr);
	PlaceNextTo(guest, cain->position);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopOpen(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // "Identify an item"
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	bool identified = false;
	for (int i = 0; i < guest._pNumInv; i++) {
		if (SameItem(guest.InvList[i], magic))
			identified = guest.InvList[i]._iIdentified;
	}
	EXPECT_TRUE(identified);
	EXPECT_EQ(guest._pGold, gold - 100);
	EXPECT_EQ(CalculateGold(guest), guest._pGold);
}

int CountUniqueOnGround(int uid)
{
	int count = 0;
	for (uint8_t i = 0; i < ActiveItemCount; i++) {
		const Item &item = Items[ActiveItems[i]];
		count += item._iMagical == ITEM_QUALITY_UNIQUE && item._iUid == uid ? 1 : 0;
	}
	return count;
}

TEST_F(LocalCoopTest, GuestHandsInTheMagicRockAndHearsGriswoldInItsOwnPanel)
{
	JoinGuest();
	Player &guest = Guest();
	ASSERT_EQ(leveltype, DTYPE_TOWN);
	const Towner *smith = GetTowner(TOWN_SMITH);
	ASSERT_NE(smith, nullptr);
	PlaceNextTo(guest, smith->position);
	// The Magic Rock is in this game, and the guest (not pad 1) has been to level 4.
	Quest &rock = Quests[Q_ROCK];
	rock._qactive = QUEST_INIT;
	rock._qvar2 = 0;
	rock._qlog = false;
	guest._pLvlVisited[4] = true;
	MyPlayer->_pLvlVisited[4] = false;
	// Pad 1 is in Gillian's store meanwhile.
	StartStore(TalkID::Barmaid);
	ASSERT_EQ(ActiveStore, TalkID::Barmaid);

	// A next to Griswold: he tells the guest about the rock, in the guest's panel.
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(GuestSpeech(guest), TEXT_INFRA5);
	EXPECT_EQ(rock._qactive, QUEST_ACTIVE);
	EXPECT_EQ(rock._qvar2, 1);
	EXPECT_TRUE(rock._qlog);
	EXPECT_FALSE(qtextflag) << "pad 1's screen gets no quest text";
	EXPECT_EQ(ActiveStore, TalkID::Barmaid) << "pad 1's store stays open";
	ActiveStore = TalkID::None;
	Snapshot("12-guest-speech");

	// The stick scrolls a text longer than the panel, pad 1's d-pad does not; pad 1 walks meanwhile.
	const int scrolled = GuestSpeechScrolls(guest) ? 1 : 0;
	EXPECT_EQ(GuestSpeechTop(guest), 0);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	EXPECT_EQ(GuestSpeechTop(guest), scrolled);
	EXPECT_TRUE(WalkPadOne(*padA_));
	EXPECT_EQ(GuestSpeechTop(guest), scrolled);
	EXPECT_EQ(GuestSpeech(guest), TEXT_INFRA5);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_EQ(GuestSpeech(guest), TEXT_NONE);
	EXPECT_FALSE(IsGuestInventoryOpen(guest));

	// With the rock in its pack the guest hands it in: the reward ring lies at Griswold's feet.
	Item stone;
	InitializeItem(stone, IDI_ROCK);
	ASSERT_TRUE(AutoPlaceItemInInventory(guest, stone));
	const int rings = CountUniqueOnGround(UITEM_INFRARING);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(GuestSpeech(guest), TEXT_INFRA7);
	EXPECT_EQ(rock._qactive, QUEST_DONE);
	EXPECT_FALSE(FindInventoryItem(guest, IDI_ROCK).has_value());
	EXPECT_EQ(CountUniqueOnGround(UITEM_INFRARING), rings + 1);
	EXPECT_FALSE(qtextflag);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // A closes the text too
	EXPECT_FALSE(IsGuestInventoryOpen(guest));

	// Nothing more to say about the rock: Griswold's shop, with "Talk to Griswold" (full game).
	gbIsSpawn = false;
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopOpen(guest));
	EXPECT_EQ(GuestSpeech(guest), TEXT_NONE);
	for (int i = 0; i < 4; i++)
		Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN); // past buy, premium, sell, repair
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // talk: gossip is the only entry now
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(GuestSpeech(guest), smith->gossip);
	EXPECT_FALSE(qtextflag);
	Snapshot("13-guest-gossip");
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // the text closes, the talk list stays
	EXPECT_TRUE(IsGuestShopOpen(guest));
	EXPECT_EQ(GuestSpeech(guest), TEXT_NONE);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // the menu
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // leave
	EXPECT_FALSE(IsGuestShopOpen(guest));

	// Ogden has no shop: his menu is talk and leave.
	const Towner *ogden = GetTowner(TOWN_TAVERN);
	ASSERT_NE(ogden, nullptr);
	PlaceNextTo(guest, ogden->position);
	guest._pLvlVisited[0] = true; // else Ogden gives his welcome
	guest._pLvlVisited[4] = false; // and no news of the king or the banner
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_TRUE(IsGuestShopOpen(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // "Talk to Ogden"
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // gossip
	EXPECT_EQ(GuestSpeech(guest), ogden->gossip);
	EXPECT_FALSE(qtextflag);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestShopOpen(guest));
	gbIsSpawn = true;

	// Cain's long tale of Lazarus scrolls with the guest's stick, never with pad 1's d-pad.
	Quest &betrayer = Quests[Q_BETRAYER];
	if (UseMultiplayerQuests()) {
		betrayer._qactive = QUEST_ACTIVE;
		betrayer._qlog = false;
	} else {
		betrayer._qactive = QUEST_INIT;
		Item staff;
		InitializeItem(staff, IDI_LAZSTAFF);
		ASSERT_TRUE(AutoPlaceItemInInventory(guest, staff));
	}
	const Towner *cain = GetTowner(TOWN_STORY);
	ASSERT_NE(cain, nullptr);
	PlaceNextTo(guest, cain->position);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_EQ(GuestSpeech(guest), TEXT_VILE1);
	EXPECT_TRUE(betrayer._qlog);
	EXPECT_FALSE(qtextflag);
	ASSERT_TRUE(GuestSpeechScrolls(guest));
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	EXPECT_EQ(GuestSpeechTop(guest), 2);
	Press(*padA_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	EXPECT_EQ(GuestSpeechTop(guest), 2);
	Snapshot("14-guest-speech-scrolled");
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_UP);
	EXPECT_EQ(GuestSpeechTop(guest), 1);
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsGuestInventoryOpen(guest));
}

TEST_F(LocalCoopTest, StartOpensAJoinPanelOfferingSavedHeroesAndNewClasses)
{
	Press(*padA_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	EXPECT_TRUE(IsLocalJoinPending(padB_->id()));
	EXPECT_EQ(LocalGuestCount(), 0u);
	EXPECT_TRUE(IsControllerDeviceClaimed(padB_->id()));
	EXPECT_FALSE(gmenu_is_active());
	// spawn.mpq allows the Warrior only; pad 1's own save 0 is not offered.
	const std::vector<std::string> expected { "Saved, level 1 Warrior", "New Warrior" };
	EXPECT_EQ(LocalJoinChoices(padB_->id()), expected);
	EXPECT_EQ(LocalJoinSelection(padB_->id()), 0);
	Snapshot("20-join-panel");

	// The stick wraps around the list and moves nothing in the world.
	const Point myStart = MyPlayer->position.tile;
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_UP);
	EXPECT_EQ(LocalJoinSelection(padB_->id()), 1);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	EXPECT_EQ(LocalJoinSelection(padB_->id()), 0);
	EXPECT_EQ(MyPlayer->position.tile, myStart);

	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_FALSE(IsLocalJoinPending(padB_->id()));
	ASSERT_EQ(LocalGuestCount(), 1u);
	EXPECT_STREQ(Guest()._pName, "Saved");
	EXPECT_STREQ(MyPlayer->_pName, "PadOne");
	EXPECT_EQ(LocalGuestOnDevice(padB_->id()), Guest().getId());
	EXPECT_EQ(MyPlayer->walkpath[0], WALK_NONE); // the confirming A never reached pad 1
}

TEST_F(LocalCoopTest, BCancelsTheJoinPanelAndReleasesThePad)
{
	Press(*padA_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsLocalJoinPending(padB_->id()));
	EXPECT_FALSE(IsControllerDeviceClaimed(padB_->id()));
	EXPECT_EQ(LocalGuestCount(), 0u);

	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	EXPECT_TRUE(IsLocalJoinPending(padB_->id()));
	padB_->Unplug();
	Tick(3);
	EXPECT_FALSE(IsLocalJoinPending(padB_->id()));
	EXPECT_EQ(LocalGuestCount(), 0u);
}

TEST_F(LocalCoopTest, ASavedHeroInPlayIsNotOfferedToTheNextPad)
{
	Press(*padA_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // "Saved"
	ASSERT_EQ(LocalGuestCount(), 1u);

	VirtualPad padC;
	Tick();
	Press(padC, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padC.id()));
	const std::vector<std::string> expected { "New Warrior" };
	EXPECT_EQ(LocalJoinChoices(padC.id()), expected);
	Press(padC, SDL_CONTROLLER_BUTTON_A);
	ASSERT_EQ(LocalGuestCount(), 2u);
	const Player &third = Players[LocalGuestOnDevice(padC.id())];
	EXPECT_STREQ(third._pName, "Player 3");
	padC.Unplug();
	Tick(3);
	EXPECT_EQ(LocalGuestCount(), 2u);
	EXPECT_TRUE(IsLocalGuestWaitingForPad(third));
}

TEST_F(LocalCoopTest, StartThenALetsAGuestLeaveAndFreesItsHero)
{
	Press(*padA_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // "Saved"
	ASSERT_EQ(LocalGuestCount(), 1u);
	EnterDungeon();
	Player &guest = Guest();
	const uint8_t guestId = guest.getId();

	// Start asks first; while it asks, the guest's stick moves nobody.
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	EXPECT_TRUE(IsLocalGuestLeaveMenuOpen(padB_->id()));
	EXPECT_FALSE(gmenu_is_active());
	const Point guestStart = guest.position.tile;
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 32767);
	Tick(30);
	padB_->Axis(SDL_CONTROLLER_AXIS_LEFTX, 0);
	Tick();
	EXPECT_EQ(guest.position.tile, guestStart);
	Snapshot("21-leave-question");
	Press(*padB_, SDL_CONTROLLER_BUTTON_B); // stay
	EXPECT_FALSE(IsLocalGuestLeaveMenuOpen(padB_->id()));
	EXPECT_EQ(LocalGuestCount(), 1u);

	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A); // leave
	EXPECT_EQ(LocalGuestCount(), 0u);
	EXPECT_FALSE(Players[guestId].plractive);
	EXPECT_FALSE(IsControllerDeviceClaimed(padB_->id()));
	EXPECT_TRUE(MyPlayer->plractive);
	EXPECT_EQ(MyPlayer->walkpath[0], WALK_NONE);

	// The freed hero is offered again.
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
	EXPECT_EQ(LocalJoinChoices(padB_->id()).front(), "Saved, level 1 Warrior");
}

TEST_F(LocalCoopTest, AGuestHeroIsSavedAndRejoinsWithItsProgress)
{
	JoinGuest(); // a new Warrior
	Player &guest = Guest();
	EXPECT_STREQ(guest._pName, "Player 2");
	// It got a save slot of its own at once: 0 is pad 1's, 1 is "Saved".
	char name[PlayerNameLength];
	HeroClass heroClass;
	uint8_t level;
	ASSERT_TRUE(pfile_read_hero_summary(2, name, heroClass, level));
	EXPECT_STREQ(name, "Player 2");
	EXPECT_EQ(level, 1);

	// Progress: a level, experience, a stat point spent, a belt potion used.
	ASSERT_FALSE(guest.SpdList[0].isEmpty());
	NextPlrLevel(guest);
	guest._pExperience = 2100;
	guest._pBaseStr += 1;
	guest.SpdList[0].clear();
	const uint8_t savedLevel = guest.getCharacterLevel();
	ASSERT_EQ(savedLevel, 2);

	// Saved with pad 1's hero (level change, the minute timer, quitting).
	pfile_write_hero();
	ASSERT_TRUE(pfile_read_hero_summary(2, name, heroClass, level));
	EXPECT_EQ(level, savedLevel);
	ASSERT_TRUE(pfile_read_hero_summary(1, name, heroClass, level));
	EXPECT_STREQ(name, "Saved"); // nobody else's save was touched
	EXPECT_EQ(level, 1);

	// More experience, then the guest leaves: that is saved too.
	guest._pExperience = 2200;
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_EQ(LocalGuestCount(), 0u);

	// Rejoining offers the hero with its progress and plays it as saved.
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
	const std::vector<std::string> expected { "Saved, level 1 Warrior", "Player 2, level 2 Warrior", "New Warrior" };
	EXPECT_EQ(LocalJoinChoices(padB_->id()), expected);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_EQ(LocalGuestCount(), 1u);
	Player &again = Guest();
	EXPECT_STREQ(again._pName, "Player 2");
	EXPECT_EQ(again.getCharacterLevel(), 2);
	EXPECT_EQ(again._pExperience, 2200u);
	EXPECT_EQ(again._pBaseStr, GetClassAttributes(HeroClass::Warrior).baseStr + 1);
	EXPECT_TRUE(again.SpdList[0].isEmpty());

	// A second new hero gets the next slot and a name of its own.
	VirtualPad padC;
	Tick();
	Press(padC, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padC.id()));
	Press(padC, SDL_CONTROLLER_BUTTON_DPAD_UP); // the last entry, "New Warrior"
	Press(padC, SDL_CONTROLLER_BUTTON_A);
	ASSERT_EQ(LocalGuestCount(), 2u);
	EXPECT_STREQ(Players[LocalGuestOnDevice(padC.id())]._pName, "Player 3");
	ASSERT_TRUE(pfile_read_hero_summary(3, name, heroClass, level));
	EXPECT_STREQ(name, "Player 3");
}

// ---- Warpzone: accounts per seat and the pause screen ------------------------

TEST_F(LocalCoopTest, AJoiningPadCreatesItsOwnAccountAndTheAccountRemembersItsHero)
{
	if (!wz::Linked())
		GTEST_SKIP() << "built without libwarpzone";
	Press(*padA_, SDL_CONTROLLER_BUTTON_BACK);
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
	// Pad 1 plays with this device's account, so the joining pad starts on
	// "No account"; RB steps to "Enter link code", then "New account".
	Press(*padB_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
	Press(*padB_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Snapshot("23-new-account-keyboard");
	// "abc" on the on-screen keyboard: a is row 3, z x c v b row 4.
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	for (int i = 0; i < 4; i++)
		Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	Press(*padB_, SDL_CONTROLLER_BUTTON_START); // done: the account exists, offline too
	ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
	Snapshot("24-join-panel-with-new-account");
	Press(*padB_, SDL_CONTROLLER_BUTTON_DPAD_DOWN); // "New Warrior"
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	ASSERT_EQ(LocalGuestCount(), 1u);

	const std::vector<LocalSeatView> seats = LocalSeatViews();
	ASSERT_EQ(seats.size(), 2u);
	EXPECT_EQ(seats[0].account, "primary");
	ASSERT_FALSE(seats[1].account.empty());
	EXPECT_EQ(wz::AccountName(seats[1].account), "abc");
	const std::string heroName = Guest()._pName;
	EXPECT_EQ(wz::AccountHero(seats[1].account), heroName);

	// Leaving offers the hero for upload on the guest's own pad, which stays
	// claimed until it is answered; B is "not now".
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_EQ(LocalGuestCount(), 0u);
	EXPECT_TRUE(IsControllerDeviceClaimed(padB_->id()));
	Snapshot("25-upload-question");
	Press(*padB_, SDL_CONTROLLER_BUTTON_B);
	EXPECT_FALSE(IsControllerDeviceClaimed(padB_->id()));

	// Joining again: the free account comes first, with its hero selected.
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	ASSERT_TRUE(IsLocalJoinPending(padB_->id()));
	const std::vector<std::string> choices = LocalJoinChoices(padB_->id());
	const int selected = LocalJoinSelection(padB_->id());
	ASSERT_GE(selected, 0);
	EXPECT_EQ(choices[selected].rfind(heroName, 0), 0u) << choices[selected];
}

TEST_F(LocalCoopTest, ThePauseScreenRemovesASeatWhosePadIsGone)
{
	JoinGuest();
	padB_->Unplug();
	Tick(5);
	ASSERT_TRUE(IsWarpMenuOpen());
	Press(*padA_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER); // Players
	Press(*padA_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);     // P2
	Snapshot("26-pause-screen-players");
	Press(*padA_, SDL_CONTROLLER_BUTTON_X); // remove
	EXPECT_EQ(LocalGuestCount(), 0u);
	Press(*padA_, SDL_CONTROLLER_BUTTON_B); // back
	Press(*padA_, SDL_CONTROLLER_BUTTON_A); // resume
	EXPECT_FALSE(IsWarpMenuOpen());
	ASSERT_TRUE(WalkPadOne(*padA_));
}

TEST_F(LocalCoopTest, PadOneUnpluggedPausesUntilAnyPadTakesItsSeat)
{
	Press(*padA_, SDL_CONTROLLER_BUTTON_BACK); // pad 1 is the first pad pressed
	padA_->Unplug();
	Tick(5);
	ASSERT_TRUE(IsWarpMenuOpen());
	const Point start = MyPlayer->position.tile;
	// Any other pad's Start takes pad 1's seat; A resumes and it walks pad 1's hero.
	Press(*padB_, SDL_CONTROLLER_BUTTON_START);
	Press(*padB_, SDL_CONTROLLER_BUTTON_A);
	EXPECT_FALSE(IsWarpMenuOpen());
	EXPECT_EQ(LocalGuestCount(), 0u);
	ASSERT_TRUE(WalkPadOne(*padB_));
	EXPECT_NE(MyPlayer->position.tile, start);
}

TEST_F(LocalCoopTest, TheWarpMenuFollowsTheKeyboardBindings)
{
	const auto key = [](SDL_Keycode code) {
		SDL_Event event {};
		event.type = SDL_KEYDOWN;
		event.key.keysym.sym = code;
		TestGameEventHandler(event, 0);
		event.type = SDL_KEYUP;
		TestGameEventHandler(event, 0);
		Tick();
	};
	OpenWarpMenu({});
	ASSERT_TRUE(IsWarpMenuOpen());
	key(SDLK_m); // change mode
	key(SDLK_ESCAPE); // back to the menu
	EXPECT_TRUE(IsWarpMenuOpen());
	key(SDLK_p); // players
	key(SDLK_ESCAPE);
	EXPECT_TRUE(IsWarpMenuOpen());
	key(SDLK_ESCAPE); // resume
	EXPECT_FALSE(IsWarpMenuOpen());
	EXPECT_FALSE(IsGamePausedByWarpzone());
	// The world runs again.
	ASSERT_TRUE(WalkPadOne(*padA_));
}
