#!/bin/bash
# tools/pair.sh <seconds> -- host and guest on this PC at the same time, both recorded: sandbox/host/host.mp4, sandbox/guest/guest.mp4. Ends with PASS, or FAIL and why.
cd "$(dirname "$0")/.." || exit 1; t=$1
c="+set r_fullscreen 0 +set r_mode 1280x720 +set com_introPlayed 1 +set developer 1 +set logfile 2 +set sv_cheats 1 +set ui_autoContinue 1"
export COOP_PORT=${COOP_PORT:-27115}
COOP_ROLE=host VIDEO=$PWD/sandbox/host/host.mp4 timeout $((t + 30)) tools/run.sh host "$t" $c +map "${MAP:-moscow}" & 
COOP_ROLE=guest VIDEO=$PWD/sandbox/guest/guest.mp4 timeout $((t + 30)) tools/run.sh guest "$t" $c &
wait
tools/check.py "$t"
