#!/bin/bash
# tools/run.sh <name> <seconds> [game args...] -- the user's own CoD2SP_s.exe, hidden (gamescope headless), in sandbox/<name>/ with its own Proton prefix.
# The Steam install is only linked, never written.
root="$(cd "$(dirname "$0")/.." && pwd)"; name=$1; t=$2; shift 2
G="${COD2_DIR:-/games/SteamLibrary/steamapps/common/Call of Duty 2}"
PROTON="${PROTON:-$HOME/.steam/steam/compatibilitytools.d/GE-Proton11-1/proton}"
r="$root/sandbox/$name"; mkdir -p "$r/game/main" "$r/prefix"
cp -n "$G"/*.exe "$G"/*.dll "$G"/localization.txt "$G"/version.inf "$G"/*.bmp "$r/game/" 2>/dev/null
ln -sfn "$G/miles" "$r/game/miles"; for f in "$G"/main/*.iwd; do ln -sf "$f" "$r/game/main/"; done
dll="${DLL:-$root/build/d3d9.dll}"; [ -f "$dll" ] && cp "$dll" "$r/game/d3d9.dll"
export STEAM_COMPAT_DATA_PATH="$r/prefix" STEAM_COMPAT_CLIENT_INSTALL_PATH="$HOME/.local/share/Steam" SteamAppId=2630 SteamGameId=2630 PROTON_LOG=${PROTON_LOG:-0} PROTON_LOG_DIR="$r"
export WINEDLLOVERRIDES="${OVERRIDES-d3d9=n,b;winemenubuilder.exe=d}"
cd "$r/game" || exit 1
mkdir -p main/players/coop; printf coop > main/players/active.txt; [ -f main/players/coop/config.cfg ] || printf 'seta com_introPlayed "1"\nseta com_recommendedSet "1"\nseta r_fullscreen "0"\nseta r_mode "1280x720"\nseta com_maxfps "60"\n' > main/players/coop/config.cfg
# test runs are silent; COOP_SOUND=1 turns the sound on
if [ -z "$COOP_SOUND" ]; then sed -i '/snd_volume/d' main/players/coop/config.cfg; echo 'seta snd_volume "0"' >> main/players/coop/config.cfg; set -- +set snd_volume 0 "$@"; else sed -i '/snd_volume/d' main/players/coop/config.cfg; fi
# no crash window and nothing to the real server; COOP_CRASHURL= is a crashd.py of the test's own (core/server)
touch d3d9.ini; sed -i 's/\r$//; /^\[crash\]$/d; /^report=/d; /^url=/d' d3d9.ini; printf '[crash]\nreport=%s\nurl=%s\n' "$([ -n "$COOP_CRASHURL" ] && echo ask || echo off)" "${COOP_CRASHURL:-http://127.0.0.1:9/}" >> d3d9.ini
rm -f coop.log main/console.log __CoD2SP_s # the last one is the "did not close properly" marker, which opens a dialog
if [ -n "$VIDEO" ]; then # raw frames go through a pipe to ffmpeg
	rm -f video.raw; mkfifo video.raw; export COOP_VIDEO=video.raw
	ffmpeg -nostdin -loglevel error -y -f rawvideo -pix_fmt bgr0 -s 1280x720 -r 30 -i video.raw -c:v h264_nvenc -pix_fmt yuv420p -cq 24 "$VIDEO" 2> "$r/ffmpeg.log" &
	ff=$!
fi
env -u DISPLAY -u WAYLAND_DISPLAY gamescope --backend headless -W 1280 -H 720 -w 1280 -h 720 -- bash -c '
	unset WAYLAND_DISPLAY; [ -n "$DISPLAY" ] || exit 1; [ "$DISPLAY" != "$1" ] || exit 1; w=$2; shift 2; "$@"; WINEPREFIX="$STEAM_COMPAT_DATA_PATH/pfx" "$w" -k' x "${DISPLAY:-}" "$(dirname "$PROTON")/files/bin/wineserver" \
	timeout -k 5 "$t" "$PROTON" waitforexitandrun ./CoD2SP_s.exe "$@" > "$r/run.log" 2>&1
WINEPREFIX="$r/prefix/pfx" "$(dirname "$PROTON")/files/bin/wineserver" -k 2>/dev/null
[ -n "$VIDEO" ] && { for i in 1 2 3 4 5; do kill -0 $ff 2>/dev/null || break; sleep 1; done; kill -9 $ff 2>/dev/null; wait $ff; }
exit 0
