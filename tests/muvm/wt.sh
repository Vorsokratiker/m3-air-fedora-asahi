#!/bin/bash
# wt.sh SECONDS PROGRAM.exe...: winerun.sh as a unit of its own; waits for it, then stops the VM
W=$HOME/codex/g15-build/muvm; s=$1; shift; systemctl --user stop winetest 2>/dev/null; rm -f $W/mon.out
# CPUMAX=KHZ: limit the fast CPU cores while the program runs; ExecStopPost lifts it also after a crash
L=(); [ -n "$CPUMAX" ] && L=(-p "ExecStartPre=-$W/cpulimit.sh $CPUMAX" -p "ExecStopPost=-$W/cpulimit.sh off")
rm -f $W/wine.log $W/vm.out; systemd-run "${L[@]}" --user --quiet --collect --unit=winetest --setenv=DISPLAY=$DISPLAY --setenv=XAUTHORITY=$XAUTHORITY --setenv=PREFIX=$PREFIX --setenv=MON=$MON --setenv=T=$s --setenv=N=60 --setenv=MEM=${MEM:-6000} --setenv="EXTRA=$EXTRA" --setenv=WENV="$WENV" --setenv=WINEDEBUG=$WINEDEBUG --working-directory=$PWD -p StandardOutput=file:$W/wine.log $W/winerun.sh "$@"
for i in $(seq $s); do sleep 1; systemctl --user is-active -q winetest || break; done; systemctl --user stop winetest 2>/dev/null; grep -vE "err:ole|ntoskrnl" $W/wine.log | tail -${N:-40}
