#!/bin/sh
# Run T on macOS (M3): SIMD shuffle / reduction / threadgroup-atomic
# encodings for the Linux OpenCL work, plus llama.cpp Metal reference numbers.
#
#   sh run-t.sh MODELDIR [OUTDIR]
#
# MODELDIR holds qwen2.5-0.5b-instruct-q4_0.gguf, qwen2.5-1.5b-instruct-q4_k_m.gguf
# and ppl.txt (copied from the Linux side: ~/codex/g15-build/models/ and
# ~/codex/g15-build/cl-test/ppl.txt). llama.cpp is optional: if llama-bench /
# llama-perplexity are on PATH (e.g. `brew install llama.cpp`), they run too.
# Bring OUTDIR (default ./run-t-out) back to Linux.
set -u
cd "$(dirname "$0")"
M=${1:?usage: sh run-t.sh MODELDIR [OUTDIR]}
O=${2:-$(pwd)/run-t-out}
mkdir -p "$O/archives"
sh build.sh > "$O/build.txt" 2>&1 || { cat "$O/build.txt"; exit 1; }
sw_vers > "$O/system.txt" 2>&1
sysctl -n machdep.cpu.brand_string >> "$O/system.txt" 2>&1
./gpu-matmul sg > "$O/sg.txt" 2>&1
./gpu-matmul archive "$O/archives" > "$O/archive.txt" 2>&1
echo "== sg"; cat "$O/sg.txt"
echo "== archives: $(ls "$O/archives" | wc -l) files"
if command -v llama-bench >/dev/null 2>&1; then
   for f in qwen2.5-0.5b-instruct-q4_0.gguf qwen2.5-1.5b-instruct-q4_k_m.gguf; do
      [ -f "$M/$f" ] || { echo "missing $M/$f"; continue; }
      for fa in 0 1; do
         llama-bench -m "$M/$f" -p 128 -n 32 -r 3 -fa $fa >> "$O/llama-bench.txt" 2>&1
      done
   done
   if command -v llama-perplexity >/dev/null 2>&1 && [ -f "$M/ppl.txt" ]; then
      for f in qwen2.5-0.5b-instruct-q4_0.gguf qwen2.5-1.5b-instruct-q4_k_m.gguf; do
         [ -f "$M/$f" ] && llama-perplexity -m "$M/$f" -c 256 -b 256 -f "$M/ppl.txt" 2>&1 \
            | grep -E 'Final estimate' | sed "s|^|$f |" >> "$O/llama-ppl.txt"
      done
   fi
   llama-bench --version >> "$O/llama-bench.txt" 2>&1
   echo "== llama.cpp"; grep -E '^\|' "$O/llama-bench.txt"; cat "$O/llama-ppl.txt" 2>/dev/null
else
   echo "llama-bench not found: skipped the llama.cpp reference (brew install llama.cpp)"
fi
echo "results in $O"
