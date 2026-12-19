# Plan: more speed for Qwen4-35B-A3B on the M3 GPU

Written 2026-12-18 as a work order for a later session. It is self-contained:
read it top to bottom once, then work through the steps in order. The user
decided the order ("speed first"); do not reorder the steps, but skip a step
when its own skip rule says so.

## 1. Goal and starting point

Model: `Qwen4-35B-A3B-Ora-2.6bpw` (two GGUF parts, 35B weights, about 3B
active per token, mixture of experts). It runs completely on the GPU through
llama.cpp's OpenCL backend and rusticl.

| | now (2026-12-18) | aim of this plan |
|---|---|---|
| generation, `tg64`, cool laptop | 15.7 t/s (about 64 ms/token) | 20 t/s from steps 2 to 4 |
| prompt, `pp512` | 180 t/s (110 to 135 in agent jobs) | not a goal here |
| generation with the draft head (step 6) | not tried | 1.3x or more on code, if it pays at all |

The aims are estimates, not promises. Generation matters most: in the agent
jobs it is nearly all of the wall time (6434 tokens in 515 s).

Last in-place cost per token (measured at 74 ms/token, before the last kernel
fixes, so step 1 measures it again):

| group | ms/token |
|---|---|
| dense matrix-vector, `iq4_xs` / `iq3_s` (`mul_mv_sg32`) | 18.1 |
| experts (`mul_mv_id_sg32`) | 11.5 |
| `q8_0` matrix-vector | 8.7 |
| `q5_K` matrix-vector (mostly the 2048 x 248320 output layer) | 8.3 |
| argsort, top_k, indexer | 3.7 |
| copies (`cpy`) | 3.6 |
| float matmul (`mul_mat_f`, attention) | 3.0 |
| gated delta, conv, concat | 2.1 |
| every other small op | about 1 each |

How far the matrix kernels are from the memory:

| kernel, 2048 x 12288 | time | reads |
|---|---|---|
| `q4_K` (the tuned one, not used by this model) | 187 us | 76 GB/s |
| `iq4_xs` | 260 us | 51 GB/s |
| `iq3_s` | 309 us | about 34 GB/s |
| `q5_K`, output layer in place | 8.3 ms | about 42 GB/s |
| plain read loop, large buffer | | 94 GB/s |

## 2. Where everything is

| what | where |
|---|---|
| this repo (public, documentation and patches) | `~/codex/m3-gpu-16gb` |
| build folder (not a repo) | `~/codex/g15-build` |
| llama.cpp, upstream `ead0e29` plus uncommitted patch | `g15-build/llama.cpp`, builds `build-cl` (normal), `build-prof` (`-DG15_SYNC_PROF=1`), `build-cpu` |
| OpenCL kernels | `llama.cpp/ggml/src/ggml-opencl/kernels/`, host code in `ops/mul_mat.cpp`, `ops/mul_mat_id.cpp` |
| Mesa source, branch `g15-j613`, head `a95fc44` (mesa-0081) | `g15-build/mesa-src`; the register allocator is `src/asahi/compiler/agx_apple9_ra.c` |
| test Mesa (OpenCL only, safe to rebuild) | `g15-build/mesa-cl-test` |
| desktop Mesa (the running compositor uses it) | `g15-build/mesa-install` |
| compiler container | `podman start g15-compiler` after every boot |
| kernel and matrix tests | `g15-build/cl-test/` |
| server and agent tests | `g15-build/agent-test/` |
| exported llama patch and its notes | `tests/opencl/llama.cpp/g15-opencl.patch`, `README.md` in this repo |
| older plan with the dead ends in detail | `LLAMA-SPEED-PLAN.md` in this repo |
| memory notes of earlier sessions | `qwen4-gpu.md`, `llama-launch-cost.md`, `llama-matrix-kernels.md`, `macos-run-u.md` in the memory folder |

Scripts you will use (each has a one-line header that says how to call it):

