#!/usr/bin/env bash
# Install a rebuilt camera module (apple-isp.ko with
# patches/0002-isp-j613-camera-firmware-14.7.patch) into an already
# installed G15 kernel. New installs don't need this: step 4 of the README
# applies the patch before install-kernel.sh copies the modules.
#
#   sudo scripts/install-camera-fix.sh KERNEL_WORKDIR
#   sudo scripts/install-camera-fix.sh --undo
#
# KERNEL_WORKDIR: the directory given to upstream kernel/build.sh (has build/).
set -euo pipefail
release=7.2.2-display-driver-g15
dst=/usr/lib/modules/$release/kernel/drivers/media/platform/apple/isp/apple-isp.ko
bak=$dst.orig-before-camfix

[[ $EUID == 0 ]] || { echo 'run with sudo' >&2; exit 1; }
[[ -e $dst ]] || { echo "no installed camera module at $dst" >&2; exit 1; }

if [[ ${1:-} == --undo ]]; then
    [[ -e $bak ]] || { echo "no backup at $bak" >&2; exit 1; }
    mv -f "$bak" "$dst"
    depmod "$release"
    echo "Original camera module restored. Reboot to use it."
    exit 0
fi

work=$(cd -- "${1:?usage: $0 KERNEL_WORKDIR | --undo}" && pwd)
src=$work/build/drivers/media/platform/apple/isp/apple-isp.ko
[[ -s $src ]] || { echo "no built module at $src" >&2; exit 1; }
[[ $(modinfo -F vermagic "$src") == "$release "* ]] \
    || { echo "$src was not built for $release" >&2; exit 1; }
grep -q 'temporal filter 0 on J613' "$src" \
    || { echo "$src does not contain the camera fix; apply patch 0002 and rebuild" >&2; exit 1; }

[[ -e $bak ]] || cp -a "$dst" "$bak"
install -m 0644 "$src" "$dst"
depmod "$release"
echo "Camera fix installed (backup: $bak)."
echo "Reboot into \"Fedora Asahi – M3 GPU-Test\" and check:"
echo "  journalctl -k -b | grep -i 'temporal filter 0'"
