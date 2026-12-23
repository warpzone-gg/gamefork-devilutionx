#include "warpzone/wzbase.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>

#include "engine/sound_defs.hpp"
#include "game_mode.hpp"
#include "options.h"
#include "utils/file_util.h"
#include "utils/log.hpp"
#include "utils/str_cat.hpp"
#include "warpzone/wzjson.hpp"

#ifdef DEVILUTIONX_WARPZONE
extern "C" {
#include "warpzone.h"
}
#endif

#include "controls/devices/joystick.h"
#ifndef USE_SDL1
#include "controls/devices/game_controller.h"
#endif

namespace devilution::wz {

namespace {

bool WarpLaunch = false;
std::vector<std::string> Players;
std::vector<std::pair<std::string, int>> HandoffDevices; // device, seat

#ifdef DEVILUTIONX_WARPZONE
// A library string as std::string, freed.
std::string Take(char *s)
{
	if (s == nullptr)
		return {};
	std::string out(s);
	wz_string_free(s);
	return out;
}

std::string LastError()
{
	const char *e = wz_last_error();
	return e != nullptr ? e : "unknown error";
}

template <typename F>
std::string Buffer(F f)
{
	std::string buf(4096, '\0');
	for (int attempt = 0; attempt < 6; attempt++) {
		const size_t n = f(buf.data(), buf.size());
		if (n < buf.size()) {
			buf.resize(n);
			return buf;
		}
		buf.assign(buf.size() * 4, '\0');
	}
	return {};
}

wz_input_tracker *Tracker = nullptr;
#endif

// ---- background worker --------------------------------------------------

struct Job {
	std::function<std::string()> work;
	std::function<void(const std::string &)> done;
};
std::mutex JobMutex;
std::condition_variable JobSignal;
std::deque<Job> Jobs;
std::deque<std::pair<std::function<void(const std::string &)>, std::string>> Finished;
int Running = 0;
bool WorkerStarted = false;

void WorkerLoop()
{
	while (true) {
		Job job;
		{
			std::unique_lock<std::mutex> lock(JobMutex);
			JobSignal.wait(lock, [] { return !Jobs.empty(); });
			job = std::move(Jobs.front());
			Jobs.pop_front();
			Running++;
		}
		std::string result = job.work ? job.work() : std::string();
		{
			const std::lock_guard<std::mutex> lock(JobMutex);
			Running--;
			if (job.done)
				Finished.emplace_back(std::move(job.done), std::move(result));
		}
		JobSignal.notify_all();
	}
}

// Tests (and players who want it) keep the game off the network entirely.
bool NetworkOff()
{
	const char *env = std::getenv("DEVILUTIONX_WARPZONE_OFFLINE");
	return env != nullptr && std::string_view(env) == "1";
}

std::string EncodeKey(std::string_view text)
{
	std::string out;
	for (const unsigned char c : text) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.') {
			out += static_cast<char>(c);
		} else {
			char buf[4];
			std::snprintf(buf, sizeof(buf), "_%02x", c);
			out += buf;
		}
	}
	return out;
}

std::string DecodeKey(std::string_view text)
{
	std::string out;
	for (size_t i = 0; i < text.size(); i++) {
		if (text[i] == '_' && i + 2 < text.size()) {
			out += static_cast<char>(std::strtol(std::string(text.substr(i + 1, 2)).c_str(), nullptr, 16));
			i += 2;
		} else {
			out += text[i];
		}
	}
	return out;
}

} // namespace

bool Linked()
{
#ifdef DEVILUTIONX_WARPZONE
	return true;
#else
	return false;
#endif
}

bool IsLaunchArgument(std::string_view arg, bool *takesValue)
{
	if (arg.substr(0, 11) != "--warpzone-")
		return false;
	const std::string_view name = arg.substr(11);
	if (takesValue != nullptr)
		*takesValue = name == "players" || name == "handoff" || name == "join" || name == "code" || name == "secret" || name == "room";
	return true;
}

