# Qwen4-35B on the M3 GPU: closing the gap to the memory bandwidth

Written 2026-12-20 for a fresh session that has not seen the earlier work.
Read this file completely before you run anything. It continues
`QWEN4-SPEED-PLAN.md` (same folder); that file's sections 2 to 4 and 7 are
required reading, and where the two disagree this file is newer.

## 1. Goal and where we stand

Machine: MacBook Air M3, 16 GB, Fedora Asahi, own GPU driver ("G15"), OpenCL
through rusticl, llama.cpp with our OpenCL patch. Model:
`Qwen4-35B-A3B-Ora-2.6bpw` (41 layers, 256 experts per layer, 8 used).

Generation runs at **20.9 t/s = 47.9 ms per token** (`tg64`, empty context,
measured 2026-12-18; 17.4 t/s at 24000 tokens of context on 2026-12-19).

What one token reads, computed from the model file on 2026-12-20 (all dense
tensors once, 8 of 256 experts; the token embedding and the 11.5 GB
`per_layer_token_embd` lookup table are left out, they are read by row):

| weights | format | MB per token |
|---|---|---|
| dense: `attn_qkv_gate` (2048 x 12288), `attn_q`, `ssm_out`, shared experts | `IQ4_XS` | 548 |
| dense: output layer 2048 x 248320 (350 MB), `ssm_out`, `attn_output` | `Q5_K` | 494 |
| dense: `hc_*` 8192 x 260 and 256 x 8192, 160 matrices | `Q8_0` | 363 |
| experts: `ffn_gate_exps`, `ffn_up_exps` (2048 x 512), `ffn_down_exps` (512 x 2048) | `IQ2_S` 121, `IQ2_XS` 109, `IQ2_XXS` 65, `Q4_K` 14 | 309 |
| dense: expert router `ffn_gate_inp` 2048 x 256 and others | `F32` | 93 |
| dense: 4 `attn_qkv_gate`, some shared experts | `IQ3_S` | 65 |
| the rest | `BF16`, `Q4_K`, `Q6_K` | 76 |
| **sum** | | **about 1950** |

1.95 GB in 47.9 ms is 41 GB/s. A plain read loop on this GPU reaches 94 GB/s
(`cl-test/gpubw`). So generation uses **about 43 % of the memory bandwidth**;
reading alone would allow about 48 t/s. Nobody reaches 100 %: macOS/Metal got
to about 80 % on a small model. A realistic aim for this plan is **23 to
26 t/s**; say so honestly in the report if it ends lower.

Where the 47.9 ms probably go. **This table is an estimate** from kernel
timings of 2026-12-18 and the byte counts above; step 1 replaces it with
measurements.

| part | MB | est. ms | reads at | at 94 GB/s it would take |
|---|---|---|---|---|
| experts (`mul_mv_id_sg32`, 2-bit formats) | 309 | 10 | about 31 GB/s | 3.3 |
| dense `IQ4_XS` (193 us for 2048 x 12288) | 548 | 8.5 | 65 GB/s | 5.8 |
| dense `Q5_K` (output layer 4.4 ms) | 494 | 6 | 80 GB/s | 5.3 |
| dense `Q8_0` (21 us per matrix) | 363 | 3.5 | about 100 GB/s | 3.9 |
| dense `IQ3_S` (239 us for 2048 x 12288) | 65 | 1.5 | 45 GB/s | 0.7 |
| `F32` and the rest | 170 | 1.5 | ? | 1.8 |
| **everything that is not a weight matrix** | little | **about 17** | | 0 |

Two things stand out and order the work:

1. **About a third of the token reads almost no weights**: about 1500 waits
   and about 2500 small launches per token, copies, sorting, the attention
   over the cache, host time between launches.
2. **The experts read at a third of the bandwidth.** Their formats decode 8
   weights from one table entry plus sign bits; the limit is computation.

The `Q8_0` and `Q5_K` kernels are already at the practical limit. Do not spend
time there.

## 2. What changed since `QWEN4-SPEED-PLAN.md` was written

