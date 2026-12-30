#!/bin/bash
# doomjobs.sh SECONDS: Doom with job times (HK_G15_PRINT_JOBS) and frame rates in vm.out, shader cache on
WINEDEBUG=-all WENV="MESA_VK_WSI_PRINT_FPS=1 HK_G15_PRINT_JOBS=1 HK_LOG=0 HK_G15_PRINT_FAILED=0 MESA_SHADER_CACHE_DISABLE=0 MESA_SHADER_CACHE_DIR=$HOME/Games/doom2016/shadercache $WENV" exec ~/codex/g15-build/muvm/doom.sh ${1:-900}