void ReadLaunch(int argc, char **argv)
{
#ifdef DEVILUTIONX_WARPZONE
#ifdef __ANDROID__
	// The Android launcher's players (or its device key), passed on by the activity:
	// seat 1 plays as the player picked in the launcher.
	if (const char *players = std::getenv("WARPZONE_ANDROID_PLAYERS"); players != nullptr && *players != '\0') {
		if (wz_adopt_players(players) < 0)
			LogWarn("Warpzone: launcher players not adopted: {}", LastError());
	} else if (const char *identity = std::getenv("WARPZONE_ANDROID_IDENTITY"); identity != nullptr && *identity != '\0') {
		if (wz_adopt_identity(identity) < 0)
			LogWarn("Warpzone: launcher identity not adopted: {}", LastError());
	}
#endif
	const std::string json = Buffer([&](char *buf, size_t cap) { return wz_warp_launch_json(argc, const_cast<const char *const *>(argv), buf, cap); });
	const wzjson::Value launch = wzjson::Parse(json);
	WarpLaunch = launch["warp"].truthy();
	Players.clear();
	for (const wzjson::Value &p : launch["players"].array)
		if (p.isString())
			Players.push_back(p.string);
	for (const wzjson::Value &p : launch["handoff"]["players"].array) {
		HandoffDevices.emplace_back(p["device"].str(), static_cast<int>(p["seat"].num(-1)));
		if (launch["players"].size() == 0 && p["account"].isString())
			Players.push_back(p["account"].string);
	}
	if (const char *env = std::getenv("DEVILUTIONX_WARP"); env != nullptr)
		WarpLaunch = std::string_view(env) == "1";
	Tracker = wz_input_tracker_new(0);
	LogInfo("Warpzone {}: warp mode {}, {} launch player(s)", wz_version(), WarpLaunch ? "on" : "off", Players.size());
#else
	(void)argc;
	(void)argv;
#endif
}

bool WarpMode()
{
	return WarpLaunch;
}

const std::vector<std::string> &LaunchPlayers()
{
	return Players;
}

std::string HandoffDevice(size_t seat)
{
	for (const auto &[device, s] : HandoffDevices) {
		if (s == static_cast<int>(seat))
			return device;
	}
	return {};
}

int VolumeFromGain(float gain)
{
	// The game's volume is logarithmic: 1000 mB of attenuation halves the
	// amplitude, and the option's range of 1600 maps onto 10000 mB.
	if (gain <= 0.0001F)
		return VOLUME_MIN;
	const double option = std::log10(gain) * 3321.9281 / 6.25;
	const int rounded = static_cast<int>(std::lround(option / 100.0) * 100);
	return std::clamp(rounded, VOLUME_MIN, VOLUME_MAX);
}

void ApplyCommonSettings()
{
#ifdef DEVILUTIONX_WARPZONE
	if (const char *env = std::getenv("DEVILUTIONX_OWN_SETTINGS"); env != nullptr && std::string_view(env) == "1")
		return;
#ifdef __ANDROID__
	// The Android launcher passes them as an intent extra; without it, the game's own.
	const char *extra = std::getenv("WARPZONE_ANDROID_SETTINGS");
	if (extra == nullptr)
		return;
	const std::string json = extra;
#else
	const std::string json = Buffer([](char *buf, size_t cap) { return wz_settings_json(buf, cap); });
#endif
	const wzjson::Value s = wzjson::Parse(json);
	if (!s.isObject())
		return;
	Options &options = GetOptions();
	// Applied before the window and the language exist: they start with these.
	OptionEntryBase::SuppressChangeHandlers = true;
	const std::string display = s["display"].str("borderless");
	// Borderless and exclusive fullscreen are one setting here: the game
	// always fills the desktop at its own resolution when fullscreen.
#ifndef __ANDROID__
	options.Graphics.fullscreen.SetValue(display != "windowed");
#endif
#ifndef USE_SDL1
	if (s["vsync"].type == wzjson::Value::Type::Bool)
		options.Graphics.frameRateControl.SetValue(s["vsync"].boolean ? FrameRateControl::VerticalSync : FrameRateControl::CPUSleep);
#endif
	const float master = static_cast<float>(s["volume"]["master"].num(1));
	const float music = static_cast<float>(s["volume"]["music"].num(0.8));
	const float effects = static_cast<float>(s["volume"]["effects"].num(1));
	options.Audio.musicVolume.SetValue(VolumeFromGain(wz_volume_gain(master) * wz_volume_gain(music)));
	options.Audio.soundVolume.SetValue(VolumeFromGain(wz_volume_gain(master) * wz_volume_gain(effects)));
	const std::string language = s["language"].str("auto");
	if (language != "auto" && !language.empty()) {
		static const std::map<std::string, std::string, std::less<>> Codes {
			{ "en", "en" },
			{ "de", "de" },
			{ "fr", "fr" },
			{ "es", "es" },
			{ "ru", "ru" },
			{ "zh-Hans", "zh_CN" },
			{ "zh-Hant", "zh_TW" },
			{ "pt-BR", "pt_BR" },
			{ "it", "it" },
			{ "pl", "pl" },
			{ "ja", "ja" },
			{ "ko", "ko" },
			{ "cs", "cs" },
			{ "uk", "uk" },
		};
		if (const auto it = Codes.find(language); it != Codes.end())
			options.Language.code = it->second;
	}
	OptionEntryBase::SuppressChangeHandlers = false;
	LogInfo("Warpzone common settings applied: display {}, language {}", display, language);
#endif
}