- **The live server is a system service now**: `qwen-server.service`, script
  `/usr/local/libexec/qwen-server`, settings `/etc/qwen-server.conf`, port
  8080. It serves Qwen Code, a Signal bridge on another machine and vision
  (`MMPROJ`, encoder on the GPU). The old `llama-gpu.scope` no longer exists.
- **The live server loads the same files you build**: binaries from
  `g15-build/llama.cpp/build-cl/bin` and OpenCL from
  `g15-build/mesa-cl-test/lib`. A broken build becomes the live server at its
  next start. See rule 2 below.
- The machine runs in text mode for this (GRUB entry "M3 GPU, text mode", no
  KDE). The user starts it with `text-mode` and a reboot. About 14.7 GB are
  available before the model loads. If you find yourself on the desktop
  (`systemctl is-active graphical.target` says active), do only steps that
  need no model run and tell the user.
- Mesa branch `g15-j613` is at `d08481e` (mesa-0082). The next Mesa commit is
  mesa-0083.
- The llama patch in `tests/opencl/llama.cpp/g15-opencl.patch` is committed
  (`4a43fa2`) and matches the working tree of `g15-build/llama.cpp` except for
  anything you add.
- The old scratch-folder problem (rule 9 of the old plan) is fixed. Scripts use
  `~/codex/g15-build/tmp`.
- Already done and not to be repeated: everything in section 7 of the old
  plan (graph reordering for expert models, state written into the cache,
  `gqa8` attention kernel, indexer / `top_k` / `top_k_mask` rewrite, the
  64-bit division in the expert kernel, `iq4_xs` float table, small-batch
  path). The draft head (speculative decoding) was measured and decided
  against; do not reopen it.

Memory notes worth reading first (folder
`the agent memory folder of this project`): `qwen4-gpu.md`,
`llama-launch-cost.md`, `llama-matrix-kernels.md`, `g15-submit-overhead.md`,
`llama-tg-dvfs.md`, `kasm-no-launch.md`, `no-model-tests-while-user-works.md`.

## 3. Rules

All rules of section 3 in `QWEN4-SPEED-PLAN.md` stay in force (test Mesa only,
no GPU faults, heat, memory, sleep lock, long jobs under a timeout and polled,
no downloads, nothing pushed or installed on the desktop without the user's
OK). In addition:

1. **Ask the user before you stop `qwen-server`**, once per sitting. Stopping
   it throws away their conversation cache and cuts off Signal and Qwen Code.
   Two copies of the model do not fit in memory, so every benchmark needs it
   stopped: `sudo systemctl stop qwen-server`. When you finish a sitting,
   start it again (`sudo systemctl start qwen-server`, then
   `curl -s 127.0.0.1:8080/health` must say ok) and say so.
2. **Protect the live server.** Before the first change:
   `mkdir -p ~/codex/g15-build/bw/before && cp -a
   ~/codex/g15-build/llama.cpp/build-cl/bin ~/codex/g15-build/bw/before/llama-bin
   && cp -a ~/codex/g15-build/mesa-cl-test/lib ~/codex/g15-build/bw/before/mesa-lib`.
   Build experiments into a second build folder (`cmake -B build-bw` with the
   options from `build-cl/CMakeCache.txt`, built inside the container) and
   point the test scripts at it with `LLB=.../build-bw/bin` (`llama-run.sh`
   reads `LLB` and `CLLIB`). Rebuild `build-cl` only in step 6, after all
   checks. If you must restart the service in between, it must run a build
   that passed the checks of section 6, or the snapshot.
3. **Never skip a kernel that writes indices.** `GGML_CL_SKIP` (see
   `cl-common.h` around line 1027) leaves the output buffer unwritten. If the
   skipped kernel produces expert numbers, sort results, row numbers or masks
   (`argsort`, `top_k`, `top_k_mask`, `lightning_indexer`, `get_rows`,
   anything feeding `mul_mv_id`), the next kernel reads at a garbage index
   and the GPU faults. Skipping is allowed only for kernels whose output is
   plain floats. Prefer `GGML_CL_TIMES=8` with `GGML_CL_TWICE=group`
   (`q4times.sh`), which launches a group 8 extra times and cannot fault.
