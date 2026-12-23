#!/bin/bash
# serve-gpu.sh [extra llama-server options]: Qwen4-35B-A3B 2.6bpw on the GPU, port 8080, local machine only. CTX= context (8192).
ulimit -c 0
W=${G15_BUILD:-$HOME/codex/g15-build}; B=$W/llama.cpp/build-cl/bin
M=${MODEL:-$W/models/qwen4-35b-a3b/Qwen4-35B-A3B-Ora-2.6bpw-00001-of-00002.gguf}
systemctl --user reset-failed llama-gpu.scope 2>/dev/null
exec systemd-run --user --scope -q -u llama-gpu -p MemoryMax=${MEM:-13900M} -p MemorySwapMax=0 choom -n 900 -- \
 env ASAHI_G15_GRAPHICS=1 RUSTICL_ENABLE=asahi OCL_ICD_FILENAMES=${CLLIB:-$W/mesa-cl-test/lib}/libRusticlOpenCL.so.1 GGML_OPENCL_ALLOW_UNKNOWN=1 LD_LIBRARY_PATH=$B \
 $B/llama-server -m $M --host 127.0.0.1 --port 8080 -c ${CTX:-8192} -np 1 -cram 0 --ctx-checkpoints ${CKPT:-4} -ngl ${NGL:-99} -fa off --lazy-mode on --jinja "$@"
