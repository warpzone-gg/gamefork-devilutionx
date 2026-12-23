#!/usr/bin/env bash
# Builds a DevilutionX Couch Co-op release package for one platform.
#
#   Packaging/warpzone/build-release.sh <linux|windows|macos|android> [version]
#   Packaging/warpzone/build-release.sh libwarpzone <target>   (prints the package's folder)
#
# The version defaults to the newest "## x.y.z" section of CHANGELOG.md.
# Output: build/dist/diablo-splitscreen-<version>-{linux-x86_64.tar.gz,windows-x64.zip,
# macos-universal.tar.gz,android.apk}. Used by .github/workflows/release.yml and
# just as well on a Linux machine (linux, windows, android) or a Mac (macos).
#
# Toolchains and libwarpzone are downloaded once into .tools/ (or $WZ_TOOLS):
# xPack GCC 14 for Linux, llvm-mingw for Windows, and libwarpzone from the Warpzone
# platform's GitHub releases at the version pinned below, checked against its
# SHA256SUMS. No game data is ever packaged: players bring their own DIABDAT.MPQ.
#
# Environment:
#   JOBS                       parallel compile jobs (default 2, the number of CPUs in CI)
#   DIABLO_SPLITSCREEN_REPORT_URL  optional fault report endpoint; release builds have none
#   ANDROID_HOME               Android SDK with sdkmanager (android)
#   ANDROID_KEYSTORE, ANDROID_KEYSTORE_PASSWORD  release signing key (android, alias "diablo");
#                              without them the APK is signed with a throwaway key
set -euo pipefail

what="${1:?usage: $0 <linux|windows|macos|android> [version]}"
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
if [ "$what" = libwarpzone ]; then
	version=0.0.0
else
	version="${2:-$(sed -n 's/^## \([0-9][0-9.]*\)$/\1/p' CHANGELOG.md | head -n1)}"
fi
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "no version (CHANGELOG.md needs a '## x.y.z' section)" >&2; exit 2; }
tools="${WZ_TOOLS:-$root/.tools}"
# Not dist/: DevilutionX takes a top-level dist/ folder for a source distribution.
dist="$root/build/dist"
name="diablo-splitscreen-$version"
if [ -n "${JOBS:-}" ]; then jobs="$JOBS"
elif [ "${CI:-}" = true ]; then jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu)"
else jobs=2; fi
report_url="${DIABLO_SPLITSCREEN_REPORT_URL:-}"
mkdir -p "$tools/dl" "$dist"

WZ_VER=0.3.84
WZ_RELEASES=https://github.com/warpzone-gg/warpzone/releases/download
GCC_VER=14.2.0-2
GCC_SHA=d27b09c677cefde24bdaacdde045d35ea1a391fbb5b4525d057e1974af912c4d
MINGW_VER=20261020
NDK_VER=29.0.14206865
CMAKE_ANDROID_VER=3.31.6

sha256() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

# libwarpzone for one target, checked against the platform release's SHA256SUMS.
fetch_libwarpzone() {
	local target="$1" ext=tar.gz dir="$tools/libwarpzone-$WZ_VER-$1"
	[[ $target == *windows* ]] && ext=zip
	if [ ! -f "$dir/lib/libwarpzone.a" ]; then
		local f="libwarpzone-$WZ_VER-$target.$ext"
		curl -fsSL -o "$tools/dl/$f" "$WZ_RELEASES/v$WZ_VER/$f"
		curl -fsSL -o "$tools/dl/libwarpzone-$WZ_VER-SHA256SUMS" "$WZ_RELEASES/v$WZ_VER/SHA256SUMS"
		(cd "$tools/dl" && grep " $f\$" "libwarpzone-$WZ_VER-SHA256SUMS" | sha256 -c -)
		if [ "$ext" = zip ]; then python3 -I -m zipfile -e "$tools/dl/$f" "$tools/"; else tar -C "$tools" -xzf "$tools/dl/$f"; fi
		rm -f "$tools/dl/$f"
	fi
	wz_dir="$dir"
}

