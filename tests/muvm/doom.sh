#!/bin/bash
# doom.sh [SECONDS] [ARGS]: DOOM (2016), Vulkan version, in the VM; stops itself after SECONDS
# CPUMAX: limit of the fast CPU cores in kHz while it runs (default 2424000; empty = none)
s=${1:-300}; shift; cd ~/Games/doom2016/game
WENV="MESA_DRICONF_EXECUTABLE_OVERRIDE=DOOMx64vk.exe $WENV" MEM=${MEM:-9000} PREFIX=$HOME/Games/doom2016/prefix WINEDEBUG=${WINEDEBUG:-fixme-all} N=${N:-60} CPUMAX=${CPUMAX-2424000} exec ~/codex/g15-build/muvm/wt.sh $s DOOMx64vk.exe "$@"
