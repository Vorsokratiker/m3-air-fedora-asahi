#!/bin/bash
# fpstest.sh: while Doom runs, switch its frame limit every 5 minutes (24, none, ...) and log it with
# clock, temperature, power and frame rate every second; afterwards the limit is 24
G=$HOME/Games/doom2016; W=$HOME/codex/g15-build/muvm; H=/sys/class/hwmon/hwmon2; s=$SECONDS; o=$G/bench/fpstest-$(date +%H%M%S).log
for h in /sys/class/hwmon/hwmon*; do [ "$(cat $h/name)" = macsmc_hwmon ] && H=$h; done
while systemctl --user is-active -q winetest; do
  c=24; [ $(((SECONDS-s)/300%2)) = 1 ] && c=0; [ "$(cat $G/maxfps)" = $c ] || echo $c > $G/maxfps
  p=$(sudo -n awk '/^pstate_actual/{split($1,a,"=");print a[2]}' /sys/kernel/debug/asahi/g15_accounting)
  echo "$(date +%T) cap=$c pstate=$p temp=$(cat $H/temp4_input) sys=$(cat $H/power1_input) fps=$(tail -c 200000 $W/vm.out | grep -aoE '[0-9.]+ fps *$' | tail -1 | cut -d' ' -f1)"; sleep 1
done > $o; echo 24 > $G/maxfps
