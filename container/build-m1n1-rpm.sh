#!/bin/bash
# Runs inside a throwaway fedora container (scripts/build-m1n1-display.sh
# mounts the work folder at /work). Builds the m1n1 RPM from /work/SPECS.
set -euo pipefail
dnf -y -q install rpm-build rpmdevtools 'dnf-command(builddep)' >/dev/null
cd /work
dnf -y -q builddep --spec SPECS/m1n1.spec >/dev/null
# m1n1's Rust crates are dynamic build dependencies: resolve them in a second pass.
rpmbuild -br --define "_topdir /work" SPECS/m1n1.spec > br.log 2>&1 || true
dnf -y -q builddep SRPMS/*.buildreqs.nosrc.rpm >/dev/null
rpmbuild -bb --define "_topdir /work" SPECS/m1n1.spec > build.log 2>&1 \
    || { tail -40 build.log; exit 1; }
tail -1 build.log
