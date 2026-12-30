#!/usr/bin/env bash
# Put the Vulkan driver of a Mesa build next to the G15 OpenGL driver, so that
# the Plasma session uses it (files/g15-plasma-env-generator.in).
#
#   scripts/install-vulkan.sh BUILD_PREFIX MESA_PREFIX
#   (e.g. ~/g15-mesa-vk ~/g15-mesa; both may be the same)
#
# Copies, then renames: running programs keep the old file. The previous driver
# stays as libvulkan_asahi.so.previous. Active from the next login.
set -euo pipefail
from=$(cd -- "${1:?usage: $0 BUILD_PREFIX MESA_PREFIX}" && pwd)
to=$(cd -- "${2:?usage: $0 BUILD_PREFIX MESA_PREFIX}" && pwd)
so=$(find "$from" -name libvulkan_asahi.so | head -1)
[[ -n $so ]] || { echo "no libvulkan_asahi.so in $from" >&2; exit 1; }
[[ -r $to/50_g15_mesa.json ]] || { echo "$to is not a G15 Mesa install" >&2; exit 1; }
if ldd "$so" | grep 'not found'; then echo 'libraries are missing' >&2; exit 1; fi
dst=$to/lib/libvulkan_asahi.so
if ! [[ $so -ef $dst ]]; then
    [[ ! -e $dst ]] || cp -p "$dst" "$dst.previous"
    cp "$so" "$dst.new"
    mv -f "$dst.new" "$dst"
fi
mkdir -p "$to/share/vulkan/icd.d"
icd=$to/share/vulkan/icd.d/asahi_icd.aarch64.json
printf '{\n    "ICD": {\n        "api_version": "1.4.359",\n        "library_arch": "64",\n        "library_path": "%s"\n    },\n    "file_format_version": "1.0.1"\n}\n' "$dst" > "$icd.new"
mv -f "$icd.new" "$icd"
echo "installed: $dst"
