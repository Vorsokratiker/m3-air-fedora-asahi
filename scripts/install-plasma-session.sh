#!/usr/bin/env bash
# Set up the "Fedora Asahi – M3 GPU-Test 7.2.15" entry to boot into the graphical
# login, load the G15 driver before it, and run the normal KDE Plasma
# (KWin Wayland) session on the G15 GPU. The login screen stays on the CPU.
#
#   sudo scripts/install-plasma-session.sh MESA_PREFIX     (e.g. ~/g15-mesa)
#   sudo scripts/install-plasma-session.sh --undo
#
# Run under the normal Fedora kernel. Nothing here is active on other kernels.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
files=$here/../files
release=7.2.15-display-driver-g15
gen=/etc/systemd/user-environment-generators/70-g15-plasma
image=/boot/g15-7.2.15/Image
. "$(dirname -- "$0")/boot-entries.sh"

[[ $EUID == 0 ]] || { echo 'run with sudo, under the normal Fedora kernel' >&2; exit 1; }
[[ $(uname -r) != *-display-driver-g15 ]] || { echo 'boot the normal Fedora kernel first' >&2; exit 1; }
[[ -s $image ]] || { echo "$image missing: run scripts/install-kernel.sh first" >&2; exit 1; }

if [[ ${1:-} == --undo ]]; then
    rm -f "$gen"
    systemctl disable g15-load.service
    rm -f /etc/systemd/system/user@.service.d/70-g15-gpu-first.conf
    for unit in plasma-login-kwin_wayland.service plasma-login.service plasma-wallpaper.service; do
        rm -f "/etc/systemd/user/$unit.d/70-g15-greeter.conf"
    done
    rm -f /etc/systemd/user/plasma-plasmashell.service.d/70-g15-cpu.conf "/etc/g15/plasmashell-$release.env"
    for i in $(g15_entries "$image" no-text); do
        grubby --update-kernel="$i" --remove-args="systemd.unit=graphical.target" \
            --args="systemd.unit=multi-user.target"
        grubby --info="$i" | grep -E '^(title|args)'
    done
    echo 'undone: G15 entry boots to the text console, driver not loaded at boot'
    exit 0
fi
mesa=$(cd -- "${1:?usage: $0 MESA_PREFIX | --undo}" && pwd)
[[ $# == 1 ]]
[[ -r $mesa/50_g15_mesa.json ]] || { echo "$mesa is not a G15 Mesa install" >&2; exit 1; }
readelf -d "$mesa/lib/gbm/dri_gbm.so" | grep -q RUNPATH \
    || { echo "run scripts/fix-mesa-runpath.sh $mesa first (needs patchelf)" >&2; exit 1; }
modinfo -k "$release" g15_dt_overlay >/dev/null
entries=$(g15_entries "$image" no-text)
[[ -n $entries ]] || { echo "no boot entry for $image: run scripts/install-kernel.sh first" >&2; exit 1; }
grep -q '^install asahi /bin/false' /etc/modprobe.d/g15.conf

# Driver loader, run at boot before the login screen (G15 kernel only).
install -Dm 0755 "$files/g15-load" /usr/local/sbin/g15-load
install -Dm 0644 "$files/g15-load.service" /etc/systemd/system/g15-load.service
restorecon /usr/local/sbin/g15-load /etc/systemd/system/g15-load.service
# User managers wait for the GPU (login after a logout was a black screen).
order=/etc/systemd/system/user@.service.d/70-g15-gpu-first.conf
install -Dm 0644 "$files/g15-user-manager-order.conf" "$order"
restorecon -R "$(dirname "$order")"
systemctl daemon-reload
systemctl enable g15-load.service

# Login screen (plasmalogin) stays on the CPU renderer on the G15 kernel. The
# wallpaper is its own service; on the GPU it rendered nothing, which left
# mouse trails.
install -Dm 0644 "$files/g15-greeter.env" "/etc/g15/greeter-$release.env"
for unit in plasma-login-kwin_wayland.service plasma-login.service plasma-wallpaper.service; do
    install -Dm 0644 "$files/g15-greeter.conf" "/etc/systemd/user/$unit.d/70-g15-greeter.conf"
done
# plasmashell renders on the GPU too since patch 0006 and mesa-0005 (small
# depth/stencil targets); remove the CPU drop-in of earlier installs.
rm -f /etc/systemd/user/plasma-plasmashell.service.d/70-g15-cpu.conf "/etc/g15/plasmashell-$release.env"
rmdir /etc/systemd/user/plasma-plasmashell.service.d 2>/dev/null || true
restorecon -R /etc/g15 /etc/systemd/user

# Plasma session on the G15 Mesa.
install -d -m 0755 "$(dirname "$gen")"
sed "s|@G15_MESA@|$mesa|" "$files/g15-plasma-env-generator.in" > "$gen"
chmod 0755 "$gen"
restorecon -R "$(dirname "$gen")"

# Boot entry: graphical login; keep kernel messages visible during boot.
for i in $entries; do
    grubby --update-kernel="$i" --remove-args="systemd.unit=multi-user.target rhgb quiet" \
        --args="systemd.unit=graphical.target ignore_loglevel"
    grubby --info="$i" | grep -E '^(title|args)'
done
echo "default kernel (unchanged): $(grubby --default-kernel)"
echo 'done. Reboot, pick "Fedora Asahi – M3 GPU-Test 7.2.15", log in with "Plasma (Wayland)".'
