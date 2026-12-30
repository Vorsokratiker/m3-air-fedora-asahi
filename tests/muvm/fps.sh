#!/bin/bash
# fps.sh BINARY: unthrottled vkcube, 200 then 3200 frames; the difference gives the rate
export MESA_SHADER_CACHE_DISABLE=1
t(){ local a=$(date +%s%N); "$1" --wsi xcb --width 1280 --height 800 --present_mode 0 --c $2 >/dev/null 2>&1; echo $(( ($(date +%s%N)-a)/1000000 )); }
a=$(t $1 200); b=$(t $1 3200); echo "$1: 200 frames ${a} ms, 3200 frames ${b} ms -> $(( 3000*1000/(b-a) )) fps"
