#!/bin/bash
# play-doom.sh: DOOM (2016) for playing (menu entry): savegame backup, external monitor, larger TVB
# frame limit from the file maxfps (0 = none), while it starts, 2.4 GHz limit of the fast cores (doom.sh); no recording of jobs, no time limit in practice
W=$HOME/codex/g15-build/muvm; G=$HOME/Games/doom2016; A=/sys/kernel/debug/asahi/g15_tvb_blocks
say(){ notify-send -a "DOOM (2016)" -i $G/doom.png "DOOM (2016)" "$1"; }
exec 9> $G/.play.lock; flock -n 9 || { say "Doom is already running."; exit 1; }
systemctl --user is-active -q winetest && { say "Doom or another test in the VM is already running."; exit 1; }
say "Starting, this takes about half a minute."
B=$G/saves; mkdir -p $B; cp -a "$G/prefix/drive_c/users/$USER/Saved Games/id Software/DOOM/base" $B/$(date +%Y%m%d-%H%M%S); ls -d $B/* | head -n -10 | xargs -r -d '\n' rm -r
$W/tomonitor.sh
back(){ echo 0 | sudo -n tee $A > /dev/null; }; trap back EXIT
echo 160 | sudo -n tee $A > /dev/null; S=$SECONDS
WINEDEBUG=-all WENV="MESA_VK_WSI_MAX_FPS=$G/maxfps MESA_VK_WSI_PRINT_FPS=1 HK_LOG=0 HK_G15_PRINT_FAILED=0 MESA_SHADER_CACHE_DISABLE=0 MESA_SHADER_CACHE_DIR=$G/shadercache" $W/doom.sh 43200 > $G/play.log 2>&1 9>&- &
p=$!; [ -f $G/fpstest ] && { rm $G/fpstest; (sleep 15; exec $W/fpstest.sh) 9>&- & }
for i in $(seq 75); do kill -0 $p 2>/dev/null || break; sleep 1; done; back
wait $p
[ $((SECONDS-S)) -lt 40 ] && say "Doom ended right after the start. Details: $G/play.log"
exit 0
