#!/usr/bin/env python3
"""tools/check.py [seconds] -- reads the logs of the last tools/pair.sh: PASS, or FAIL and why. Exit code 1 for FAIL."""
import re, sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent / "sandbox"
want = int(sys.argv[1]) if len(sys.argv) > 1 else 0
STATE = re.compile(r"state (-?\d+): at (\S+) (\S+) (\S+) health (-?\d+) weapon (\d+) texts (\w+)")
bad, states = [], {}
for who in ("host", "guest"):
    p = root / who / "game/coop.log"
    log = p.read_text("latin1").splitlines() if p.exists() else []
    runs, seen, times = [{}], 0, []
    for l in log:
        if m := re.match(r"(\d+) ", l):
            times.append(int(m[1]))
        if re.search(r"crash(?! watch)|exception|bytes differ|value at \w+ differs|is not at|not a call|nothing received|does not unpack|snapshot too long", l, re.I):
            bad.append(f"{who}: {l}")
        if m := STATE.search(l):
            t = int(m[1])
            if runs[-1] and t <= max(runs[-1]):  # the mission again
                runs.append({})
            runs[-1][t] = ([float(x) for x in m.groups()[1:4]], int(m[5]), int(m[6]), m[7])
            seen += 1
    if not any("link up" in l for l in log):
        bad.append(f"{who}: no link")
    ran = (times[-1] - times[0]) / 1000 if times else 0
    if want and ran < want * 0.6:
        bad.append(f"{who}: ran {ran:.0f} of {want} seconds")
    if seen < 3:
        bad.append(f"{who}: only {seen} state lines")
    states[who] = runs

n, wrong = 0, {"place": 0, "health": 0, "weapon": 0, "texts": 0}
# from the end: the guest may have come in later. The last run may be cut short in either game
for h, g in zip(reversed(states["host"]), reversed(states["guest"])):
    row = 0
    for t in sorted(h.keys() & g.keys()):
        a, b = h[t], g[t]
        n += 1
        wrong["place"] += any(abs(x - y) > 1 for x, y in zip(a[0], b[0]))
        wrong["health"] += a[1] != b[1]
        wrong["weapon"] += a[2] != b[2]
        # a text travels by itself and may be a moment late
        row = row + 1 if a[3] != b[3] else 0
        wrong["texts"] += row > 2
if n < 3:
    bad.append(f"only {n} moments to compare")
bad += [f"{k} differs in {v} of {n} moments" for k, v in wrong.items() if v]
print(f"{'FAIL' if bad else 'PASS'}: {n} moments compared")
print("\n".join(bad[:20]))
sys.exit(bool(bad))
