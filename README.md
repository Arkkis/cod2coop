# cod2coop

Two-player co-op for the Call of Duty 2 campaign (`CoD2SP_s.exe`, your own copy of the game). In development: both players are in the
mission and see each other; the second player can fight, but looks stiff to the other player.

The host runs the mission. The second player is a real player on the host's game, and their own game shows the host's world live.

## Build
`git submodule update --init`, then `./build.sh` (needs `i686-w64-mingw32-g++`) makes `build/d3d9.dll`; put it beside the game's exe with a `d3d9.ini`:

    [coop]
    role=host      ; or guest
    online=1       ; host: open the router and make an invite code (written to coop-invite.txt beside the game)
    join=XXXX-XXXX ; guest: the host's invite code, or an address

Without `online` the guest joins by address, UDP port 27015 (`COOP_PORT` changes it). Logs: `coop.log`, `coop-net.log`.

## How it talks
- `src/frame.cpp`: a world frame (20 a second) carries only what changed since the newest frame the guest confirmed.
- `src/net.cpp`: the link, on the GTA co-op mods' transport (`core/`). Frames may be lost; one-off messages arrive once, in order.
- `src/coop.cpp`: the second player on the host, and the live playback on the guest. `src/engine.cpp`, `src/main.cpp`: hooks, video, logging.

## Test
- `tools/pair.sh <seconds>`: host and guest hidden on one Linux PC, both recorded (`sandbox/`). `MAP=` picks the mission.
- `COOP_SIMLAG=ms[,jitter]`, `COOP_SIMLOSS=percent`, `COOP_SIMRATE=bytes per second`: a bad line, set for each side.
- `tests/frametest.cpp`: the frame packer on frames recorded with `COOP_DUMP=file`.

MIT licence. zlib (`third_party/zlib`) has its own. No game files are included.
