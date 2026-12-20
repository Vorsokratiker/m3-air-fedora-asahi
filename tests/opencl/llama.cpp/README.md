# llama.cpp on the G15 through OpenCL (rusticl)

`g15-opencl.patch` applies to llama.cpp `ead0e29` and lets its OpenCL
backend run on the M3 GPU through rusticl (Mesa with mesa-0043 to
mesa-0082, built with `-Dgallium-rusticl=true`, see the main README).

What the patch does, all behind `GGML_OPENCL_ALLOW_UNKNOWN=1`:

- Takes an unknown GPU instead of dropping it, on the Intel code path, and
  skips the `cl_khr_subgroups` check (rusticl reports the OpenCL 3.0
  feature `__opencl_c_subgroups` instead).
- Compiles the kernels with the Intel variant macros (`-DINTEL_GPU=1`,
  empty `REQD_SUBGROUP_SIZE_*`). Their 16-wide work-groups run as partial
  32-wide subgroups. The 12 kernels whose Intel layout uses two subgroups
  per work-group (`q8_0`, `q6_K`, `q1_0`, `mxfp4` matrix-vector, also the
  `_id` variants) emulate two 16-lane subgroups inside one hardware
  subgroup (`GGML_OPENCL_SG32_EMU16`).
- Splits launches whose global size is not a multiple of the local size
  into uniform launches (rusticl has no non-uniform work-groups).
- Reports flash attention as unsupported on devices without images (its
  kernels read K/V through `image1d_buffer_t`).
- Fixes one kernel that used an unqualified pointer for global memory
  (`mul_mm_q4_k_f32_l4_lm.cl`; the device has no generic address space) and
  the pointer casts in `argsort.cl` (clang rejects them).
- Reports non-uniform work-group support (the split above), so ops keep
  their intended local sizes; with a NULL local size the runtime may pick
  y/z sizes above 1, which broke kernels that index rows by group id (PAD).
- Native 32-wide variants (`GGML_OPENCL_SG32`, host `sg32`) of the `q4_0`
  and `q8_0` matrix-vector kernels instead of 16-wide subgroups that leave
  half of each 32-lane subgroup idle, and `q8_0` quants loaded as one 8-byte
  word (a `char` `vload8` has alignment 1 and becomes eight byte loads).
  4096 x 14336 matrix-vector: `q4_0` 1428 -> 787 us, `q8_0` 1577 -> 1060 us.
  The same for `q4_K` (1916 -> 1050 us) and `q6_K` (two native 32-wide
  subgroups instead of two emulated 16-lane ones).
- Fixes the Adreno E031 detection on other GPUs:
  `get_adreno_cl_compiler_version()` defaults to E031 0.0 when the driver
  string has no Adreno version, so every non-Adreno GPU (Intel too) built
  the `q6_K` kernel with `ADRENO_OLD_COMPILER` and its `printf`
  workaround. A kernel with `printf` makes the runtime read the printf
  buffer back after each launch, one GPU sync per `q6_K` launch (29 per
  token on Qwen2.5-1.5B). Also passes upstream's `GGML_CL_NO_PRINTF_WA`.
- `GGML_CL_TRACE=1` prints every kernel launch with its sizes;
  `GGML_CL_TIME=1` times each launch (around a `clFinish`, so each time
  includes one submit round trip) and prints a summary at exit.

- Vision files (`--mmproj`): initialises OpenCL before its buffer alignment and
  maximum size are asked. The server measures the vision file before any
  backend exists and crashed there. `LLAMA_MTMD_FA=on|off|auto` sets flash
  attention for the vision encoder alone: the language model is faster with
  `-fa off`, but the encoder then builds the full attention table, about 1 GB for
  a picture of 1024 tokens. With `on` the encoder's attention runs on the CPU,
  the rest on the GPU.

