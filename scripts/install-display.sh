#!/usr/bin/env bash
# External display on the front USB-C port (J613), Fedora port of m3_gpu's
# display/ setup. Run scripts/backup-boot.sh first.
#
#   sudo scripts/install-display.sh M1N1_BIN KERNEL_WORKDIR M3_GPU_DIR
#   sudo scripts/install-display.sh --undo
#
# M1N1_BIN:       from scripts/build-m1n1-display.sh
# KERNEL_WORKDIR: the G15 kernel work folder; needs build/arch/arm64/boot/dts
#                 (run `make dtbs`, see the README)
# M3_GPU_DIR:     the vartia-ai/m3_gpu checkout (display/start etc.)
#
# What it changes:
#  1. m1n1 and device trees: copies them to /usr/local/lib/j613-display and
#     points /etc/sysconfig/update-m1n1 at them (backup: .before-j613-display),
#     so package updates keep them; update-m1n1 then rewrites
#     /boot/efi/m1n1/boot.bin. Both kernels boot with the G15 device trees.
#  2. j613-display.service, which runs only on a G15 kernel (any version).
#  3. Kernel command lines: the G15 entry gets modprobe.blacklist=sn201202x
#     (the service loads it once the display route exists; a system-wide
#     blacklist would break USB-C on Fedora's kernel, which also has it).
#     Fedora's entries get module_blacklist=appledrm, so they stay on the boot
#     framebuffer as before (the G15 device trees enable the display
#     controller, which Fedora's kernel was never tested with).
#     appledrm.no_10bit_formats=1 (patch 0004) is no longer added, and is
#     removed from earlier installs: with mesa-0004 the G15 Mesa
#     renders into the 10-bit (AR30) buffers KWin picks.
set -euo pipefail
files=$(cd -- "$(dirname -- "$0")/../files" && pwd)
G15=7.2.15-display-driver-g15
G15_IMAGE=/boot/g15-7.2.15/Image
. "$files/../scripts/boot-entries.sh"
LIB=/usr/local/lib/j613-display
CONF=/etc/sysconfig/update-m1n1
CONF_BAK=$CONF.before-j613-display
ESP_BOOT=/boot/efi/m1n1/boot.bin
ESP_BAK=/boot/efi/m1n1/boot.bin.before-j613-display
MODULES='appledrm phy_apple_atc mux_apple_display_crossbar tps6598x_core sn201202x j613_dispext_overlay thunderbolt_apple reset_apple_cio'

[[ $EUID == 0 ]] || { echo 'run with sudo' >&2; exit 1; }
mountpoint -q /boot/efi || { echo '/boot/efi is not mounted' >&2; exit 1; }
stock_kernels() { ls /boot/vmlinuz-* 2>/dev/null | grep -v -- '-rescue-' || true; }

if [[ ${1:-} == --undo ]]; then
    systemctl disable j613-display.service 2>/dev/null || true
    rm -f /etc/systemd/system/j613-display.service /usr/local/libexec/j613-display-start \
          /usr/local/libexec/j613-display-check-reservations
    rm -rf /var/lib/j613-display /etc/systemd/system/j613-display.service.d
    systemctl daemon-reload
    for image in /boot/g15*/Image; do      # every installed G15 kernel
        for i in $(g15_entries "$image"); do
            grubby --update-kernel="$i" \
                --remove-args='modprobe.blacklist=sn201202x appledrm.no_10bit_formats=1'
        done
    done
    for k in $(stock_kernels); do grubby --update-kernel="$k" --remove-args='module_blacklist=appledrm'; done
    if [[ -e $CONF_BAK ]]; then
        cp -p "$CONF_BAK" "$CONF"
        update-m1n1
        if [[ -e $ESP_BAK ]] && cmp -s "$ESP_BOOT" "$ESP_BAK"; then
            echo 'boot.bin is identical to the backup again.'
        else
            echo 'NOTE: boot.bin was rebuilt from the restored settings; it differs from'
            echo "      $ESP_BAK (an m1n1 or U-Boot update in between?). The backup is kept."
        fi
    fi
    echo 'Display setup removed. Reboot.'
    exit 0
fi

m1n1=$(realpath -e "${1:?usage: $0 M1N1_BIN KERNEL_WORKDIR M3_GPU_DIR | --undo}")
dts=$(realpath -e "${2:?missing KERNEL_WORKDIR}")/build/arch/arm64/boot/dts/apple
display=$(realpath -e "${3:?missing M3_GPU_DIR}")/display

