#!/usr/bin/env bash
# Make the normal Firefox and Google Chrome render on the G15 GPU.
#
#   scripts/install-browser-launchers.sh MESA_PREFIX [VA_DRIVER_DIR]
#   scripts/install-browser-launchers.sh --undo
#
# MESA_PREFIX: a G15 Mesa install built with
# patches/mesa-0001-g15-browser-emulation.patch (e.g. ~/g15/mesa).
# VA_DRIVER_DIR (optional): folder with v4l2_request_drv_video.so from
# scripts/build-libva-v4l2-request.sh; Chrome then decodes video on the AVD.
# No root needed. Installs files/g15-browser.in as ~/.local/bin/firefox and
# ~/.local/bin/google-chrome(-stable), and per-user copies of the browsers'
# menu entries that run it. The normal profiles are used; on another kernel
# the browsers start as usual. Kill switch: touch ~/.config/g15-browsers-cpu
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
bin=$HOME/.local/bin
apps=${XDG_DATA_HOME:-$HOME/.local/share}/applications
entries="org.mozilla.firefox.desktop google-chrome.desktop com.google.Chrome.desktop"
links="firefox google-chrome google-chrome-stable firefox-g15 chrome-g15"

remove() {
    for f in $entries firefox-g15.desktop chrome-g15.desktop; do
        [[ -f $apps/$f ]] && grep -q 'g15-browser' "$apps/$f" && rm -f "$apps/$f"
    done
    rm -f "$apps/firefox-g15.desktop" "$apps/chrome-g15.desktop"
    for l in $links; do
        [[ -e $bin/$l ]] && grep -q 'g15-browser\|G15_MESA' "$bin/$l" 2>/dev/null && rm -f "$bin/$l"
        [[ -L $bin/$l ]] && rm -f "$bin/$l"
    done
    rm -f "$bin/g15-browser"
    update-desktop-database "$apps" 2>/dev/null || true
}

if [[ ${1:-} == --undo ]]; then
    remove
    echo "Removed. Firefox and Chrome start as usual again. The g15-browser block"
    echo "in Firefox's user.js stays until you delete it (between the // >>> and"
    echo "// <<< g15-browser lines)."
    exit 0
fi

mesa=$(cd -- "${1:?usage: $0 MESA_PREFIX [VA_DRIVER_DIR] | --undo}" && pwd)
vadir=
if [[ -n ${2:-} ]]; then
    vadir=$(cd -- "$2" && pwd)
    [[ -r $vadir/v4l2_request_drv_video.so ]] \
        || { echo "no v4l2_request_drv_video.so in $vadir" >&2; exit 1; }
fi
[[ -r $mesa/50_g15_mesa.json ]] || { echo "no G15 Mesa at $mesa" >&2; exit 1; }
lib=$(ls "$mesa"/lib/libgallium-*.so 2>/dev/null | head -1)
[[ -n $lib ]] && grep -q 'ASAHI_G15_FAKE_MSAA' "$lib" \
    || { echo "$mesa lacks the browser emulation patch (mesa-0001)" >&2; exit 1; }

remove
install -d "$bin" "$apps"
sed -e "s|@G15_MESA@|$mesa|" -e "s|@VA_DRIVER_DIR@|$vadir|" \
    "$here/../files/g15-browser.in" > "$bin/g15-browser"
chmod 0755 "$bin/g15-browser"
for l in firefox google-chrome google-chrome-stable; do ln -sf g15-browser "$bin/$l"; done

# Per-user copies of the menu entries, every Exec= pointed at the launcher.
for f in $entries; do
    src=/usr/share/applications/$f
    [[ -f $src ]] || continue
    case $f in *firefox*) target=$bin/firefox ;; *) target=$bin/google-chrome-stable ;; esac
    sed -E "s#^Exec=[^ ]+#Exec=$target#; 1a X-G15-Note=g15-browser: renders on the G15 GPU" "$src" > "$apps/$f"
done
update-desktop-database "$apps" 2>/dev/null || true
echo "Installed: $(ls "$apps" | grep -E "^(${entries// /|})\$" | tr '\n' ' ')"
echo "Quit Firefox and Chrome completely once; their next start uses the G15 GPU."
