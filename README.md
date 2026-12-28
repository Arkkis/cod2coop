# cod2coop

Two-player co-op for the whole Call of Duty 2 campaign (`CoD2SP_s.exe`, your own copy of the game, version 1.3). The host runs the mission. The
second player is a real player on the host's game, and their own game shows the host's world live.

A fan project: not made, supported or approved by Activision or Infinity Ward. Call of Duty is a trademark of Activision.

## Install
Both players download `cod2coop.zip` of the same version from the Releases page, unpack it and run the installer:
- Windows: `install.bat` (`uninstall.bat` removes the mod)
- Linux, Steam Proton: `bash install.sh` (`bash install.sh --uninstall`). No launch option is needed.

It finds the game through Steam's library list, checks that it is the version the mod is made for, and puts one file, `d3d9.dll`, beside the game. Another mod's `d3d9.dll` is kept and put back.

From 0.1.1 on the mod updates itself: when the game starts and a newer version is out, a window shows what is new, with **Install**, **Not now** and **Skip this version**. Both players should install it.

The files are not signed, so Windows may warn ("Windows protected your PC": **More info**, **Run anyway**), and an antivirus program may complain about a
`d3d9.dll` that loads into a game. If you would rather not trust the download, build it yourself (below).

## Play
1. Host: main menu, **Co-op**, **Host**. Give the invite code to your friend (**Copy** puts it on the clipboard; it is also in `coop-invite.txt` beside the game).
2. Friend: **Co-op**, type or paste the code, **Join**. An address works too (UDP port 27015).
   On the same network or VPN no code is needed: the host sets **When you host, play over** to **same network**, the friend leaves the code empty and presses **Join**.
3. Host: start or resume a mission. It opens on the other game by itself, also when the friend joins in the middle.
   At the start the host's mission waits up to 20 seconds for the friend's game to load, and shows a countdown.
   In the first mission both players see their co-op keys for a few seconds.

- A downed player gets up when the other holds USE beside them for three seconds; a short break does not start it over. Both screens show the time left for that: 60 seconds, which the host can change on the **Co-op** page.
  After that the downed player dies, the mission fails and the last checkpoint loads, as it does when both are down. Whoever lies where the other cannot get to, as in a blown up bunker or in the back of a truck, is brought out beside them. A downed player can also give up: holding USE for three seconds loads the last checkpoint.
- The co-op key (**T**), tapped, marks the enemy or the place you look at on both screens. Held for two seconds, until the bar is full, it brings the friend to the host.
- The compass shows the other player as a light blue arrow, red while they are down.
- The host's **F5** saves the game (three saves take turns; not while a player is down or badly hurt), **F9** held for a second loads the last save.
- A checkpoint also saves while the players are far apart: each keeps their own place. No checkpoint is saved while a player is down: it waits until both are up.
- If the friend leaves or the line drops, the host plays on, and the friend's game keeps trying to come back. If the host quits, the **Co-op** page opens on the friend's screen and says so.
  Each start of the host's game makes a new invite code and the old one stops working: after a restart, give the friend the new one, to enter on the **Co-op** page.
- Co-op keeps its own saves (`main/players/<profile>/coop`) and its own last save. The host's saves of playing alone are neither used nor overwritten.
- Only the host can restart the mission, save or load; the friend's game says so.
- The game goes on while the Escape menu is open, for both players.
- Use the same version of the mod on both PCs. If they differ, the Co-op page says who has the older one and what to do. **Check for update** there looks for a newer version at any time.
- **Report bug** on the Co-op page (Escape opens the menu during a mission) shows your log in a window of its own, where you can write what went wrong. **Send** sends it.
  The other player is then told: if they press **Report bug** within five minutes, their log goes with yours.
- To play alone again, press **Stop co-op** on the Co-op page. The game restarts, after asking.

Every setting is on the Co-op page, which keeps them in `d3d9.ini` beside the game. A key can be a letter, a digit or F1 to F12.

## Safety and privacy
Play only with people you trust. Your game reads the other game's messages with its own old code, which was not written with an attacker in mind; the mod checks what it can.
- **With an invite code** (the default) only somebody who has the code can join, and every packet carries a check made with the code's key. Packets are not encrypted.
  Hosting asks the router to open UDP port 27015 (UPnP).
- **Without a code** anybody who can reach UDP port 27015 on your PC can join. The mod does not open the router then. Use it only on your own network or a VPN, never with the port forwarded.

Invite codes go through a server of the mod's author, `crash.arkkis.com`. It gets the host's public address and port (they are the code), and the friend's when they join, so that the two games find each other.
It keeps them in memory only: a code for 5 minutes after the host last renewed it, a friend's address for 2 minutes.

When the game starts it asks GitHub for the list of the mod's releases, so GitHub sees your address, as when you open its page. **At the start, look for a newer version** on the Co-op page turns that off.
An update is downloaded from GitHub only when you press **Install**, and is used only if it matches the release's checksum.