// ---- input mode -----------------------------------------------------------

std::string DeviceString(SDL_JoystickID device)
{
#if !defined(USE_SDL1) && !defined(USE_SDL3)
	SDL_Joystick *joystick = SDL_JoystickFromInstanceID(device);
	if (joystick == nullptr)
		return {};
	char guid[64];
	SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick), guid, sizeof(guid));
	return std::string("pad:") + guid + "#" + std::to_string(device);
#else
	return "pad:" + std::to_string(device);
#endif
}

uint32_t PadFamilyOfDevice(SDL_JoystickID device)
{
#if defined(DEVILUTIONX_WARPZONE) && !defined(USE_SDL1) && !defined(USE_SDL3)
	SDL_Joystick *joystick = SDL_JoystickFromInstanceID(device);
	if (joystick == nullptr)
		return 0;
	char guid[64];
	SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick), guid, sizeof(guid));
	uint32_t family = wz_pad_family_from_guid(guid);
	if (family == 0) {
		if (const char *name = SDL_JoystickName(joystick); name != nullptr)
			family = wz_pad_family_from_name(name);
	}
	return family;
#else
	(void)device;
	return 0;
#endif
}

void TrackInputEvent(const SDL_Event &event)
{
#if defined(DEVILUTIONX_WARPZONE) && !defined(USE_SDL1) && !defined(USE_SDL3)
	if (Tracker == nullptr)
		return;
	switch (event.type) {
	case SDL_CONTROLLERDEVICEADDED:
		wz_input_pad_connected(Tracker, 0);
		break;
	case SDL_CONTROLLERDEVICEREMOVED:
		wz_input_pad_disconnected(Tracker);
		break;
	case SDL_CONTROLLERBUTTONDOWN:
		wz_input_pad(Tracker, PadFamilyOfDevice(event.cbutton.which));
		break;
	case SDL_JOYBUTTONDOWN:
		wz_input_pad(Tracker, PadFamilyOfDevice(event.jbutton.which));
		break;
	case SDL_CONTROLLERAXISMOTION:
		if (std::abs(event.caxis.value) > 16000)
			wz_input_pad(Tracker, PadFamilyOfDevice(event.caxis.which));
		break;
	case SDL_KEYDOWN:
		wz_input_key(Tracker);
		break;
	case SDL_MOUSEMOTION:
		wz_input_mouse_moved(Tracker, static_cast<float>(event.motion.xrel), static_cast<float>(event.motion.yrel));
		break;
	case SDL_MOUSEBUTTONDOWN:
		wz_input_mouse_button(Tracker);
		break;
	default:
		break;
	}
#else
	(void)event;
#endif
}

Hints CurrentHints()
{
#ifdef DEVILUTIONX_WARPZONE
	if (Tracker == nullptr)
		return Hints::Pad;
	switch (wz_input_hints(Tracker)) {
	case 0: return Hints::None;
	case 1: return Hints::Keys;
	default: return Hints::Pad;
	}
#else
	return Hints::Pad;
#endif
}

uint32_t CurrentPadFamily()
{
#ifdef DEVILUTIONX_WARPZONE
	return Tracker != nullptr ? wz_input_family(Tracker) : 0;
#else
	return 0;
#endif
}

// ---- accounts ---------------------------------------------------------------

namespace {

Account ToAccount(const wzjson::Value &v)
{
	Account a;
	a.id = v["id"].str();
	a.pending = v["username"].isNull() && v["pending_name"].isString();
	a.name = v["username"].str(v["pending_name"].str());
	a.conflict = v["name_conflict"].truthy();
	a.lastUsed = static_cast<int64_t>(v["last_used"].num());
	return a;
}

} // namespace

namespace {
// Menus ask for names every frame: the list is read again at most once a second
// and whenever this game changed it.
std::vector<Account> AccountCache;
uint32_t AccountCacheTicks = 0;
} // namespace

void InvalidateAccounts()
{
	AccountCache.clear();
}