- Expert models (tested with Qwen4-35B-A3B at 2.6 bits per weight) run
  completely on the GPU. New kernels for 32-wide subgroups, one source for
  `IQ2_XXS`, `IQ2_XS`, `IQ2_S`, `IQ3_S` and `IQ4_XS`: matrix-vector
  (`mul_mv_sg32_f32_flat.cl`), matrix-matrix with the subgroup matrix
  instruction (`mul_mm_sg32_f32.cl`), both also as `MUL_MAT_ID`. The
  codebooks are stored as 16-bit floats with the sign bits ready for an xor
  (`sg32_tables.cl`, generated). For prompts, `moe_tiles.cl` sorts the
  (token, expert) pairs by expert, so each weight is unpacked once for up to
  32 tokens. `q5_K` gets the tuned `q4_K` code.
- Matrix-vector kernels no longer branch on every row (`if (row < ne01)`):
  rows past the end repeat the last one and are not stored. Each branch made
  the compiler shuffle all live registers.
- `gated_delta_net` adds up a column with one subgroup reduction (29 to
  5.6 ms for 512 tokens), `im2col` puts many channels into one work-group.
- The server picks the next token from the top-k candidates only, when no
  other sampler needs the full list (same output). The GPU waits 1.2 instead
  of 1.9 ms per token; `LLAMA_NO_TOP_K_PREFILTER=1` turns it off.
- `q8_0` matrix-vector products use the shared 32-wide kernel too. Matrices
  with few, wide rows split their columns over 2 or 4 subgroups
  (`SG32_SPLIT`), so that a launch keeps the whole GPU busy.
- The expert kernel gets slot and token as separate dimensions: the 64-bit
  remainder of the group id took 2000 instructions per thread.
- Graphs of expert models are reordered too, so that independent nodes run at
  the same time (`GGML_OPENCL_REORDER_MOE=0` turns it off).
- `gated_delta_net` writes the new state of a single token straight into the
  cache (`GGML_OPENCL_FUSE_STATE=0` turns it off).
- Attention of single tokens with 8 query heads per key/value head uses the
  matrix instruction (`mul_mv_f16_gqa8.cl`), up to 7 times faster with a long
  context (`GGML_OPENCL_GQA8=0` turns it off).
- Batches of 2 to 8 tokens: matrix-vector kernels instead of 64 x 64 tiles, and
  `mul_mv_sg32_cols.cl` for the large matrices. `MUL_MAT_ID` also takes `Q4_K`.
- Sparse attention at long contexts (time per launch with 8192 cells, one
  token): `lightning_indexer` with 4 heads uses the matrix instruction, 499 to
  29 us (`GGML_OPENCL_INDEXER_MAT=0` turns it off); `top_k` 149 to 30 us;
  `top_k_mask` 35 to 12 us. rusticl defines `__opencl_c_subgroups` but not
  `cl_khr_subgroups`, so `top_k` had always compiled its slow fallback.
- `-DG15_SYNC_PROF=1` builds a timer that waits for every launch and writes
  the time per kernel to `$G15_PROF_OUT`.

Build and run:

```sh
git clone https://github.com/ggml-org/llama.cpp && cd llama.cpp
git checkout ead0e29 && git apply /path/to/g15-opencl.patch
cmake -B build-cl -DGGML_OPENCL=ON -DGGML_OPENCL_USE_ADRENO_KERNELS=OFF \
      -DGGML_OPENCL_EMBED_KERNELS=ON -DLLAMA_CURL=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cl -j8 --target llama-bench llama-simple test-backend-ops
ASAHI_G15_GRAPHICS=1 RUSTICL_ENABLE=asahi OCL_ICD_FILENAMES=~/g15/mesa-cl/lib/libRusticlOpenCL.so.1 \
GGML_OPENCL_ALLOW_UNKNOWN=1 ./build-cl/bin/llama-bench -m model.gguf -ngl 99 -fa 0
```

Measured 2026-12-13 (Qwen2.5-0.5B-Instruct Q4_0, `llama-bench -p 128 -n 32`):

| | prompt pp128 | generation tg32 |
|---|---|---|
| CPU (`-ngl 0`) | 446 t/s | 21.6 t/s |
| G15 GPU (`-ngl 99`) | 679 t/s | 29.6 t/s |

Perplexity on 12 KB of text (`-c 256`): CPU 36.757, GPU 36.739.

Qwen2.5-1.5B-Instruct Q4_K_M (mesa-0058, 2026-12-14):