4. **`kasm` compiles only.** Never launch a kernel with made-up arguments.
5. **One change at a time, each behind an environment switch** that turns it
   off (as `GGML_OPENCL_REORDER_MOE`, `GGML_OPENCL_GQA8` do), so before and
   after are measured in the same sitting with the same binary.
6. **A change stays only if `q4bench.sh` improves by more than the noise.**
   Base run first and last; if the two base runs differ by more than 3 %,
   the laptop was hot: pause and repeat. Kernel time or instruction count
   alone has been wrong as a predictor more than once.
7. Text you write for the user and into the repo is plain English, short
   sentences. The repo is public: no names, addresses, domains or device
   names of the user in it.

## 4. Tools you have

All in `~/codex/g15-build/cl-test` unless noted; each script's first comment
line says how to call it.

| tool | for |
|---|---|
| `q4bench.sh -p 512 -n 64 -r 3` | prompt and generation speed; `-p 0 -n 48 -d DEPTH` for generation at a context depth |
| `q4times.sh DEPTH group...` | true cost of a kernel group inside generation in ms/token (8 extra launches, added time / 8). Group names are substrings of kernel names, comma-separated inside one group |
| `q4twice.sh` | the same with one extra launch; noisy below 1 ms; its default group list is the list of all groups |
| `q4prof.sh OUT -p 0 -n 16` | per kernel and shape with every launch waited for (`build-prof`). Good for shapes and launch counts. Each small launch shows about 200 us of waiting that is not real |
| `iqtest.sh test` / `perf` / `mm` | correctness and time of every matrix kernel shape this model uses; prints the GPU's `crashed=` and `completion_errors=` counters, which must stay 0 |
| `kasm.sh`, `kbody.py`, `mesab.sh` | instruction counts and inner loops of compiled kernels |
| `gpubw`, `gpubw2`, `oprate` | plain read rate; cost of single instructions |
| `skipsum.py` | sums a skip experiment (read rule 3 first) |
| `ppl.sh 0.5b`, `ppl.sh 1.5b`, `llamab.sh LABEL` | the two small models: perplexity must stay 29.557 and 20.27, speed must not drop |
| `pairtest.sh 1`, `cts-all.sh` | needed after any Mesa compiler change |
| `agent-test/try-gpu.sh 99`, `run-gpu.sh LABEL`, `heat.sh TOKENS`, `ctxspeed.py` | one-question check, the three agent jobs, heat log, speed by context length |
| `~/codex/g15-build/vision/run.sh`, `ask.py` | vision check with four pictures (24 facts) |
| environment: `GGML_CL_ORDER`, `GGML_CL_TRACE`, `GGML_CL_TIME`, `G15_PROF_OUT`, `G15_PROF_TG` | launch order, node trace, timing (see `cl-common.h` and `ggml-opencl.cpp`) |

Code: kernels in `g15-build/llama.cpp/ggml/src/ggml-opencl/kernels/`. The
matrix kernels of this model are in `mul_mv_sg32_f32_flat.cl` (dense and,
with `-DSG32_ID=1`, experts: `kernel_mul_mv_id_sg32`; variants
`SG32_LANE_ROWS`, `SG32_SPLIT=2|4`), tables in `sg32_tables.cl` and
`iq*_grid.cl`, the matrix-instruction version in `mul_mv_sg32_cols.cl`. Host
side: `ops/mul_mat.cpp`, `ops/mul_mat_id.cpp` (expert launch near line 990),
graph reordering and fusing in `ggml-opencl.cpp` (near lines 1090 to 1210 and
1526 to 1610). The many `GGML_OPENCL_*` switches for Adreno paths are
upstream and not used on this GPU.

## 5. Steps

Work in this order. Steps 2 to 5 are sized by what step 1 finds; if the
measurement contradicts the estimates in section 1, follow the measurement and
write that down.

