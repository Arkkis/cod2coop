# tools/env.sh, read by the other tools: STEAM, PROTON (the newest GE-Proton for this kind of processor, or PROTON= from outside), and game: the game's folder, from Steam's library list or COD2_DIR=
for STEAM in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do [ -f "$STEAM/steamapps/libraryfolders.vdf" ] && break; done
[ -n "$PROTON" ] || PROTON="$(ls -d "$STEAM"/compatibilitytools.d/GE-Proton*/proton 2>/dev/null | grep -v aarch64 | sort -V | tail -n 1)"
game() {
	[ -n "$COD2_DIR" ] && { echo "$COD2_DIR"; return; }
	sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$STEAM/steamapps/libraryfolders.vdf" | while IFS= read -r p; do
		[ -f "$p/steamapps/common/Call of Duty 2/CoD2SP_s.exe" ] && { echo "$p/steamapps/common/Call of Duty 2"; break; }; done | grep .
}
