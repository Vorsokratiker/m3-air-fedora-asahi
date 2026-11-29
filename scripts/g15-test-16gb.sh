#!/bin/bash
# Step-by-step G15 driver load for the 16 GB test (UAT regions moved from
# 0x105fff70000.. to 0x103fff70000..). Run as root on the G15 kernel, booted
# into multi-user.target, once per boot:  sudo ./g15-test-16gb.sh
# Film the screen with the phone (or watch `sudo dmesg -w` over SSH) while it runs.
set -u
say() { echo; echo ">>> $*"; sync; }

case "$(uname -r)" in
    *-display-driver-g15) ;;
    *) echo "not the G15 kernel ($(uname -r))"; exit 2 ;;
esac
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 2; }
if [ -e /sys/kernel/debug/asahi/g15_accounting ] || lsmod | grep -q '^asahi '; then
    echo "asahi is already loaded on this boot; reboot first"; exit 2
fi

dmesg -n 8                     # print every kernel message on the console too
mem=$(awk '/MemTotal/{print int($2/1048576+0.5)}' /proc/meminfo)
say "RAM ${mem} GB, kernel $(uname -r)"
grep -E 'System RAM' /proc/iomem | tail -2

say "STEP 1/2: modprobe g15_dt_overlay (adds device-tree nodes only)"
if ! modprobe g15_dt_overlay; then
    dmesg | grep -i g15_dt_overlay | tail -20
    echo "overlay refused; stopping (nothing else touched)"; exit 1
fi
dmesg | grep -i g15_dt_overlay | tail -10
B=/sys/firmware/devicetree/base/reserved-memory
for n in uat-ttbs uat-pagetables uat-shared-l2 uat-handoff; do
    printf '%-16s %s\n' "$n" "$(od -An -tx4 --endian=big "$B/$n/reg" 2>/dev/null)"
done

say "Overlay OK. Next: STEP 2/2 loads the GPU driver. If anything resets, it is this step."
read -r -p "Start recording on the phone, then press Enter (Ctrl+C to stop here) " _

say "STEP 2/2: modprobe asahi (tested options)"
sync; sleep 1
modprobe --ignore-install asahi g15_render_trial=1 g15_stage_delay_ms=0 \
    g15_recovery=1 g15_ordinary_compute=1 g15_render_user_vdm=1 g15_render_user_rt=1 \
    g15_render_user_regs=1 g15_render_mesa_shape=1 g15_render_bridge=1 \
    g15_render_user_bgeot=1 g15_job_timeout_ms=5000
rc=$?
sleep 2
say "modprobe asahi exit=$rc"
dmesg | grep -iE 'asahi|g15|agx' | tail -30
grep -E '^(crashed|submissions)=' /sys/kernel/debug/asahi/g15_accounting 2>/dev/null \
    && echo "G15 driver loaded"