# --- preflight ---
[[ -e $ESP_BAK ]] || { echo "no $ESP_BAK: run scripts/backup-boot.sh first" >&2; exit 1; }
cmp -s "$ESP_BOOT" "$ESP_BAK" || [[ -e $CONF_BAK ]] \
    || { echo 'boot.bin differs from the backup and this script never ran: make a new backup' >&2; exit 1; }
grep -q 'J613 dcpext' "$m1n1" || { echo "$m1n1 has no display patch" >&2; exit 1; }
[[ -s $dts/t8122-j613.dtb ]] && grep -q 'dcp@31ac00000' "$dts/t8122-j613.dtb" \
    || { echo "no G15 device trees with the dcpext node in $dts (make dtbs)" >&2; exit 1; }
for f in start check-reservations.py j613-display.service; do
    [[ -s $display/$f ]] || { echo "no $display/$f" >&2; exit 1; }
done
[[ -e $G15_IMAGE && -d /usr/lib/modules/$G15 ]] || { echo 'G15 kernel not installed' >&2; exit 1; }
for m in $MODULES; do
    modinfo -k "$G15" "$m" >/dev/null 2>&1 \
        || { echo "module $m missing in $G15 (see README: kernel-config-usb4.patch, install-module-fixes.sh)" >&2; exit 1; }
done

modinfo -k "$G15" -F parm appledrm | grep -q '^no_10bit_formats:' \
    || { echo 'appledrm lacks no_10bit_formats: apply patch 0004 and install-module-fixes.sh' >&2; exit 1; }

# --- 1. m1n1 + device trees ---
install -d -m 0755 "$LIB/dtb/apple"
install -m 0644 "$m1n1" "$LIB/m1n1.bin"
rm -f "$LIB"/dtb/apple/*.dtb
install -m 0644 "$dts"/t6*.dtb "$dts"/t81*.dtb "$LIB/dtb/apple/"
[[ -e $CONF_BAK ]] || cp -p "$CONF" "$CONF_BAK"
tmpconf=$(mktemp)
grep -vE '^(M1N1|DTBS)=' "$CONF_BAK" > "$tmpconf"
{ echo "M1N1=\"$LIB/m1n1.bin\""; echo "DTBS=\"$LIB/dtb\""; } >> "$tmpconf"
install -m 0644 "$tmpconf" "$CONF"; rm -f "$tmpconf"

trial=$(mktemp -d)
update-m1n1 "$trial/boot.bin" >/dev/null
size=$(stat -c %s "$LIB/m1n1.bin")
if ! cmp -s -n "$size" "$trial/boot.bin" "$LIB/m1n1.bin" \
   || ! grep -q 'dcp@31ac00000' "$trial/boot.bin"; then
    cp -p "$CONF_BAK" "$CONF"; rm -rf "$trial"
    echo 'trial boot image does not contain the new m1n1 and device trees; settings restored, EFI untouched' >&2
    exit 1
fi
update-m1n1
cmp -s "$trial/boot.bin" "$ESP_BOOT" || { rm -rf "$trial"; echo "WARNING: $ESP_BOOT differs from the trial image; run --undo" >&2; exit 1; }
rm -rf "$trial"; sync
echo "boot.bin written and verified: $(sha256sum "$ESP_BOOT" | cut -d' ' -f1)"

# --- 2. display service ---
install -d -m 0755 /usr/local/libexec /var/lib/j613-display
install -m 0755 "$display/start" /usr/local/libexec/j613-display-start
install -m 0755 "$display/check-reservations.py" /usr/local/libexec/j613-display-check-reservations
install -m 0644 "$display/j613-display.service" /etc/systemd/system/j613-display.service
install -D -m 0644 "$files/j613-display-any-g15-kernel.conf" \
    /etc/systemd/system/j613-display.service.d/20-any-g15-kernel.conf
echo "$G15" > /var/lib/j613-display/kernel-release
systemctl daemon-reload
systemctl enable j613-display.service

# --- 3. kernel command lines ---
for i in $(g15_entries "$G15_IMAGE"); do
    grubby --update-kernel="$i" --args='modprobe.blacklist=sn201202x' \
        --remove-args='appledrm.no_10bit_formats=1'
done
for k in $(stock_kernels); do grubby --update-kernel="$k" --args='module_blacklist=appledrm'; done
echo
grubby --info=ALL | grep -E '^(kernel|args)='
echo
echo 'Done. Connect the monitor or hub to the FRONT USB-C port (the one nearer to you),'
echo 'boot "Fedora Asahi – M3 GPU-Test 7.2.15", then check:'
echo '  sudo /usr/local/libexec/j613-display-check-reservations'
echo '  systemctl status j613-display.service'
