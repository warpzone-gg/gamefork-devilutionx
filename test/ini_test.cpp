#include "utils/ini.hpp"

#include <algorithm>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string_view>

namespace devilution {
namespace {

using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;

std::string ReplaceNewlines(std::string_view s)
{
	std::string out;
	bool prevR = false;
	for (const char c : s) {
		if (c == '\r') {
			prevR = true;
		} else {
			if (c == '\n' && !prevR) out += '\r';
			prevR = false;
		}
		out += c;
	}
	return out;
}

} // namespace

TEST(IniTest, BasicTest)
{
	std::expected<Ini, std::string> result = Ini::parse(R"(
; Section A comment
[sectionA]
key1 = value1
key2 = value2
; comment multi 1
multi = a
; comment multi 2
multi = b
int=-3
float=2.5
; bool yes comment
bool yes=1
bool no=0

; Section B comment line 1
; Section B comment line 2
[sectionB]
key = value
)");

	ASSERT_TRUE(result.has_value()) << result.error();
	EXPECT_EQ(result->getString("sectionA", "key1"), "value1");
	EXPECT_EQ(result->getString("sectionA", "key2"), "value2");
	{
		const std::span<const Ini::Value> multiVals = result->get("sectionA", "multi");
		std::vector<std::string> multiStrs;
		for (const Ini::Value &val : multiVals) {
			multiStrs.push_back(val.value);
		}
		EXPECT_THAT(multiStrs, ElementsAre(Eq("a"), Eq("b")));
	}
	EXPECT_EQ(result->getInt("sectionA", "int", 0), -3);
	EXPECT_NEAR(result->getFloat("sectionA", "float", 0.0f), 2.5f, 0.001f);
	EXPECT_EQ(result->getString("sectionB", "key"), "value");

	result->set("newSection", "newKey", "hello");
	result->set("sectionA", "key1", "newValue");
	result->set("sectionA", "int", 1337);
	result->set("sectionA", "bool yes", false);
	const std::vector<std::string> newMulti { "x", "y", "z" };
	result->set("sectionA", "multi", newMulti);
	result->set("sectionA", "float", 10.5F);
	EXPECT_EQ(result->serialize(), ReplaceNewlines(R"(; Section A comment
[sectionA]
key1=newValue
key2=value2
; comment multi 1
multi=x
; comment multi 2
multi=y
multi=z
int=1337
float=10.5
; bool yes comment
bool yes=0
bool no=0

; Section B comment line 1
; Section B comment line 2
[sectionB]
key=value

[newSection]
newKey=hello
)"));
}

// Per-account options: the machine ini and the account ini keep their own
// sections (options.cpp splits them on save, merges them on load).
TEST(IniTest, SplitsAndMergesSections)
{
	std::expected<Ini, std::string> machine = Ini::parse(ReplaceNewlines(R"([Graphics]
Fullscreen=1

[Game]
Auto Pickup=1
)"));
	ASSERT_TRUE(machine.has_value());
	std::expected<Ini, std::string> account = Ini::parse(ReplaceNewlines(R"([Game]
Auto Pickup=0
Friendly Fire=1
)"));
	ASSERT_TRUE(account.has_value());
	std::vector<std::string> sections = machine->getSections();
	std::sort(sections.begin(), sections.end());
	EXPECT_EQ(sections, (std::vector<std::string> { "Game", "Graphics" }));

	machine->markAsUnchanged();
	machine->copySection(*account, "Game");
	EXPECT_TRUE(machine->changed());
	EXPECT_FALSE(machine->getBool("Game", "Auto Pickup", true));
	EXPECT_TRUE(machine->getBool("Game", "Friendly Fire", false));
	EXPECT_TRUE(machine->getBool("Graphics", "Fullscreen", false));

	// A section the account does not have is gone (defaults), not the machine's.
	machine->copySection(*account, "Keymapping");
	EXPECT_TRUE(machine->getKeys("Keymapping").empty());

	machine->removeSection("Game");
	EXPECT_EQ(machine->serialize(), ReplaceNewlines(R"([Graphics]
Fullscreen=1
)"));
	machine->removeSection("Missing");
}
} // namespace devilution
