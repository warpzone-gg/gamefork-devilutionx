#include "fault_report.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef DEVILUTIONX_FAULT_REPORTS
#include <csignal>

#include "utils/paths.h"
#ifdef _WIN32
#include <windows.h>
#elif defined(__ANDROID__)
#include <SDL.h>
#include <fcntl.h>
#include <jni.h>
#include <unistd.h>
#elif defined(__linux__)
#include <sys/wait.h>
#include <unistd.h>
#endif
#endif

namespace devilution {

#ifdef DEVILUTIONX_FAULT_REPORTS
namespace {

#ifndef DIABLO_SPLITSCREEN_VERSION
#define DIABLO_SPLITSCREEN_VERSION "dev"
#endif
// The fault report endpoint, set at build time (DIABLO_SPLITSCREEN_REPORT_URL).
// Empty (the default, and every release build) sends nothing.
#ifndef DIABLO_SPLITSCREEN_REPORT_URL
#define DIABLO_SPLITSCREEN_REPORT_URL ""
#endif

#ifdef _WIN32
constexpr const char *Platform = "Windows";
#elif defined(__ANDROID__)
constexpr const char *Platform = "Android";
#else
constexpr const char *Platform = "Linux";
#endif

// While the game runs, this file exists in the settings folder. A clean exit, a
// reported fatal error or a crash handler removes it; finding it at the next start
// means the last session ended without any of those (a crash nobody caught, the
// process killed, power lost). It holds nothing but a fixed word.
constexpr const char *SessionMarkerName = "fault-session.marker";
// Kept in a plain buffer so signal handlers can use it.
char SessionMarker[4096] = "";

bool ReportsEnabled()
{
	const char *optOut = std::getenv("DEVILUTIONX_NO_REPORT");
	return DIABLO_SPLITSCREEN_REPORT_URL[0] != '\0' && (optOut == nullptr || std::strcmp(optOut, "1") != 0);
}

void ClearSessionMarker()
{
	if (SessionMarker[0] != '\0')
		std::remove(SessionMarker);
}

// Only fixed text: version, platform and a category from the code. No paths,
// names, save contents or device identifiers. The category is one of our own
// literals; quotes and backslashes are dropped anyway so the JSON stays valid.
std::string ReportBody(std::string_view category)
{
	std::string clean;
	for (char c : category) {
		if (c != '"' && c != '\\' && static_cast<unsigned char>(c) >= 0x20)
			clean += c;
	}
	const std::string who = std::string("Diablo Splitscreen " DIABLO_SPLITSCREEN_VERSION " ") + Platform;
	return "{\"project\":\"diablo-splitscreen\",\"kind\":\"bug\",\"title\":\"" + who + ": " + clean
	    + "\",\"detail\":\"" + clean + " reported by the game itself (" + who
	    + ")\",\"source\":\"" + who + " fault reporter\"}";
}

// Starts a helper process that posts the report; never waits for the network.
void SendReport(std::string_view category)
{
	const std::string body = ReportBody(category);
#ifdef _WIN32
	// curl.exe ships with Windows 10 and later; inside a quoted argument \" is a quote.
	std::string escaped;
	for (char c : body) {
		if (c == '"') escaped += '\\';
		escaped += c;
	}
	std::string command = std::string("curl.exe -fsS --max-time 8 -o NUL -H \"content-type: application/json\" -d \"")
	    + escaped + "\" " + DIABLO_SPLITSCREEN_REPORT_URL;
	STARTUPINFOA start {};
	PROCESS_INFORMATION process {};
	start.cb = sizeof(start);
	if (CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process)) {
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
	}
#elif defined(__ANDROID__)
	// No curl on Android: the activity posts it on a background thread.
	auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
	auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
	if (env == nullptr || activity == nullptr)
		return;
	jclass activityClass = env->GetObjectClass(activity);
	jmethodID post = env->GetStaticMethodID(activityClass, "postFaultReport", "(Ljava/lang/String;Ljava/lang/String;)V");
	if (post != nullptr) {
		jstring url = env->NewStringUTF(DIABLO_SPLITSCREEN_REPORT_URL);
		jstring json = env->NewStringUTF(body.c_str());
		env->CallStaticVoidMethod(activityClass, post, url, json);
		env->DeleteLocalRef(json);
		env->DeleteLocalRef(url);
	}
	if (env->ExceptionCheck())
		env->ExceptionClear();
	env->DeleteLocalRef(activityClass);
	env->DeleteLocalRef(activity);
#elif defined(__linux__)
	// Double fork: the helper outlives us without becoming a zombie.
	const pid_t child = fork();
	if (child == 0) {
		if (fork() == 0) {
			execlp("curl", "curl", "-fsS", "--max-time", "8", "-o", "/dev/null", "-H", "content-type: application/json",
			    "-d", body.c_str(), DIABLO_SPLITSCREEN_REPORT_URL, static_cast<char *>(nullptr));
		}
		_exit(0);
	}
	if (child > 0)
		waitpid(child, nullptr, 0);
#else
	(void)body;
#endif
}

#ifdef _WIN32
// Windows has no launcher script around the game: an unhandled exception or an
// abort() reports here, then Windows ends the process as usual.
LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS *info)
{
	char category[64];
	std::snprintf(category, sizeof(category), "crash: exception 0x%08lX",
	    info != nullptr && info->ExceptionRecord != nullptr ? static_cast<unsigned long>(info->ExceptionRecord->ExceptionCode) : 0UL);
	ReportFault(category);
	return EXCEPTION_CONTINUE_SEARCH;
}

