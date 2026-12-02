#!/usr/bin/env bash
# Build Fedora's own m1n1 (the version installed on this machine) plus the
# J613 external-display patch from m3_gpu (display/m1n1.patch) and this
# repo's patches/m1n1-0001 (GPU memory regions for the kernel), with Fedora's
# spec file and build flags, in a throwaway fedora container. No root needed.
#
#   scripts/build-m1n1-display.sh M3_GPU_DIR OUTDIR
#
# M3_GPU_DIR: the vartia-ai/m3_gpu checkout (has display/m1n1.patch).
# OUTDIR:     new or empty work folder; the result is OUTDIR/m1n1.bin.
# Tested with m1n1 1.9.9-1.fc45 (m3_gpu's display patch) and 2.0.1-1.fc45
# (patches/m1n1-display-2.0.1.patch, the same patch ported); the display
# patch only touches src/kboot.c.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
m3gpu=$(cd -- "${1:?usage: $0 M3_GPU_DIR OUTDIR}" && pwd)
out=${2:?usage: $0 M3_GPU_DIR OUTDIR}
mkdir -p "$out"; out=$(cd -- "$out" && pwd)
[[ -z $(ls -A "$out") ]] || { echo "$out is not empty" >&2; exit 1; }
patch=$m3gpu/display/m1n1.patch
[[ -s $patch ]] || { echo "no $patch" >&2; exit 1; }
nvr=$(rpm -q --qf '%{NAME}-%{VERSION}-%{RELEASE}' m1n1)
# m1n1 2.0 moved the code the display patch hooks into: use this repo's port.
if [[ $(rpm -q --qf '%{VERSION}' m1n1) == 2.* ]]; then
    patch=$here/../patches/m1n1-display-2.0.1.patch
fi
image=registry.fedoraproject.org/fedora:$(rpm -E %fedora)

mkdir -p "$out/srpm" "$out/SOURCES" "$out/SPECS"
(cd "$out/srpm" && dnf download -q --source "$nvr" && rpm2cpio ./*.src.rpm | cpio -idm --quiet)
find "$out/srpm" -maxdepth 1 -type f ! -name '*.spec' ! -name '*.src.rpm' -exec cp -t "$out/SOURCES" {} +
cp "$patch" "$out/SOURCES/j613-display-dcpext.patch"
cp "$here/../patches/m1n1-0001-t8122-gpu-regions.patch" "$out/SOURCES/j613-gpu-regions.patch"
python3 -I - "$out/srpm/m1n1.spec" "$out/SPECS/m1n1.spec" <<'EOF'
import re, sys
t = open(sys.argv[1]).read()
patches = list(re.finditer(r'^Patch\d*:.*$', t, re.M))
if not patches:
    sys.exit('no Patch lines in m1n1.spec')
last = patches[-1]
t = t[:last.end()] + ('\n# J613 external display: reserve dcpext firmware (m3_gpu display/m1n1.patch)'
                      '\nPatch900:       j613-display-dcpext.patch'
                      '\n# J613 G15: GPU memory regions from Apple\'s device tree (patches/m1n1-0001)'
                      '\nPatch901:       j613-gpu-regions.patch') + t[last.end():]
t, n = re.subn(r'^(Release:\s*).*$', r'\g<1>1.j613display%{?dist}', t, count=1, flags=re.M)
if n != 1:
    sys.exit('no Release line in m1n1.spec')
open(sys.argv[2], 'w').write(t)
EOF
cp "$here/../container/build-m1n1-rpm.sh" "$out/build.sh"
podman run --rm -v "$out:/work:z" "$image" /work/build.sh

rpmfile=$(ls "$out"/RPMS/noarch/m1n1-[0-9]*.j613display*.rpm)
mkdir -p "$out/extract"
(cd "$out/extract" && rpm2cpio "$rpmfile" | cpio -idm --quiet)
cp "$out/extract/usr/lib/m1n1/m1n1.bin" "$out/m1n1.bin"
n=$(strings "$out/m1n1.bin" | grep -c 'J613 dcpext' || true)
[[ $n -gt 0 ]] || { echo 'the built m1n1.bin has no J613 dcpext code' >&2; exit 1; }
g=$(strings "$out/m1n1.bin" | grep -c 'GPU: T8122' || true)
[[ $g -gt 0 ]] || { echo 'the built m1n1.bin has no T8122 GPU-region code' >&2; exit 1; }
echo "built $out/m1n1.bin from $nvr + display patch ($n display messages) + GPU regions"
sha256sum "$out/m1n1.bin"