| | prompt pp128 | generation tg32 |
|---|---|---|
| CPU (`-ngl 0`) | 102 t/s | 24.8 t/s |
| G15 GPU (`-ngl 99`) | 74 t/s | 11.9 t/s |

Perplexity: CPU 25.468, GPU 25.328. K-quants are still slower on the GPU:
the tiled `q4_K` matmul reaches about 190 GFLOPS (dequantization inside the
tile load) and the matrix-vector kernels about 30 GB/s.
`test-backend-ops -o MUL_MAT`: every supported case passes (f32, f16,
bf16, q4_0..q8_0, k-quants, iq-quants, q1_0, mxfp4). All ops: 11778 pass
before the PAD and argsort fixes; after them the remaining failures are
`MUL_MAT_ID` with `q4_0` at one token (the MoE decode kernel
`kernel_mul_mv_id_q4_0_f32_8x_flat`, cause not found yet) and one `f16`
ADD at 1.09e-7 against a 1e-7 limit.

Measured 2026-12-15 with mesa-0060 (full clock, native subgroup reductions,
early submission; on battery, mean of two runs). Generation is over 512
and 256 tokens, so it is not directly comparable with tg32 above:

| | prompt pp128 | generation |
|---|---|---|
| 0.5B Q4_0 | 918 t/s | 48.0 t/s (tg512) |
| 1.5B Q4_K_M | 313 t/s | 18.0 t/s (tg256) |

The 1.5B prompt speed was 99 t/s until the patch stopped the tiled matmul
kernels (q2_0, q2_K to q5_K, iq*) from taking the Intel tile: rusticl
advertises `cl_intel_required_subgroup_size`, so they used 8x8 outputs per
thread. With 4x8, as in the `q4_0` kernel, it is 258 t/s; unpacking `q4_K`
one tile row at a time (one scale lookup per 16 weights instead of per 4)
gives 313. `test-backend-ops -o MUL_MAT`: 2611 pass, 0 fail.

With mesa-0061 to mesa-0064 and two new `q4_K` kernels, 1.5B Q4_K_M reaches
399 t/s (pp128), 437 t/s (pp512) and 28 t/s (tg64), so generation is now
faster than on the CPU (24.8). The matrix-vector kernel uses vector loads and
converts the weights in place; the prompt kernel uses the matrix instruction
(`cl_mesa_simdgroup_matrix`). Perplexity is unchanged.

With mesa-0065 to mesa-0067, matrix kernels for `q6_K`, `q8_0` and `q4_0`,
and rewritten matrix-vector kernels for `q4_0`, `q4_K`, `q6_K` and `q8_0`
(2026-12-15, on the charger, median of 8 runs; generation varies by about
15% between runs):

| | pp128 | pp512 | tg64 | tg256 |
|---|---|---|---|---|
| 0.5B Q4_0 | 1201 | 1444 | 62 | 62 |
| 1.5B Q4_K_M | 470 | 507 | 34 | 39 |

The matrix-vector kernels read 74 to 85 GB/s on large matrices; a plain read
loop reaches 85. `test-backend-ops -o MUL_MAT`: 2609 pass, 0 fail.

With mesa-0068 to mesa-0070 and concurrent launches (2026-12-15, on the
charger, medians; runs agree within about 3%):

| | pp128 | pp512 | tg64 |
|---|---|---|---|
| 0.5B Q4_0 | 1350 | 1473 | 96 |
| 1.5B Q4_K_M | 494 | 511 | 49.8 |

Concurrent launches: the backend uses an out-of-order queue, tracks which
memory the nodes of the graph read and write, and puts a barrier only where
two nodes overlap. It also moves nodes forward so that independent ones (the
Q, K and V branches) run side by side. Both follow llama.cpp's Metal backend.
`GGML_OPENCL_CONCURRENT=0` and `GGML_OPENCL_REORDER=0` turn them off,
`GGML_CL_ORDER=1` prints which nodes wait. Graphs with `MUL_MAT_ID` (MoE) are
not reordered. The backend also no longer waits for a queue that is already
empty, and small tensor writes are copied and queued instead of blocking: 14
blocking calls between two tokens cost 0.7 ms. Without any waiting, which gives wrong results, generation
would reach 124 and 61 t/s; that measurement was made before mesa-0070.

