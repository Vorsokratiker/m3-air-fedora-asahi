#!/usr/bin/env bash
# Build megi's libva-v4l2_request (VA-API on V4L2 stateless decoders) with
# patches/libva-v4l2-request-0001-apple-avd-chrome.patch, so Chrome can
# decode video on the M3's AVD. No root needed.
#
#   scripts/build-libva-v4l2-request.sh OUTDIR
#
# The driver ends up in OUTDIR/build/src/v4l2_request_drv_video.so; pass
# OUTDIR/build/src to install-browser-launchers.sh. Fedora's own
# libva-v4l2-request package is bootlin's 2019 version and doesn't work.
# Needs avd-fw (README step 11) at runtime.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
out=${1:?usage: $0 OUTDIR}
rev=cac6ece
patch=$here/../patches/libva-v4l2-request-0001-apple-avd-chrome.patch
image=registry.fedoraproject.org/fedora:$(rpm -E %fedora)

[[ ! -e $out ]] || [[ -z $(ls -A "$out") ]] || { echo "$out is not empty" >&2; exit 1; }
git clone -q https://xff.cz/git/libva-v4l2_request/ "$out"
git -C "$out" checkout -q "$rev"
git -C "$out" apply "$patch"
out=$(cd -- "$out" && pwd)

podman run --rm -v "$out:/src:z" "$image" bash -c '
    set -e
    dnf -y -q install gcc meson ninja-build libva-devel libdrm-devel kernel-headers >/dev/null
    cd /src && meson setup build >/dev/null && ninja -C build'

so=$out/build/src/v4l2_request_drv_video.so
[[ -s $so ]] || { echo "build failed" >&2; exit 1; }
echo "built $so"
echo "check: LIBVA_DRIVERS_PATH=$out/build/src LIBVA_DRIVER_NAME=v4l2_request vainfo --display drm --device /dev/dri/renderD128"