void OnAbort(int)
{
	ReportFault("crash: abort");
}
#elif defined(__ANDROID__)
// Android has no launcher script, and it ends apps in the background without
// notice, so a leftover marker alone is no fault here. A crash signal marks the
// marker instead (open/write are async-signal-safe); the next start reports it.
constexpr char CrashWord[] = "crash\n";

void OnCrashSignal(int sig)
{
	if (SessionMarker[0] != '\0') {
		const int fd = open(SessionMarker, O_WRONLY | O_TRUNC);
		if (fd >= 0) {
			(void)!write(fd, CrashWord, sizeof(CrashWord) - 1);
			close(fd);
		}
	}
	raise(sig); // SA_RESETHAND: delivered with the default action on return.
}
#elif defined(__linux__)
// On Linux the launcher script reports crash signals from the exit status; the
// game only removes its marker so the next start does not report it again.
void OnCrashSignal(int sig)
{
	ClearSessionMarker();
	raise(sig); // SA_RESETHAND: delivered with the default action on return.
}

// Asked to stop (Steam, the Warpzone launcher, Ctrl+C): not a fault. Remove the
// marker, then let SDL's own handler turn it into a quit as before.
constexpr int StopSignals[] = { SIGTERM, SIGINT, SIGHUP };
struct sigaction PreviousStop[3];

void OnStopSignal(int sig)
{
	ClearSessionMarker();
	for (size_t i = 0; i < 3; ++i) {
		if (StopSignals[i] != sig) continue;
		const struct sigaction &previous = PreviousStop[i];
		if ((previous.sa_flags & SA_SIGINFO) == 0 && previous.sa_handler == SIG_IGN) return;
		if ((previous.sa_flags & SA_SIGINFO) == 0 && previous.sa_handler == SIG_DFL) {
			signal(sig, SIG_DFL);
			raise(sig);
			return;
		}
		if ((previous.sa_flags & SA_SIGINFO) == 0) previous.sa_handler(sig);
		return;
	}
}
#endif

} // namespace
#endif

void ReportFault(std::string_view category)
{
#ifdef DEVILUTIONX_FAULT_REPORTS
	static bool sent = false;
	if (sent || !ReportsEnabled())
		return;
	sent = true;
	ClearSessionMarker();
	SendReport(category);
#else
	(void)category;
#endif
}

void StartFaultSession()
{
#ifdef DEVILUTIONX_FAULT_REPORTS
	if (!ReportsEnabled())
		return;
	const std::string marker = paths::PrefPath() + SessionMarkerName;
	if (marker.size() >= sizeof(SessionMarker))
		return;
	if (FILE *previous = std::fopen(marker.c_str(), "rb")) {
#ifdef __ANDROID__
		char word[8] = "";
		const bool crashed = std::fgets(word, sizeof(word), previous) != nullptr && std::strcmp(word, CrashWord) == 0;
		std::fclose(previous);
		if (crashed)
			SendReport("previous session crashed");
#else
		std::fclose(previous);
		SendReport("previous session ended unexpectedly");
#endif
	}
	FILE *file = std::fopen(marker.c_str(), "wb");
	if (file == nullptr)
		return;
	std::fputs("running\n", file);
	std::fclose(file);
	std::memcpy(SessionMarker, marker.c_str(), marker.size() + 1);
	std::atexit(ClearSessionMarker);
#ifdef _WIN32
	SetUnhandledExceptionFilter(OnUnhandledException);
	signal(SIGABRT, OnAbort);
#elif defined(__ANDROID__)
	struct sigaction crash {};
	crash.sa_handler = OnCrashSignal;
	crash.sa_flags = SA_RESETHAND;
	sigemptyset(&crash.sa_mask);
	for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT })
		sigaction(sig, &crash, nullptr);
#elif defined(__linux__)
	struct sigaction crash {};
	crash.sa_handler = OnCrashSignal;
	crash.sa_flags = SA_RESETHAND;
	sigemptyset(&crash.sa_mask);
	for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT })
		sigaction(sig, &crash, nullptr);
	struct sigaction stop {};
	stop.sa_handler = OnStopSignal;
	sigemptyset(&stop.sa_mask);
	for (size_t i = 0; i < 3; ++i)
		sigaction(StopSignals[i], &stop, &PreviousStop[i]);
#endif
#endif
}

} // namespace devilution