### Step 0. Set up (20 minutes)

1. Check text mode, ask about stopping the server (rule 1), stop it, take the
   sleep lock (`systemd-inhibit --what=sleep:idle:handle-lid-switch ... sleep
   8h &`), `podman start g15-compiler`.
2. Snapshot (rule 2). Create `build-bw`.
3. `iqtest.sh test` clean, counters 0. `q4bench.sh -p 512 -n 64 -r 3` should
   give about 185 and 20.9. If generation is under 20, find out why before
   anything else (heat: GPU clock step with `heat.sh`; a second process; the
   desktop).

### Step 1. The budget (no code changes, about 1.5 hours with pauses)

The result is one table: every ms of a token assigned to a cause, and for
each matrix group how far it is from 94 GB/s. Without it the later steps are
guesses.

1. **Matrix kernels alone.** `iqtest.sh perf` gives time per shape. Take the
   launch count per shape and token from `q4prof.sh` (`-p 0 -n 16`; use only
   the generation part). For every shape: bytes = rows x columns x bits per
   weight / 8 (IQ4_XS 4.25, IQ3_S 3.44, IQ2_S 2.5, IQ2_XS 2.31, IQ2_XXS
   2.06, Q5_K 5.5, Q8_0 8.5), GB/s, ms per token, and the ms it would take
   at 94 GB/s. Sum per group. For experts count 8 x one expert's bytes per
   launch.
2. **In-place cost per group** at depth 0: `q4times.sh 0` with the groups
   from `q4twice.sh`'s default list, in two or three portions with pauses.
   Compare each matrix group with 1. A group that costs clearly more in
   place than alone loses time to something around it (waiting, a cold
   table, the clock step).
3. **The part that is not a matrix.** Sum of all groups from 2 against the
   base time: what is left is host time and waiting. Split it further:
   - count launches, waits (`clFinish`/readbacks) and driver submits per
     token (`G15_PROF_*`, `GGML_CL_ORDER=1`, and the counters in
     `/sys/kernel/debug/asahi/g15_accounting` before and after a run);
   - host time: run generation under `perf record -g` for 20 s (CPU side
     only) and list where llama.cpp, rusticl and the kernel driver spend
     time per token; one CPU core is busy for how many of the 48 ms?
   - the readback of 248320 logits and the sampler: time `llama_decode`
     against the whole token in `llama-bench` and in the server
     (`timings` of a 200-token answer at temperature 1.0, top_k 20).
4. **The same at depth 16000** (`q4times.sh 16000 ...` for `mul_mat_f`,
   `gqa8`, `top_k`, `lightning`, `cpy`, `concat`): the user's real
   conversations sit between 8000 and 25000 tokens, where speed is 17 to 19
   t/s. What grows with the context, and by how much?
5. Write the table into section 7. Then decide: order steps 2 to 5 by ms to
   win, and drop any whose possible win is under 1 ms.

### Step 2. The experts (estimate: 10 ms now, 3 to 5 ms to win)

Per layer and token: router (`ffn_gate_inp`, F32) -> `top_k` 8 of 256 ->
`gate` and `up` (2048 -> 512 each, same input) -> SwiGLU -> `down` (512 ->
2048) -> weighted sum. 41 layers. Three formats occur (see section 1); the
kernel is shared and chosen by type.

Try in this order, cheapest first, and stop when a try fails its check:

1. **Occupancy.** A launch needs about 130 subgroups to keep the GPU busy.
   For each of the three expert launches write down global size, subgroups,
   rows per lane, and which variant (`G15_ID_SHORT`, `SG32_LANE_ROWS`) is
   picked. `gate`/`up` have 512 rows of 2048 weights x 8 experts; `down` has
   2048 rows of 512 x 8. Test the other variants per shape with
   `iqtest.sh perf` (the switch `G15_ID_SHORT` exists for this).
