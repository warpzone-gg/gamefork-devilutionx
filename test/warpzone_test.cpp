#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "engine/sound_defs.hpp"
#include "options.h"
#include "utils/paths.h"
#include "warpzone/wzbase.hpp"
#include "warpzone/wzjson.hpp"
#include "warpzone/wzui.hpp"

namespace devilution {
namespace {

TEST(WarpzoneJson, ParsesWhatTheLibraryReturns)
{
	const wzjson::Value v = wzjson::Parse(R"({"warp":true,"players":["primary","käthe"],"handoff":null,"n":-12.5,"o":{"a":[1,2,{"b":false}]}})");
	ASSERT_TRUE(v.isObject());
	EXPECT_TRUE(v["warp"].truthy());
	ASSERT_EQ(v["players"].size(), 2u);
	EXPECT_EQ(v["players"][1].str(), "k\xC3\xA4the");
	EXPECT_TRUE(v["handoff"].isNull());
	EXPECT_DOUBLE_EQ(v["n"].num(), -12.5);
	EXPECT_FALSE(v["o"]["a"][2]["b"].truthy());
	EXPECT_TRUE(v["missing"]["deeper"].isNull());
}

TEST(WarpzoneJson, MalformedTextIsNull)
{
	EXPECT_TRUE(wzjson::Parse("").isNull());
	EXPECT_TRUE(wzjson::Parse("{\"a\":").isNull());
	EXPECT_TRUE(wzjson::Parse("[1,2").isNull());
}

TEST(WarpzoneJson, WritesWhatItReads)
{
	wzjson::Value v = wzjson::Value::Obj();
	v.set("hero", wzjson::Value::Str("Ada \"the\" Rogue\n"));
	v.set("level", wzjson::Value::Num(12));
	v.set("list", wzjson::Value::Arr().push(wzjson::Value::Bool(true)));
	const std::string text = wzjson::Write(v);
	EXPECT_EQ(text, R"({"hero":"Ada \"the\" Rogue\n","level":12,"list":[true]})");
	EXPECT_EQ(wzjson::Parse(text)["hero"].str(), "Ada \"the\" Rogue\n");
}

TEST(WarpzoneSettings, VolumeFollowsTheGamesLogarithmicScale)
{
	EXPECT_EQ(wz::VolumeFromGain(1.0F), VOLUME_MAX);
	EXPECT_EQ(wz::VolumeFromGain(0.0F), VOLUME_MIN);
	// Half the amplitude is 1000 mB, which is 160 of the option's 1600 steps
	// (rounded to the menu's steps of 100).
	EXPECT_EQ(wz::VolumeFromGain(0.5F), -200);
	EXPECT_EQ(wz::VolumeFromGain(0.64F), -100);
	EXPECT_EQ(wz::VolumeFromGain(0.0001F), VOLUME_MIN);
}

TEST(WarpzoneLaunch, ArgumentsAreRecognisedWithTheirValues)
{
	bool value = false;
	EXPECT_TRUE(wz::IsLaunchArgument("--warpzone-warp", &value));
	EXPECT_FALSE(value);
	EXPECT_TRUE(wz::IsLaunchArgument("--warpzone-players", &value));
	EXPECT_TRUE(value);
	EXPECT_TRUE(wz::IsLaunchArgument("--warpzone-handoff", &value));
	EXPECT_TRUE(value);
	EXPECT_FALSE(wz::IsLaunchArgument("--diablo", &value));
	EXPECT_FALSE(wz::IsLaunchArgument("--warp", &value));
}

TEST(WarpzoneAccounts, NamesFollowTheServersRule)
{
	EXPECT_TRUE(wz::IsValidAccountName("Robin"));
	EXPECT_TRUE(wz::IsValidAccountName("a_b-9"));
	EXPECT_FALSE(wz::IsValidAccountName("ab"));
	EXPECT_FALSE(wz::IsValidAccountName("seventeen_chars__"));
	EXPECT_FALSE(wz::IsValidAccountName("with space"));
}

TEST(WarpzoneKeyboard, ControllerTypesANameAndFinishes)
{
	wz::TextEntry entry;
	// "qwertyuiop" is the second row; Y shifts the next letter.
	wz::EntryMove(entry, 0, 1);
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_Y), wz::EntryResult::None);
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_A), wz::EntryResult::None);
	wz::EntryMove(entry, 1, 0);
	wz::EntryButton(entry, ControllerButton_BUTTON_A);
	EXPECT_EQ(entry.text, "Qw");
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_B), wz::EntryResult::None);
	EXPECT_EQ(entry.text, "Q");
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_START), wz::EntryResult::Done);
	entry.text.clear();
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_B), wz::EntryResult::Cancel);
}

