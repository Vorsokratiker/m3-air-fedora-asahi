#!/usr/bin/env bash
# Put the plasmalogin greeter (login screen after a logout) on the G15 GPU.
#
#   scripts/install-greeter-gpu.sh MESA_PREFIX     (uses sudo)
#
# Copies the OpenGL part of MESA_PREFIX to /usr/local/lib/g15-mesa, because the
# greeter user cannot read home directories, and installs
# files/g15-greeter-env-generator. Run it again after a Mesa update; the copy
# is not updated by itself. Needs scripts/install-plasma-session.sh first.
#
# Back to the CPU renderer: sudo touch /etc/g15/greeter-cpu
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
prefix=$(cd -- "${1:?usage: $0 MESA_PREFIX}" && pwd)
dest=/usr/local/lib/g15-mesa
release=$(uname -r)
[[ $release == *-display-driver-g15 ]] || { echo "not the G15 kernel: $release" >&2; exit 1; }
command -v patchelf >/dev/null || { echo 'install patchelf first: sudo dnf install patchelf' >&2; exit 1; }

tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/lib/gbm"
cp -L "$prefix"/lib/libgallium-*-devel.so "$prefix/lib/libEGL_mesa.so.0" "$prefix/lib/libgbm.so.1" "$tmp/lib/"
cp -L "$prefix/lib/gbm/dri_gbm.so" "$tmp/lib/gbm/"
for f in "$tmp/lib/libEGL_mesa.so.0" "$tmp/lib/libgbm.so.1" "$tmp/lib/gbm/dri_gbm.so"; do
    patchelf --set-rpath "$dest/lib" "$f"
done
printf '{"file_format_version": "1.0.0", "ICD": {"library_path": "%s/lib/libEGL_mesa.so.0"}}\n' "$dest" > "$tmp/50_g15_mesa.json"

# New directory, then swap: never write into libraries that may be in use.
sudo rm -rf "$dest.new"
sudo mkdir -p "$dest.new"
sudo cp -r "$tmp/." "$dest.new/"
sudo chown -R root:root "$dest.new"
sudo chmod -R u=rwX,go=rX "$dest.new"
if [[ -e $dest ]]; then sudo rm -rf "$dest.old"; sudo mv "$dest" "$dest.old"; fi
sudo mv "$dest.new" "$dest"
sudo rm -rf "$dest.old"
sudo restorecon -R "$dest" 2>/dev/null || true

sudo install -Dm 0755 "$root/files/g15-greeter-env-generator" /etc/systemd/user-environment-generators/71-g15-greeter
# The CPU settings of install-plasma-session.sh would win over the generator.
env=/etc/g15/greeter-$release.env
if [[ -e $env ]]; then sudo mv "$env" "$env.off"; fi
echo "installed $dest; the next login screen uses the GPU"
