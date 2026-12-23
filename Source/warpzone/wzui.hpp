#pragma once

// Drawing Warpzone UI pieces in the game's own style: controller glyphs on
// the 8-bit screen, hint rows ("(A) Join  (B) Cancel") and the on-screen
// keyboard for account names and link codes.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "controls/controller_buttons.h"
#include "engine/point.hpp"
#include "engine/rectangle.hpp"

namespace devilution {

struct Surface;

namespace wz {

/** @brief Draws a glyph with its top-left corner at pos; returns its width (0: none drawn). */
int DrawGlyph(const Surface &out, std::string_view name, Point pos, int height, uint32_t family);

struct Hint {
	std::string pad;   // glyph name for controllers ("south"), empty: none
	std::string key;   // glyph name for the keyboard ("key:esc"), empty: none
	std::string label; // what it does
};

enum class HintStyle : uint8_t {
	Auto,    // as the player last used: pad glyphs, keycaps, or none for the mouse
	PadOnly, // a panel only a controller drives
	Keys,    // keyboard keycaps
};

/** @brief A centred row of glyph + label pairs inside rect. */
void DrawHints(const Surface &out, const std::vector<Hint> &hints, Rectangle rect, HintStyle style, uint32_t family = 0);
/** @brief Width DrawHints would use. */
int HintsWidth(const std::vector<Hint> &hints, HintStyle style, uint32_t family = 0);

// ---- on-screen keyboard -----------------------------------------------------

struct TextEntry {
	std::string title;
	std::string text;
	bool codeAlphabet = false; // link codes: no 0 O 1 I L, upper case
	size_t maxLength = 16;
	int row = 0;
	int col = 0;
	bool shift = false;
	std::string message; // an error or hint under the field
};

enum class EntryResult : uint8_t { None,
	Done,
	Cancel };

/** @brief Controller input: d-pad/stick moves, A presses, B backspace (cancel when empty), Y shift, Start done. */
EntryResult EntryButton(TextEntry &entry, ControllerButton button);
/** @brief A step of the stick or d-pad. */
void EntryMove(TextEntry &entry, int dx, int dy);
/** @brief Keyboard: typed text, Backspace, Enter done, Esc cancel. */
EntryResult EntryKey(TextEntry &entry, int sdlKey);
void EntryText(TextEntry &entry, std::string_view utf8);
/** @brief Draws the field and the keys; returns the bottom edge. */
int DrawTextEntry(const Surface &out, const TextEntry &entry, Point topLeft, int width, uint32_t family);

} // namespace wz
} // namespace devilution
