#!/usr/bin/env bash
# Run one test program on lavapipe and on our Vulkan driver and compare.
# Run it from the build copy (see build.sh).
#
#   ~/codex/g15-build/vulkan-test/run-ref.sh [--ref-only] PROGRAM [ARGS...]
#
# vktri also gets a .ppm path as last argument; the two images may differ by
# at most 1 per channel. G15_VK_ICD selects another driver file, HK_G15=1 is
# passed on when it is set. OUT keeps the images (default: a temporary
# directory).
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
ours=${G15_VK_ICD:-$HOME/codex/g15-build/mesa-vk-install/share/vulkan/icd.d/asahi_icd.aarch64.json}
ref=/usr/share/vulkan/icd.d/lvp_icd.aarch64.json
ref_only=0
[[ ${1:-} == --ref-only ]] && { ref_only=1; shift; }
prog=${1:?usage: $0 [--ref-only] PROGRAM [ARGS...]}; shift
if [[ -z ${OUT:-} ]]; then
    OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
fi
mkdir -p "$OUT"

run() { # name, driver file, args...
    local name=$1 icd=$2; shift 2
    local extra=()
    [[ $prog == vktri ]] && extra=("$OUT/$name.ppm")
    [[ -e $icd ]] || { echo "$name: no driver file $icd" >&2; return 3; }
    echo "--- $name"
    VK_DRIVER_FILES=$icd timeout 120 "$here/$prog" "$@" "${extra[@]}"
}

run lavapipe "$ref" "$@"
(( ref_only )) && exit 0
run ours "$ours" "$@"
if [[ $prog == vktri ]]; then
    python3 "$here/ppmcmp.py" "$OUT/lavapipe.ppm" "$OUT/ours.ppm" 1
fi
