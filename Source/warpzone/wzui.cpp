#include "warpzone/wzui.hpp"

#include <algorithm>
#include <array>
#include <map>

#include "engine/palette.h"
#include "engine/render/primitive_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/surface.hpp"
#include "utils/language.h"
#include "utils/sdl_compat.h"
#include "utils/str_cat.hpp"
#include "warpzone/wzbase.hpp"

namespace devilution::wz {

namespace {

uint32_t PaletteHash()
{
	uint32_t h = 2166136261U;
	for (const SDL_Color &c : system_palette) {
		h = (h ^ c.r) * 16777619U;
		h = (h ^ c.g) * 16777619U;
		h = (h ^ c.b) * 16777619U;
	}
	return h;
}

uint8_t NearestColor(uint8_t r, uint8_t g, uint8_t b)
{
	int best = 0;
	int bestDist = INT32_MAX;
	// The first and last 32 entries cycle (water, lava) on some levels.
	for (int i = 32; i < 224; i++) {
		const SDL_Color &c = system_palette[i];
		const int dr = c.r - r;
		const int dg = c.g - g;
		const int db = c.b - b;
		const int dist = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
		if (dist < bestDist) {
			bestDist = dist;
			best = i;
		}
	}
	return static_cast<uint8_t>(best);
}

// A glyph converted to palette indices (255 = transparent) for one palette.
struct Indexed {
	uint32_t palette = 0;
	std::vector<uint8_t> pixels;
};

constexpr uint8_t Transparent = 0;

const Indexed &IndexedGlyph(const GlyphImage &img)
{
	static std::map<const GlyphImage *, Indexed> Cache;
	Indexed &entry = Cache[&img];
	const uint32_t palette = PaletteHash();
	if (entry.palette == palette && !entry.pixels.empty())
		return entry;
	entry.palette = palette;
	entry.pixels.assign(static_cast<size_t>(img.width) * img.height, Transparent);
	std::map<uint32_t, uint8_t> colors;
	for (size_t i = 0; i < entry.pixels.size(); i++) {
		const uint8_t *p = &img.rgba[i * 4];
		if (p[3] < 128)
			continue;
		const uint32_t rgb = (p[0] << 16) | (p[1] << 8) | p[2];
		auto it = colors.find(rgb);
		if (it == colors.end())
			it = colors.emplace(rgb, NearestColor(p[0], p[1], p[2])).first;
		entry.pixels[i] = it->second == Transparent ? 1 : it->second;
	}
	return entry;
}

std::string_view GlyphFor(const Hint &hint, HintStyle style)
{
	if (style == HintStyle::PadOnly)
		return hint.pad;
	if (style == HintStyle::Keys)
		return hint.key;
	switch (CurrentHints()) {
	case Hints::Pad: return hint.pad;
	case Hints::Keys: return hint.key;
	default: return {};
	}
}

constexpr int GlyphHeight = 14;
constexpr int GlyphGap = 4;
constexpr int PairGap = 14;

// Text fallback for builds without glyphs: "A", "Esc".
std::string FallbackLabel(std::string_view glyph)
{
	if (glyph == "south" || glyph == "a")
		return "A";
	if (glyph == "east" || glyph == "b")
		return "B";
	if (glyph == "west" || glyph == "x")
		return "X";
	if (glyph == "north" || glyph == "y")
		return "Y";
	if (glyph == "menu")
		return "Start";
	if (glyph == "view")
		return "Back";
	if (glyph == "rb")
		return "RB";
	if (glyph == "lb")
		return "LB";
	if (glyph.substr(0, 4) == "dpad" || glyph.substr(0, 2) == "ls")
		return "Stick";
	if (glyph.substr(0, 4) == "key:") {
		std::string k(glyph.substr(4));
		if (!k.empty())
			k[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(k[0])));
		return k;
	}
	return std::string(glyph);
}

int PairWidth(std::string_view glyph, std::string_view label, uint32_t family)
{
	int w = 0;
	if (!glyph.empty()) {
		if (const GlyphImage *img = Glyph(glyph, GlyphHeight, family); img != nullptr)
			w += static_cast<int>(img->width) + GlyphGap;
		else
			w += GetLineWidth(FallbackLabel(glyph) + ":", GameFont12) + GlyphGap;
	}
	return w + GetLineWidth(label, GameFont12);
}

} // namespace

