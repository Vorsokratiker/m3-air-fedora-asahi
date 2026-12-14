#!/bin/sh
# Build gpu-matmul on macOS (Apple silicon), next to this script.
set -e
cd "$(dirname "$0")"
clang -fobjc-arc -O2 -mmacosx-version-min=14.0 -arch arm64 \
    -framework Metal -framework MetalPerformanceShaders -framework Foundation \
    matmul.m -o gpu-matmul
echo "built $(pwd)/gpu-matmul"
echo "run S: ./gpu-matmul rheavy [N=8] [MS=200] [VMS=12]"
