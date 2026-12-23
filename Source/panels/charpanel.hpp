#pragma once

#include <expected>
#include <string>

#include "engine/clx_sprite.hpp"
#include "engine/point.hpp"
#include "engine/surface.hpp"

namespace devilution {

extern OptionalOwnedClxSpriteList pChrButtons;

void DrawChr(const Surface &);
/** @brief InspectPlayer's character sheet at a position, without the stat buttons. */
void DrawChrPanel(const Surface &out, Point position);
std::expected<void, std::string> LoadCharPanel();
void FreeCharPanel();

} // namespace devilution
