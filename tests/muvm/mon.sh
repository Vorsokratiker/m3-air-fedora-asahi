#!/bin/bash
# in the VM: profile Doom's threads after PROFWAIT seconds
W=$HOME/codex/g15-build/muvm; exec > $W/mon.out 2>&1
sleep ${PROFWAIT:-75}; p=$(ps -eo pid,args --sort=-time | grep -E 'DOOMx64vk.exe' | grep -v grep | head -1 | awk '{print $1}'); echo "pid $p"; cat /proc/sys/kernel/perf_event_paranoid
top -H -b -n2 -d3 -p $p | awk '/PID/{n++} n==2' | head -14
perf record -e cpu-clock -F 999 -p $p -o $W/perf.data -- sleep 10 2>&1 | tail -3
ls -la /tmp/perf-$p.map; cp /tmp/perf-$p.map $W/perf.map; cp /proc/$p/maps $W/perf.maps; echo done
