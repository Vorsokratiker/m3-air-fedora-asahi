#!/usr/bin/env bash
# Install rebuilt modules into a G15 kernel that is already installed, after
# applying patches 0002-0006 and kernel-config-usb4.patch to its tree and
# running `make modules` (README, "Updating an existing install"). New installs
# don't need this: install-kernel.sh copies all modules.
#
#   sudo scripts/install-module-fixes.sh KERNEL_WORKDIR
#   sudo scripts/install-module-fixes.sh --undo
#
#   apple-isp.ko          camera fix (patch 0002)
#   appledrm.ko           DisplayPort link at most HBR2 on M3 (patch 0003),
#                         no_10bit_formats option (patch 0004), monitor
#                         back after a hub replug (0032)
#   thunderbolt.ko, thunderbolt_apple.ko, reset-apple-cio.ko
#                         USB4/CIO drivers (kernel-config-usb4.patch); without
#                         them the USB-C PD controllers never probe, so no
#                         external monitor is detected
#   brcmfmac.ko           Wi-Fi with wpa_supplicant >= 2.12 (patch 0005)
#   asahi.ko              G15 GPU driver: depth and stencil targets under one
#                         page per side (patch 0006, with mesa-0005)
#   g15_pmp_cpu.ko        the CPUs' memory requests to the PMP (0029); rerun
#                         install-plasma-session.sh for the g15-load that uses it
set -euo pipefail
release=7.2.15-display-driver-g15
mods=/usr/lib/modules/$release/kernel
initrd=/boot/g15-7.2.15/initramfs.img
tag=orig-before-fixes
list=(
    drivers/media/platform/apple/isp/apple-isp.ko
    drivers/gpu/drm/apple/appledrm.ko
    drivers/thunderbolt/thunderbolt.ko
    drivers/thunderbolt/thunderbolt_apple.ko
    drivers/reset/reset-apple-cio.ko
    drivers/net/wireless/broadcom/brcm80211/brcmfmac/brcmfmac.ko
    drivers/gpu/drm/asahi/asahi.ko
    drivers/gpu/drm/asahi/g15_pmp_cpu.ko
)
[[ $EUID == 0 ]] || { echo 'run with sudo' >&2; exit 1; }
[[ -d $mods ]] || { echo "no $mods: install the G15 kernel first" >&2; exit 1; }

rebuild_initrd() {
    if lsinitrd "$initrd" 2>/dev/null | grep -qE 'appledrm\.ko|apple-isp\.ko'; then
        echo "rebuilding $initrd (it contains a changed module)"
        cp -p "$initrd" "$initrd.before-fixes" 2>/dev/null || true
        dracut --force --kver "$release" --add 'asahi-firmware' --add-drivers 'btrfs' \
            --omit-drivers 'asahi g15_dt_overlay appledrm reset-apple-cio' "$initrd"
    fi
}

if [[ ${1:-} == --undo ]]; then
    for rel in "${list[@]}"; do
        dst=$mods/$rel
        if [[ -e $dst.$tag ]]; then mv -f "$dst.$tag" "$dst"
        elif [[ -e $dst.none-$tag ]]; then rm -f "$dst" "$dst.none-$tag"
        fi
    done
    rmdir "$mods/drivers/thunderbolt" 2>/dev/null || true
    depmod "$release"; rebuild_initrd
    echo 'Original modules restored. Reboot.'
    exit 0
fi

build=$(realpath -e "${1:?usage: $0 KERNEL_WORKDIR | --undo}")/build
for rel in "${list[@]}"; do
    src=$build/$rel
    [[ -s $src ]] || { echo "not built: $src" >&2; exit 1; }
    [[ $(modinfo -F vermagic "$src") == "$release "* ]] || { echo "$src is not for $release" >&2; exit 1; }
done
# Rust modules (asahi.ko) only load into a kernel built with the same rustc:
# their symbols carry a hash of the core and kernel crates ("Unknown symbol
# _RNv..." at load, no GPU, blank greeter).
rustc_of() { sed -n 's/^CONFIG_RUSTC_VERSION=//p' "$1"; }
[[ $(rustc_of "$build/.config") == "$(rustc_of "/usr/lib/modules/$release/config")" ]] \
    || { echo "the tree was configured with another rustc than the installed kernel" \
              "($(rustc_of "$build/.config") vs $(rustc_of "/usr/lib/modules/$release/config"));" \
              "rerun olddefconfig and modules with the 1.98.1 toolchain first (README)" >&2; exit 1; }
grep -q 'temporal filter 0 on J613' "$build/${list[0]}" \
    || { echo 'apple-isp.ko lacks the camera fix: apply patch 0002 and rebuild' >&2; exit 1; }

for rel in "${list[@]}"; do
    dst=$mods/$rel
    if [[ -e $dst ]]; then
        [[ -e $dst.$tag || -e $dst.none-$tag ]] || cp -a "$dst" "$dst.$tag"
    else
        install -D -m 0644 /dev/null "$dst.none-$tag"     # marks "did not exist" for --undo
    fi
    install -D -m 0644 "$build/$rel" "$dst"
    strip --strip-debug "$dst"      # as modules_install INSTALL_MOD_STRIP=1
done
depmod "$release"; rebuild_initrd
modinfo -k "$release" thunderbolt_apple >/dev/null
echo 'Modules installed. Reboot into "Fedora Asahi – M3 GPU-Test 7.2.15".'