Reports go to the same server as the invite codes, and only when you press **Send**. They are kept until the author deletes them, without the sender's address. A report holds the log, the versions of the game, the mod and Windows, the names of other mods, and your note.
User and computer names, network addresses, mail addresses and links are taken out first; the window shows exactly what is sent.

## Troubleshooting
Everything named here is beside the game (Steam: right-click the game, **Manage**, **Browse local files**).
- **No Co-op in the main menu**: `d3d9.dll` is missing. Some antivirus programs remove it: put it back with the installer and allow the file. The mod is made for
  `CoD2SP_s.exe` of version 1.3, not for the multiplayer game. Steam's works, and so does a disc version whose program holds the same code; the installer checks it. For a game outside Steam give its folder: `install.bat -Game "C:\path\to\Call of Duty 2"`, `bash install.sh "/path/to/Call of Duty 2"`.
- **The friend cannot connect**: allow the game in both firewalls (private and public networks). If it still fails, forward UDP port 27015 to the host's PC in the router (only with the invite code on), or use a VPN such as Tailscale or ZeroTier.
- **No host found without a code**: the host must have **When you host, play over** on **same network**, and both must be on the same network. If a VPN does not pass the search on, type the host's address there as the code.
- **The page says that the versions differ**: the one with the older version restarts the game and presses **Check for update** on the Co-op page, or both install the same `cod2coop.zip`.
- **The game crashed or froze**: a window asks whether to send a report, once the game has ended. `coop-crash-report.txt` keeps a copy; `coop-crash.txt` or `coop-freeze.txt` says where it happened.
  If you send logs by hand (`coop.log`, `coop-net.log`, `coop.prev.log` from the game before), names and addresses are still in them.

## Build
`git submodule update --init`, then `./build.sh` (needs `i686-w64-mingw32-g++`) makes `build/d3d9.dll`, and `build/test/d3d9.dll`, which can also do what only tests need (`COOP_TEST`). `tools/package.sh` makes `build/cod2coop.zip`.

GitHub builds every push that touches the mod (`.github/workflows/build.yml`), and such a push to `main` also releases: a development build while `CHANGELOG.md` has something
under Unreleased, else the version in `VERSION`, once. To release: run `tools/pair.sh`, give the entries under Unreleased a heading with the version, push. Then raise `VERSION`.

## How it talks
- `src/frame.cpp`: a world frame (20 a second) carries only what changed since the newest frame the guest confirmed.
- `src/net.cpp`: the link, on the GTA co-op mods' transport (`core/`). Frames may be lost; one-off messages arrive once, in order.
- `src/host.cpp`: player 2 in the host's game, their inputs, and the stream. `src/playback.cpp`: the guest plays it live and sends its inputs.
- On the host: `src/place.cpp` where player 2 stands and rides, `src/health.cpp` hits, going down and helping up, `src/lag.cpp` player 2's shots land where they saw the target, up to 250 ms ago, `src/scripts.cpp` the mission's scripts for two players, `src/checkpoint.cpp` saves and restarts, `src/body.cpp` the players' bodies and weapons, `src/settings.cpp` game settings the mission changes.
- On both: `src/sound.cpp` what each player hears.
- `src/coop.cpp`: start, menu actions, each frame. `src/tag.cpp`: the other player's name, marks and the co-op key. `src/menu.cpp`: the Co-op page. `src/engine.cpp`, `src/main.cpp`: hooks, video, logging. `src/report.cpp`: crash and freeze reports. `src/bugreport.cpp`: Report bug; the window and the sending are `core/src/crashwatch.cpp`. `src/game.h`: the game's memory by name. `src/coop.h`: what the co-op files share.

## Test
The tools need Linux, Steam running, GE-Proton, `gamescope` and `ffmpeg`. They find the game and GE-Proton through Steam (`COD2_DIR=` and `PROTON=` override) and use the test build.
- `tools/pair.sh <seconds>`: host and guest hidden on one Linux PC, both recorded (`sandbox/`). `MAP=` picks the mission. Ends with PASS, or FAIL and why (`tools/check.py`): a crash, a short run, a lost link, or a guest
  whose place, health, weapon or objectives differ from the host's.
- `COOP_SIMLAG=ms[,jitter]`, `COOP_SIMLOSS=percent`, `COOP_SIMRATE=bytes per second`, `COOP_SIMSTALL=every,length` in ms: a bad line, set for each side.
- `COOP_CRASHURL=http://127.0.0.1:PORT/v1/report` turns the reports on in a test, for a `core/server/crashd.py` of your own; without it a test sends none.
- `tests/frametest.cpp`: the frame packer on frames recorded with `COOP_DUMP=file`, also damaged ones.

MIT licence. zlib (`third_party/zlib`) has its own. No game files are included.
