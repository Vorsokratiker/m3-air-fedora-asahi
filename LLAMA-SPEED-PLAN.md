# Plan: llama.cpp speed on the M3 GPU under Linux

Written 2026-12-15. Goal: bring llama.cpp (OpenCL through rusticl) on the
G15 GPU close to macOS (Metal) on the same laptop.

## Update, 2026-12-17: the memory was not at full speed

The "85 GB/s ceiling" below was wrong. It was the state of this laptop without
its power management processor (PMP), which runs the 8 MB system level cache and
sets the memory clock. macOS recordings (run U) showed 128 to 131 GB/s for
4 MB. Since kernel 0028 and 0029 the PMP runs on Linux too:

| | before | now | macOS |
|---|---|---|---|
| GPU read, 4 MB | 80 GB/s | 112 | 128 to 131 |
| GPU read, 256 MB | 82 to 86 | 94 | 85 to 94 |
| CPU read, 4 threads | 77 | 98 | not measured |
| 0.5B prompt (pp512) / generation (tg64) | 2412 / 111 | 2460 / 117 | - / 179 |
| 1.5B prompt (pp512) / generation (tg64) | 764 / 55.6 | 778 / 58.3 | 909 (pp) / 76 |

Perplexity is unchanged (29.557 and 20.270).

What is left against macOS. The same kernel on both systems (`own-mv.metal`,
8960 x 1536, the same matrix every launch):

| | Linux | macOS |
|---|---|---|
| only the loads | 70 us | 83 |
| only the arithmetic | 73 | 59 |
| complete | 103 | 84 |
| complete, 256 rows | 15 | 6 |

- macOS overlaps loads and arithmetic completely, Linux only partly.
- Per row of a large matrix both are about equal (10.6 and 10.3 ns). Linux
  loses about 10 us per launch, whatever its size: the end of a launch waits
  for its last thread, and a single thread takes 14 us for 1536 columns. The
  barrier itself is the one macOS uses and costs nothing extra.
- Next: for wide matrices, split the columns four ways instead of two
  (1536 x 8960: 109 -> 101 us in a test kernel, results exact).
- Not the cause: number of registers (86, Apple 90) and number of operations.
- Tried, no gain: a scheduler that keeps dependent instructions apart, as
  Apple's code does. The arithmetic alone got 7% faster, llama.cpp's generation
  did not change, and the 1.5B prompt lost 6%. Not adopted.
- Open: Apple's loads use one pointer with fixed offsets where ours calculate
  each address, and an empty launch costs 2.6 us against 0.6 to 1.5.

## Status, 2026-12-16

Tokens per second, Qwen2.5:

| | before the plan | now | macOS | CPU |
|---|---|---|---|---|
| 0.5B Q4_0 prompt (pp128 / pp512) | 920 | 2200 / 2412 | 3010 | 446 |
| 0.5B Q4_0 generation | 42 to 54 | 107 | 179 | 21.6 |
| 1.5B Q4_K_M prompt (pp128 / pp512) | 399 / 437 | 741 / 764 | 909 | 102 |
| 1.5B Q4_K_M generation | 28 | 55 | 76 | 24.8 |

Start with a filled cache: 4 s (before: 20 to 50 s).

Mesa up to mesa-0072 is on the desktop since 2026-12-16: 5920 piglit tests give
the same results as with mesa-0060. Occlusion query tests were left out because
they can hang the GPU with any version (a late counter write, still open).

**Correction.** The plan below assumed that generation is bound by a fixed
cost of 20 to 40 us per launch. That was wrong: timing launches alone
(`GGML_CL_TIME=2`) inflates them. Measured in place, `add_row` costs 2 us on
0.5B, not 20. One 0.5B token before today's kernels (17.4 ms):

| | ms |
|---|---|
| matrix-vector kernels | 8.2 |
| `mul_mat_f16`, `rope`, `rms_norm`, `cpy`, `set_rows`, `soft_max`, `swiglu` | 6.3 |
| `add` | 0.3 |
| GPU idle between tokens (CPU work) | 1.4 |

Done: A1, A2 (mesa-0067), A4 (all four matrix-vector kernels, now close to the
85 GB/s a plain read loop reaches), B1, B3 (mesa-0065, 0066),
less CPU work per launch (mesa-0068), and independent launches side by side
(mesa-0069 and the llama.cpp patch). Dropped: fusing `add_row`.

Next, in this order:

1. Done: the time between tokens in which the GPU is idle (0.5B) went from 1.3
   to 0.5 ms (cached buffers in mesa-0070, no needless blocking calls in
   llama.cpp).
   `-fa off` avoids a copy of the V cache per layer. A wrong attention kernel
   was found and fixed on the way (generated text was bad after 128 tokens);
   check every change with one token per step as well (`-ub 1`).
