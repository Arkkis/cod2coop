# Changelog

What changed for players, newest first. Changes not yet in a release wait under Unreleased.

## Unreleased

- The guest is no longer shut out by an invisible wall that closed behind the host. This was upstairs in the Comrade Sniper mission, and could also happen in the silo town mission and in the basement of the Moscow training mission.

## 0.1.7

- After the host loads a save, the guest no longer sees a car or another wrong model around their own gun: the guest has their hands back.

## 0.1.6

- The host no longer sees the guest as an enemy soldier: both players look like the nearest friendly soldier, also when an enemy is closer.
- When the guest joins in a pipe or another narrow place, there is more often room for them beside the host. If the two still stand inside each other, the other player's body and gun no longer fill the picture.

## 0.1.5

- The guest's game no longer stops with "No XModel loaded for item index" when a weapon lies on the ground that only the host's game had loaded, such as one from a save or from the mission before.
- Holding the co-op key in a pipe or another narrow place puts the guest on the way the host came, crouched if need be. Before, they got stuck inside the host.

## 0.1.4

- The friend can enter another invite code without restarting the game: after a wrong code, a failed join or a lost connection the Co-op page shows the box for the code again.
- The guest's shots no longer sound and kick twice.
- Stairs no longer shake the guest's view, and on the other screen a player's body no longer hops from step to step.
- The guest's game no longer crashes when the host goes on to the next level or their mission starts over: the fix in 0.1.3 did not work.
- The guest no longer hears the host's heavy breathing when the host is hurt, as if they were hurt themselves.
- The guest heals again: after a mission started over or changed, a badly hurt guest could stay hurt with a red screen, and one hit put them down.
- The guest's aim no longer gets stuck or slow after a hit that leaves them badly hurt but still on their feet.
- A bar on both screens shows how far a downed player has been helped up.
- The host no longer sees and hears themselves shoot while they are down.
- When both players are down, the guest lies down too and a line on the screen says so before the mission starts over.

## 0.1.3

- The invite code is new each time the host starts the game, and old codes stop working. After a restart of the host's game the friend needs the new code. The old key file `coop-host.key` is removed.
- Helping a downed player up works from a little further away, a short break no longer starts it over, and a line on the screen tells when it has begun.
- Beside a downed player, or looking at them, the screen names the key that helps them up.
- **Copy** beside the invite code on the Co-op page puts it on the clipboard; the friend's **Paste**, or Ctrl+V in the box, takes it from there.
- The guest's game no longer crashes when the host's mission starts over or changes at a bad moment.

## 0.1.2

- The mod also works with a disc version of the game, 1.3, when its program holds the same code as Steam's.
- The guest's picture no longer stands still when shots are fired: 0.1.0 and 0.1.1 refused every frame with a shot or a hit in it.
- The guest's game no longer runs a mission by itself for a moment when a film begins, which could crash it.

## 0.1.1

- The game looks for a newer version of the mod when it starts, shows what is new and installs it if you say so. The Co-op page can turn this off. From 0.1.0 you still update by hand, once.

## 0.1.0

The first release: the whole Call of Duty 2 campaign for two players.

- **Co-op** in the main menu: host with an invite code, or on the same network or a VPN without one.
- The friend is a real player in the host's mission, with their own weapons, health, hurt screen, sounds and music, and can join in the middle of a mission.
- A downed player can be helped up; the last checkpoint loads when both are down.
- Marks on enemies and places, the other player on the compass and by name, and a key that brings the friend to the host.
- Checkpoints, quick save and quick load for two. Co-op keeps its own saves.
- If the line drops, the host plays on and the friend's game comes back by itself.
- Crash and bug reports, sent only when you press Send.
- Installers for Windows and for Linux with Steam Proton.