`test-backend-ops` over all ops finishes since mesa-0073 (`TOP_K` needs
`__local` atomics): 14660 of 14664 pass. The four failures are three `bf16`
`MUL_MAT_ID` (the CPU result is NaN as well) and one `RMS_NORM_MUL_ROPE` case
(`reuse=MUL`): `rope.cl` takes `src2 == src0` to mean that there are no
frequency factors, and this test passes the input itself as factors. That is
in upstream llama.cpp and no model does it.

**Fixed on 2026-12-16: wrong attention while generating.** The upstream kernel
`kernel_mul_mat_f16_f32_l4_x8` copies the query to local memory with one lane
per entry and assumes 64-wide subgroups. With 32 lanes, rows of more than 128
values were computed with garbage. This hit the V cache with 192 or 256 cells,
so generated text was bad from token 129 on until the cache window grew past
256. All generation before this fix had the error; prompt processing uses
other kernels and was right, which is why the usual perplexity run did not
show it. One token per step (`-c 512 -ub 1`) does:

| | 0.5B | 1.5B |
|---|---|---|
| GPU, batches of 512 | 29.557 | 20.271 |
| GPU, one token per step, before | 48.225 | not measured |
| GPU, one token per step, fixed | 29.557 | 20.271 |
| CPU, batches | 29.547 | not measured |

The patch also adds these shapes to `test-backend-ops` (`MUL_MAT`: 2627 pass).
Speed did not change.

**Fixed on 2026-12-16: `q4_0` mixture-of-experts models.** The upstream kernel
`kernel_mul_mv_id_q4_0_f32_8x_flat` divides by `r2 = ne12/ne02`, which is 0 for
fewer tokens than experts, so every generated token used wrong weights. The
division is not needed. The `mxfp4` kernel had the same line. `MUL_MAT_ID` goes
from 641 to 693 of 696.

**Use `-fa off`.** With `auto`, llama.cpp lays out the V cache for flash
attention, then finds that the device has none, and copies the whole V cache
in every layer of every token. Generation (tg64) on battery, with the fix:

| | auto | off |
|---|---|---|
| 0.5B Q4_0 | 98 | 102 |
| 1.5B Q4_K_M | 50 | 54 |

The `auto` values were measured before the fix.

Perplexity (12 KB of text, `-c 256`): 36.739 and 25.327, the same with early
submission off. macOS: 36.738 and 25.343.

macOS 15.7.4 (Metal) on the same model of laptop: 3010 and 179 t/s (tg32)
for 0.5B, 909 and 76 t/s for 1.5B.

`GGML_CL_TIME=2` prints the GPU time per kernel without the submit round
trip. It repeats each launch, so the model's output is wrong in this mode.
It overstates short launches a lot (`add_row`: 20 us, in place 2 to 6 us).
For the cost in place, use `GGML_CL_TWICE=name,name` with `GGML_CL_TIMES=8`:
the kernels are launched 8 more times, and the added token time divided by 8
is their cost. `GGML_CL_SKIP=name,name` leaves them out.

Open: flash attention (needs images), and generation speed. Launch overhead is small
(6-7 us per dependent dispatch, one submit per token); per token most time
goes to the `q8_0` output projection (151936 x 896, about 11 ms, 13 GB/s)
and, before mesa-0059, the subgroup reductions.

**Faster prompts (2026-12-16).** Tokens per second, `-fa off`, on the charger,
medians:

| | 0.5B pp128 | 0.5B pp512 | 1.5B pp128 | 1.5B pp512 |
|---|---|---|---|---|
| before | 1331 | 1447 | 491 | 507 |
| mesa-0071 and 0072 (local memory accesses joined) | 1679 | 1777 | 628 | 643 |
| `f16` with the matrix instruction, K and Q not copied | 1953 | 2117 | 678 | 706 |
| faster `cpy` and `rope` | 2200 | 2412 | 708 | 739 |
| `q4_K`, `q6_K`: scales and shared weight words read once (means) | 2200 | 2412 | 741 | 764 |

- The `f16` prompt kernel (attention) used to copy permuted K and Q into
  contiguous buffers first. Their rows are only apart, and the kernel takes
  strides.