2. **`gate` and `up` in one launch.** They read the same vector and do not
   depend on each other. Check with `GGML_CL_ORDER=1` whether the reordering
   already overlaps them. If not, or if two launches still cost more than
   one, give the kernel a second weight buffer and write both results (or
   write the SwiGLU result directly and drop that launch too). Compare with
   the upstream idea in `moe_add_id_glu.cl`; do not use the Adreno code.
3. **Decoding.** With `kasm.sh` and `kbody.py` count the inner loop of the
   expert kernel for `IQ2_S`, `IQ2_XS`, `IQ2_XXS`: instructions per 8
   weights, how many are loads, shifts, integer multiplies (those two run
   at 1 per clock, the rest at about 3.5) and register moves. Then, one at a
   time:
   - sign handling without a variable shift (a 128-entry sign table as a
     global buffer, or signs applied to the input vector instead of the
     weights: `w*s*x = w*(s*x)` costs one XOR on a float instead of work per
     weight; check which is fewer instructions);
   - the grid table as half floats (`IQ2_XXS` 256 x 8, `IQ2_XS` 512 x 8,
     `IQ2_S` 1024 x 8 entries: 4, 8 and 16 KB). Floats helped `IQ4_XS` and
     hurt `IQ3_S`, where the table got too large; half floats are half the
     size, and the compiler reads a half without a shift since mesa-0082;
   - scale: multiply once per block of 32 weights, not per group of 8.
4. **The matrix instruction for experts.** `mul_mv_sg32_cols.cl` computes
   several input vectors against one weight read. For one token there is
   only one vector, so it gives nothing by itself; skip unless step 1 shows
   something new.

Stop rule: if two tries in a row bring less than 2 % on the expert shapes in
`iqtest.sh perf`, stop this step.

Checks: `iqtest.sh test`; `test-backend-ops test -o MUL_MAT_ID -p
'type_a=iq2'` and `'type_a=q4_K'`; greedy text (section 6); `q4bench.sh`
before and after.

### Step 3. Time between the kernels (estimate: 17 ms now, 3 to 6 ms to win)

Only with the numbers from step 1.3. Candidates, in the order of likely gain:

1. **Waits.** Each wait is a round trip to the GPU firmware. On 2026-12-18
   going from 2102 to 1545 waits per token gave 7 %. List what still waits
   and why (`GGML_CL_ORDER=1`): a readback, a host decision that needs a
   result (expert numbers? sizes?), a buffer mapped on the host, or simply
   the end of a dependent chain (mesa-0015 submits one job per dependent
   chain). For each class: can the host decision move into a kernel, or the
   dependent node be chained without a wait? The expert numbers are the
   likely main cause: `top_k` on the GPU feeds `mul_mv_id` on the GPU, so no
   host round trip should be needed for them.
2. **Fusing small neighbours**, only for groups that step 1.2 shows above
   1 ms: `dsv4_hc` pre and post with what lies between (160 launches per
   token), norm + scale + add chains, `swiglu` + `moe_combine`. A fused
   kernel must not need more registers than the compiler has (spills made a
   fused prompt kernel 3 times slower before); check with `kasm.sh`.
3. **Copies** (`cpy`, `concat`): find the nodes with `GGML_CL_TRACE=1`. A
   copy disappears when its reader takes offset and stride from the source.
4. **Host time**, if `perf` shows more than about 3 ms per token on the CPU:
   look for repeated `clSetKernelArg` of unchanged values, per-launch
   allocations, graph rebuilds, rusticl locks. Fix in llama.cpp first; a
   rusticl change is a Mesa commit and needs the full Mesa checks.

Stop rule: a change that saves launches but not time is dropped (rule 6).

Checks: `test-backend-ops test -o OP` for each changed operation, `iqtest.sh
test`, both `ppl.sh`, greedy text, `try-gpu.sh 99`, `q4bench.sh`.

### Step 4. Dense `IQ4_XS` and `IQ3_S` (estimate: 10 ms now, 1 to 3 ms to win)

