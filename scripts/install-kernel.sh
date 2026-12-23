#!/usr/bin/env bash
# Install the built G15 kernel next to Fedora's own kernel and add a separate
# GRUB entry "Fedora Asahi – M3 GPU-Test 7.2.15". Fedora's entry stays the default.
#
#   sudo scripts/install-kernel.sh KERNEL_WORKDIR MODULE_STAGE
#
# KERNEL_WORKDIR: the directory given to upstream kernel/build.sh (has build/).
# MODULE_STAGE:   where `make modules_install INSTALL_MOD_PATH=...` put the
#                 modules (has lib/modules/7.2.15-display-driver-g15/).
# Run under the normal Fedora kernel.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$here/..
work=$(cd -- "${1:?usage: $0 KERNEL_WORKDIR MODULE_STAGE}" && pwd)
stage_root=$(cd -- "${2:?usage: $0 KERNEL_WORKDIR MODULE_STAGE}" && pwd)
release=7.2.15-display-driver-g15
modules=/usr/lib/modules/$release
stage=$stage_root/lib/modules/$release
boot=/boot/g15-7.2.15
build=$work/build

[[ $EUID == 0 ]] || { echo 'run with sudo, under the normal Fedora kernel' >&2; exit 1; }
[[ $(uname -r) != *-display-driver-g15 ]] || { echo 'boot the normal Fedora kernel first' >&2; exit 1; }
[[ $(grubby --default-kernel) == "/boot/vmlinuz-$(uname -r)" ]] \
    || { echo 'the running kernel is not the GRUB default; boot the default Fedora kernel' >&2; exit 1; }
mountpoint -q /boot
[[ -s $build/arch/arm64/boot/Image && -s $stage/modules.order ]] \
    || { echo "no built Image in $build or no modules in $stage" >&2; exit 1; }
[[ ! -e $modules && ! -L $modules && ! -e $boot && ! -L $boot ]] \
    || { echo "$modules or $boot already exists: something already installed this release" >&2; exit 1; }

python3 -I "$here/fedora-boot-entry.py"            # preview, checks the entry format
install -d -m 0755 "$modules"
cp -R "$stage/kernel" "$stage"/modules.{order,builtin,builtin.modinfo} "$modules/"
install -m 0644 "$build/.config" "$modules/config"
depmod "$release"
for driver in asahi g15_dt_overlay btrfs; do
    modinfo -k "$release" "$driver" >/dev/null
done
install -d -m 0755 "$boot"
install -m 0644 "$build/arch/arm64/boot/Image" "$boot/Image"
# appledrm must not load before j613-display.service has set up the display.
dracut --kver "$release" --add 'asahi-firmware' --add-drivers 'btrfs' \
    --omit-drivers 'asahi g15_dt_overlay appledrm reset-apple-cio' "$boot/initramfs.img"
image_contents=$(lsinitrd "$boot/initramfs.img")
[[ $image_contents == *btrfs.ko* && $image_contents == *load-asahi-firmware.sh* ]]
restorecon -RF "$modules" "$boot"

# The G15 driver must load only through g15-load, with its options.
install -m 0644 "$repo/files/modprobe-g15.conf" /etc/modprobe.d/g15.conf
restorecon /etc/modprobe.d/g15.conf

python3 -I "$here/fedora-boot-entry.py" --write
python3 -I "$here/fedora-boot-entry.py" --verify
echo "default kernel (unchanged): $(grubby --default-kernel)"
echo 'next: sudo scripts/install-plasma-session.sh MESA_PREFIX'
