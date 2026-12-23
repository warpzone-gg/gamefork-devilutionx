#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "whatsnew/changelog.hpp"

namespace devilution {
namespace {

constexpr const char *Sample = "# Title\r\n"
                               "\r\n"
                               "Intro text that is not a section.\r\n"
                               "\r\n"
                               "## 0.2.1\r\n"
                               "\r\n"
                               "- First bullet that goes on\r\n"
                               "  on the next line with `code`.\r\n"
                               "- Second bullet.\r\n"
                               "\r\n"
                               "## 0.2.0\r\n"
                               "\r\n"
                               "A plain sentence\r\n"
                               "wrapped over two lines.\r\n"
                               "\r\n"
                               "## 0.1.10\r\n"
                               "\r\n"
                               "- Ten.\r\n"
                               "\r\n"
                               "## 0.1.9\r\n"
                               "\r\n"
                               "- Nine.\r\n";

std::vector<std::string> Versions(const std::vector<ChangelogSection> &sections)
{
	std::vector<std::string> v;
	for (const ChangelogSection &s : sections)
		v.push_back(s.version);
	return v;
}

TEST(WhatsNew, ParsesSectionsAndJoinsWrappedLines)
{
	const std::vector<ChangelogSection> sections = ParseChangelog(Sample);
	ASSERT_EQ(Versions(sections), (std::vector<std::string> { "0.2.1", "0.2.0", "0.1.10", "0.1.9" }));
	EXPECT_EQ(sections[0].paragraphs, (std::vector<std::string> { "- First bullet that goes on on the next line with code.", "- Second bullet." }));
	EXPECT_EQ(sections[1].paragraphs, (std::vector<std::string> { "A plain sentence wrapped over two lines." }));
}

TEST(WhatsNew, ComparesVersionsNumerically)
{
	EXPECT_LT(CompareVersions("0.1.9", "0.1.10"), 0);
	EXPECT_GT(CompareVersions("v0.2.0", "0.1.10"), 0);
	EXPECT_EQ(CompareVersions("v0.2.0", "0.2.0"), 0);
	EXPECT_EQ(CompareVersions("0.2", "0.2.0"), 0);
	EXPECT_TRUE(IsReleaseVersion("0.2.1"));
	EXPECT_TRUE(IsReleaseVersion("v0.2.1"));
	EXPECT_FALSE(IsReleaseVersion("dev"));
	EXPECT_FALSE(IsReleaseVersion(""));
	EXPECT_FALSE(IsReleaseVersion("0.2.1-rc"));
}

TEST(WhatsNew, ShowsEveryVersionSinceTheLastOneSeen)
{
	const std::vector<ChangelogSection> sections = ParseChangelog(Sample);
	EXPECT_EQ(Versions(SectionsToShow(sections, "0.1.9", "0.2.1")), (std::vector<std::string> { "0.2.1", "0.2.0", "0.1.10" }));
	EXPECT_EQ(Versions(SectionsToShow(sections, "0.2.0", "0.2.1")), (std::vector<std::string> { "0.2.1" }));
	// The installed version is older than the newest section (built from a later checkout).
	EXPECT_EQ(Versions(SectionsToShow(sections, "0.1.9", "0.2.0")), (std::vector<std::string> { "0.2.0", "0.1.10" }));
}

TEST(WhatsNew, NewInstallShowsOnlyTheCurrentVersion)
{
	const std::vector<ChangelogSection> sections = ParseChangelog(Sample);
	EXPECT_EQ(Versions(SectionsToShow(sections, "", "0.2.1")), (std::vector<std::string> { "0.2.1" }));
	EXPECT_EQ(Versions(SectionsToShow(sections, "garbage", "0.2.0")), (std::vector<std::string> { "0.2.0" }));
}

TEST(WhatsNew, NothingForSameVersionDowngradeOrDevelopmentBuild)
{
	const std::vector<ChangelogSection> sections = ParseChangelog(Sample);
	EXPECT_TRUE(SectionsToShow(sections, "0.2.1", "0.2.1").empty());
	EXPECT_TRUE(SectionsToShow(sections, "0.2.1", "0.2.0").empty());
	EXPECT_TRUE(SectionsToShow(sections, "0.2.0", "dev").empty());
	EXPECT_TRUE(SectionsToShow(sections, "", "dev").empty());
	// A version without its own section shows nothing new rather than older notes.
	EXPECT_TRUE(SectionsToShow(sections, "", "0.3.0").empty());
}

TEST(WhatsNew, EmbeddedChangelogParses)
{
	const std::vector<ChangelogSection> sections = ParseChangelog(EmbeddedChangelog());
	ASSERT_FALSE(sections.empty());
	for (const ChangelogSection &section : sections) {
		EXPECT_TRUE(IsReleaseVersion(section.version)) << section.version;
		EXPECT_FALSE(section.paragraphs.empty()) << section.version;
		for (const std::string &p : section.paragraphs)
			EXPECT_EQ(p.find('`'), std::string::npos) << p;
	}
	for (size_t i = 1; i < sections.size(); ++i)
		EXPECT_GT(CompareVersions(sections[i - 1].version, sections[i].version), 0) << "newest first";
}

} // namespace
} // namespace devilution
