# llama.cpp speed on the M3 GPU: results

llama.cpp runs on the G15 GPU through its OpenCL backend and rusticl. This
file keeps the results of three finished speed plans (December 2026): the
comparison with macOS, the final numbers and what did not work. What each
change does, its off switch and the measurements step by step are in
[`tests/opencl/llama.cpp/README.md`](../tests/opencl/llama.cpp/README.md).

## Small models: Qwen2.5 0.5B and 1.5B

Tokens per second, `-fa off`, on the charger:

| | Linux GPU | macOS (Metal) | CPU |
|---|---|---|---|
| 0.5B Q4_0 prompt (pp512) | 2460 | 3010 | 446 (pp128) |
| 0.5B Q4_0 generation (tg64) | 122.3 | 179 | 21.6 |
| 1.5B Q4_K_M prompt (pp512) | 778 | 909 | 102 (pp128) |
| 1.5B Q4_K_M generation (tg64) | 59.7 | 76 | 24.8 |

Generation is from mesa-0080, the prompt figures from the first boot with
the PMP (see below). Perplexity is unchanged by all of it: 29.557 (0.5B) and
20.27 (1.5B), with batches and with one token per step.

### The memory was not at full speed

For a long time the GPU read at most 85 GB/s, and the plans took that as the
hardware limit. It was not: Linux did not start the power management
processor (PMP), which runs the 8 MB system level cache and sets the memory
clock. A macOS run of the test in
[`tests/macos-gpu-matvec`](../tests/macos-gpu-matvec/README.md) ("run U")
showed 128 to 131 GB/s for 4 MB. Since kernel 0028 and 0029 the PMP runs on
Linux too:

| | PMP off | PMP on | macOS |
|---|---|---|---|
| GPU read, 4 MB | 80 GB/s | 112 | 128 to 131 |
| GPU read, 256 MB | 82 to 86 | 94 | 85 to 94 |
| CPU read, 4 threads | 77 | 98 | not measured |
| 0.5B pp512 / tg64 | 2412 / 111 | 2460 / 117 | 3010 / 179 |
| 1.5B pp512 / tg64 | 764 / 55.6 | 778 / 58.3 | 909 / 76 |

### Linux against macOS, same kernel

The same matrix-vector kernel on both systems (`own-mv.metal` from run U,
8960 x 1536 `q4_K`, the same matrix every launch), time per launch in us:

| | Linux | macOS |
|---|---|---|
| only the loads | 70 | 83 |
| only the arithmetic | 73 | 59 |
| complete | 103 | 84 |
| complete, 256 rows | 15 | 6 |

- macOS overlaps loads and arithmetic completely, Linux only partly.
- Per row of a large matrix both are about equal (10.6 and 10.3 ns). Linux
  loses about 10 us per launch, whatever its size: the end of a launch waits
  for its last thread, and a single thread takes 14 us for 1536 columns. The
  barrier between launches is the one macOS uses and costs nothing extra.
- For wide matrices, splitting the columns four ways instead of two made a
  test kernel faster (1536 x 8960: 109 to 101 us, results exact).
- Not the cause: number of registers (86, Apple 90), number of operations.
- Still different: Apple's loads use one pointer with fixed offsets where
  ours calculate each address, and an empty launch costs 2.6 us on Linux
  against 0.6 to 1.5 on macOS.
- Per clock and core the GPU does about 3.5 multiply-adds, logic operations
  or additions and 3 conversions (each for 32 lanes), but only 1 shift or
  integer multiplication. Keep shifts and integer multiplies out of inner
  loops.

### Tried without gain (small models)

Generation, the matrix-vector kernels:

- integer constants in uniform registers;
- decoding the scales without shifts;
- no divisions or bounds checks at the start of the kernel;
- loading 2 to 4 rows ahead (slower, up to 144 us instead of 111 to 115);
- `unpack_unorm_4x8` instead of and + convert (slower);
- fewer or more rows per group, smaller code;
- a scheduler that keeps dependent instructions apart, as Apple's code does:
  the arithmetic alone got 7 % faster, generation did not change and the
  1.5B prompt lost 6 %;
- fusing `add_row`. Without any `add` and `rope` a token would take only 3 %
  less time.

Not the cause: code fetch, work-group size, number of registers.
`ffn_gate` and `ffn_up` already overlap, as do Q, K and V.

Prompt, the `q4_K` matrix kernel (8960 x 1536, 512 tokens):

- 16-bit floats or a 4-wide layout in local memory: slower (1209 against
  2190 GFLOPS);
- larger tiles (64 x 128: 1832, 128 x 128: 1518 GFLOPS against 2130 for
  64 x 64) and a smaller depth (64 x 64 x 16: 1761);
- reading B ahead of the multiplication: 1387 GFLOPS, the registers run out.

The multiplication alone runs at 2953 of 3041 GFLOPS. Filling the local
tiles costs about a quarter of the time.

## Qwen4-35B-A3B (2.6 bits per weight)

The mixture-of-experts model (35B weights, about 3B active per token, two
GGUF parts) runs completely on the GPU. It needs about 11.3 GB of the 16 GB,
so it runs in text mode, without the KDE desktop.

| | prompt pp512 | generation |
|---|---|---|
| first run on the GPU | 69 t/s | 6.5 t/s |
| new kernels, mesa-0080 | 180 t/s | 15.7 t/s |
| graph reordering, state into the cache, mesa-0082 | 183 t/s | 20.9 t/s |
| final (2026-12-20) | 192 t/s | 22.9 t/s |

