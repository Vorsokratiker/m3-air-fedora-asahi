#!/bin/bash
# install-laptop.sh: sets up (or updates) the model server on the laptop: qwen-server with its chat template, the web search tool,
# the lid lock, the text-mode switch, the private network (Tailscale with your Headscale) and the pull of the memory backups.
# Fedora Asahi on the G15 GPU (see the main README for the driver, the llama.cpp build and the text-mode boot entry). Run from a
# copy of this repository:
#
#   sudo files/qwen-local/install/install-laptop.sh           install or update
#   sudo files/qwen-local/install/install-laptop.sh --check   only show what would change; changes nothing
#
# Settings: /etc/qwen-install/laptop.conf (the first run copies laptop.conf.example there and stops). Running it again is the
# update: it writes only files whose content differs, keeps the old copy in /var/backups/qwen-install/DATE and never restarts the
# running model by itself (that would throw away the conversation it holds); it says when a restart is needed.
# /etc/qwen-server.conf is created once; later runs only add settings that are missing there.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); Q=$(dirname "$HERE")
CONF=${CONF:-/etc/qwen-install/laptop.conf}
CHECK=false; [ "${1:-}" = --check ] && CHECK=true
[ "$(id -u)" = 0 ] || { echo "Run it as root: sudo $0 $*"; exit 1; }
if [ ! -r "$CONF" ]; then
  $CHECK && { echo "No $CONF yet: nothing to compare."; exit 1; }
  install -D -m 600 "$HERE/laptop.conf.example" "$CONF"
  sed -i "s/^MODEL_USER=.*/MODEL_USER=${SUDO_USER:-}/" "$CONF"
  echo "Wrote $CONF from the example. Check the settings there, then run this again."; exit 1
fi
. "$CONF"
: "${MODEL_USER:=${SUDO_USER:-}}" "${HEADSCALE_URL:=}" "${LAPTOP_NAME:=laptop}" "${BACKUP_FROM:=}" "${IDENTITY:=}"
die() { echo "Stopped: $*" >&2; exit 1; }
[ -n "$MODEL_USER" ] && id "$MODEL_USER" >/dev/null 2>&1 || die "MODEL_USER in $CONF is not a user of this computer."
UHOME=$(getent passwd "$MODEL_USER" | cut -d: -f6); UGROUP=$(id -gn "$MODEL_USER")
: "${G15_BUILD:=$UHOME/codex/g15-build}"
[[ $LAPTOP_NAME =~ ^[a-z][a-z0-9-]{0,30}$ ]] || die "LAPTOP_NAME in $CONF: small letters, digits and hyphens only."

W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
BK=/var/backups/qwen-install/$(date +%Y%m%d-%H%M%S)
CHANGED=" "; WOULD=0; NOTES=()
note() { NOTES+=("$*"); }
step() { echo; echo "== $*"; }
# put SRC DEST MODE OWNER GROUP [WHAT...]: install SRC as DEST if it differs
put() {
  local src=$1 dst=$2 mode=$3 o=$4 g=$5; shift 5
  if [ -e "$dst" ] && cmp -s "$src" "$dst"; then
    [ "$(stat -c '%a %U %G' "$dst")" = "$mode $o $g" ] && return 0
    if $CHECK; then echo "would set owner/mode $o:$g $mode on $dst"; WOULD=1; return 0; fi
    chown "$o:$g" "$dst"; chmod "$mode" "$dst"; echo "owner/mode set: $dst"; return 0
  fi
  if $CHECK; then
    echo "would write $dst"; WOULD=1
    [ -e "$dst" ] && diff -u "$dst" "$src" | tail -n +3 | head -40 | sed 's/^/    /' || true
    return 0
  fi
  if [ -e "$dst" ]; then mkdir -p "$BK$(dirname "$dst")"; cp -a "$dst" "$BK$dst"; fi
  install -D -m "$mode" -o "$o" -g "$g" "$src" "$dst"; echo "wrote $dst"
  local u; for u in "$@"; do CHANGED+="$u "; done
}
# units in the repository name the user "user" (home /home/user); here they get the real one
for_user() { sed -e "s/^User=user$/User=$MODEL_USER/" -e "s|/home/user/|$UHOME/|g" "$1" > "$W/${1##*/}"; echo "$W/${1##*/}"; }

