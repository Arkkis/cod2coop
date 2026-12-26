#!/bin/bash
# tools/stop.sh <name>: ends only this sandbox's game (own Wine prefix, own gamescope)
root="$(cd "$(dirname "$0")/.." && pwd)"
PROTON="${PROTON:-$HOME/.steam/steam/compatibilitytools.d/GE-Proton11-1/proton}"; W="$(dirname "$PROTON")/files/bin/wineserver"
WINEPREFIX="$root/sandbox/$1/prefix/pfx" "$W" -k; sleep 1
for p in $(pgrep -x 'gamescope|gamescope-wl|gamescopereaper'); do [ "$(readlink /proc/$p/cwd)" = "$root/sandbox/$1/game" ] && kill -9 $p; done