`IQ4_XS` reads at 65 GB/s, `Q4_K` in the same kernel family at 76, `Q8_0` at
about 100. The 30 big `attn_qkv_gate` launches (26 `IQ4_XS`, 4 `IQ3_S`) are
most of it.

1. Compare the inner loops of `IQ4_XS` and `Q4_K` with `kbody.py`. The
   difference is the table lookup per 4 bits and the block scale. Is the
   table read per weight or per pair (a 256-entry table of two floats saves
   half the loads at 2 KB)?
2. `SG32_SPLIT` and rows per lane for 2048 x 12288 and 2048 x 8192: the
   best split was chosen before the last compiler fixes; test the
   neighbours again (`G15_MV_VARIANT`, `G15_COLS_SPLIT`).
3. `IQ3_S`: only 65 MB per token. Spend at most an hour.

Stop rule: less than 3 % on the 2048 x 12288 shape after two tries.

### Step 5. Long context (only if step 1.4 shows more than 3 ms growth at 16000)

Tune what grows. Known from 2026-12-19: attention 2.0 ms, `top_k` 1.4,
`lightning_indexer` 1.4 at 8192 tokens before their rewrite. Measure again;
they may already be small.

### Step 6. Close

1. Full checks on `build-bw` (all must pass, list them in the report):
   - `iqtest.sh test`, counters 0;
   - `ppl.sh 0.5b` = 29.557, `ppl.sh 1.5b` = 20.27; `llamab.sh` not slower;
   - **greedy text**: before your first change, save the answer to one fixed
     prompt of about 300 tokens with 200 new tokens, temperature 0, from the
     unchanged build (`llama-completion` through `llama-run.sh`, or the
     server with `"temperature":0`). After the changes compare. Identical is
     the aim. If a change reorders float additions the text may differ after
     a while; then show with the perplexity of Qwen4 itself over 3 x 8192
     tokens (it was 6.0160 on 2026-12-19; no script was kept for it:
     `cl-test/ppl.sh` covers only the two small models, so adapt it with
     `-c 8192 --chunks 3` and first reproduce 6.0160 with the unchanged
     build) that nothing got worse, and say in
     the report that the text differs;
   - `agent-test/run-gpu.sh LABEL`: 3 of 3 jobs solved, speed per job;
   - vision: `vision/run.sh` + `ask.py` with
     `mmproj-Q4_0-pad.gguf` at 768 tokens: 24 of 24 facts;
   - for any Mesa change the whole list of step 3 in `QWEN4-SPEED-PLAN.md`
     (`pairtest.sh 1`, CTS suites, the piglit set against run `ab81`).
2. Rebuild `build-cl` from the same source, run `iqtest.sh test` and
   `q4bench.sh` once more on it, start `qwen-server`, check `/health`, send
   one text question and one picture through it. The saved Qwen Code start
   state (`~/.cache/qwen-local`) must still load: `journalctl -u qwen-server`
   shows the restore, and the first Qwen Code request answers in seconds,
   not a minute.
3. Results into section 7: the budget table, each change with numbers before
   and after, each try that was dropped and why.
4. Export the llama patch (`git add -N` new files, `git diff HEAD >
   ~/codex/m3-gpu-16gb/tests/opencl/llama.cpp/g15-opencl.patch`), check that
   it applies to a clean checkout of the base commit, add a paragraph to the
   `README.md` beside it, update the Qwen4 numbers there and in the main
   `README.md`.
5. Commit in this repo. Mesa changes are numbered commits on `g15-j613`
   (mesa-0083 ...). **Ask the user before pushing anything and before
   installing a Mesa on the desktop.**
6. Update the memory note `qwen4-gpu.md`: state, numbers, next step.

## 6. Limits this plan does not move

- **Heat.** No fan. A hot laptop drops to 11 W for about 12 s and to 5 t/s.
  Long jobs lose about 10 % on average. More speed means more power, so a
  short benchmark gain can shrink in a long job; that is why step 6 judges
  on the agent jobs.
- **Memory.** A faster format for the experts (`Q4_K`) would need about 20 GB.
  Converting weights at load time into anything larger is out: with vision
  about 560 MB stay free in a long conversation.
