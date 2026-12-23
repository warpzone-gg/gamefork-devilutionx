#!/bin/bash
# Starts Diablo Splitscreen (Linux, Steam Deck). The Warpzone launcher installs and
# updates it; this script only starts the game. When the build was made with a fault
# report endpoint, a crash sends an anonymous report (version, platform, signal) without
# delaying anything; DEVILUTIONX_NO_REPORT=1 turns that off. Release builds have none.
DSS_VERSION="@VERSION@"
DSS_REPORT_URL="@REPORT_URL@"
BASEDIR="$(dirname "$(realpath "$0")")"

if [ -e /dev/fuse ]; then
    "$BASEDIR/devilutionx.AppImage" "$@"
else
    "$BASEDIR/devilutionx.AppImage" --appimage-extract-and-run "$@"
fi
rc=$?
if [ "$rc" -gt 128 ] && [ -n "$DSS_REPORT_URL" ] && [ "${DEVILUTIONX_NO_REPORT:-}" != "1" ]; then
    who="Diablo Splitscreen $DSS_VERSION Linux"
    body="{\"project\":\"diablo-splitscreen\",\"kind\":\"bug\",\"title\":\"$who: crash signal $((rc - 128))\",\"detail\":\"The game ended on signal $((rc - 128)) ($who).\",\"source\":\"$who launcher script\"}"
    (curl -fsS --max-time 8 -o /dev/null -H 'content-type: application/json' -d "$body" "$DSS_REPORT_URL" >/dev/null 2>&1 &)
fi
exit "$rc"
