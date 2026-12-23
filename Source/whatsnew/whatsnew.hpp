#pragma once

namespace devilution {

/**
 * On the first start of a new fork version: shows the CHANGELOG.md text of every
 * version since the last one shown (only this version's on a new install), until a
 * player dismisses it, then remembers the version. Nothing in development builds.
 */
void ShowWhatsNewOnce();

} // namespace devilution
