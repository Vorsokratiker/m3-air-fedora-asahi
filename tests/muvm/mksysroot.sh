#!/bin/bash
# in the container: mksysroot.sh DIR [dnf options]
R=$1; shift
P="glibc-devel gcc libgcc libstdc++-devel libatomic libdrm-devel wayland-devel libX11-devel libxcb-devel libxshmfence-devel libXrandr-devel xcb-util-keysyms-devel zlib-ng-compat-devel libzstd-devel expat-devel systemd-devel libdisplay-info-devel libffi-devel libXau-devel libXext-devel libXrender-devel vulkan-loader-devel"
Q=; for a in x86_64 i686; do for p in $P; do [ $a = i686 ] && [ $p = gcc ] && continue; Q="$Q $p.$a"; done; done
exec dnf --installroot=$R --forcearch=x86_64 --releasever=45 --use-host-config --setopt=install_weak_deps=False --setopt=tsflags=noscripts,nodocs --setopt=keepcache=False --repo=fedora --repo=updates "$@" install $Q wayland-protocols-devel