TEST(WarpzoneKeyboard, LinkCodesUseTheCodeAlphabet)
{
	wz::TextEntry entry;
	entry.codeAlphabet = true;
	wz::EntryText(entry, "ab0O1IL-9z");
	EXPECT_EQ(entry.text, "AB9Z");
	// The last row ends with Del and OK.
	entry.row = 3;
	entry.col = 7;
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_A), wz::EntryResult::None);
	EXPECT_EQ(entry.text, "AB9");
	entry.col = 8;
	EXPECT_EQ(wz::EntryButton(entry, ControllerButton_BUTTON_A), wz::EntryResult::Done);
}

#ifdef DEVILUTIONX_WARPZONE
class WarpzoneLibraryTest : public ::testing::Test {
protected:
	void SetUp() override
	{
		home_ = std::filesystem::temp_directory_path() / "devilutionx-warpzone-test";
		std::filesystem::remove_all(home_);
		std::filesystem::create_directories(home_);
		setenv("WARPZONE_HOME", home_.string().c_str(), 1);
		setenv("DEVILUTIONX_WARPZONE_OFFLINE", "1", 1);
		setenv("WARPZONE_SERVER", "http://127.0.0.1:9", 1);
	}
	void TearDown() override
	{
		std::filesystem::remove_all(home_);
	}
	std::filesystem::path home_;
};

TEST_F(WarpzoneLibraryTest, AccountsAreCreatedOfflineAndRememberTheirHero)
{
	const std::vector<wz::Account> before = wz::Accounts();
	ASSERT_FALSE(before.empty());
	EXPECT_EQ(before.front().id, "primary");
	std::string error;
	const std::optional<wz::Account> robin = wz::CreateAccount("Robin", &error);
	ASSERT_TRUE(robin.has_value()) << error;
	EXPECT_EQ(wz::AccountName(robin->id), "Robin");
	EXPECT_TRUE(wz::AccountHero(robin->id).empty());
	wz::SetAccountHero(robin->id, "Ada");
	EXPECT_EQ(wz::AccountHero(robin->id), "Ada");
	EXPECT_EQ(wz::Accounts().size(), before.size() + 1);
}

TEST_F(WarpzoneLibraryTest, WarpStateBelongsToThePlayerSet)
{
	std::string error;
	const std::optional<wz::Account> robin = wz::CreateAccount("Robin", &error);
	ASSERT_TRUE(robin.has_value()) << error;
	const std::vector<std::string> pair { "primary", robin->id };
	EXPECT_FALSE(wz::LoadWarpState(pair).has_value());
	wz::WarpState state;
	state.hellfire = true;
	state.difficulty = 1;
	state.heroes = { "PadOne", "Ada" };
	wz::SaveWarpState(pair, state);
	const std::optional<wz::WarpState> loaded = wz::LoadWarpState({ robin->id, "primary" });
	ASSERT_TRUE(loaded.has_value());
	EXPECT_TRUE(loaded->hellfire);
	EXPECT_EQ(loaded->difficulty, 1);
	EXPECT_EQ(loaded->heroes, state.heroes);
	// Another set of players has its own state.
	EXPECT_FALSE(wz::LoadWarpState({ "primary" }).has_value());
}

