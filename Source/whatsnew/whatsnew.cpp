#include "whatsnew/whatsnew.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#ifdef USE_SDL3
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_surface.h>
#else
#include <SDL.h>
#endif

#include "DiabloUI/diabloui.h"
#include "DiabloUI/ui_flags.hpp"
#include "controls/input.h"
#include "controls/menu_controls.h"
#include "engine/point.hpp"
#include "engine/render/clx_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/surface.hpp"
#include "headless_mode.hpp"
#include "hwcursor.hpp"
#include "utils/display.h"
#include "utils/language.h"
#include "utils/log.hpp"
#include "utils/paths.h"
#include "utils/sdl_compat.h"
#include "utils/str_cat.hpp"
#include "whatsnew/changelog.hpp"

namespace devilution {

namespace {

constexpr const char *SeenFileName = "whatsnew-seen.txt";

constexpr int TextX = 40;
constexpr int TextWidth = 560;
constexpr int BulletIndent = 18;
constexpr int TitleY = 20;
constexpr int TextTop = 76;
constexpr int LineHeight = 24;
constexpr int VisibleLines = 14;
constexpr int HintY = TextTop + VisibleLines * LineHeight + 14;

struct Line {
	std::string text;
	UiFlags flags;
	int indent;
	bool bullet;
};

std::string SeenFilePath()
{
	return paths::PrefPath() + SeenFileName;
}

std::string ReadSeenVersion()
{
	std::string version;
	FILE *file = std::fopen(SeenFilePath().c_str(), "rb");
	if (file == nullptr)
		return version;
	char buffer[64] = {};
	const size_t n = std::fread(buffer, 1, sizeof(buffer) - 1, file);
	std::fclose(file);
	for (size_t i = 0; i < n && buffer[i] != '\n' && buffer[i] != '\r'; ++i)
		version += buffer[i];
	return version;
}

void WriteSeenVersion(std::string_view version)
{
	FILE *file = std::fopen(SeenFilePath().c_str(), "wb");
	if (file == nullptr) {
		LogWarn("What's new: cannot write {}", SeenFilePath());
		return;
	}
	std::fwrite(version.data(), 1, version.size(), file);
	std::fputc('\n', file);
	std::fclose(file);
}

std::vector<Line> LayoutSections(const std::vector<ChangelogSection> &sections)
{
	constexpr UiFlags Heading = UiFlags::FontSize24 | UiFlags::ColorUiGold;
	constexpr UiFlags Body = UiFlags::FontSizeDialog | UiFlags::ColorDialogWhite;
	std::vector<Line> lines;
	for (const ChangelogSection &section : sections) {
		if (!lines.empty())
			lines.push_back({ "", Body, 0, false });
		lines.push_back({ StrCat(_("Version"), " ", section.version), Heading, 0, false });
		for (const std::string &paragraph : section.paragraphs) {
			const bool bullet = paragraph.substr(0, 2) == "- ";
			const int indent = bullet ? BulletIndent : 0;
			const std::string wrapped = WordWrapString(bullet ? std::string_view(paragraph).substr(2) : std::string_view(paragraph), TextWidth - indent, FontSizeDialog, -1);
			size_t begin = 0;
			bool first = true;
			while (true) {
				const size_t end = wrapped.find('\n', begin);
				lines.push_back({ wrapped.substr(begin, end - begin), Body, indent, bullet && first });
				first = false;
				if (end == std::string::npos)
					break;
				begin = end + 1;
			}
		}
	}
	return lines;
}

void Render(const std::vector<Line> &lines, size_t top)
{
	const Surface out(DiabloUiSurface());
	SDL_FillSurfaceRect(DiabloUiSurface(), nullptr, 0);
	const Point origin = GetUIRectangle().position;

	DrawString(out, _("What's new in DevilutionX Couch Co-op"), { origin + Displacement { 0, TitleY }, { 640, 40 } },
	    { .flags = UiFlags::FontSize30 | UiFlags::ColorUiSilver | UiFlags::AlignCenter, .spacing = 3 });

	const size_t end = std::min(lines.size(), top + VisibleLines);
	int y = origin.y + TextTop;
	for (size_t i = top; i < end; ++i, y += LineHeight) {
		const Line &line = lines[i];
		const int x = origin.x + TextX;
		if (line.bullet)
			DrawString(out, "-", Point { x, y }, { .flags = line.flags, .spacing = -1 });
		DrawString(out, line.text, Point { x + line.indent, y }, { .flags = line.flags, .spacing = -1 });
	}

	const bool more = end < lines.size();
	const std::string hint = (top > 0 || more)
	    ? StrCat(_("Up/Down: scroll"), "    ", _("A/Enter: continue"))
	    : std::string(_("A/Enter: continue"));
	DrawString(out, hint, { origin + Displacement { 0, HintY }, { 640, 30 } },
	    { .flags = UiFlags::FontSize24 | UiFlags::ColorUiGold | UiFlags::AlignCenter, .spacing = 1 });
}

void WhatsNewDialog(const std::vector<Line> &lines)
{
	UiLoadBlackBackground();
	if (IsHardwareCursor())
		SetHardwareCursorVisible(false);

	const size_t maxTop = lines.size() > VisibleLines ? lines.size() - VisibleLines : 0;
	size_t top = 0;
	bool done = false;
	SDL_Event event;
	while (!done) {
		Render(lines, top);
		UiFadeIn();
		while (PollEvent(&event)) {
			if (event.type == SDL_EVENT_QUIT) {
				done = true;
			}
#ifndef USE_SDL1
			if (event.type == SDL_EVENT_MOUSE_WHEEL) {
				if (event.wheel.y > 0 && top > 0)
					--top;
				else if (event.wheel.y < 0 && top < maxTop)
					++top;
			}
#endif
			if (event.type == SDL_EVENT_MOUSE_BUTTON_UP)
				done = true;
			for (const MenuAction action : GetMenuActions(event)) {
				switch (action) {
				case MenuAction_SELECT:
				case MenuAction_BACK:
					done = true;
					break;
				case MenuAction_UP:
					if (top > 0) --top;
					break;
				case MenuAction_DOWN:
					if (top < maxTop) ++top;
					break;
				case MenuAction_PAGE_UP:
					top = top > VisibleLines - 1 ? top - (VisibleLines - 1) : 0;
					break;
				case MenuAction_PAGE_DOWN:
					top = std::min(maxTop, top + VisibleLines - 1);
					break;
				default:
					break;
				}
			}
			UiHandleEvents(&event);
		}
	}
}

} // namespace

void ShowWhatsNewOnce()
{
	if (HeadlessMode)
		return;
	const std::string_view current = ForkVersion();
	if (!IsReleaseVersion(current))
		return;
	const std::string seen = ReadSeenVersion();
	if (seen == current)
		return;
	const std::vector<ChangelogSection> sections = SectionsToShow(ParseChangelog(EmbeddedChangelog()), seen, current);
	if (!sections.empty())
		WhatsNewDialog(LayoutSections(sections));
	WriteSeenVersion(current);
}

} // namespace devilution
