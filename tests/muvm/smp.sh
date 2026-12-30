#!/bin/bash
A=/sys/kernel/debug/asahi/g15_accounting; H=/sys/class/hwmon/hwmon2; end=$((EPOCHSECONDS+$1))
while [ $EPOCHSECONDS -lt $end ]; do
 p=$(awk '/^pstate_actual/{print $1" "$2}' $A); b=$(awk -F= '/^job_gate_busy/{print $2}' $A)
 c=$(cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq | awk '{printf "%d/",$1/1000}')
 echo "$(date +%T) $p busy=$b sys=$(($(cat $H/power1_input)/100000)) ac=$(($(cat $H/power2_input)/100000)) heatpipe=$(($(cat $H/power3_input)/100000)) wifi=$(($(cat $H/temp4_input)/1000)) nand=$(($(cat $H/temp1_input)/1000)) chg=$(($(cat $H/temp3_input)/1000)) cpu=$c bat=$(cat /sys/class/power_supply/macsmc-battery/power_now)"; sleep 0.8
done