std::vector<Account> Accounts()
{
	const uint32_t now = SDL_GetTicks();
	if (!AccountCache.empty() && now - AccountCacheTicks < 1000)
		return AccountCache;
	std::vector<Account> out;
#ifdef DEVILUTIONX_WARPZONE
	const wzjson::Value list = wzjson::Parse(Take(wz_accounts_list()));
	for (const wzjson::Value &v : list.array)
		out.push_back(ToAccount(v));
	std::stable_sort(out.begin(), out.end(), [](const Account &a, const Account &b) { return a.lastUsed > b.lastUsed; });
#endif
	if (out.empty())
		out.push_back({ "primary", {}, false, false, 0 });
	AccountCache = out;
	AccountCacheTicks = now;
	return out;
}

std::string AccountName(std::string_view id)
{
	for (const Account &a : Accounts()) {
		if (a.id == id)
			return a.name;
	}
	return {};
}

std::string PrimarySeatAccount()
{
	if (!Players.empty())
		return Players.front();
#ifdef DEVILUTIONX_WARPZONE
	if (std::string active = Take(wz_accounts_active()); !active.empty())
		return active;
#endif
	return "primary";
}

std::string AccountSaveDir(std::string_view id)
{
#ifdef DEVILUTIONX_WARPZONE
	std::string dir = Take(wz_accounts_save_dir(std::string(id).c_str(), std::string(GameId).c_str()));
	if (dir.empty()) {
		LogError("Warpzone: no save folder for account {}: {}", id, LastError());
		return {};
	}
	if (dir.back() != '/' && dir.back() != '\\')
		dir += DIRECTORY_SEPARATOR_STR;
	return dir;
#else
	(void)id;
	return {};
#endif
}

void SetActiveAccount(std::string_view id)
{
#ifdef DEVILUTIONX_WARPZONE
	if (wz_accounts_set_active(std::string(id).c_str()) != 0)
		LogError("Warpzone: could not make {} the current player: {}", id, LastError());
#else
	(void)id;
#endif
}

namespace {

// The files of the game's save data in the old shared folder: hero saves
// (single_/multi_/spawn_/share_, any extension a mod uses) and the stash.
bool IsLegacySaveFile(std::string_view name)
{
	for (const std::string_view prefix : { "single_", "multi_", "spawn_", "share_", "stash" }) {
		if (name.substr(0, prefix.size()) == prefix)
			return true;
	}
	return false;
}

} // namespace

void AdoptLegacySaves(std::string_view id, const std::string &prefPath, const std::string &configPath)
{
#ifdef DEVILUTIONX_WARPZONE
	// The library copies a whole folder; the shared one may also hold MPQs,
	// mods, screenshots and machine files. Only the save data goes, through a
	// staging folder, and only until it was handed over once.
	const std::string marker = prefPath + "warpzone-saves-adopted.txt";
	if (FileExists(marker))
		return;
	const std::string staging = prefPath + "warpzone-legacy-saves" DIRECTORY_SEPARATOR_STR;
	RecursivelyCreateDir(staging.c_str());
	size_t files = 0;
	for (const std::string &name : ListFiles(prefPath.c_str())) {
		if (!IsLegacySaveFile(name))
			continue;
		CopyFileOverwrite((prefPath + name).c_str(), (staging + name).c_str());
		files++;
	}
	if (const std::string ini = configPath + "diablo.ini"; FileExists(ini)) {
		CopyFileOverwrite(ini.c_str(), (staging + "diablo.ini").c_str());
		files++;
	}
	const int result = wz_accounts_adopt_legacy_saves(std::string(id).c_str(), std::string(GameId).c_str(), staging.c_str());
	for (const std::string &name : ListFiles(staging.c_str()))
		RemoveFile((staging + name).c_str());
	std::error_code ec;
#ifdef _WIN32
	std::filesystem::remove(std::filesystem::path(ToWideChar(staging.substr(0, staging.size() - 1)).get()), ec);
#else
	std::filesystem::remove(std::filesystem::path(staging.substr(0, staging.size() - 1)), ec);
#endif
	if (result < 0) {
		LogError("Warpzone: the saves of the shared folder could not be copied to account {}: {}", id, LastError());
		return;
	}
	LogInfo("Warpzone: {} save file(s) of the shared folder {}", files, result == 1 ? StrCat("copied to account ", id) : std::string("were handed over before"));
	if (FILE *f = OpenFile(marker.c_str(), "wb"); f != nullptr) {
		std::fputs("The hero saves and diablo.ini of this folder were copied to the first Warpzone account's save folder.\n", f);
		std::fclose(f);
	}
#else
	(void)id;
	(void)prefPath;
	(void)configPath;
#endif
}

