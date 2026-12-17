#!/bin/sh
# Run U on macOS (M3): compiled code and timings of llama.cpp's matrix-vector
# kernels, for the generation speed on Linux. See README.md.
#
#   sh run-u.sh [MODELDIR]
#
# Results: run-u-out.tgz next to this script. MODELDIR (optional) holds the two
# GGUF files; with it and llama-bench on PATH, llama.cpp is measured again too.
cd "$(dirname "$0")" || exit 1
case "${1:-}" in "" | /*) M=${1:-} ;; *) M=$OLDPWD/$1 ;; esac
O=run-u-out
if ! xcode-select -p >/dev/null 2>&1; then
   echo "The command line tools are missing. Run: xcode-select --install"
   exit 1
fi
mkdir -p $O/archives || exit 1
{ sw_vers; sysctl -n machdep.cpu.brand_string; pmset -g batt | head -1; pmset -g | grep -i lowpower; } > $O/system.txt 2>&1
echo "== building"
if ! clang -fobjc-arc -O2 -mmacosx-version-min=14.0 -arch arm64 -framework Metal -framework Foundation \
   matvec.m -o gpu-matvec > $O/build.txt 2>&1; then
   cat $O/build.txt
   echo "Build failed. Please bring back $O/build.txt."
   exit 1
fi
./gpu-matvec archive $O/archives > $O/archive.txt 2>&1
echo "== compiled code: $(ls $O/archives | wc -l | tr -d ' ') of 19 files"
for t in speed bench token; do
   echo "== $t"
   ./gpu-matvec $t > $O/$t.txt 2>&1 || echo "ERROR $t ended with status $?" >> $O/$t.txt
   grep -E '^(READ|RATE|EMPTY|BENCH|TOKEN)' $O/$t.txt
done
if [ -n "$M" ] && command -v llama-bench >/dev/null 2>&1; then
   for f in qwen2.5-0.5b-instruct-q4_0.gguf qwen2.5-1.5b-instruct-q4_k_m.gguf; do
      [ -f "$M/$f" ] || { echo "missing: $f"; continue; }
      (cd "$M" && llama-bench -m "$f" -p 0 -n 64 -r 5 -fa 0) 2>&1 | grep '^|' | tee -a $O/llama-bench.txt
   done
fi
echo
if grep -h -E 'ERROR|WRONG' $O/*.txt; then
   echo "Some parts failed (lines above). The results are still useful, please bring them back."
else
   echo "All parts worked."
fi
tar czf run-u-out.tgz $O && echo "Results: $(pwd)/run-u-out.tgz"
