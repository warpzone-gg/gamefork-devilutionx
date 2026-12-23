#pragma once

#include <string>

namespace devilution {

namespace paths {

const std::string &BasePath();
const std::string &PrefPath();
const std::string &ConfigPath();
const std::string &AssetsPath();
/**
 * @brief Save data of the player account that decides (Warpzone: seat 1's
 * account): hero saves, the stash and the per-account options. Empty: none,
 * everything lives in PrefPath()/ConfigPath() as upstream.
 */
const std::string &AccountPath();
/** @brief Where hero saves and the stash live: AccountPath(), else PrefPath(). */
const std::string &SavePath();

void SetBasePath(const std::string &path);
void SetPrefPath(const std::string &path);
void SetConfigPath(const std::string &path);
void SetAssetsPath(const std::string &path);
/** @brief Empty switches the per-account folder off. */
void SetAccountPath(const std::string &path);

} // namespace paths

} // namespace devilution