int DrawGlyph(const Surface &out, std::string_view name, Point pos, int height, uint32_t family)
{
	const GlyphImage *img = Glyph(name, static_cast<uint32_t>(height), family);
	if (img == nullptr)
		return 0;
	const Indexed &indexed = IndexedGlyph(*img);
	for (uint32_t y = 0; y < img->height; y++) {
		const int sy = pos.y + static_cast<int>(y);
		if (sy < 0 || sy >= out.h())
			continue;
		for (uint32_t x = 0; x < img->width; x++) {
			const int sx = pos.x + static_cast<int>(x);
			const uint8_t c = indexed.pixels[y * img->width + x];
			if (c == Transparent || sx < 0 || sx >= out.w())
				continue;
			*out.at(sx, sy) = c;
		}
	}
	return static_cast<int>(img->width);
}

int HintsWidth(const std::vector<Hint> &hints, HintStyle style, uint32_t family)
{
	int width = 0;
	for (const Hint &hint : hints) {
		if (width != 0)
			width += PairGap;
		width += PairWidth(GlyphFor(hint, style), hint.label, family);
	}
	return width;
}

void DrawHints(const Surface &out, const std::vector<Hint> &hints, Rectangle rect, HintStyle style, uint32_t family)
{
	if (style == HintStyle::Auto && CurrentHints() == Hints::Pad)
		family = CurrentPadFamily();
	int x = rect.position.x + std::max(0, (rect.size.width - HintsWidth(hints, style, family)) / 2);
	const int y = rect.position.y + std::max(0, (rect.size.height - GlyphHeight) / 2);
	for (const Hint &hint : hints) {
		const std::string_view glyph = GlyphFor(hint, style);
		if (!glyph.empty()) {
			const int w = DrawGlyph(out, glyph, { x, y }, GlyphHeight, family);
			if (w > 0) {
				x += w + GlyphGap;
			} else {
				const std::string label = FallbackLabel(glyph) + ":";
				DrawString(out, label, { { x, y + 1 }, { 200, GlyphHeight } }, { .flags = UiFlags::FontSize12 | UiFlags::ColorWhitegold });
				x += GetLineWidth(label, GameFont12) + GlyphGap;
			}
		}
		DrawString(out, hint.label, { { x, y + 1 }, { 400, GlyphHeight } }, { .flags = UiFlags::FontSize12 | UiFlags::ColorWhitegold });
		x += GetLineWidth(hint.label, GameFont12) + PairGap;
	}
}

// ---- on-screen keyboard ---------------------------------------------------------