| script | does |
|---|---|
| `cl-test/q4bench.sh -p 512 -n 64 -r 3` | prompt and generation speed of Qwen4 |
| `cl-test/q4twice.sh [groups]` | true cost per kernel group inside generation: launches the group 8 more times and divides the added time by 8 |
| `cl-test/q4prof.sh OUT -p 0 -n 16` | per kernel and shape, every launch waited for. Use it for shapes and launch counts and for the big kernels only: each small launch shows about 200 us of waiting that is not real |
| `cl-test/iqtest.sh test` / `perf` / `mm` | correctness and timing of all matrix kernels this model needs; `perf` prints GB/s |
| `cl-test/kasm.sh OUT KERNEL "DEFS" FILES` | opcode counts of one compiled kernel; `kbody.py OUT` prints the inner loop |
| `cl-test/mesab.sh` | builds the test Mesa in the container and counts instructions |
| `cl-test/pairtest.sh 1` | rebuilds the test Mesa and checks the IQ and K kernels with a fresh shader cache |
| `cl-test/ppl.sh 0.5b`, `ppl.sh 1.5b` | perplexity of the two small models, batches and one token per step; must stay 29.557 and 20.27 |
| `cl-test/llamab.sh LABEL` | speed of the two small models (about 2460 / 122 and 778 / 60) |
| `cl-test/cts-run.sh`, `cts-all.sh` | OpenCL conformance suites against the test Mesa |
| `agent-test/serve-gpu.sh`, `try-gpu.sh NGL`, `run-gpu.sh LABEL [task]` | server, one-question check, the three agent jobs |
| `agent-test/heat.sh TOKENS` | speed, GPU clock step, temperatures and power once per second |

## 3. Rules for this machine

These come from earlier damage. Keep all of them.

1. **Work only in the test Mesa** (`mesa-cl-test`). Never copy or patch
   `libgallium` inside `mesa-install` while the desktop runs (KWin dies with
   SIGBUS). A desktop install is a copy next to the file and then `mv`, and it
   is the last act of a finished step, after asking the user.
2. **Never provoke GPU faults on the live session.** A new kernel that might
   read out of bounds is first run through `test-backend-ops` on small shapes.
   After each test look at the `crashed=` and `completion_errors=` counters
   that `iqtest.sh` prints; they must not grow.
3. **Heat.** The MacBook Air has no fan. When it is hot the firmware cuts the
   power from 22 to 11 W for about 12 s and generation drops to 5 t/s. Do not
   try to override this. For you it means: a measurement taken hot is
   worthless. Before every timing run check that the GPU clock step is at its
   top value (`sudo awk -F'[= ]' '/^pstate_actual/{print $2}'
   /sys/kernel/debug/asahi/g15_accounting` while it runs, or use `heat.sh`).
   Leave a pause of a few minutes between long runs. Compare "before" and
   "after" in the same sitting, base run first and again last; if the two base
   runs differ by more than 3 %, repeat.
4. **Memory.** The model needs about 11.3 GB on the GPU; the machine has
   16 GB. Run with the terminal session (no KDE desktop), at least 14 GB
   available before the start. `llama-bench` needs `-lzm on -lm mmap` or it
   runs out of memory; the scripts already pass it. `llama-server` needs
   `--ctx-checkpoints 4`.
5. **A `llama-server` may already be running** (port 8080, unit
   `llama-gpu.scope`, started 2026-12-18 12:00 for the Qwen Code hookup). Two
   copies do not fit in memory. Ask the user before stopping one you did not
   start; then `systemctl --user stop llama-gpu.scope`.
6. **Sleep lock.** Hold `systemd-inhibit --what=sleep:idle` while working and
   set it again after a reboot.
7. **Long jobs.** Every benchmark runs under a timeout. Poll a background job
   (process list, its log, `dmesg`) and kill it if it hangs.
8. **No downloads** above a few MB without asking. Step 6 needs none.
9. **Scratch paths.** Twelve scripts contain the fixed folder
   `/tmp/claude-1000/s/632675030447/scratchpad` of an old session
   (`grep -l 632675030447 cl-test/*.sh agent-test/*.sh`). It is gone after a
   reboot. Step 0 replaces it.
10. **Do not commit or push until a step's checks are green.** Mesa fixes are
    numbered commits on `g15-j613` (next: mesa-0082). Pushing and installing
    on the desktop need the user's OK each time.

## 4. Already tried without gain. Do not repeat

