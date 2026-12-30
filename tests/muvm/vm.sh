#!/bin/bash
# vm.sh PROGRAM...: run in the VM on our Vulkan driver (ARM), output in vm.out;
# reports GPU errors of the host. HOSTVIRGL=system uses Fedora's virglrenderer.
W=$HOME/codex/g15-build/muvm; I=$HOME/codex/g15-build/mesa-vk-install; 
# muvm hands a command to a VM that is still running, without the settings below
if sudo -n sh -c 'for p in /proc/[0-9]*; do readlink $p/fd/* 2>/dev/null | grep -q kvm-vm && exit 0; done; exit 1'; then echo "a VM is still running"; exit 3; fi
rm -f $W/vm.out
acc(){ sudo -n cat /sys/kernel/debug/asahi/g15_accounting | grep -oE '(crashed|completion_errors|recoveries)=[0-9]+' | tr '\n' ' '; }
printf '#!/bin/bash\ncd %q\nexec > %q 2>&1\n%s\necho "guest rc=$?"\n' "$PWD" "$W/vm.out" "${CMD:-$(printf '%q ' "$@")}" > $W/job.sh; chmod +x $W/job.sh
A=$(acc); S=$(date '+%F %T'); L=$W/virgl/lib64; [ "$HOSTVIRGL" = system ] && L=
env -u LD_PRELOAD LD_LIBRARY_PATH=$L timeout ${T:-60} muvm --mem=${MEM:-4096} --gpu-mode=drm \
  -e LD_LIBRARY_PATH=$I/lib -e HK_G15=1 -e ASAHI_G15_GRAPHICS=1 -e MESA_SHADER_CACHE_DISABLE=${NOCACHE:-1} \
  -e VK_DRIVER_FILES=$I/share/vulkan/icd.d/asahi_icd.aarch64.json $EXTRA -- $W/job.sh < /dev/null > $W/host.out 2>&1
echo "muvm rc=$?"; cat $W/vm.out | tail -${N:-40}; echo "-- host:"; grep -v "environment variable\|IPv6" $W/host.out | tail -15
B=$(acc); echo "GPU before: $A"; echo "GPU after:  $B"; sudo -n journalctl -k --since "$S" --no-pager | grep -iE 'asahi' | grep -iE "fault|timeout|crash|error|refus|inval" | tail -8; [ "$A" = "$B" ]