namespace {

const std::array<std::string_view, 4> NameRows = { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_" };
// The code alphabet leaves out 0 O 1 I L.
const std::array<std::string_view, 4> CodeRows = { "23456789", "ABCDEFGH", "JKMNPQRS", "TUVWXYZ" };

// The last row also holds the special keys after its letters.
constexpr std::array<std::string_view, 2> SpecialKeys = { "Del", "OK" };

const std::array<std::string_view, 4> &Rows(const TextEntry &entry)
{
	return entry.codeAlphabet ? CodeRows : NameRows;
}

int RowLength(const TextEntry &entry, int row)
{
	const int letters = static_cast<int>(Rows(entry)[row].size());
	return row == 3 ? letters + static_cast<int>(SpecialKeys.size()) : letters;
}

bool Accepts(const TextEntry &entry, char c)
{
	if (entry.codeAlphabet)
		return std::any_of(CodeRows.begin(), CodeRows.end(), [c](std::string_view row) { return row.find(c) != std::string_view::npos; });
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

void Type(TextEntry &entry, char c)
{
	if (entry.codeAlphabet)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	else if (entry.shift && c >= 'a' && c <= 'z')
		c = static_cast<char>(c - 'a' + 'A');
	if (!Accepts(entry, c) || entry.text.size() >= entry.maxLength)
		return;
	entry.text += c;
	entry.message.clear();
	if (!entry.codeAlphabet)
		entry.shift = false;
}

} // namespace

void EntryMove(TextEntry &entry, int dx, int dy)
{
	entry.row = (entry.row + dy + 4) % 4;
	const int len = RowLength(entry, entry.row);
	entry.col = dx == 0 ? std::min(entry.col, len - 1) : (entry.col + dx + len) % len;
}

EntryResult EntryButton(TextEntry &entry, ControllerButton button)
{
	switch (button) {
	case ControllerButton_BUTTON_DPAD_UP: EntryMove(entry, 0, -1); break;
	case ControllerButton_BUTTON_DPAD_DOWN: EntryMove(entry, 0, 1); break;
	case ControllerButton_BUTTON_DPAD_LEFT: EntryMove(entry, -1, 0); break;
	case ControllerButton_BUTTON_DPAD_RIGHT: EntryMove(entry, 1, 0); break;
	case ControllerButton_BUTTON_A: {
		const std::string_view letters = Rows(entry)[entry.row];
		if (entry.col < static_cast<int>(letters.size())) {
			Type(entry, letters[entry.col]);
		} else if (SpecialKeys[entry.col - letters.size()] == "Del") {
			if (!entry.text.empty())
				entry.text.pop_back();
		} else {
			return EntryResult::Done;
		}
		break;
	}
	case ControllerButton_BUTTON_B:
		if (entry.text.empty())
			return EntryResult::Cancel;
		entry.text.pop_back();
		break;
	case ControllerButton_BUTTON_Y:
		entry.shift = !entry.shift;
		break;
	case ControllerButton_BUTTON_START:
		return EntryResult::Done;
	default:
		break;
	}
	return EntryResult::None;
}

EntryResult EntryKey(TextEntry &entry, int sdlKey)
{
	switch (sdlKey) {
	case SDLK_RETURN:
	case SDLK_KP_ENTER: return EntryResult::Done;
	case SDLK_ESCAPE: return EntryResult::Cancel;
	case SDLK_BACKSPACE:
		if (!entry.text.empty())
			entry.text.pop_back();
		break;
	default: break;
	}
	return EntryResult::None;
}

void EntryText(TextEntry &entry, std::string_view utf8)
{
	const bool shift = entry.shift;
	entry.shift = false; // typed text arrives with its case
	for (const char c : utf8)
		Type(entry, c);
	entry.shift = shift;
}

int DrawTextEntry(const Surface &out, const TextEntry &entry, Point topLeft, int width, uint32_t family)
{
	constexpr int LineHeight = 18;
	constexpr int KeyWidth = 28;
	int y = topLeft.y;
	const int height = LineHeight * 8 + 8;
	DrawHalfTransparentRectTo(out, topLeft.x, y, width, height);
	DrawHalfTransparentRectTo(out, topLeft.x, y, width, height);
	DrawString(out, entry.title, { { topLeft.x, y + 4 }, { width, LineHeight } }, { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorWhitegold });
	y += LineHeight + 4;
	const std::string field = entry.text + "_";
	DrawString(out, field, { { topLeft.x, y }, { width, LineHeight } }, { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorGold });
	y += LineHeight;
	for (int row = 0; row < 4; row++) {
		const std::string_view letters = Rows(entry)[row];
		const int len = RowLength(entry, row);
		int rowWidth = 0;
		for (int col = 0; col < len; col++)
			rowWidth += col < static_cast<int>(letters.size()) ? KeyWidth : KeyWidth + 12;
		int x = topLeft.x + (width - rowWidth) / 2;
		for (int col = 0; col < len; col++) {
			std::string label;
			int w = KeyWidth;
			if (col < static_cast<int>(letters.size())) {
				char c = letters[col];
				if (entry.shift && !entry.codeAlphabet && c >= 'a' && c <= 'z')
					c = static_cast<char>(c - 'a' + 'A');
				label = std::string(1, c);
			} else {
				label = std::string(SpecialKeys[col - letters.size()]);
				w += 12;
			}
			const bool selected = row == entry.row && col == entry.col;
			if (selected)
				DrawHalfTransparentRectTo(out, x, y, w - 2, LineHeight);
			DrawString(out, selected ? StrCat(">", label) : label, { { x, y + 2 }, { w, LineHeight } },
			    { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | (selected ? UiFlags::ColorGold : UiFlags::ColorWhite) });
			x += w;
		}
		y += LineHeight;
	}
	if (!entry.message.empty()) {
		DrawString(out, entry.message, { { topLeft.x, y }, { width, LineHeight } }, { .flags = UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorRed });
	}
	y += LineHeight;
	std::vector<Hint> hints = {
		{ "south", "", std::string(_("Type")) },
		{ "east", "key:backspace", std::string(_("Delete")) },
		{ "menu", "key:enter", std::string(_("Done")) },
	};
	if (!entry.codeAlphabet)
		hints.insert(hints.begin() + 2, Hint { "north", "", std::string(_("Shift")) });
	DrawHints(out, hints, { { topLeft.x, y }, { width, LineHeight } }, HintStyle::PadOnly, family);
	return topLeft.y + height;
}

} // namespace devilution::wz