TEST_F(WarpzoneLibraryTest, AHeroSaveIsRegisteredForUploadUnderAValidName)
{
	EXPECT_EQ(wz::HeroBlobName("Ada"), "hero.multi.Ada");
	EXPECT_EQ(wz::HeroBlobName("Player 2_x"), "hero.multi.Player_202_5fx");
	EXPECT_LE(wz::HeroBlobName(std::string(31, '#')).size(), 64u);
	const std::filesystem::path save = home_ / "multi_3.sv";
	FILE *f = std::fopen(save.string().c_str(), "wb");
	ASSERT_NE(f, nullptr);
	std::fputs("not really a hero", f);
	std::fclose(f);
	const std::string blob = wz::HeroBlobName("Ada");
	EXPECT_FALSE(wz::HeroNeedsUpload("primary", blob));
	wz::RegisterHeroSave("primary", "Ada", save.string(), "Ada, level 3 Rogue");
	EXPECT_TRUE(wz::HeroNeedsUpload("primary", blob));
	EXPECT_FALSE(wz::AlwaysUpload("primary"));
	wz::SetAlwaysUpload("primary");
	EXPECT_TRUE(wz::AlwaysUpload("primary"));
	// Only heroes from elsewhere are listed for download.
	EXPECT_TRUE(wz::CloudHeroes("primary").empty());
}

namespace fs = std::filesystem;

void WriteText(const fs::path &path, const std::string &text)
{
	fs::create_directories(path.parent_path());
	FILE *f = std::fopen(path.string().c_str(), "wb");
	ASSERT_NE(f, nullptr);
	std::fputs(text.c_str(), f);
	std::fclose(f);
}

std::string ReadText(const fs::path &path)
{
	std::string out;
	if (FILE *f = std::fopen(path.string().c_str(), "rb"); f != nullptr) {
		char buf[4096];
		size_t n;
		while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
			out.append(buf, n);
		std::fclose(f);
	}
	return out;
}

TEST_F(WarpzoneLibraryTest, EveryAccountHasItsOwnSaveFolderAndSeatOneFollowsTheCurrentPlayer)
{
	std::string error;
	const std::optional<wz::Account> robin = wz::CreateAccount("Robin", &error);
	ASSERT_TRUE(robin.has_value()) << error;
	const std::string primaryDir = wz::AccountSaveDir("primary");
	const std::string robinDir = wz::AccountSaveDir(robin->id);
	ASSERT_FALSE(primaryDir.empty());
	ASSERT_FALSE(robinDir.empty());
	EXPECT_NE(primaryDir, robinDir);
	EXPECT_TRUE(fs::is_directory(primaryDir));
	EXPECT_TRUE(fs::is_directory(robinDir));
	EXPECT_NE(robinDir.find(std::string(wz::GameId)), std::string::npos);
	// No launch players: seat 1 is the machine's current player.
	EXPECT_EQ(wz::PrimarySeatAccount(), "primary");
	wz::SetActiveAccount(robin->id);
	EXPECT_EQ(wz::PrimarySeatAccount(), robin->id);
	wz::SetActiveAccount("primary");
	EXPECT_EQ(wz::PrimarySeatAccount(), "primary");
}

TEST_F(WarpzoneLibraryTest, OldSharedSavesAreCopiedOnceToTheFirstAccountOnly)
{
	const fs::path legacy = home_ / "legacy";
	WriteText(legacy / "multi_0.sv", "hero");
	WriteText(legacy / "single_2.hsv", "hellfire hero");
	WriteText(legacy / "stash.sv", "stash");
	WriteText(legacy / "diablo.ini", "[Game]\nAuto Gold Pickup=1\n");
	WriteText(legacy / "DIABDAT.MPQ", "game data stays");
	WriteText(legacy / "fault-session.marker", "machine");
	WriteText(legacy / "mods" / "big" / "init.lua", "mod");
	const std::string legacyDir = legacy.string() + "/";

	wz::AdoptLegacySaves("primary", legacyDir, legacyDir);
	const fs::path first = wz::AccountSaveDir("primary");
	EXPECT_EQ(ReadText(first / "multi_0.sv"), "hero");
	EXPECT_EQ(ReadText(first / "single_2.hsv"), "hellfire hero");
	EXPECT_EQ(ReadText(first / "stash.sv"), "stash");
	EXPECT_EQ(ReadText(first / "diablo.ini"), "[Game]\nAuto Gold Pickup=1\n");
	EXPECT_FALSE(fs::exists(first / "DIABDAT.MPQ"));
	EXPECT_FALSE(fs::exists(first / "fault-session.marker"));
	EXPECT_FALSE(fs::exists(first / "mods"));
	// The originals stay; the staging folder is gone.
	EXPECT_EQ(ReadText(legacy / "multi_0.sv"), "hero");
	EXPECT_FALSE(fs::exists(legacy / "warpzone-legacy-saves"));
	EXPECT_TRUE(fs::exists(legacy / "warpzone-saves-adopted.txt"));

	std::string error;
	const std::optional<wz::Account> robin = wz::CreateAccount("Robin", &error);
	ASSERT_TRUE(robin.has_value()) << error;
	wz::AdoptLegacySaves(robin->id, legacyDir, legacyDir);
	const fs::path second = wz::AccountSaveDir(robin->id);
	EXPECT_FALSE(fs::exists(second / "multi_0.sv"));
	EXPECT_FALSE(fs::exists(second / "diablo.ini"));
}

