#!/bin/bash
# vmx.sh PROGRAM...: an x86_64 program in the VM (FEX) on our x86 Vulkan driver
W=$HOME/codex/g15-build/muvm
export CMD="export LD_LIBRARY_PATH= VK_DRIVER_FILES=$W/mesa-x86_64/share/vulkan/icd.d/asahi_icd.x86_64.json:$W/mesa-i686/share/vulkan/icd.d/asahi_icd.i686.json; FEXBash -c '$*'"
exec $W/vm.sh