# ---------------------------------------------------------------------------------------------------------------------------
step "What the model needs first"
B=$G15_BUILD/llama.cpp/build-cl/bin
[ -x "$B/llama-server" ] || note "No llama-server in $B: build llama.cpp with the G15 OpenCL patch first (tests/opencl/llama.cpp/README.md)."
[ -e /etc/systemd/system/g15-load.service ] || note "g15-load.service is missing: install the GPU driver part first (main README)."
ls /boot/loader/entries/*-text.conf >/dev/null 2>&1 || note "No text-mode boot entry (/boot/loader/entries/*-text.conf): the model starts with that entry (main README)."
pk=""; for p in python3 tailscale age; do rpm -q "$p" >/dev/null 2>&1 || pk="$pk $p"; done
if [ -n "$pk" ]; then
  if $CHECK; then echo "would install:$pk"; WOULD=1; else dnf install -y -q $pk; fi
else echo "packages there"; fi

# ---------------------------------------------------------------------------------------------------------------------------
step "Model server, web search, lid lock, text mode"
put "$Q/qwen-server" /usr/local/libexec/qwen-server 755 root root model
put "$Q/qwen4-template.jinja" /usr/local/share/qwen-server/qwen4-template.jinja 644 root root model
put "$Q/search-tool" /usr/local/libexec/search-tool 755 root root qwen-search
put "$(for_user "$Q/qwen-server.service")" /etc/systemd/system/qwen-server.service 644 root root daemon-reload model
put "$Q/qwen-search.service" /etc/systemd/system/qwen-search.service 644 root root daemon-reload qwen-search
put "$Q/qwen-lid-lock.service" /etc/systemd/system/qwen-lid-lock.service 644 root root daemon-reload
put "$Q/text-mode" /usr/local/bin/text-mode 755 root root

# /etc/qwen-server.conf: made once; afterwards only missing settings are added
S=/etc/qwen-server.conf
if [ -e $S ]; then cp $S "$W/qwen-server.conf"; else
  { echo "# settings of qwen-server.service, see the head of /usr/local/libexec/qwen-server"
    echo "# vision file; remove the line for a model that reads only text"
    echo "MMPROJ=$G15_BUILD/models/qwen4-35b-a3b/mmproj-Q4_0-pad.gguf"; } > "$W/qwen-server.conf"
fi
has() { grep -q "^$1=" "$W/qwen-server.conf"; }
q() { python3 -c 'import shlex, sys; print(shlex.quote(sys.argv[1]))' "$1"; }
has G15_BUILD || [ "$G15_BUILD" = "$UHOME/codex/g15-build" ] || { echo "# llama.cpp build and models"; echo "G15_BUILD=$(q "$G15_BUILD")"; } >> "$W/qwen-server.conf"
if ! has IDENTITY && [ -n "$IDENTITY" ]; then
  { echo "# Which model this is; the chat template adds it to every request (chat page, Signal, Qwen Code)."
    echo "IDENTITY=\"${IDENTITY//\"/\\\"}\""; } >> "$W/qwen-server.conf"
fi
put "$W/qwen-server.conf" $S 644 root root model

# ---------------------------------------------------------------------------------------------------------------------------
step "Private network"
if [ -n "$HEADSCALE_URL" ]; then
  if ! tailscale status >/dev/null 2>&1; then
    if $CHECK; then echo "would join $HEADSCALE_URL as $LAPTOP_NAME"; WOULD=1
    else
      systemctl enable -q --now tailscaled
      echo "One-time key from the server (there: add-device), not shown:"; read -r -s key; echo
      tailscale up --login-server "$HEADSCALE_URL" --authkey "$key" --hostname "$LAPTOP_NAME"; unset key
      note "Run install-server.sh on the server once more: it puts the laptop's address into the access rules and the chat page."
    fi
  fi
  # the model (8080) and the web search tool (8090) for the network only, kept across restarts
  serve=$(tailscale serve status 2>/dev/null || true)
  for p in 8080 8090; do
    grep -q "127.0.0.1:$p" <<<"$serve" && continue
    if $CHECK; then echo "would share port $p with the network (tailscale serve)"; WOULD=1
    else tailscale status >/dev/null 2>&1 && tailscale serve --bg --tcp $p tcp://127.0.0.1:$p >/dev/null && echo "port $p shared with the network"; fi
  done
else echo "HEADSCALE_URL is empty: no private network set up"; fi

# ---------------------------------------------------------------------------------------------------------------------------
step "Memory backups from the server"
if [ -n "$BACKUP_FROM" ]; then
  put "$Q/qwen-memory-pull" /usr/local/bin/qwen-memory-pull 755 root root
  put "$(for_user "$Q/qwen-memory-pull.service")" /etc/systemd/system/qwen-memory-pull.service 644 root root daemon-reload
  put "$Q/qwen-memory-pull.timer" /etc/systemd/system/qwen-memory-pull.timer 644 root root daemon-reload pull-timer
  if [ ! -e /etc/qwen-memory-pull.conf ]; then
    printf '# where the encrypted memory backups come from (an SSH login with a key)\nFROM=%s\n' "$BACKUP_FROM" > "$W/pull.conf"
    put "$W/pull.conf" /etc/qwen-memory-pull.conf 644 root root
  fi
  K=$UHOME/.config/qwen-memory/backup-key.txt
  if [ ! -e "$K" ]; then
    if $CHECK; then echo "would make the backup key pair $K"; WOULD=1
    else
      install -d -m 700 -o "$MODEL_USER" -g "$UGROUP" "$(dirname "$K")"
      sudo -u "$MODEL_USER" age-keygen -o "$K" 2>/dev/null; chmod 600 "$K"
      note "Backup key made. Put this public key into /etc/qwen-memory-backup.pub on the server, then run install-server.sh there: $(age-keygen -y "$K")"
      note "Keep a copy of $K somewhere safe (not on the server): without it the backups cannot be read."
    fi
  fi
else echo "BACKUP_FROM is empty: no backups fetched"; fi

# ---------------------------------------------------------------------------------------------------------------------------
if $CHECK; then
  echo; [ $WOULD = 0 ] && echo "Everything is up to date." || echo "Run without --check to apply the changes above."
  for n in "${NOTES[@]}"; do echo "- $n"; done; exit 0
fi
step "Services"
[[ $CHANGED == *" daemon-reload "* ]] && systemctl daemon-reload
[[ $CHANGED == *" pull-timer "* ]] && systemctl enable -q --now qwen-memory-pull.timer
if [[ $CHANGED == *" qwen-search "* ]] && systemctl is-active -q qwen-search; then systemctl restart qwen-search; echo "restarted qwen-search"; fi
if [[ $CHANGED == *" model "* ]]; then
  if systemctl is-active -q qwen-server; then
    note "The model server changed. It keeps running the old version until: sudo systemctl restart qwen-server (the current conversations are read again once)."
  fi
fi
echo; echo "Done. Old copies of changed files: $BK"
for n in "${NOTES[@]}"; do echo "- $n"; done
echo "- The model starts with the text-mode boot entry: text-mode, then restart."
