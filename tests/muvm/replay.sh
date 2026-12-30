#!/bin/bash
# replay.sh N.fs...: compile dumped Doom shaders again (nothing runs on the GPU); statistics, OUT=file, asm with ASM=1
D=${D:-$HOME/Games/doom2016/shaders}; l=; for n in "$@"; do l=$l${l:+,}$D/$n; done
[ -n "$ASM" ] && export AGX_APPLE9_ASM=1
HK_G15_REPLAY_OUT=$OUT AGX_APPLE9_STATS=1 HK_G15_REPLAY_SHADERS=$l ~/.local/bin/g15-vk $HOME/codex/g15-build/vulkan-test/vkcompute 2>&1
