# Host profile for qwen-server (github.com/Vorsokratiker/qwen-home) on the MacBook Air M3 with the G15 GPU driver from this
# repository: llama.cpp built with tests/opencl/llama.cpp, Mesa's OpenCL (rusticl) from the G15 Mesa build.
# Install as /etc/qwen-server.d/g15.sh. Settings in /etc/qwen-server.conf win: G15_BUILD (~/codex/g15-build), MODEL, CLLIB, FA.
W=${G15_BUILD:-$HOME/codex/g15-build}
: "${LLAMA_SERVER:=$W/llama.cpp/build-cl/bin/llama-server}"
: "${MODEL:=$W/models/qwen4-35b-a3b/Qwen4-35B-A3B-Ora-2.6bpw-00001-of-00002.gguf}"
: "${FA:=off}"   # the G15 OpenCL path has no flash attention kernel
export ASAHI_G15_GRAPHICS=1 RUSTICL_ENABLE=asahi GGML_OPENCL_ALLOW_UNKNOWN=1 LD_LIBRARY_PATH=${LLAMA_SERVER%/*}
export OCL_ICD_FILENAMES=${CLLIB:-$W/mesa-cl-test/lib}/libRusticlOpenCL.so.1
# patched llama-server: the vision part does not build the full attention table (up to 1 GB), although the model runs with FA off
export LLAMA_MTMD_FA=${LLAMA_MTMD_FA:-on}
: "${LOCAL_MEMORY_MAX:=13900M}"   # qwen-local: memory limit when it starts the model itself (outside qwen-server.service)
