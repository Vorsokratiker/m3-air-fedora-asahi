#!/bin/bash
# cpulimit.sh KHZ|off: highest clock of the fast CPU cores (Doom: more room for the GPU before it gets too hot)
d=/sys/devices/system/cpu/cpufreq; m=0
for p in $d/policy*; do f=$(cat $p/cpuinfo_max_freq); [ $f -gt $m ] && { m=$f; P=$p; }; done
v=$1; [ "$v" = off ] && v=$m
echo $v | sudo -n tee $P/scaling_max_freq > /dev/null; echo "fast CPU cores: at most $(($(cat $P/scaling_max_freq)/1000)) MHz"
