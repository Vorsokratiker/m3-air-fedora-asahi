#!/usr/bin/env bash
# Install "Firefox (G15 GPU)" and "Chrome (G15 GPU)" for the current user.
#
#   scripts/install-browser-launchers.sh MESA_PREFIX
#   scripts/install-browser-launchers.sh --undo
#
# MESA_PREFIX: a G15 Mesa install built with
# patches/mesa-0001-g15-browser-emulation.patch (e.g. ~/g15/mesa).
# No root needed. The normal browsers and their profiles are not touched.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
bin=$HOME/.local/bin
apps=${XDG_DATA_HOME:-$HOME/.local/share}/applications

if [[ ${1:-} == --undo ]]; then
    rm -f "$bin/firefox-g15" "$bin/chrome-g15" "$apps/firefox-g15.desktop" "$apps/chrome-g15.desktop"
    update-desktop-database "$apps" 2>/dev/null || true
    echo "Launchers removed. The profiles in ~/.local/share/g15-browsers are kept."
    exit 0
fi

mesa=$(cd -- "${1:?usage: $0 MESA_PREFIX | --undo}" && pwd)
[[ -r $mesa/50_g15_mesa.json ]] || { echo "no G15 Mesa at $mesa" >&2; exit 1; }
lib=$(ls "$mesa"/lib/libgallium-*.so 2>/dev/null | head -1)
[[ -n $lib ]] && grep -q 'ASAHI_G15_FAKE_MSAA' "$lib" \
    || { echo "$mesa lacks the browser emulation patch (mesa-0001)" >&2; exit 1; }

install -d "$bin" "$apps"
sed "s|@G15_MESA@|$mesa|" "$here/../files/g15-browser.in" > "$bin/firefox-g15"
chmod 0755 "$bin/firefox-g15"
ln -sf firefox-g15 "$bin/chrome-g15"

desktop() { # id name exec icon wmclass
    cat > "$apps/$1.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=$2
GenericName=Web Browser (G15 GPU, experimental)
Comment=Renders on the experimental M3 G15 GPU driver
Exec=$3 %U
Icon=$4
Terminal=false
Categories=Network;WebBrowser;
MimeType=text/html;x-scheme-handler/http;x-scheme-handler/https;
StartupWMClass=$5
DESKTOP
}
desktop firefox-g15 "Firefox (G15 GPU)" "$bin/firefox-g15" firefox firefox-g15
command -v google-chrome >/dev/null \
    && desktop chrome-g15 "Chrome (G15 GPU)" "$bin/chrome-g15" google-chrome chrome-g15
update-desktop-database "$apps" 2>/dev/null || true
echo "Installed: $(ls "$apps" | grep -E '^(firefox|chrome)-g15' | tr '\n' ' ')"
