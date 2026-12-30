#!/bin/bash
# build-x86.sh x86_64|i686: our Vulkan driver for x86 programs (run on the laptop)
a=$1; W=$HOME/codex/g15-build/muvm; D=$HOME/codex/g15-build/mesa-vk; B=$D/build-$a
[ -f $B/build.ninja ] || S="meson setup $B $D --cross-file=$W/cross-$a.ini --prefix=$W/mesa-$a --libdir=lib -Dbuildtype=release -Db_ndebug=true -Dgallium-drivers= -Dvulkan-drivers=asahi -Dplatforms=x11,wayland -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system -Dvideo-codecs= -Dtools= &&"
podman exec g15-compiler sh -c "cd $D && export PATH=$W/native-tools:\$PATH && $S nice ninja -j6 -C $B install" > $W/build-$a.log 2>&1; r=$?; echo "$a rc=$r"; grep -aE "ERROR|error:|undefined|FAILED" -A2 $W/build-$a.log | cut -c1-220 | head -${N:-14}; exit $r