bool IsValidAccountName(std::string_view name)
{
	if (name.size() < 3 || name.size() > 16)
		return false;
	return std::all_of(name.begin(), name.end(), [](char c) {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
	});
}

std::optional<Account> CreateAccount(std::string_view name, std::string *error)
{
#ifdef DEVILUTIONX_WARPZONE
	InvalidateAccounts();
	const std::string json = Take(wz_accounts_create(std::string(name).c_str()));
	if (json.empty()) {
		if (error != nullptr)
			*error = LastError();
		return std::nullopt;
	}
	return ToAccount(wzjson::Parse(json));
#else
	(void)name;
	if (error != nullptr)
		*error = "Warpzone is not available in this build";
	return std::nullopt;
#endif
}

std::optional<Account> LinkAccountBlocking(std::string_view code, std::string *error)
{
#ifdef DEVILUTIONX_WARPZONE
	if (NetworkOff()) {
		if (error != nullptr)
			*error = "offline";
		return std::nullopt;
	}
	const std::string json = Take(wz_accounts_link(std::string(code).c_str(), nullptr));
	if (json.empty()) {
		if (error != nullptr)
			*error = LastError();
		return std::nullopt;
	}
	return ToAccount(wzjson::Parse(json));
#else
	(void)code;
	if (error != nullptr)
		*error = "Warpzone is not available in this build";
	return std::nullopt;
#endif
}

void TouchAccount(std::string_view id)
{
#ifdef DEVILUTIONX_WARPZONE
	InvalidateAccounts();
	wz_accounts_touch(std::string(id).c_str());
#else
	(void)id;
#endif
}

std::string AccountHero(std::string_view id)
{
#ifdef DEVILUTIONX_WARPZONE
	const wzjson::Value s = wzjson::Parse(Take(wz_accounts_settings(std::string(id).c_str(), std::string(GameId).c_str())));
	return s["hero"].str();
#else
	(void)id;
	return {};
#endif
}

void SetAccountHero(std::string_view id, std::string_view heroName)
{
#ifdef DEVILUTIONX_WARPZONE
	const std::string account(id);
	const std::string game(GameId);
	wzjson::Value s = wzjson::Parse(Take(wz_accounts_settings(account.c_str(), game.c_str())));
	if (!s.isObject())
		s = wzjson::Value::Obj();
	if (s["hero"].str() == heroName)
		return;
	s.set("hero", wzjson::Value::Str(std::string(heroName)));
	wz_accounts_set_settings(account.c_str(), game.c_str(), wzjson::Write(s).c_str());
#else
	(void)id;
	(void)heroName;
#endif
}

// ---- background ---------------------------------------------------------------

void RunInBackground(std::function<std::string()> work, std::function<void(const std::string &)> done)
{
	{
		const std::lock_guard<std::mutex> lock(JobMutex);
		if (!WorkerStarted) {
			std::thread(WorkerLoop).detach();
			WorkerStarted = true;
		}
		Jobs.push_back({ std::move(work), std::move(done) });
	}
	JobSignal.notify_all();
}

void PollBackground()
{
	std::deque<std::pair<std::function<void(const std::string &)>, std::string>> finished;
	{
		const std::lock_guard<std::mutex> lock(JobMutex);
		finished.swap(Finished);
	}
	for (auto &[done, result] : finished)
		done(result);
}

bool BackgroundBusy()
{
	const std::lock_guard<std::mutex> lock(JobMutex);
	return !Jobs.empty() || Running > 0;
}

void FinishBackground(uint32_t maxMs)
{
	std::unique_lock<std::mutex> lock(JobMutex);
	JobSignal.wait_for(lock, std::chrono::milliseconds(maxMs), [] { return Jobs.empty() && Running == 0; });
}

void StartSessionSync(const std::vector<std::string> &accounts)
{
#ifdef DEVILUTIONX_WARPZONE
	if (NetworkOff())
		return;
	RunInBackground([accounts]() {
		// Claims names created offline, then sends queued writes and fetches
		// what changed. Offline, both return quickly and everything stays queued.
		wz_string_free(wz_accounts_reconcile(nullptr));
		for (const std::string &account : accounts) {
			char *report = wz_sync_fetch(account.c_str(), std::string(GameId).c_str(), nullptr);
			if (report != nullptr) {
				// Settings are taken as they come; newer hero saves are offered
				// in the join list ("from the cloud"), never replaced unasked.
				if (std::string_view(report).find("\"needs_prompt\":true") != std::string_view::npos)
					wz_sync_resolve(account.c_str(), std::string(GameId).c_str(), "newest", nullptr);
				wz_string_free(report);
			}
		}
		return std::string();
	},
	    nullptr);
#else
	(void)accounts;
#endif
}