- Fewer launches or cheaper launches: the launch count is not the problem
  (about 2500 small launches per token cost little in place).
- Instruction-level tuning of the `q4_K` matrix-vector inner loop: integer
  constants in uniform registers, loading 2 to 4 rows ahead, scale decoding
  without shifts, prologue divisions. All within 2 %.
- `unpack_unorm_4x8` for weight conversion: slower.
- The barrier between launches: it is the one macOS uses and costs nothing.
- `--backend-sampling`: does not work together with tools.
- Shorter idle gap per token to avoid the speed dips: the dips are heat.

What did work and should be applied wherever it is still missing:

- No branch per row. `if (row < ne01)` makes the compiler shuffle every live
  register at each branch. Clamp the row index and skip the store instead.
- Tables as global buffers with a 32-bit index, not `constant` arrays.
- One row per lane without a reduction for small matrices
  (`SG32_LANE_ROWS`, rows of at most 1024 weights).
- Shifts and integer multiplies run at 1 per clock, everything else at about
  3.5. Keep them out of inner loops.

## 5. Steps

### Step 0. Set up (half an hour)

1. Read rule 5; get the memory free. `podman start g15-compiler`. Take the
   sleep lock.
2. In the twelve scripts replace the old scratch folder with
   `${S:-$HOME/codex/g15-build/tmp}` and create that folder.
3. `cl-test/iqtest.sh test` must be clean (all OK, 0 fail, counters 0).
   `cl-test/q4bench.sh -p 512 -n 64 -r 3` must give about 180 and 15.7. If
   generation is below 15, the laptop is hot or something else runs; fix that
   first.

### Step 1. Measure again per operation

Nothing in this step changes code. Its result decides how much time steps 2
to 4 get.

1. `cl-test/q4twice.sh` with its default groups. It takes long and heats the
   laptop: run it in two halves (pass half of the group names each time) with
   a pause between, and check the clock step during each.
2. `cl-test/q4prof.sh $S/tg3.prof -p 0 -n 16`, then list the matrix kernels by
   shape: which tensors are `q8_0` (expected: the `dsv4_hc` head matrices and
   an 8192 x 260 one), how many launches of each shape per token, and the
   minimum time of each.
3. `cl-test/iqtest.sh perf` for GB/s per format.
4. Write the table into the results section at the end of this file: group,
   ms/token, share of the token, launches per token.

Decision rule: work on groups in order of their cost. A group under 1.5 ms is
left alone. If the measured order contradicts steps 2 to 4, follow the
measurement and say so in the results section.

### Step 2. `q8_0` and `q5_K` matrix-vector

Expected gain: 3 to 6 ms/token together.

`q8_0` (8.7 ms). The kernel is `mul_mv_q8_0_f32_flat.cl`; it was tuned for one
huge matrix of the 0.5B model, not for the shapes here.

1. For each `q8_0` shape from step 1 compute its GB/s (rows x columns x 8.5
   bits / 8 / time). Large shapes should reach 70 GB/s or more. Small shapes
   are bound by the run time of one thread, not by memory.
2. `kasm.sh` on the kernel: look for IOR moves (register shuffling) and for
   branches per row. Apply the list in section 4.
3. For the small shapes add the one-row-per-lane variant, as
   `mul_mv_sg32_f32_flat.cl` does under `SG32_LANE_ROWS`. Copy that design; do
   not invent a new one.
4. If several `q8_0` launches of the same layer do not depend on each other,
   check with `GGML_CL_ORDER=1` that they overlap. Graphs with `MUL_MAT_ID`
   are not reordered today (`GGML_OPENCL_REORDER`), so independent nodes may
   run one after the other. If so, reordering this model's graph is worth a
   try for the dense nodes; test with perplexity-like comparison in step 2's
   checks before trusting it.

`q5_K` output layer (about 8 ms for 350 MB, 42 GB/s; `q4_K` on a similar
matrix reaches 76).

5. `kasm.sh` on `kernel_mul_mv_q5_K_f32_flat` and compare the inner loop with
   `q4_K`'s using `kbody.py`. The fifth bit (`qh`) is the difference; make
   sure it is read as whole words once per block and not per weight, and that
   no shift by a variable amount sits in the inner loop.