The final 22.9 t/s is the median time per token of repeated runs at an
empty context (43.8 ms); a single `tg64` run gave 22.4. With 8000 tokens of
context it is 21.0 t/s, with 16000 tokens 19.4. This is the speed of the
running server.

One token reads about 1.95 GB of weights. At 22.9 t/s that is about 45 GB/s,
half of what a plain read loop reaches (94 GB/s). The matrix kernels take
about 30 of the 44 ms; `IQ4_XS` (65 GB/s) and the expert kernels (37 to
40 GB/s, about half of it table loads) are the only parts with more than
1 ms left to win.

### What mattered

- **The launch count does matter for this model.** An earlier rule, taken
  from the small models, said that launches are cheap. Here about 2100 small
  launches per token cost about 15 ms together: launching every kernel twice
  added 45 ms, of which the matrix kernels explain only about 27. Reordering the
  graph so that independent nodes run at the same time (2102 to 1545 waits
  per token) and writing the `gated_delta_net` state straight into the cache
  brought 18.0 to 20.4 t/s.
- No branch per row in the matrix kernels (`if (row < ne01)`): it made the
  compiler shuffle every live register. Clamp the row index and skip the
  store instead.
- Tables as global buffers with a 32-bit index, not `constant` arrays.
- `get_group_id(1) % ne20` is a 64-bit division: about 2000 instructions at
  the start of every thread. Look for `size_t` divisions in every kernel.
- A launch needs about 130 subgroups to keep the GPU busy; matrices with few
  rows split their columns over 2 or 4 subgroups.
- A work-group of one or two subgroups that declares local memory runs about
  7 times slower than one without.

### Tried without gain. Do not repeat

- Instruction tuning of the matrix-vector inner loop (see the list above):
  all within 2 %.
- `--backend-sampling`: does not work together with tools.
- A shorter idle gap per token against the speed dips: the dips are heat.
- The model's own draft head (`--spec-type draft-mtp`). It runs and fits
  (`CTX=8192`), but with drafts of 2 tokens it gains on new code (21.2 to
  22.8 t/s), hardly on edits (21.3 to 21.6) and loses on prose (21.2 to
  17.9). The agent thinks in prose before it writes code, so it was left
  off. Drafts of 1 or 3 tokens and `--spec-draft-p-min` 0.7 or 0.85 are not
  better.
- Sharing the weights between the tokens of a small batch: these kernels
  are bound by computation, not by memory. The matrix instruction does help
  (`mul_mv_sg32_cols.cl`, 3 to 8 tokens for the price of about 1.8).
- Tables in local memory: slower in the model, although faster in a
  microbenchmark. Float tables for the larger codebooks (`iq3_s` 254 to
  295 us); only `IQ4_XS` gains from them.
- One fused launch for the `hc` product + `scale` + `silu`: 160 launches
  fewer, the same time.
- 2 to 8 rows per subgroup in the float router product; joined loads in
  `gated_delta_net` (it is near the memory limit already); other
  `G15_MV_VARIANT` choices (2.5 to 3.7 ms slower).
- A shuffle table for `IQ4_XS`: the hardware shuffle takes one index per
  quad; another mode would need hardware probing.
- `Q8_0` and `Q5_K` kernels: already at 80 to 100 GB/s, nothing to gain.

### Limits

- **Heat.** The MacBook Air has no fan. When it gets hot the firmware cuts
  the power from 22 to 11 W for about 12 s and generation drops to 5 t/s.
  Long jobs lose about 10 % on average. Only cooling helps.
- **Memory.** A faster weight format for the experts (`Q4_K`) would need
  about 20 GB. With vision about 560 MB stay free in a long conversation.
- **The output layer** (2048 x 248320, 350 MB) is read for every token, at
  80 GB/s already.

### How to measure

- **Heat and pauses.** A measurement taken hot is worthless. Check that the
  GPU clock step is at its top value while it runs, and leave a pause of a
  few minutes between long runs. Without pauses the second run of a long
  series drops to half speed: the laptop then draws 33 to 36 W from a
  32.5 W supply. Measure "before" and "after" in the same sitting, the base
  run first and again last; if the two base runs differ by more than 3 %,
  repeat.
- **Bit-exact checks.** This model magnifies rounding: near-equal experts
  swap places, so a changed order of additions shows up as a KL divergence
  of 0.006 although every kernel result is within 3e-8. When a change is
  meant to be exact, keep the order of additions and check it with fixed
  test data (`G15_DUMP=file test-backend-ops ...`) and with
  `llama-perplexity --kl-divergence` against the old build. The final build
  has a KL divergence of 0.0004 against the one before and the same top
  token in 99.3 % (two kernel paths of the old build differ by 0.0023).
- **Perplexity of Qwen4.** `-c 8192` needs about 4 GB beyond the model and
  ran the laptop out of memory; use `-c 1024` (8 x 1024 tokens: 9.1061).
- **In-place cost.** Timing launches alone (`GGML_CL_TIME=2`) makes short
  launches look far more expensive than they are. Measure the cost of a
  group inside a real token with `GGML_CL_TWICE` and `GGML_CL_TIMES=8`. Never
  skip a kernel that writes indices (`argsort`, `top_k`, anything that feeds
  `mul_mv_id`) with `GGML_CL_SKIP`: the next kernel reads at a garbage index
  and the GPU faults.
- Text mode needs `ASAHI_G15_GRAPHICS=1`; without it llama.cpp silently runs
  on the CPU (7.5 t/s).
- `llama-bench` needs `-lzm on -lm mmap` and `llama-server`
  `--ctx-checkpoints 4`, or the model runs out of memory.
