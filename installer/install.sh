#!/bin/bash
# install.sh [--uninstall] [game folder] -- puts the co-op mod (d3d9.dll) beside CoD2SP_s.exe, or takes it away. Without a folder it asks Steam's library list.
here="$(cd "$(dirname "$0")" && pwd)"; un=; [ "$1" = --uninstall ] && { un=1; shift; }
game=$1
if [ -z "$game" ]; then
	for s in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
		[ -f "$s/steamapps/libraryfolders.vdf" ] || continue
		while IFS= read -r p; do g="$p/steamapps/common/Call of Duty 2"; [ -f "$g/CoD2SP_s.exe" ] && { game=$g; break 2; }; done < <(sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$s/steamapps/libraryfolders.vdf")
	done
fi
[ -f "$game/CoD2SP_s.exe" ] || { echo "Call of Duty 2 was not found. Give its folder: $0 ${un:+--uninstall }\"/path/to/Call of Duty 2\""; exit 1; }
dll="$game/d3d9.dll"; old="$game/d3d9.dll.before-coop"
ours() { grep -aq coop_popmenu "$1"; }
fail() { echo "Could not write to $game"; exit 1; }
if [ -n "$un" ]; then
	[ -f "$dll" ] && ours "$dll" || { echo "The co-op mod is not installed in $game"; exit 0; }
	rm "$dll" || fail; [ -f "$old" ] && { mv "$old" "$dll" || fail; }
	echo "Co-op mod removed from $game"
	echo "Left there, if you used it, to delete by hand: d3d9.ini, coop-host.key, the texts and logs coop*.txt and coop*.log, main/coop-saves.dat, main/demos/coop.spd, and the co-op saves in main/players/<profile>/coop"; exit 0
fi
# the mod works with one build of the game only: the one with this time in its header (Steam), or with the same code under another header (disc)
exe="$game/CoD2SP_s.exe"; pe=$(od -An -tu4 -j60 -N4 "$exe" | tr -d ' ')
[ "$(od -An -tx4 -j$((pe + 8)) -N4 "$exe" | tr -d ' ')" = 442ca3f7 ] || [ "$(tail -c +8193 "$exe" | head -c 1470464 | sha256sum | cut -d' ' -f1)" = 3fae47e46dac9aaa515d68d58489338ebe43b65d2bff4ac047307e66c23fa680 ] || { echo "This is another version of Call of Duty 2 (CoD2SP_s.exe) than the one the co-op mod is made for: version 1.3. Nothing was changed."; exit 1; }
[ -f "$here/d3d9.dll" ] || { echo "d3d9.dll is missing beside this script."; exit 1; }
if [ -f "$dll" ] && ! ours "$dll"; then # another mod's file: kept, and put back by --uninstall
	[ -e "$old" ] && { echo "$dll belongs to another mod and $old exists already. Nothing was changed."; exit 1; }
	mv "$dll" "$old" || fail; echo "Another mod's d3d9.dll was kept as d3d9.dll.before-coop"
fi
cp "$here/d3d9.dll" "$dll.new" && mv "$dll.new" "$dll" || fail
echo "Co-op mod installed in $game"; echo "Start the game and choose Co-op in the main menu."
