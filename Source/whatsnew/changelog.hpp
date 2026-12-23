#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace devilution {

/** One "## <version>" section of the player-facing CHANGELOG.md. */
struct ChangelogSection {
	std::string version;
	/** Bullets and sentences, Markdown removed, each one paragraph. */
	std::vector<std::string> paragraphs;
};

/** Sections of CHANGELOG.md in file order (newest first); text before the first section is ignored. */
std::vector<ChangelogSection> ParseChangelog(std::string_view markdown);

/** True for a fork release version such as "0.2.1" or "v0.2.1" (digits and dots only). */
bool IsReleaseVersion(std::string_view version);

/** Numeric comparison of dotted versions; a leading 'v' is ignored. <0, 0 or >0. */
int CompareVersions(std::string_view a, std::string_view b);

/**
 * The sections to show on start: everything newer than @p lastSeen up to @p current.
 * Nothing for a development build, the same version or a downgrade; only the
 * current version's section when nothing was seen before (a new install).
 */
std::vector<ChangelogSection> SectionsToShow(const std::vector<ChangelogSection> &sections, std::string_view lastSeen, std::string_view current);

/** CHANGELOG.md as it was when the game was built. */
std::string_view EmbeddedChangelog();

/** The fork version of this build ("0.2.1"), or "dev" for builds outside build-release.sh. */
std::string_view ForkVersion();

} // namespace devilution