6. The matrix is very wide in rows (248320) and short in columns (2048), so
   each row is short: check rows per lane and columns per subgroup the way
   `cl-test/ownmv2.cl` did (`-DCS`, `-DRH`).

Checks for this step: `iqtest.sh test` clean; `test-backend-ops test -o
MUL_MAT -p 'type_a=q8_0'` and `q5_K` clean; `ppl.sh 0.5b` and `ppl.sh 1.5b`
unchanged (they use `q8_0`; `q5_K` only through `iqtest`); `try-gpu.sh 99`
gives a sensible answer; `q4bench.sh` before and after.

### Step 3. Register moves in the IQ kernels

Expected gain: 2 to 5 ms/token in generation, more in prompts. Dense `iq4_xs`
and `iq3_s` plus the experts are 30 ms of the token and read at 34 to 51 GB/s
against 76 for `q4_K`.

1. `cl-test/mesab.sh` prints instruction counts for the IQ kernels. With
   `kasm.sh` and `kbody.py` find out, for `IQ3_S`, `IQ4_XS` and `IQ2_S`
   (matrix-vector and the `mul_mm_sg32` matrix kernel): how many of the
   inner-loop instructions are IOR moves, and where they sit (at loop
   back-edges, around loads, at spills). Known from before: each
   `DEVICE_LOAD` carries one IOR that only passes on the wait, and the matrix
   kernels have about 1200 IOR moves when the registers run out.
2. **Try the kernel source first**, because it is cheap and cannot break other
   shaders: fewer values alive across the loop (recompute a constant instead
   of keeping it, decode one codebook group at a time, split a loop that
   keeps two sets of tables alive). Count with `kasm.sh`, time with
   `iqtest.sh perf`. Keep a change only if the time drops, not the count:
   instruction count alone did not predict speed before.
3. Then the compiler, `agx_apple9_ra.c`: (a) do not copy the live set at a
   loop back-edge when source and target registers can be made equal (give
   phi webs one register, look at the existing `phiweb` handling first);
   (b) drop the wait-only IOR after a load when the next use already waits on
   that load; (c) when registers run out, spill the value with the farthest
   next use instead of shuffling. Take one at a time, each behind an
   environment switch like `ASAHI_G15_ADDRESS_PAIRS` so that it can be
   compared and turned off.
4. Stop rule: if two compiler attempts bring less than 3 % on `iqtest.sh
   perf` for the 2048 x 12288 shapes, stop this step and write down what the
   moves turned out to be.

Checks for a compiler change, all of them, because it touches every shader on
the desktop too: `pairtest.sh 1`; `iqtest.sh test`; `ppl.sh` both models;
`llamab.sh` (no model slower); OpenCL CTS suites basic, subgroups,
relationals, buffers, commonfns (`cts-all.sh`, 226 of 226 last time); the
piglit set in `g15-build/row12` (compare against run `ab81`, 5920 tests, no
regressions). Only then commit as mesa-0082 and ask about push and desktop
install. Last time a pair-merging change passed the timing runs and broke
spilled pairs in two formats, so do not shorten this list.

### Step 4. The small operations

Expected gain: 2 to 4 ms/token. Only groups that step 1 shows above 1.5 ms.

- Copies (3.6 ms): find which graph nodes they are (`GGML_CL_TRACE=1`, shapes
  524288 and 24576 are the frequent ones). Earlier wins came from not copying
  at all: reading with strides instead of making a contiguous copy first.
  Check each copy for whether its reader could take the source directly.
- argsort, top_k, indexer (3.7 ms): 40 sorts of 256 values per token. For 256
  values one work-group can compute each element's rank by counting smaller
  elements; no sorting network is needed. Results must be identical including
  the order of equal values (`test-backend-ops -o ARGSORT`, `-o TOP_K`).
- Float matmul for attention (3.0 ms) grows with the context; leave it for
  step 5.
- Fusing neighbours (for example `dsv4_hc_pre` and `_post` with what is
  between them, 160 launches per token) only if the in-place cost says they
  matter. The sync profile makes them look expensive; it is not evidence.