- `kernel_cpy_f32_f32_rows` moves contiguous rows in vectors. The old kernel
  moved one float at a time: 728 us per launch, now 34 (1.5B).
- `kernel_rope_neox_f32_heads` computes pow, sin and cos once per position
  instead of once per head: 311 us, now 57 (1.5B). It is used for more than
  one position; for a single token the old kernel is 1 to 2% faster.

**Cheaper `rope` (2026-12-16).** It now uses `native_cos`, `native_sin` and
`native_exp2`, and computes the YaRN limits only for YaRN models: 12 us per
launch, now 6, for 56 launches per token. Measured with `../ropeacc.c` up to
position 32768, the largest error is the same as with the library functions
and the mean error is 25% larger. Other OpenCL devices may be less exact.
`add` no longer divides to find its row, which changed nothing measurable.
Without any `add` and `rope` a token would take only 3% less time, so the
small kernels are done.

Generation is about 107 and 55 (54 before `rope`). Perplexity is unchanged with
batches and with one token per step. `test-backend-ops`: `MUL_MAT` 2777 pass
(150 new cases with permuted inputs and tiles that are not full), `ROPE` 690,
`CPY` 149, `CONT` 85, 0 fail. Over all ops the known failures above remain.

Measured 2026-12-18 (Qwen4-35B-A3B, Ora 2.6 bpw, no desktop running, 14.4 GB
of memory free; `-lzm on -lm mmap` leaves the 11.5 GB n-gram table on the SSD):

| | prompt pp512 | generation tg64 |
|---|---|---|
| first run on the GPU | 69 t/s | 6.5 t/s |
| with the new kernels and mesa-0080 | 180 t/s | 15.7 t/s |
| with `QWEN4-SPEED-PLAN.md`, steps 2 to 4, and mesa-0082 | 183 t/s | 20.9 t/s |
| with `QWEN4-BANDWIDTH-PLAN.md` (2026-12-20) | 192 t/s | 22.4 t/s |

`QWEN4-BANDWIDTH-PLAN.md` brought three changes, each with an off switch
(the old way back), measured as time per token in the same session:

- `GGML_OPENCL_ARGSORT_RANK=0`: the expert choice (`argsort` of 256 values)
  counts for each value how many come before it, one launch, instead of a
  bitonic sort: 46.4 to 45.5 ms. For equal values the new sort keeps the order
  of the experts; the old one did not fix it. That is the only difference.
- `GGML_OPENCL_FLUSH=0` (or `RUSTICL_FLUSH_EVERY` set by hand): the backend
  submits the graph itself, first after 16 launches, then every 128, instead
  of rusticl submitting every 32: about 0.6 ms.
- `GGML_OPENCL_TSIGN=0`: `IQ2_XXS`, `IQ2_XS` and `IQ2_S` store their sign bits
  reordered when loaded, so the kernels set the signs with a mask and need no
  sign table: 0.95 ms. The results are bit for bit the same as with the table
  (checked with fixed test data, `G15_DUMP=file test-backend-ops ...`).

Together 46.4 to 43.8 ms per token: 22.9 instead of 21.6 t/s at an empty
context, 21.0 instead of 20.1 at 8000 tokens and 19.4 instead of 18.2 at
16000. Against the old build over 3 x 1024 tokens, one token per step, the
KL divergence is 0.0004 and the most likely token is the same in 99.3 %
(with `GGML_OPENCL_ARGSORT_RANK=0`: 0 and 100 %). The same model with the
batch kernels instead differs from the one-token kernels by 0.0023: this
model magnifies rounding, because near-equal experts swap places. Dropped
because they gained nothing: tables in local memory, float tables, fusing
the `hc` matrix product with `scale` and `silu`, several rows per subgroup in
the float router product, joined loads in `gated_delta_net` (it moves 2 MB of
state per layer and is close to the memory limit already).

`llama-server` needs `--ctx-checkpoints 4`: the default of 32 snapshots of
about 60 MB each runs out of memory.

On the fanless MacBook Air the firmware halves the power (22 to 11 W) for
about 12 seconds whenever the machine gets hot, and generation drops to
5 t/s meanwhile. Starting cool, the first drop came after several minutes.
