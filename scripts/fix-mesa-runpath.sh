#!/usr/bin/env bash
# Make the G15 Mesa build usable by KWin.
#
#   scripts/fix-mesa-runpath.sh MESA_PREFIX      (e.g. ~/g15-mesa)
#
# 1. /usr/bin/kwin_wayland has the cap_sys_nice file capability, so glibc runs
#    it in secure mode and ignores LD_LIBRARY_PATH: KWin never found
#    libgallium and quit with "Found no render device". Setting an absolute
#    RUNPATH on the G15 libraries works in secure mode too.
# 2. The build bundles an older libexpat.so.1 (2.5). With LD_LIBRARY_PATH set
#    for the session it shadowed the system copy and broke Python programs
#    (pyexpat: undefined symbol XML_SetReparseDeferralEnabled). It is moved
#    aside; Mesa works with the system libexpat.
#
# Needs patchelf (sudo dnf install patchelf). Keeps a backup of every file it
# changes. Safe to run again.
set -euo pipefail
prefix=$(cd -- "${1:?usage: $0 MESA_PREFIX}" && pwd)
lib=$prefix/lib
command -v patchelf >/dev/null || { echo 'install patchelf first: sudo dnf install patchelf' >&2; exit 1; }
[[ -e $lib/gbm/dri_gbm.so && -e $lib/libEGL_mesa.so.0 && -e $prefix/50_g15_mesa.json ]] \
    || { echo "$prefix does not look like a G15 Mesa install" >&2; exit 1; }

backup=$prefix/lib-backup-before-runpath
if [[ ! -d $backup ]]; then
    mkdir -p "$backup"
    cp -a "$lib/gbm/dri_gbm.so" "$(readlink -f "$lib/libEGL_mesa.so.0")" \
        "$(readlink -f "$lib/libgbm.so.1")" "$backup/"
fi
for f in "$lib/gbm/dri_gbm.so" "$(readlink -f "$lib/libEGL_mesa.so.0")" "$(readlink -f "$lib/libgbm.so.1")"; do
    patchelf --set-rpath "$lib" "$f"
    printf '%s: RUNPATH %s\n' "${f#"$prefix"/}" "$(patchelf --print-rpath "$f")"
done

shopt -s nullglob
expat=("$lib"/libexpat.so*)
if (( ${#expat[@]} )); then
    mkdir -p "$prefix/bundled-expat-disabled"
    mv "${expat[@]}" "$prefix/bundled-expat-disabled/"
    echo "moved bundled libexpat to $prefix/bundled-expat-disabled/"
fi

echo '--- resolved without LD_LIBRARY_PATH:'
env -u LD_LIBRARY_PATH ldd "$lib/gbm/dri_gbm.so" "$lib/libEGL_mesa.so.0" | grep -E 'gallium|gbm|expat|not found'
if env -u LD_LIBRARY_PATH ldd "$lib/gbm/dri_gbm.so" "$lib/libEGL_mesa.so.0" | grep -q 'not found'; then
    echo 'some libraries are not found, see above' >&2; exit 1
fi
echo ok
