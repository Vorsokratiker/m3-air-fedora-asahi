#!/usr/bin/env bash
# Copy the test programs to a directory the build container can see, build
# them there and link nothing back: run them from that copy.
#
#   tests/vulkan/build.sh [DIR]        (default ~/codex/g15-build/vulkan-test)
#
# The container needs vulkan-headers, vulkan-loader-devel and glslang.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
dir=${1:-$HOME/codex/g15-build/vulkan-test}
mkdir -p "$dir/shaders"
cp -pu "$here"/{*.c,*.h,Makefile,*.sh,*.py} "$dir/"
cp -pu "$here"/shaders/* "$dir/shaders/"
podman exec "${CONTAINER:-g15-compiler}" make -C "$dir"
echo "built in $dir"
