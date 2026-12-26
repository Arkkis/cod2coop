# cod2coop

Two-player co-op for the whole Call of Duty 2 campaign (`CoD2SP_s.exe`, your own Steam copy of the game). The host runs the mission. The
second player is a real player on the host's game, and their own game shows the host's world live.

## Install
Both players unpack `cod2coop.zip` (`tools/package.sh` makes it) and run the installer:
- Windows: `install.bat` (`uninstall.bat` removes the mod)
- Linux, Steam Proton: `bash install.sh` (`bash install.sh --uninstall`). No launch option is needed.

It finds the game through Steam's library list and puts one file, `d3d9.dll`, beside the game. Another mod's `d3d9.dll` is kept and put back.

## Play
1. Host: main menu, **Co-op**, **Host**. Give the invite code to your friend (it is also in `coop-invite.txt` beside the game).
2. Friend: **Co-op**, type the code, **Join**. An address works too (UDP port 27015).
3. Host: start or resume a mission. It opens on the other game by itself, also when the friend joins in the middle.

- A downed player gets up when the other holds USE beside them for three seconds. Left alone, they are back after 45 seconds: player 2 beside player 1,
  player 1 where they lie. When both are down, the last checkpoint loads.
- **T**, tapped, marks the enemy or the place you look at on both screens. Held for two seconds, it brings player 2 to player 1.
- A checkpoint waits while the players are far apart. After ten seconds player 2 is brought to player 1, and the game saves.
- If the friend leaves or the line drops, the host plays on, and the friend's game keeps trying to come back. This works after a restart of the host's game too:
  the host's key is kept in `coop-host.key` (delete it to shut out everybody who has an old code).
- A checkpoint made without co-op has no second player in it: the host's mission then starts from its beginning.
- Both need the same version of the mod; the Co-op page says so if they differ.
- To play alone again, restart the game.

Hosting asks the router to open the port (UPnP) and uses a code server for the invite code. `d3d9.ini` beside the game can replace the menu:

    [coop]
    ; host or guest
    role=host
    ; host: 1 makes an invite code, 0: address only
    online=1
    ; guest: the host's invite code, or an address
    join=XXXX-XXXX
    ; host: seconds until a downed player is back without help, 0: never
    bleedout=45
    ; each player: the key for marks and for bringing player 2: a letter, a digit or F1 to F12
    key=T

Logs: `coop.log`, `coop-net.log`.

## Build
`git submodule update --init`, then `./build.sh` (needs `i686-w64-mingw32-g++`) makes `build/d3d9.dll`.

## How it talks
- `src/frame.cpp`: a world frame (20 a second) carries only what changed since the newest frame the guest confirmed.
- `src/net.cpp`: the link, on the GTA co-op mods' transport (`core/`). Frames may be lost; one-off messages arrive once, in order.
- `src/host.cpp`: player 2 in the host's game, their inputs, and the stream. `src/playback.cpp`: the guest plays it live and sends its inputs.
- On the host: `src/place.cpp` where player 2 stands and rides, `src/health.cpp` hits, going down and helping up, `src/lag.cpp` player 2's shots land where they saw the target, up to 250 ms ago, `src/scripts.cpp` the mission's scripts for two players, `src/checkpoint.cpp` saves and restarts, `src/body.cpp` the players' bodies and weapons, `src/settings.cpp` game settings the mission changes.
- `src/coop.cpp`: start, menu actions, each frame. `src/tag.cpp`: the other player's name, marks and the co-op key. `src/menu.cpp`: the Co-op page. `src/engine.cpp`, `src/main.cpp`: hooks, video, logging. `src/game.h`: the game's memory by name. `src/coop.h`: what the co-op files share.

## Test
- `tools/pair.sh <seconds>`: host and guest hidden on one Linux PC, both recorded (`sandbox/`). `MAP=` picks the mission.
- `COOP_SIMLAG=ms[,jitter]`, `COOP_SIMLOSS=percent`, `COOP_SIMRATE=bytes per second`: a bad line, set for each side.
- `tests/frametest.cpp`: the frame packer on frames recorded with `COOP_DUMP=file`.

MIT licence. zlib (`third_party/zlib`) has its own. No game files are included.
