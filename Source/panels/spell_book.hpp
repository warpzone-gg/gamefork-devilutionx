#pragma once

#include <cstddef>
#include <expected>
#include <string>

#include "engine/clx_sprite.hpp"
#include "engine/point.hpp"
#include "engine/surface.hpp"
#include "player.h"
#include "spells.h"

namespace devilution {

std::expected<void, std::string> InitSpellBook();
void FreeSpellBook();
void CheckSBook();
void DrawSpellBook(const Surface &out);

/** @brief Pages of the spellbook (4 in Diablo, 5 in Hellfire). */
size_t SpellBookTabCount();
/** @brief The spell at a page entry for this player (entry 0 of page 0 is the class skill), or Invalid. */
SpellID SpellBookEntry(const Player &player, size_t tab, size_t entry);
/** @brief How the player has the spell: Skill, Charges (staff), Spell (learned) or Invalid. */
SpellType SpellBookEntryType(const Player &player, SpellID spell);
/** @brief Bottom-left corner of an entry's small icon, relative to the panel. */
Point SpellBookIconPosition(size_t entry);
/**
 * @brief Draws InspectPlayer's spellbook page at any position, with a gold border on the
 * readied spell (Invalid for none). DrawSpellBook draws it at the usual place for pad 1.
 */
void DrawSpellBookPanel(const Surface &out, Point panel, size_t tab, SpellID readied, SpellType readiedType);

} // namespace devilution