2. Done as far as it goes: the matrix-vector kernels, about 15 of 18.4 ms per
   token on 1.5B. A fit over row counts gives 80 GB/s plus a fixed 17 to 18 us
   per launch (a plain read loop: 85 GB/s plus about 7 us). Writing the eight
   sums at once saved 4 us on 8960 x 1536. No gain from: fewer or more rows per
   group, no bounds checks, smaller code.
   (Wrong, see the update above: the PMP was off.)
   The 85 GB/s do not depend on CPU load (tested with idle and busy cores). One
   1.5B token reads 980 MB of weights, so 11.5 ms or 85 t/s is the ceiling.
   Looked at again in the night of 2026-12-16, no speedup found. One 1.5B
   token (18.05 ms): leaving out all matrix-vector kernels saves 14.8 ms, all
   others 3.0 ms. The GPU alone reads at most 84 to 86 GB/s with any access
   pattern. CPU and GPU together reach about 100, so the memory itself is not
   the limit. One `q4_K` launch of 8960 x 1536: 111 to 115 us. With all loads
   but no arithmetic it takes 99, at 85 GB/s it would take 91. So at most 10 to
   20% of these launches can be gained. What did not help: integer constants in
   uniform registers, decoding the scales without shifts, no divisions or
   bounds checks at the start, loading 2 to 4 rows ahead (slower, up to 144 us),
   `unpack_unorm_4x8` instead of and + convert (slower). Not the cause: code
   fetch, work group size, number of registers. `ffn_gate` and `ffn_up` already
   overlap, as do Q, K and V.
   Per clock and core the GPU does about 3.5 multiply-adds, logic operations or
   additions and 3 conversions (each for 32 lanes), but only 1 shift or integer
   multiplication.
3. Done: `mul_mat_f16` for 64-wide heads (0.5B) 23.6 -> 15.5 us, 0.4 ms per
   token.
4. Done: the small kernels. `rope` 12 -> 6 us per launch (cheaper sine, cosine
   and power, same largest error). Leaving out every `add` and `rope` would save
   only 3% of a token, so there is nothing left to gain here. The rest of the
   gap to macOS is in the matrix-vector kernels (point 2).
5. B2, the prompt speed: 1.5B pp512 went from 507 to 764 (macOS 909), 0.5B
   from 1447 to 2412 (macOS 3010).
   - The matrix kernels lost time to register moves: our compiler loaded each
     value from local memory alone (fixed in mesa-0072). 16-bit floats and a
     4-wide local layout are not needed; the latter is slower (1209 against
     2190 GFLOPS).
   - `f16` uses the matrix instruction and reads K and Q in place.
   - `cpy` and `rope` cost almost nothing now.
   - Where the `q4_K` kernel's time goes (8960 x 1536, n = 512, 6.4 ms): the
     multiplication alone runs at 2953 of 3041 GFLOPS. Filling the local tiles
     costs 25%: about 1.15 ms reading memory, 0.7 ms storing. Reading scales
     and shared weight words once instead of in every tile saves 4 to 6%.
   - No gain: larger tiles (64x128 1832, 128x128 1518 GFLOPS against 2130 for
     64x64), smaller depth (64x64x16 1761). Reading B ahead of the
     multiplication falls to 1387 because the registers run out. It is not
     worth fixing: with enough registers (parameters as constants) the best
     variant reaches 2224, the plain kernel 2274.
   Left on 1.5B: `q4_K` about three quarters of the time, `q6_K` 14%, `f16` 3%,
   `swiglu` 3% (at the memory limit), `soft_max` 2%.

The rest of this file is the plan as first written.

## Where we were

Qwen2.5, tokens per second:

| | Linux GPU now | macOS | CPU |
|---|---|---|---|
| 0.5B Q4_0 prompt (pp128) | about 920 | 3010 | 446 |
| 0.5B Q4_0 generation | 42 to 54 | 179 | 21.6 |
| 1.5B Q4_K_M prompt (pp128 / pp512) | 399 / 437 | 909 | 102 |
| 1.5B Q4_K_M generation | about 28 | 76 | 24.8 |

Mesa is at mesa-0064 (only in the test install, the desktop runs mesa-0060).
The llama.cpp patch is in `tests/opencl/llama.cpp`.

## Finding: generation and prompt have different bottlenecks

**Generation is bound by a fixed cost per kernel launch.** Measured with
`GGML_CL_TIME=2` (each launch timed alone, so sums are above wall time):

| | launches per token | launches under 60 us: count, time | our token | macOS token |
|---|---|---|---|---|
| 0.5B | 465 | 294, about 11 ms | 24 ms | 5.6 ms |
| 1.5B | 682 | 507, about 17 ms | 36 ms | 13 ms |