// ---- hero saves ------------------------------------------------------------------

std::string HeroBlobName(std::string_view heroName)
{
	// Save names are 1-64 of A-Z a-z 0-9 . _ - : "hero.multi.Ada", "hero.multi-hf.Ada".
	std::string prefix = gbIsSpawn ? "share" : "multi";
	if (gbIsHellfire)
		prefix += "-hf";
	std::string name = "hero." + prefix + "." + EncodeKey(heroName);
	if (name.size() > 64)
		name.resize(64); // the hero's own name is in the save's meta as well
	return name;
}

std::vector<CloudHero> CloudHeroes(std::string_view account)
{
	std::vector<CloudHero> out;
#ifdef DEVILUTIONX_WARPZONE
	const wzjson::Value saves = wzjson::Parse(Take(wz_sync_saves(std::string(account).c_str(), std::string(GameId).c_str())));
	const std::string prefix = HeroBlobName("");
	for (const wzjson::Value &s : saves.array) {
		const std::string name = s["name"].str();
		const std::string state = s["state"].str();
		if (name.compare(0, prefix.size(), prefix) != 0)
			continue;
		if (state != "cloud" && state != "cloud_newer")
			continue;
		CloudHero hero;
		hero.blob = name;
		hero.state = state;
		hero.heroName = s["meta"]["hero"].str(DecodeKey(std::string_view(name).substr(prefix.size())));
		hero.title = s["meta"]["title"].str(hero.heroName);
		out.push_back(std::move(hero));
	}
#else
	(void)account;
#endif
	return out;
}

bool DownloadHeroBlocking(std::string_view account, std::string_view blob, const std::string &savePath, std::string *error)
{
#ifdef DEVILUTIONX_WARPZONE
	if (NetworkOff()) {
		if (error != nullptr)
			*error = "offline";
		return false;
	}
	const std::string json = Take(wz_sync_download_blob(std::string(account).c_str(), std::string(GameId).c_str(), std::string(blob).c_str(), nullptr));
	const wzjson::Value path = wzjson::Parse(json);
	const std::string from = path.isString() ? path.string : path["path"].str();
	if (from.empty()) {
		if (error != nullptr)
			*error = json.empty() ? LastError() : json;
		return false;
	}
	// What a download replaces is kept next to it, never lost.
	if (FileExists(savePath.c_str())) {
		const std::string backup = savePath + ".before-cloud-" + std::to_string(static_cast<long long>(std::time(nullptr)));
		CopyFileOverwrite(savePath.c_str(), backup.c_str());
		if (!FileExists(backup.c_str())) {
			if (error != nullptr)
				*error = "could not back up the local save";
			return false;
		}
	}
	CopyFileOverwrite(from.c_str(), savePath.c_str());
	if (!FileExists(savePath.c_str())) {
		if (error != nullptr)
			*error = "could not write the save";
		return false;
	}
	return true;
#else
	(void)account;
	(void)blob;
	(void)savePath;
	if (error != nullptr)
		*error = "Warpzone is not available in this build";
	return false;
#endif
}

void RegisterHeroSave(std::string_view account, std::string_view heroName, const std::string &savePath, std::string_view title)
{
#ifdef DEVILUTIONX_WARPZONE
	wzjson::Value meta = wzjson::Value::Obj();
	meta.set("title", wzjson::Value::Str(std::string(title)));
	meta.set("hero", wzjson::Value::Str(std::string(heroName)));
	const int rc = wz_sync_put_blob(std::string(account).c_str(), std::string(GameId).c_str(), HeroBlobName(heroName).c_str(), savePath.c_str(), wzjson::Write(meta).c_str());
	if (rc != 0)
		LogInfo("Warpzone: hero save not registered: {}", LastError());
#else
	(void)account;
	(void)heroName;
	(void)savePath;
	(void)title;
#endif
}

bool AlwaysUpload(std::string_view account)
{
#ifdef DEVILUTIONX_WARPZONE
	const wzjson::Value status = wzjson::Parse(Take(wz_sync_status(std::string(account).c_str(), std::string(GameId).c_str())));
	return status["prefs"]["upload"].str() == "always";
#else
	(void)account;
	return false;
#endif
}