# What every package carries besides the game: the licences and the how-to-play page.
copy_docs() {
	cp LICENSE.md docs/LOCAL-COOP.md Packaging/resources/LICENSE.CC-BY.txt Packaging/resources/LICENSE.OFL.txt "$1/"
	mkdir -p "$1/libwarpzone"
	cp "$wz_dir/LICENSE-APACHE" "$wz_dir/LICENSE-MIT" "$wz_dir/THIRD-PARTY-NOTICES.html" "$1/libwarpzone/"
}

common_flags() {
	flags=(-DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DDISCORD_INTEGRATION=OFF
		"-DDIABLO_SPLITSCREEN_VERSION=$version" "-DDEVILUTIONX_WARPZONE_DIR=$wz_dir")
	if [ -n "$report_url" ]; then
		flags+=(-DDEVILUTIONX_FAULT_REPORTS=ON "-DDIABLO_SPLITSCREEN_REPORT_URL=$report_url")
	fi
}

build_linux() {
	local gcc_dir="$tools/xpack-gcc-$GCC_VER"
	if [ ! -x "$gcc_dir/bin/g++" ]; then
		local f="xpack-gcc-$GCC_VER-linux-x64.tar.gz"
		curl -fsSL -o "$tools/dl/$f" "https://github.com/xpack-dev-tools/gcc-xpack/releases/download/v$GCC_VER/$f"
		echo "$GCC_SHA  $tools/dl/$f" | sha256sum -c -
		tar -C "$tools" -xzf "$tools/dl/$f"
		rm -f "$tools/dl/$f"
	fi
	if [ ! -x "$tools/linuxdeploy-x86_64.AppImage" ]; then
		curl -fsSL -o "$tools/linuxdeploy-x86_64.AppImage" \
			https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
		chmod +x "$tools/linuxdeploy-x86_64.AppImage"
	fi
	export APPIMAGE_BUILDER="$tools/linuxdeploy-x86_64.AppImage"
	# AppImages unpack themselves into TMPDIR, and /tmp may be mounted noexec.
	export TMPDIR="$root/build/tmp"
	mkdir -p "$TMPDIR"
	fetch_libwarpzone x86_64-linux-gnu
	common_flags
	local b=build/release-linux
	# xPack's default stack guard symbol does not exist in glibc, hence the tls guard.
	CC="$gcc_dir/bin/gcc" CXX="$gcc_dir/bin/g++" cmake -S. -B"$b" -G Ninja "${flags[@]}" \
		-DDEVILUTIONX_SYSTEM_LIBSODIUM=OFF -DDEVILUTIONX_STATIC_LIBSODIUM=ON -DDEVILUTIONX_SYSTEM_BZIP2=OFF \
		-DCMAKE_INSTALL_PREFIX=/usr \
		"-DCMAKE_C_FLAGS=-mstack-protector-guard=tls" "-DCMAKE_CXX_FLAGS=-mstack-protector-guard=tls" \
		"-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc"
	cmake --build "$b" --parallel "$jobs"
	rm -rf "$b/AppDir"
	Packaging/nix/AppImage.sh "$b"
	local stage="$b/pkg" dir="$b/pkg/diablo-splitscreen"
	rm -rf "$stage"
	mkdir -p "$dir"
	mv devilutionx.appimage "$dir/devilutionx.AppImage"
	chmod +x "$dir/devilutionx.AppImage"
	sed -e "s|@VERSION@|$version|" -e "s|@REPORT_URL@|$report_url|" \
		Packaging/warpzone/linux/diablo-splitscreen.sh > "$dir/diablo-splitscreen.sh"
	chmod +x "$dir/diablo-splitscreen.sh"
	copy_docs "$dir"
	"$dir/devilutionx.AppImage" --appimage-extract-and-run --version 2>&1 | grep DevilutionX
	tar -C "$stage" -czf "$dist/$name-linux-x86_64.tar.gz" diablo-splitscreen
}