- Trivial kernels (`add_row`, `rms_norm_mul`, `rope`, `set_rows`, `cpy`)
  take 20 to 48 us each. macOS averages about 12 us per launch including the
  large ones.
- The 0.5B mat-vec (`mul_mat_q4_0_f32_8x_flat`) takes 79 us for a matrix
  that can be read in about 5 us.
- The floor is avoidable: tiny dependent kernels in our chain test run in
  3 to 6 us, and the narrower macOS barrier word (`0x60000160` instead of
  `0x600fffff`) halved one launch (65 to 36 us).

Tuning kernels one by one cannot remove this cost, which is why progress on
generation was slow.

**Prompt speed is bound by kernel throughput.** The matrix kernel runs at
1400 to 1600 GFLOPS of a 3041 peak. A port of llama.cpp's Metal kernel
(64x32 tiles) is no faster on our driver, and with 16-bit floats in local
memory, as Metal uses, it is about 40% slower. There is no shortcut here.

## Part A: generation

### A1. Find what a llama launch pays for (about half a day)

Replay llama's real small kernels (`rms_norm_mul`, `add_row`, `rope`) in the
chain test and vary one factor at a time:

- barrier word after the dispatch
- compiled code size (about 11 us per 1000 instructions on each launch)
- argument and uniform upload
- number of work groups and local size
- dependent or independent of the previous launch

Compare with the macOS run-T trace (what macOS emits between dispatches).
Result: a table of where the 20 to 40 us go.

Decision point: if the floor is in the firmware and not in our driver, skip
A2 and rely on A3.

### A2. Lower the floor in the driver

- Make the narrow barrier the default between launches of a batch. Keep the
  full barrier on the last record and around kernels that use images.
  Before that, write a coherence test: dependent chains over large buffers,
  compute write followed by texture read.
- Fix whatever else A1 finds (code size, uploads).
- Target: under 8 us per small launch.
- Check: OpenCL-CTS basic, buffers, events, api; perplexity unchanged;
  desktop stays stable.

This helps every OpenCL program, not only llama.cpp.

### A3. Launch fewer kernels

- `add_row` alone is 140 launches per token on 1.5B.
- llama.cpp's Metal backend fuses op chains (`ggml-metal-fusion.cpp`: norm
  chains, add chains). Port the ones that apply to the OpenCL backend.
- Look at the KV-cache copies (`set_rows`, `cpy`): 3 launches per layer.

### A4. Rewrite the two kernels that are really slow

- `mul_mv_q6_K_f32_flat`: 435 us, 29 times per token, about 12 ms on 1.5B.
  Rewrite like the `q4_K` kernel (vector loads, convert in place).
- `mul_mv_q8_0_f32_flat` (output layer, 151936 rows): 2.6 ms per token.

### Expected result (estimate, not measured)

| | now | after A2 + A3 | after A4 | macOS |
|---|---|---|---|---|
| 1.5B generation | 28 | about 50 | about 70 | 76 |
| 0.5B generation | 42 to 54 | about 80 | about 90 | 179 |

0.5B stays short of macOS because its output layer alone is 2.6 ms per token.

## Part B: prompt

### B1. Finish the matrix kernels

- `q6_K`: second largest part of prompt time on 1.5B (522 of about 2400 ms
  at pp512, still the old kernel). Written, untested.
- `q8_0`: written, untested. `q4_0`: written, passes its tests.
- `f16` (attention, 143 ms at pp512): not written yet.
- Check: `test-backend-ops -o MUL_MAT`, perplexity, benchmark both models.

### B2. Close the gap to the instruction's peak

- Find why 16-bit floats in local memory are slow on our compiler (guess:
  conversions are separate instructions). Halving local memory should help:
  32 KB per group halves the speed, 16 KB is the best so far.
- Compare our compiled code with Apple's for the same Metal kernel. This
  needs one more macOS capture of llama.cpp's compiled `kernel_mul_mm`.
- Look at Metal's `mul_mv_mma.metal` (matrix instruction for few rows) for
  short prompts and batches.

### B3. Startup

Compiling all kernels takes 35 to 50 s at every start. Check why rusticl's
disk cache does not cover it; register allocation
(`place_constrained_value`) was 26% of the compile time.

### Expected result (estimate)

1.5B prompt 400 to roughly 600 t/s after B1 and B2. Reaching macOS's 909
needs the compiler to match Apple's code for the matrix kernel, which B2
will show to be possible or not.

## Order

1. A1 (decides the rest of part A)
2. A2, then A3
3. B1 (small, already written)
4. A4
5. B2, B3

Before any of it: install mesa-0061 to 0064 on the desktop only after the
CTS suites pass again, and commit the saved work
(`g15-build/llama-wip-20261215c.diff`).