- **The output layer** (350 MB, 4.4 ms, already 80 GB/s) is read for every
  token. No way around it is known.
- **Speculative decoding**: measured, loses on prose, closed.

## 7. Results

Done 2026-12-20. Measured with `q4ab.sh` (median ms per token, no context)
and in place (extra launches of one group, `q4times.sh`).

**Budget per token before the changes (46.4 ms):**

| part | ms |
|---|---|
| matrix kernels: experts 8.3, dense sg32 13.85, `q5_K` 6.46, rest | 31.9 |
| `argsort` (expert choice) | 1.53 |
| float router product `mul_mat_f32_f32` (40 per token) | 1.58 |
| `rms_norm` | 1.2 |
| `silu`, `sigmoid`, `softplus`, `clamp` | 1.73 |
| `scale` | 0.98 |
| `get_rows`/`set_rows` | 0.94 |
| `gated_delta_net` (moves 2 MB of state per layer) | 0.91 |
| `rope`, `fill`, `swiglu`, `moe_combine`, `dsv4_hc`, `add`, `soft_max`, ... | about 4 |
| GPU idle between tokens | 1.1 |

2521 launches and 1509 waits per token. Host work (about 3 ms) runs beside the
GPU. A small dependent launch costs 3.35 us with rusticl's submit every 32
and about 1.7 us with 128.

**Kept (each has an off switch, see the llama.cpp README):**

| change | ms per token |
|---|---|
| `argsort` by counting ranks | 46.44 to 45.50 |
| signs without a table for `IQ2_XXS`, `IQ2_XS`, `IQ2_S` | -0.95 |
| backend submits 16, then every 128 launches | -0.6 |
| all together | 46.4 to 43.8 (21.6 to 22.9 t/s) |

At 8000 tokens of context 20.1 to 21.0 t/s, at 16000 18.2 to 19.4 t/s (each
pair measured back to back with pauses; without pauses the second run of a
long series drops to half speed, the laptop draws 33 to 36 W with a 32.5 W
supply).

**Dropped:** tables in local memory (slower in the model, although faster in a
microbenchmark), float tables, one fused launch for `hc` product + `scale` +
`silu` (160 launches fewer, same time), 2 to 8 rows per subgroup in the float
router product (within noise or slower), joined loads in `gated_delta_net`
(no gain, near the memory limit), other `G15_MV_VARIANT` choices (2.5 to 3.7 ms
slower), a shuffle table for `IQ4_XS` (the hardware shuffle takes one index
per quad; finding another mode would need hardware probing).

**Checks:** `iqtest.sh test` all pass, counters 0; `ppl.sh` 29.5568/29.5569
and 20.2704/20.2708; `llamab.sh` unchanged within noise; Qwen4 perplexity
8 x 1024 tokens 9.1061 (old 9.1066), one token per step 9.6192 (old 9.6272);
KL divergence against the old build 0.0004, same top token 99.3 % (two kernel
paths of the old build differ by 0.0023); agent jobs 3 of 3 with
`MAXTOK=12000` (with the old default of 4096 the feature job fails on both
builds); vision 24 of 24 facts; live server restored a saved state, answered
a text and a picture question.

**Lessons:** this model magnifies rounding (near-equal experts swap), so a
changed order of additions shows up as a KL divergence of 0.006 although
every kernel result is within 3e-8; keep the order of additions when a change
is meant to be exact, and check with `G15_DUMP` (fixed test data) and
`--kl-divergence`. The Qwen4 perplexity with `-c 8192` needs about 4 GB
beyond the model and ran the laptop out of memory; use `cl-test/qwen4ppl.sh`
(`-c 1024`).

**Next, if more speed is wanted:** the matrix kernels are 30 of the 44 ms.
`IQ4_XS` (65 GB/s against 82 for `Q4_K`) and the expert kernels (37 to 40 GB/s,
about half of it table loads) are the only parts with more than 1 ms left.
