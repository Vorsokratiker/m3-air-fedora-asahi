#!/usr/bin/env bash
# Run scripts/check-after-upgrade.sh automatically after every dnf transaction
# (dnf5's actions plugin). dnf then ends with one line, "G15 check after dnf:
# nothing broken", or with the full report when an update broke something.
#
#   sudo scripts/install-upgrade-hook.sh [USER]    # USER: whose session to check
#                                                  # (default: the one running sudo)
#   sudo scripts/install-upgrade-hook.sh --undo
#
# Installs libdnf5-plugin-actions (Fedora package), the check as
# /usr/local/libexec/g15-check-after-upgrade, a small wrapper, and
# /etc/dnf/libdnf5-plugins/actions.d/g15-check.actions. The hook only reads
# and never fails the transaction.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
[[ $EUID == 0 ]] || { echo "run with sudo" >&2; exit 1; }

libexec=/usr/local/libexec
actions=/etc/dnf/libdnf5-plugins/actions.d/g15-check.actions

if [[ ${1:-} == --undo ]]; then
    rm -f "$actions" "$libexec/g15-check-after-upgrade" "$libexec/g15-check-after-dnf"
    echo "removed the hook (libdnf5-plugin-actions stays installed)"
    exit 0
fi

user=${1:-${SUDO_USER:-}}
[[ -n $user && $user != root ]] || { echo "usage: sudo $0 [USER]" >&2; exit 1; }
getent passwd "$user" >/dev/null || { echo "no user $user" >&2; exit 1; }

rpm -q libdnf5-plugin-actions >/dev/null || dnf -y install libdnf5-plugin-actions

install -Dm 0755 "$here/check-after-upgrade.sh" "$libexec/g15-check-after-upgrade"
# In the plugin's plain mode, dnf reads the command's standard output as
# instructions, so the report goes to standard error; and a broken install
# must not make dnf report the transaction as failed.
cat > "$libexec/g15-check-after-dnf" <<EOF
#!/bin/bash
# Installed by scripts/install-upgrade-hook.sh (m3-air-fedora-asahi).
$libexec/g15-check-after-upgrade --user $user --quiet >&2
exit 0
EOF
chmod 0755 "$libexec/g15-check-after-dnf"
install -d -m 0755 "$(dirname "$actions")"
cat > "$actions" <<EOF
# Installed by scripts/install-upgrade-hook.sh (m3-air-fedora-asahi).
# After every transaction: did the update break the G15 setup?
post_transaction::::$libexec/g15-check-after-dnf
EOF
restorecon "$libexec/g15-check-after-upgrade" "$libexec/g15-check-after-dnf" "$actions" 2>/dev/null || true
echo "installed: dnf now runs the G15 check after every transaction (for user $user)"
echo "test it:   sudo dnf reinstall -y libdnf5-plugin-actions"