Checks: `test-backend-ops` for each changed op, `iqtest.sh test`, `ppl.sh`
both, `try-gpu.sh 99`, `q4bench.sh`.

### Step 5. Why generation slows with a long context

Observed: 15.5 falls to about 13 t/s late in an agent job. Not yet known
whether that is heat or real cost.

1. Start the server (`CTX=32768 agent-test/serve-gpu.sh`). With a cool laptop
   send prompts of about 1k, 8k, 16k and 24k tokens, 200 new tokens each, and
   take `predicted_per_second` from the answer's `timings`. Log the clock step
   once per second as `heat.sh` does. Pause between the four.
2. If the speed falls while the clock step stays at the top, it is real. Then
   find which kernels grow: the profile build with a long prompt
   (`q4prof.sh OUT -p 8192 -n 16` against `-p 0 -n 16`; take only the
   generation part). Expect the attention matmul over the cache, the indexer
   and top_k. Tune what grows; the attention kernel for one query row against
   a long cache is `mul_mv_f16_f32_l4` / `kernel_mul_mat_f16_f32_l4_x8`.
3. If the clock step falls, it is heat: write that down and go on.

### Step 6. The model's own draft head

This is the only route to a big gain and the one most likely to fail on
memory. Do it last.

Facts found on 2026-12-18:

- The GGUF contains the head: the server log shows `blk.40.nextn.*` tensors
  "unused ... ignoring" (`eh_proj`, `enorm`, `hnorm`, `hc_head_norm`,
  `hc_head_down`, and more). Nothing has to be downloaded.
- This llama.cpp has `--spec-type draft-mtp`, with `--spec-draft-n-max`
  (default 3), `--spec-draft-n-min`, `--spec-draft-p-min`,
  `--spec-draft-ngl`. The draft context keeps its own plain attention cache
  for the head layer (`src/llama-model.cpp` around lines 3120 to 3220).

Order of work:

1. **Does it pay at all? Measure before writing code.** A draft of n tokens
   pays only if the main model checks n+1 tokens in one batch much faster
   than n+1 single tokens. Time batches of 1, 2, 3, 4 and 8 tokens:
   `q4bench.sh -p 4 -b 4 -ub 4 -n 0 -r 5` and likewise for the other sizes
   (prompt speed x batch size gives ms per batch). Small batches go through
   the prompt kernels, which were tuned for 512 tokens (expert tiles of up to
   16 tokens, matrix instruction); at 2 to 4 tokens they may be slower than
   the matrix-vector path. Rule of thumb: with batch time T(n), draft time D
   per token and a acceptances on average, speed is (a + 1) / (T(n + 1) +
   n x D). If T(4) is above about 2.5 x T(1), fix the small-batch path first
   (use the matrix-vector kernels in a loop for up to about 4 tokens, or look
   at Metal's `mul_mv_mma` idea in `LLAMA-SPEED-PLAN.md`), or stop here.
2. Try it on the CPU build first with a tiny context to see it work and to get
   the acceptance rate on code (`--spec-type draft-mtp`, the server prints
   draft statistics). If fewer than about half of the drafted tokens are
   accepted with the agent's sampling (temp 1.0, top_p 0.95, top_k 20), it
   will not pay; try `--spec-draft-p-min` and n-max 1 to 2 before giving up.
3. On the GPU: start with `EXTRA="--spec-type draft-mtp"` and a small `CTX`.
   Look in the log for unsupported ops or weight formats (graph splits above
   the usual 2, "unsupported", CPU fallbacks). An earlier note expects the
   head to need a `q4_K` `MUL_MAT_ID` kernel; write it from the `sg32` design
   if the log confirms it, and pass `test-backend-ops -o MUL_MAT_ID` for that
   type.
4. Memory: note available memory before and after loading, with and without
   the draft. Today 1 GB is left at `CTX=32768`. If the draft does not fit,
   try `CTX=24576`; if it still does not fit, stop and report the numbers.
5. Judge it on the real jobs, not on a benchmark: `agent-test/run-gpu.sh
   LABEL` with and without the draft, cool laptop each time. Compare solved
   jobs (must stay 3 of 3), wall time and tokens per second. More power per
   second means the heat limit comes sooner, so a short test can look better
   than a long job really is.

### Step 7. Close each step

After every step that changed something:

1. Results into the section below: what changed, numbers before and after,
   what was tried and dropped.
2. Export the llama patch: in `g15-build/llama.cpp`, `git add -N` new files,
   `git diff HEAD > ~/codex/m3-gpu-16gb/tests/opencl/llama.cpp/g15-opencl.patch`,
   and add a short paragraph to the `README.md` beside it. Check that the
   patch applies to a clean `ead0e29` checkout.
3. Update the Qwen4 table in that README and the row in the main `README.md`.
4. Commit in this repo. Ask the user before pushing, and before installing a
   new Mesa on the desktop.
5. Update the memory note `qwen4-gpu.md` with the state and the next step.

## 6. Limits that this plan does not move

- Heat: about 10 % on average in long jobs. Only cooling the laptop helps.
- Memory: a faster weight format such as `Q4_K` would need about 20 GB.
- The matrix-vector inner loop itself: once the IQ formats read at `q4_K`'s
  rate, more tuning there has been shown not to pay.

## 7. Results

### 2026-12-18, steps 0 to 4

| | before | after |
|---|---|---|
| generation `tg64` | 15.75 t/s (63.5 ms/token) | 20.9 t/s (47.9 ms/token) |
| prompt `pp512` | 180 t/s | 183 t/s |

Greedy output of a 120-token test is byte-identical before and after the
graph changes; all matrix tests pass; perplexity of the two small models is
unchanged (29.557, 20.27).

**Step 1**, in-place cost at 66 ms/token: dense IQ 14.4, experts 10.9, `q8_0`
7.4, `q5_K` 6.1, copies 2.9, sort/top-k/indexer 2.6, float matmul 2.0,
delta/conv 1.9, softmax/rows 1.4, rms norm 1.2, the rest about 1 or less.
Correction to section 2: `q4twice.sh` adds one extra launch, not eight, so
groups below about 1 ms are lost in the noise.

**Step 2** (15.75 to 16.9 t/s). `q8_0` moved into `mul_mv_sg32`. A launch needs
about 130 subgroups to keep the GPU busy; matrices with few rows now split
their columns over 2 or 4 subgroups (`SG32_SPLIT`). 8192 x 260: 50 to 22 us,
256 x 8192: 38 to 21 us, `iq4_xs` 2048 x 512: 28 to 18 us. The `q5_K` output
layer already reads at 80 GB/s (4.4 ms, not 8): nothing to gain.

**Step 3** (to 18.4 t/s).
- `iq4_xs` table as 32-bit floats: 226 to 193 us for 2048 x 12288. The same for
  the larger codebooks is slower (254 to 295 us for `iq3_s`), so they stay
  packed.
- Compiler: reading the upper half of a word as a half float needs no shift
  (`ASAHI_G15_UPPER_HALF=0` turns it off). `iq3_s` 259 to 239 us, experts up to
  9 %.
- The largest find was not a register move: `get_group_id(1) % ne20` is a
  64-bit division and cost about 2000 instructions at the start of every
  thread. The expert kernel now gets slot and token as separate dimensions:
  2048 x 512 from 75 to 59 us.

**Step 4** (to 20.9 t/s). Section 4 says that the launch count does not matter.
That does not hold for this model: launching every kernel twice adds 45 ms,
the matrix kernels explain only about 27 of them.
- The graph of an expert model is now reordered and runs independent nodes at
  the same time (`GGML_OPENCL_REORDER_MOE=0` turns it off): 2102 to 1545 waits
  per token, 18.0 to 19.3 t/s.
- `gated_delta_net` writes its state straight into the cache instead of
  copying 2 MB per layer (`GGML_OPENCL_FUSE_STATE=0`): 19.8 to 20.4 t/s. Only for
  single tokens: in the prompt version the extra address caused spills (5.6 to
  16.8 ms per launch).

**Mistake to avoid.** `kasm` launched each kernel once with zero arguments. One
of them never ended, the GPU watchdog failed all jobs and the session was
gone. `kasm` only compiles now.

**Text mode** needs `ASAHI_G15_GRAPHICS=1`; without it llama.cpp silently runs
on the CPU (7.5 t/s). The scripts set it.

### 2026-12-18, step 5: long context

The slowdown is real, not only heat: the GPU clock stayed at its top step.

| prompt | before | after |
|---|---|---|
| 938 tokens | 20.5 t/s | 21.0 t/s |
| 6681 tokens | 17.2 t/s | 18.8 t/s |
| 12187 tokens | not measured | 17.9 t/s |

The attention kernels for one token had 10000 instructions and read at 13 and
27 GB/s. `mul_mv_f16_gqa8.cl` replaces both: 8 query heads share a key/value
head and become the 8 columns of the matrix instruction. 8448 x 256: 651 to 88
us (98 GB/s), 256 x 8448: 314 to 114 us. `GGML_OPENCL_GQA8=0` turns it off.

Left at 8192 tokens (`cl-test/q4times.sh 8192 ...`): attention 2.0 ms/token,
`top_k` 1.4, `lightning_indexer` 1.4. The last two grow with the context and are
the next candidates; the indexer (4 heads x 128) would suit the matrix
instruction as well.

### 2026-12-18, step 6: draft head, decided against

It runs on the GPU and fits (`CTX=8192`, 1.9 GB left) after two fixes: `Q4_K`
for `MUL_MAT_ID`, and small batches no longer go through the 64 x 64 tile
kernels (`GGML_OPENCL_SMALL_BATCH`). Time for a batch of 1, 2, 3, 4 and 8 tokens:
51, 122, 138, 157, 224 ms before, 51, 73, 85, 110, 182 ms after.

| `--spec-type draft-mtp --spec-draft-n-max 2` | without | with | accepted |
|---|---|---|---|
| new code | 21.2 t/s | 22.8 t/s | 82 % |
| editing a file | 21.3 t/s | 21.6 t/s | 74 % |
| prose | 21.2 t/s | 17.9 t/s | 53 % |

The agent thinks in prose before it writes code, so this would lose more than it
gains. Drafts of 1 or 3 tokens and `--spec-draft-p-min` 0.7 or 0.85 are not
better. A step of three tokens spends 21 of its 85 ms in the experts, which
differ per token and cannot share work.

Two findings worth keeping:
- Sharing the weights between tokens does not help by itself: these kernels are
  bound by computation, not by memory. The matrix instruction does help
  (`mul_mv_sg32_cols.cl`, 3 to 8 tokens for the price of about 1.8).
- A work-group of one or two subgroups that declares local memory runs about 7
  times slower than one without. Build a variant without the argument.

### 2026-12-18, the agent jobs at the end

`run-gpu.sh`, `CTX=32768`, all three jobs solved, hidden tests included. The
answers are sampled (temperature 1.0), so the number of tokens differs from run
to run; compare the speed, not the wall time.

| job | morning | now |
|---|---|---|
| 1-bugfix | 102 s, 1364 tokens, 15.3 t/s | 87 s, 1560 tokens, 20.8 t/s |
| 2-feature | 368 s, 4627 tokens, 13.6 t/s | 781 s, 13981 tokens, 18.3 t/s |
| 3-multi | 515 s, 6434 tokens, 13.1 t/s | 237 s, 4026 tokens, 18.6 t/s |

### 2026-12-19, long contexts again

`lightning_indexer`, `top_k` and `top_k_mask` (see `tests/opencl/llama.cpp`).
Old and new build, same boot; the laptop gets warm in these runs (up to 59 C).

| context | before | now |
|---|---|---|
| 0 tokens | 19.6 t/s | 20.0 t/s |
| 6700 | 18.6 t/s | 20.3 t/s |
| 12000 | 17.7 t/s | 19.1 t/s |
| 24000 | 15.9 t/s | 17.4 t/s |
| reading 512 tokens | 182.7 t/s | 187.4 t/s |
| reading 8850 tokens | 153 t/s | 174 t/s |

The new `top_k` and mask give byte-identical text. The indexer adds in another
order, so scores at the edge of the top 2048 can swap: greedy text can differ
from the old one after a while. Both versions match the CPU to 9 decimal places
(NMSE), and the perplexity over 3 x 8192 tokens is 6.0160 with both.

The first minute of Qwen Code is solved with a saved state (`files/qwen-local`).
