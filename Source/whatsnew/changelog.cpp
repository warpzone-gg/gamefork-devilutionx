#include "whatsnew/changelog.hpp"

#include <cstddef>

namespace devilution {

namespace {

std::string_view Trim(std::string_view s)
{
	while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
		s.remove_prefix(1);
	while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
		s.remove_suffix(1);
	return s;
}

std::string_view StripV(std::string_view v)
{
	if (!v.empty() && (v.front() == 'v' || v.front() == 'V'))
		v.remove_prefix(1);
	return v;
}

void AppendText(std::string &out, std::string_view text)
{
	for (const char c : text) {
		if (c != '`')
			out += c;
	}
}

} // namespace

bool IsReleaseVersion(std::string_view version)
{
	version = StripV(version);
	if (version.empty() || version.front() == '.' || version.back() == '.')
		return false;
	for (const char c : version) {
		if ((c < '0' || c > '9') && c != '.')
			return false;
	}
	return true;
}

int CompareVersions(std::string_view a, std::string_view b)
{
	a = StripV(a);
	b = StripV(b);
	while (!a.empty() || !b.empty()) {
		auto take = [](std::string_view &s) {
			unsigned long n = 0;
			while (!s.empty() && s.front() >= '0' && s.front() <= '9') {
				n = n * 10 + static_cast<unsigned long>(s.front() - '0');
				s.remove_prefix(1);
			}
			if (!s.empty())
				s.remove_prefix(1); // the dot (or anything else) between parts
			return n;
		};
		const unsigned long x = take(a);
		const unsigned long y = take(b);
		if (x != y)
			return x < y ? -1 : 1;
	}
	return 0;
}

std::vector<ChangelogSection> ParseChangelog(std::string_view markdown)
{
	std::vector<ChangelogSection> sections;
	bool paragraphOpen = false;
	while (!markdown.empty()) {
		const size_t end = markdown.find('\n');
		std::string_view line = markdown.substr(0, end);
		markdown.remove_prefix(end == std::string_view::npos ? markdown.size() : end + 1);

		const bool indented = !line.empty() && (line.front() == ' ' || line.front() == '\t');
		line = Trim(line);
		if (line.substr(0, 3) == "## ") {
			sections.push_back({ std::string(Trim(line.substr(3))), {} });
			paragraphOpen = false;
			continue;
		}
		if (line.empty() || line.front() == '#') {
			paragraphOpen = false;
			continue;
		}
		if (sections.empty())
			continue;
		std::vector<std::string> &paragraphs = sections.back().paragraphs;
		const bool bullet = line.substr(0, 2) == "- " || line.substr(0, 2) == "* ";
		if (bullet || !paragraphOpen || (!indented && paragraphs.back().substr(0, 2) == "- ")) {
			paragraphs.emplace_back(bullet ? "- " : "");
			AppendText(paragraphs.back(), bullet ? Trim(line.substr(2)) : line);
			paragraphOpen = true;
			continue;
		}
		paragraphs.back() += ' ';
		AppendText(paragraphs.back(), line);
	}
	return sections;
}

std::vector<ChangelogSection> SectionsToShow(const std::vector<ChangelogSection> &sections, std::string_view lastSeen, std::string_view current)
{
	std::vector<ChangelogSection> result;
	if (!IsReleaseVersion(current))
		return result;
	const bool seenBefore = IsReleaseVersion(lastSeen);
	if (seenBefore && CompareVersions(lastSeen, current) >= 0)
		return result;
	for (const ChangelogSection &section : sections) {
		if (!IsReleaseVersion(section.version) || section.paragraphs.empty())
			continue;
		if (CompareVersions(section.version, current) > 0)
			continue;
		if (seenBefore ? CompareVersions(section.version, lastSeen) <= 0 : CompareVersions(section.version, current) != 0)
			continue;
		result.push_back(section);
	}
	return result;
}

} // namespace devilution
