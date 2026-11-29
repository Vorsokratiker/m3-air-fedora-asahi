#!/usr/bin/env bash
# Back up the Asahi boot chain before install-display.sh changes m1n1.
#
#   sudo scripts/backup-boot.sh
#
# 1. m1n1/boot.bin.before-j613-display on the EFI partition itself: macOS or
#    Recovery can copy it back without Linux (docs/RECOVERY.md).
# 2. ~/m1n1-backup-<date>/: boot.bin, a tar of the whole EFI partition,
#    /etc/sysconfig/update-m1n1, /etc/m1n1.conf, the disk layout, SHA256SUMS.
# Nothing else is changed.
set -euo pipefail
[[ $EUID == 0 ]] || { echo 'run with sudo' >&2; exit 1; }
user=${SUDO_USER:?run via sudo from your normal user}
home=$(getent passwd "$user" | cut -d: -f6)
esp=/boot/efi
cur=$esp/m1n1/boot.bin
espbak=$esp/m1n1/boot.bin.before-j613-display
dest=$home/m1n1-backup-$(date +%Y%m%d-%H%M%S)

mountpoint -q "$esp" || { echo "$esp is not mounted" >&2; exit 1; }
[[ -s $cur ]] || { echo "no $cur" >&2; exit 1; }

if [[ -e $espbak ]]; then
    if cmp -s "$cur" "$espbak"; then
        echo "EFI copy already exists and matches the current boot.bin."
    else
        echo "$espbak exists and differs from the current boot.bin." >&2
        echo "Rename it (e.g. add a date) and run again; not overwriting it." >&2
        exit 1
    fi
else
    cp -p "$cur" "$espbak.tmp"; sync
    mv "$espbak.tmp" "$espbak"; sync
    cmp "$cur" "$espbak"
    echo "EFI copy: $espbak"
fi

install -d -m 0700 -o "$user" -g "$user" "$dest"
cp -p "$cur" "$dest/boot.bin"
tar -C "$esp" -cpf "$dest/efi-partition.tar" .
cp -p /etc/sysconfig/update-m1n1 "$dest/" 2>/dev/null || echo "(no /etc/sysconfig/update-m1n1)"
cp -p /etc/m1n1.conf "$dest/" 2>/dev/null || true
readlink /boot/dtb > "$dest/boot-dtb-link.txt" || true
lsblk -o NAME,SIZE,FSTYPE,LABEL,PARTLABEL,PARTUUID > "$dest/disk-layout.txt"
(cd "$dest" && find . -maxdepth 1 -type f -printf '%f\n' | sort | xargs sha256sum > "$dest/../.sha256sums.$$" \
    && mv "$dest/../.sha256sums.$$" SHA256SUMS)
echo "$(sha256sum "$espbak" | cut -d' ' -f1)  EFI:m1n1/boot.bin.before-j613-display" >> "$dest/SHA256SUMS"
chown -R "$user:$user" "$dest"
sync

echo
echo "Backup folder: $dest"
cat "$dest/SHA256SUMS"
echo
echo "boot.bin and its EFI copy must have the same checksum (first column)."
echo "The EFI partition is: $(findmnt -no SOURCE "$esp") label \"$(lsblk -no LABEL "$(findmnt -no SOURCE "$esp")")\""