void SetAlwaysUpload(std::string_view account)
{
#ifdef DEVILUTIONX_WARPZONE
	const std::string acc(account);
	const wzjson::Value status = wzjson::Parse(Take(wz_sync_status(acc.c_str(), std::string(GameId).c_str())));
	wzjson::Value prefs = status["prefs"].isObject() ? status["prefs"] : wzjson::Value::Obj();
	prefs.set("upload", wzjson::Value::Str("always"));
	wz_sync_set_prefs(acc.c_str(), std::string(GameId).c_str(), wzjson::Write(prefs).c_str());
#else
	(void)account;
#endif
}

bool HeroNeedsUpload(std::string_view account, std::string_view blob)
{
#ifdef DEVILUTIONX_WARPZONE
	const wzjson::Value saves = wzjson::Parse(Take(wz_sync_saves(std::string(account).c_str(), std::string(GameId).c_str())));
	for (const wzjson::Value &s : saves.array) {
		if (s["name"].str() == blob) {
			const std::string state = s["state"].str();
			return state == "local" || state == "local_newer";
		}
	}
	return false;
#else
	(void)account;
	(void)blob;
	return false;
#endif
}

void UploadHeroesInBackground(std::string_view account, std::vector<std::string> blobs)
{
#ifdef DEVILUTIONX_WARPZONE
	if (NetworkOff())
		return;
	RunInBackground([acc = std::string(account), blobs = std::move(blobs)]() {
		for (const std::string &blob : blobs)
			wz_string_free(wz_sync_upload_blob(acc.c_str(), std::string(GameId).c_str(), blob.c_str(), nullptr));
		wz_string_free(wz_sync_flush(acc.c_str(), std::string(GameId).c_str(), nullptr));
		return std::string();
	},
	    nullptr);
#else
	(void)account;
	(void)blobs;
#endif
}

// ---- warp state -----------------------------------------------------------------

namespace {

std::string PlayerSetKey(const std::vector<std::string> &accounts)
{
#ifdef DEVILUTIONX_WARPZONE
	std::vector<std::string> sorted = accounts;
	std::sort(sorted.begin(), sorted.end());
	std::string csv;
	for (const std::string &a : sorted) {
		if (!csv.empty())
			csv += ',';
		csv += a;
	}
	return Buffer([&](char *buf, size_t cap) { return wz_warp_player_set_key(csv.c_str(), buf, cap); });
#else
	(void)accounts;
	return {};
#endif
}

} // namespace

std::optional<WarpState> LoadWarpState(const std::vector<std::string> &accounts)
{
#ifdef DEVILUTIONX_WARPZONE
	const std::string key = PlayerSetKey(accounts);
	for (const std::string &account : accounts) {
		const wzjson::Value all = wzjson::Parse(Take(wz_sync_get(account.c_str(), std::string(GameId).c_str(), "_wz.warp")));
		const wzjson::Value &state = all[key];
		if (!state.isObject())
			continue;
		WarpState out;
		out.hellfire = state["settings"]["hellfire"].truthy();
		out.difficulty = static_cast<int>(state["settings"]["difficulty"].num());
		for (const wzjson::Value &h : state["save"]["heroes"].array)
			out.heroes.push_back(h.str());
		return out;
	}
#else
	(void)accounts;
#endif
	return std::nullopt;
}

void SaveWarpState(const std::vector<std::string> &accounts, const WarpState &state)
{
#ifdef DEVILUTIONX_WARPZONE
	const std::string key = PlayerSetKey(accounts);
	wzjson::Value entry = wzjson::Value::Obj();
	entry.set("mode", wzjson::Value::Str("offline-coop"));
	wzjson::Value settings = wzjson::Value::Obj();
	settings.set("hellfire", wzjson::Value::Bool(state.hellfire));
	settings.set("difficulty", wzjson::Value::Num(state.difficulty));
	entry.set("settings", std::move(settings));
	wzjson::Value heroes = wzjson::Value::Arr();
	for (const std::string &h : state.heroes)
		heroes.push(wzjson::Value::Str(h));
	wzjson::Value save = wzjson::Value::Obj();
	save.set("heroes", std::move(heroes));
	entry.set("save", std::move(save));
	entry.set("updated_at", wzjson::Value::Num(static_cast<double>(std::time(nullptr))));
	for (const std::string &account : accounts) {
		wzjson::Value all = wzjson::Parse(Take(wz_sync_get(account.c_str(), std::string(GameId).c_str(), "_wz.warp")));
		if (!all.isObject())
			all = wzjson::Value::Obj();
		all.set(key, entry);
		wz_sync_set(account.c_str(), std::string(GameId).c_str(), "_wz.warp", wzjson::Write(all).c_str(), 1);
	}
#else
	(void)accounts;
	(void)state;
#endif
}