TEST_F(WarpzoneLibraryTest, GlyphsAreDrawnFromCode)
{
	const wz::GlyphImage *a = wz::Glyph("south", 16, 0);
	ASSERT_NE(a, nullptr);
	EXPECT_EQ(a->height, 16u);
	EXPECT_GT(a->width, 0u);
	EXPECT_EQ(a->rgba.size(), static_cast<size_t>(a->width) * a->height * 4);
	EXPECT_EQ(wz::Glyph("no-such-glyph", 16, 0), nullptr);
	EXPECT_FALSE(wz::WarpMenuBindings().empty());
	EXPECT_EQ(wz::WarpMenuBindings().front().action, "resume");
}
#endif

// The player's own options live in the account folder, the machine's in the
// shared diablo.ini; seat 1 switching accounts swaps only the player's.
TEST(AccountOptions, PlayerOptionsFollowTheAccountMachineOptionsStay)
{
	namespace fs = std::filesystem;
	const fs::path root = fs::temp_directory_path() / "devilutionx-account-options-test";
	fs::remove_all(root);
	const fs::path machine = root / "machine";
	const fs::path first = root / "first";
	const fs::path second = root / "second";
	fs::create_directories(machine);
	fs::create_directories(first);
	fs::create_directories(second);
	const auto write = [](const fs::path &path, const char *text) {
		FILE *f = std::fopen(path.string().c_str(), "wb");
		ASSERT_NE(f, nullptr);
		std::fputs(text, f);
		std::fclose(f);
	};
	const auto read = [](const fs::path &path) {
		std::string out;
		if (FILE *f = std::fopen(path.string().c_str(), "rb"); f != nullptr) {
			char buf[4096];
			size_t n;
			while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
				out.append(buf, n);
			std::fclose(f);
		}
		return out;
	};
	// An old shared ini: its Game section must not reach a new account.
	write(machine / "diablo.ini", "[Graphics]\nShow FPS=1\n\n[Game]\nAuto Gold Pickup=1\n");
	write(first / "diablo.ini", "[Game]\nAuto Gold Pickup=1\n");
	paths::SetConfigPath(machine.string());
	paths::SetAccountPath(first.string());
	LoadOptions();
	Options &options = GetOptions();
	EXPECT_TRUE(*options.Gameplay.autoGoldPickup);
	EXPECT_TRUE(*options.Graphics.showFPS);
	SaveOptions();

	SwitchAccountOptions(second.string() + "/");
	EXPECT_EQ(paths::AccountPath(), second.string() + "/");
	EXPECT_FALSE(*options.Gameplay.autoGoldPickup); // the default: nothing of the first account
	EXPECT_TRUE(*options.Graphics.showFPS);         // the machine's
	options.Gameplay.autoGoldPickup.SetValue(false);
	SaveOptions();

	const std::string machineIni = read(machine / "diablo.ini");
	EXPECT_NE(machineIni.find("[Graphics]"), std::string::npos);
	EXPECT_EQ(machineIni.find("[Game]"), std::string::npos);
	EXPECT_NE(read(first / "diablo.ini").find("Auto Gold Pickup=1"), std::string::npos);
	EXPECT_EQ(read(first / "diablo.ini").find("[Graphics]"), std::string::npos);
	EXPECT_NE(read(second / "diablo.ini").find("Auto Gold Pickup=0"), std::string::npos);

	SwitchAccountOptions(first.string() + "/");
	EXPECT_TRUE(*options.Gameplay.autoGoldPickup);
	paths::SetAccountPath({});
	fs::remove_all(root);
}

} // namespace
} // namespace devilution