build_windows() {
	local mingw_dir="$tools/llvm-mingw-$MINGW_VER-ucrt-ubuntu-22.04-x86_64"
	if [ ! -x "$mingw_dir/bin/x86_64-w64-mingw32-clang++" ]; then
		local f="llvm-mingw-$MINGW_VER-ucrt-ubuntu-22.04-x86_64.tar.xz"
		curl -fsSL -o "$tools/dl/$f" "https://github.com/mstorsjo/llvm-mingw/releases/download/$MINGW_VER/$f"
		tar -C "$tools" -xJf "$tools/dl/$f"
		rm -f "$tools/dl/$f"
	fi
	fetch_libwarpzone x86_64-windows-gnu
	common_flags
	local b=build/release-windows
	LLVM_MINGW_ROOT="$mingw_dir" PATH="$mingw_dir/bin:$PATH" cmake -S. -B"$b" -G Ninja "${flags[@]}" \
		-DCMAKE_TOOLCHAIN_FILE="$root/Packaging/warpzone/llvm-mingw64.toolchain.cmake" \
		-DSCREEN_READER_INTEGRATION=OFF \
		-DDEVILUTIONX_SYSTEM_LIBSODIUM=OFF -DDEVILUTIONX_STATIC_LIBSODIUM=ON -DDEVILUTIONX_SYSTEM_BZIP2=OFF \
		-DDEVILUTIONX_SYSTEM_ZLIB=OFF -DDEVILUTIONX_SYSTEM_SDL2=OFF -DDEVILUTIONX_STATIC_SDL2=ON \
		-DDEVILUTIONX_SYSTEM_SDL_IMAGE=OFF -DDEVILUTIONX_STATIC_SDL_IMAGE=ON
	PATH="$mingw_dir/bin:$PATH" cmake --build "$b" --parallel "$jobs" --target devilutionx
	local stage="$b/pkg" dir="$b/pkg/diablo-splitscreen"
	rm -rf "$stage"
	mkdir -p "$dir/mods"
	cp "$b/devilutionx.exe" "$dir/"
	"$mingw_dir/bin/llvm-strip" "$dir/devilutionx.exe"
	cp "$b/devilutionx.mpq" "$dir/"
	cp "$b"/mods/*.mpq "$dir/mods/"
	# Runtime DLLs of llvm-mingw, if the exe needs any (libc++ and unwind are static).
	for dll in $("$mingw_dir/bin/llvm-objdump" -p "$dir/devilutionx.exe" | sed -n 's/^ *DLL Name: //p'); do
		if [ -f "$mingw_dir/x86_64-w64-mingw32/bin/$dll" ]; then cp "$mingw_dir/x86_64-w64-mingw32/bin/$dll" "$dir/"; fi
	done
	copy_docs "$dir"
	rm -f "$dist/$name-windows-x64.zip"
	(cd "$stage" && python3 -I -m zipfile -c "$dist/$name-windows-x64.zip" diablo-splitscreen)
}

# One universal (Apple Silicon and Intel) app; every library is built from source.
# Signed ad hoc: there is no Apple developer account, so it is not notarized.
build_macos() {
	fetch_libwarpzone universal-apple-darwin
	common_flags
	local b=build/release-macos
	cmake -S. -B"$b" -G Ninja "${flags[@]}" \
		"-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" \
		-DDEVILUTIONX_SYSTEM_SDL2=OFF -DDEVILUTIONX_STATIC_SDL2=ON \
		-DDEVILUTIONX_SYSTEM_SDL_IMAGE=OFF -DDEVILUTIONX_STATIC_SDL_IMAGE=ON \
		-DDEVILUTIONX_SYSTEM_SDL_AUDIOLIB=OFF -DDEVILUTIONX_SYSTEM_LIBSODIUM=OFF -DDEVILUTIONX_STATIC_LIBSODIUM=ON \
		-DDEVILUTIONX_SYSTEM_BZIP2=OFF -DDEVILUTIONX_SYSTEM_LUA=OFF \
		-DDEVILUTIONX_SYSTEM_ZLIB=ON -DZLIB_ROOT="$(xcrun --show-sdk-path)/usr" \
		-DDEVILUTIONX_SYSTEM_LIBPNG=OFF -DDEVILUTIONX_STATIC_LIBPNG=ON -DPNG_HARDWARE_OPTIMIZATIONS=OFF -DPNG_ARM_NEON=off -DPNG_INTEL_SSE=off \
		-DBUILD_ASSETS_MPQ=OFF -DBUILD_MOD_MPQS=OFF
	cmake --build "$b" --parallel "$jobs" --target devilutionx
	local stage="$b/pkg" app="$b/pkg/DevilutionX Couch Co-op.app"
	rm -rf "$stage"
	mkdir -p "$stage"
	cp -R "$b/devilutionx.app" "$app"
	lipo -info "$app/Contents/MacOS/devilutionx"
	if otool -L "$app/Contents/MacOS/devilutionx" | grep -E '/(opt|usr/local)/'; then
		echo "the app links libraries outside the system" >&2
		exit 1
	fi
	mkdir -p "$app/Contents/Resources/licenses"
	copy_docs "$app/Contents/Resources/licenses"
	codesign --force --deep --sign - "$app"
	codesign --verify --verbose "$app"
	# Smoke test: the packaged app starts (the runner's own architecture) and knows its version.
	"$app/Contents/MacOS/devilutionx" --version 2>&1 | grep DevilutionX
	tar -C "$stage" -czf "$dist/$name-macos-universal.tar.gz" "DevilutionX Couch Co-op.app"
}

build_android() {
	local sdk="${ANDROID_HOME:?ANDROID_HOME must point to an Android SDK}"
	local sdkmanager="$sdk/cmdline-tools/latest/bin/sdkmanager"
	if [ ! -d "$sdk/ndk/$NDK_VER" ] || [ ! -d "$sdk/cmake/$CMAKE_ANDROID_VER" ] || [ ! -d "$sdk/build-tools/35.0.0" ]; then
		yes | "$sdkmanager" --licenses >/dev/null || true
		"$sdkmanager" "platforms;android-35" "build-tools;35.0.0" "ndk;$NDK_VER" "cmake;$CMAKE_ANDROID_VER" >/dev/null
	fi
	fetch_libwarpzone aarch64-linux-android
	export PATH="$sdk/cmake/$CMAKE_ANDROID_VER/bin:$PATH"
	# The NDK's CMake build runs Ninja with this many jobs.
	export CMAKE_BUILD_PARALLEL_LEVEL="$jobs"
	export DevilutionX_Android_StagingDirectory="$root/build/android-cxx"
	local props=(-PwzVersion="$version" -PwzLibDir="$wz_dir" -PwzAbis=arm64-v8a)
	[ -n "$report_url" ] && props+=(-PwzReportUrl="$report_url")
	(cd android-project &&
		printf 'sdk.dir=%s\ncmake.dir=%s\n' "$sdk" "$sdk/cmake/$CMAKE_ANDROID_VER" > local.properties &&
		./gradlew --no-daemon --max-workers="$jobs" "${props[@]}" assembleRelease)

	local key="${ANDROID_KEYSTORE:-}" pass="${ANDROID_KEYSTORE_PASSWORD:-}"
	if [ -z "$key" ]; then
		echo "warning: no ANDROID_KEYSTORE, signing with a throwaway key (it cannot update an installed app)" >&2
		key="$tools/throwaway-android.jks" pass=throwaway
		[ -f "$key" ] || keytool -genkeypair -keystore "$key" -alias diablo -keyalg RSA -keysize 4096 \
			-validity 36500 -storepass "$pass" -keypass "$pass" -dname "CN=Diablo Splitscreen test build"
	fi
	local bt="$sdk/build-tools/35.0.0" out="$dist/$name-android.apk"
	"$bt/zipalign" -f -p 4 android-project/app/build/outputs/apk/release/app-release-unsigned.apk "$out.tmp"
	"$bt/apksigner" sign --ks "$key" --ks-pass "pass:$pass" --ks-key-alias diablo --out "$out" "$out.tmp"
	rm -f "$out.tmp" "$out.idsig"
	"$bt/apksigner" verify "$out"
	"$bt/aapt2" dump badging "$out" | grep -E "^package|^application-label:"
}

case "$what" in
linux) build_linux ;;
windows) build_windows ;;
macos) build_macos ;;
android) build_android ;;
libwarpzone) fetch_libwarpzone "${2:?which target}" >&2; echo "$wz_dir"; exit 0 ;;
*) echo "unknown platform $what" >&2; exit 2 ;;
esac
ls -l "$dist"/"$name"-*