// ---- switching ------------------------------------------------------------------

std::vector<SwitchableGame> SwitchableGamesBlocking()
{
	std::vector<SwitchableGame> out;
#ifdef DEVILUTIONX_WARPZONE
	const std::string json = Buffer([](char *buf, size_t cap) { return wz_warp_switchable_json(std::string(GameId).c_str(), nullptr, buf, cap); });
	for (const wzjson::Value &g : wzjson::Parse(json).array) {
		if (g["id"].str() == GameId)
			continue;
		out.push_back({ g["id"].str(), g["name"].str(g["id"].str()), g["installed"].truthy() });
	}
#endif
	return out;
}

bool SwitchGame(std::string_view to, const std::vector<SwitchPlayer> &players, std::string *error)
{
#ifdef DEVILUTIONX_WARPZONE
	wzjson::Value list = wzjson::Value::Arr();
	for (const SwitchPlayer &p : players) {
		wzjson::Value v = wzjson::Value::Obj();
		v.set("account", wzjson::Value::Str(p.account));
		v.set("device", wzjson::Value::Str(p.device));
		v.set("seat", wzjson::Value::Num(p.seat));
		list.push(std::move(v));
	}
	if (wz_warp_switch(std::string(GameId).c_str(), std::string(to).c_str(), wzjson::Write(list).c_str(), "null") == 0)
		return true;
	if (error != nullptr)
		*error = LastError();
	return false;
#else
	(void)to;
	(void)players;
	if (error != nullptr)
		*error = "Warpzone is not available in this build";
	return false;
#endif
}

// ---- warp menu bindings -------------------------------------------------------------

namespace {

struct BindingCache {
	std::vector<MenuBinding> bindings;
	uint32_t holdMs = 800;
	bool loaded = false;
};
BindingCache Bindings;

void LoadBindings()
{
	if (Bindings.loaded)
		return;
	Bindings.loaded = true;
#ifdef DEVILUTIONX_WARPZONE
	const wzjson::Value v = wzjson::Parse(Buffer([](char *buf, size_t cap) { return wz_warp_menu_bindings_json(buf, cap); }));
	for (const wzjson::Value &b : v["bindings"].array)
		Bindings.bindings.push_back({ b["action"].str(), b["label"].str(), b["button"].str(), b["key"].str(), b["hold"].truthy() });
	Bindings.holdMs = static_cast<uint32_t>(v["hold_ms"].num(800));
#endif
	if (Bindings.bindings.empty()) {
		Bindings.bindings = {
			{ "resume", "Resume", "south", "key:esc", false },
			{ "change_mode", "Change mode", "north", "key:M", false },
			{ "switch_game", "Switch game", "west", "key:G", false },
			{ "players", "Players", "rb", "key:P", false },
			{ "quit_to_menu", "Quit to menu", "east", "key:Q", true },
		};
	}
}

} // namespace

const std::vector<MenuBinding> &WarpMenuBindings()
{
	LoadBindings();
	return Bindings.bindings;
}

uint32_t WarpMenuHoldMs()
{
	LoadBindings();
	return Bindings.holdMs;
}

// ---- glyphs -------------------------------------------------------------------------

const GlyphImage *Glyph(std::string_view name, uint32_t height, uint32_t family)
{
#ifdef DEVILUTIONX_WARPZONE
	static std::map<std::tuple<std::string, uint32_t, uint32_t>, GlyphImage> Cache;
	auto key = std::make_tuple(std::string(name), height, family);
	if (const auto it = Cache.find(key); it != Cache.end())
		return it->second.width != 0 ? &it->second : nullptr;
	GlyphImage &img = Cache[key];
	wz_glyph_style style {};
	style.family = family;
	style.pixel_art = height < 20 ? 1 : 0;
	const std::string n(name);
	const uint32_t width = wz_glyph_width(n.c_str(), height, &style);
	if (width == 0)
		return nullptr;
	img.rgba.resize(static_cast<size_t>(width) * height * 4);
	if (wz_glyph_render(n.c_str(), height, &style, img.rgba.data(), img.rgba.size()) == 0)
		return nullptr;
	img.width = width;
	img.height = height;
	return &img;
#else
	(void)name;
	(void)height;
	(void)family;
	return nullptr;
#endif
}

} // namespace devilution::wz
