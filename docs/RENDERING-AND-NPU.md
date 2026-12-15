# Rendering and the Neural Engine on the M3 Air: what to fix in the G15 driver

This document reviews [vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu)
at `232d2d8`, the revision this repository is tested with, and lists the
pieces the G15 driver needs so that the workarounds in this repository can
go. The rule is to fix a gap in the driver rather than work around it,
wherever a fix is possible. The last section covers the Neural Engine (ANE).

It started on 2026-12-01 as a reading of upstream's kernel patch, Mesa
patch and spec, and of the [Gravity Mesa](https://github.com/GravityLinux/mesa)
tree at `87ac51d` that upstream's Mesa patch applies to. Since then each
section records what was measured and fixed on the laptop, with dates;
**Done** and **Fixed** mark the pieces that landed. Fix numbers (0006,
mesa-0004) are the commits on branch `g15-j613` of
[Vorsokratiker/linux](https://github.com/Vorsokratiker/linux/commits/g15-j613)
and [Vorsokratiker/mesa](https://github.com/Vorsokratiker/mesa/commits/g15-j613).
Estimates and inferences say so. Last updated 2026-12-11.

Paths in `code` are files in
[m3_gpu at 232d2d8](https://github.com/vartia-ai/m3_gpu/tree/232d2d8eb645ee19ac0d25ec381c015440151def)
unless they name Gravity Mesa or m1n1; function and parameter names are in
`kernel/g15.patch` or `mesa/g15-render.patch`.

## Summary

State on 2026-12-11:

- **Most rendering workarounds are gone.** KWin uses buffer modifiers
  (mesa-0002), thin, small and stencil-only targets and R8/RG8/A8/RGB10A2
  render (mesa-0003 to mesa-0006, kernel 0006), transform feedback works
  (mesa-0007), and the GPU's memory regions come from Apple's device tree
  (m1n1-0001, kernel 0007). What remains needs pieces the G15 driver still
  lacks, most of which exist for the M4 in Gravity Mesa: RGBA16F and several
  render targets, MSAA, robustness ([section 8](#8-the-pieces-in-order)).
- **GPU compute works in GL contexts** (kernel 0008/0009, mesa-0008 to
  mesa-0015): many workgroups, up to 1024 invocations, 32 KiB threadgroup
  memory, spills, atomics, dependent dispatches in one job. OpenCL (rusticl)
  and Vulkan (Honeykrisp on Apple9) are the next large pieces
  ([section 5](#5-compute)).
- **Submission is no longer the bottleneck it was.** The 300 µs wait after
  each render is gone (0010), a render no longer clears 7 MiB (0013),
  compute jobs of one client run up to 3 in flight (0015) and renders of one
  queue up to 2 (0016): glmark2 went from about 690 to about 2500 with the
  desktop on the CPU ([section 1](#1-job-submission-the-wait-and-jobs-in-flight)).
- **The GPU clock reaches its top state** since the firmware's clock check is
  off (0012, about 4x for compute), and since 0025 at its full nominal clock:
  with the PMGR domain `pms_c1ppt` off, the hardware had skipped a quarter
  of the cycles ([section 5](#5-compute)).
- **Robustness:** the per-client memory leak is fixed (0011); hangs the
  firmware does not report still need a reboot, and the GPU stays powered
  in system sleep ([section 7](#7-hangs-robustness-and-suspend)).
- **The ANE cannot take over rendering.** With compute, the GPU joins the
  ANE as an accelerator for machine learning
  ([section 10](#10-the-neural-engine)).

## Workarounds and the fixes that replace them

| Workaround here | Cause | Fix | Section |
|---|---|---|---|
| kernel 0001 (16 GB addresses) | The overlay hard-codes the GPU memory regions of a 24 GB J613 | **Done** (m1n1-0001, kernel 0007): m1n1 fills them in from Apple's device tree; 0001 stays as the fallback | 6 |
| `fix-mesa-runpath.sh` | KWin ignores `LD_LIBRARY_PATH` | Install the G15 Mesa as the system Mesa (a package); no driver change | - |
| Chrome's `--force-color-profile=srgb` | No RGBA16F render target | **Done** (kernel 0018, mesa-0031): switch removed from the launcher 2026-12-12 after a Chrome test (half-float WebGL targets and float16 canvases exact) | 2 |
| `ASAHI_G15_FAKE_MSAA` | No MSAA | **Done** (kernel 0019/0021, mesa-0032/0034/0037): real MSAA by default, removed from the launcher 2026-12-12 | 4 |
| `ASAHI_G15_FAKE_ROBUSTNESS` | No robust buffer access, no reset status | Bounds-checked accesses; reset status once hangs recover | 7 |
| `GSK_RENDERER=cairo` | GTK4's GL renderer draws blank windows | Trace the refusal with `AGX_G15_TRACE_TARGET=1`, then the matching piece | - |
| Ghostty on the CPU | Needs desktop GL 4.3 | MSAA, compute and timestamps on the way to GL 3.x and 4.x | 4, 5 |
| No GPU machine learning | No compute path | Compute, then OpenCL or Vulkan | 5 |
| CPU renderer by default on the Apple display driver | A black GPU desktop there cannot be left | Pieces 1 and 4 of [section 8](#8-the-pieces-in-order), then the GPU by default | 9 |

## 1. Job submission: the wait, and jobs in flight

**Status 2026-12-11.** Fixed: the 300 µs wait after each render (0010), the
per-render clear of the fixed sections (0013), one job at a time (0015 for
compute, 0016 for renders), one job per dependent compute dispatch
(mesa-0015). Left: the firmware's ~160 µs pickup and ~70 µs completion per
job, which overlap now partly hides. The rest of this section is the history
in order.

**What happened at `232d2d8`.** The G15 firmware runs one job for the whole device.
Overlapping the jobs of two clients crashed it, so the driver queues every
submission behind one device-wide slot. After a render completes, the
firmware still writes that job's event-control words for 26 to 187 µs, and
preparing the next job's event state inside that window hung the GPU. The
driver therefore holds each render until 300 µs after the previous one
finished. Upstream measured glmark2 about 15 % faster without the wait, but
back-to-back small renders then hang (`docs/g15-spec/70-known-limits.md`,
section 4). One job at a time also means that the next render's vertex pass
cannot run during the current render's fragment pass; the M1/M2 driver keeps
several jobs in flight for that (inference from the submission model).

**Who pays.** Renders more than 300 µs apart pay nothing, for example a
compositor that draws one pass per 16.7 ms frame. A frame with N
back-to-back render passes loses up to N x 0.3 ms: browsers, and KWin
effects such as blur that render into intermediate buffers. With 20 passes
the GPU would sit idle for 6 ms of a 16.7 ms frame (arithmetic, not a
measurement).

**Measure it** with the driver's counters; this needs no module option and
changes nothing. Run it once during a workload, for example a YouTube video
in the browser, and once on the idle desktop:

```sh
read_counters() {
    sudo cat /sys/kernel/debug/asahi/g15_accounting | tr ' ' '\n' |
        grep -E '^(submissions|reseed_age_wait_total_ns|partial_renders)='
}
read_counters > /tmp/g15-before; sleep 60; read_counters > /tmp/g15-after
paste -d= /tmp/g15-before /tmp/g15-after | awk -F= '
    $1 == "reseed_age_wait_total_ns" { printf "renders held by the wait: %.1f %% of the time\n", ($4 - $2) / 6e8; next }
    { printf "%s: %.1f per second\n", $1, ($4 - $2) / 60 }'
```

`submissions` per second divided by the frame rate gives the GPU jobs per
frame. Upstream's `tools/desktop/g15top` shows the job rate and partial
renders live (`sudo g15top`).

**Measured** on a 16 GB J613 on 2026-12-01, 60 s each:

| Workload | Submissions per second | Partial renders | Renders held by the wait |
|---|---|---|---|
| Idle desktop | 16.2 | 0 | 0.1 % of the time |
| YouTube video in Chrome | 227.0 | 0 | 4.7 % of the time |

During the video the wait costs about 47 ms per second, roughly 0.8 ms of a
16.7 ms frame and 0.2 ms per submission; at 60 Hz (assumed, not measured)
that is about 3.8 GPU jobs per frame. Removing the wait would win back about
5 % here, so for video it is not the bottleneck, which supports doing rows 1
to 3 of [section 8](#8-the-pieces-in-order) first. Workloads with more
render passes per frame (scrolling with GPU rasterization, KWin blur) are
not measured yet and may pay more.

**Fixed 2026-12-04 (patch 0010): the wait is gone.** Hypervisor traces of
macOS (the m1n1 hypervisor on a Raspberry Pi, 2026-12-03) show that macOS
reseeds the next event-control state about 20 µs after the previous
completion and never waits. After filling the 0xc0 control, it raises the
state's four-byte stamp (the count the control's +0x00 points at) once per
command it queues on the state: to 2 for a render, whose TA and 3D commands
share one state. This driver left that count at 0. Patch 0010 sets it (1
for compute, 2 on the render pair's shared state, 0 on the TA lease's
unused one), gives every count its own 64-byte cache line, and splits the
wait into `g15_reseed_min_age_us` (renders) and
`g15_compute_reseed_min_age_us`, both 0 by default. Boot tests with the
desktop on the CPU:

| Kernel | Wait | Result |
|---|---|---|
| count lines only | 0 | compute hung after about 1,000 jobs |
| count 1 on compute | 0 for compute | 8,500 compute jobs, mix and fill pass |
| count 1 on renders too | 300 µs | first render's 3D command hangs |
| count 2 on the shared render state | 300 µs | all pass |
| count 2 on the shared render state | 0 | all pass, 0 waits; `mix 500` 0.72 → 0.45 s |

On the GPU desktop, glmark2-es2-wayland (800 x 600) then scored 1141 over
458,694 submissions without a wait or an error. The old behaviour stays one
line away: `g15_evctl_count=0 g15_reseed_min_age_us=300
g15_compute_reseed_min_age_us=300` in `/etc/g15-load.options`.

**Where a small render's time goes (2026-12-10).** With the wait gone, a
small render still took about 650 µs from one submit to the next.
`g15_job_timing=1` stamps each render job (38,601 jobs from `mix`, glmark2
and a 5000-round `mix`):

| Step | Median |
|---|---|
| Waiting for the device job slot (previous job still running) | ~140 µs |
| Kernel work after taking the slot, before the kick | ~250 µs |
| Kick until the GPU stamps TA done (firmware pickup, TA) | ~160 µs |
| 3D on the GPU | ~16 µs |
| GPU done until the CPU sees the completion | ~70 µs |

Mesa is not the limit: under glmark2 it enters the next submit before the
previous job finishes. `g15_job_timing=3` (per-stage breadcrumbs) put
~235 µs of the kernel's share in one step: `g15_persist_fixed=2` zeroed the
~7 MiB of R9 fixed sections with stores before every render, inside the
slot, as containment for the F2 hangs that patch 0010 later traced to the
event-control counts. Renders leave these sections zero (macOS never
rewrites them either). Patch 0013 clears them once per VM
(`g15_persist_fixed=1`). Boot tests with the desktop on the CPU, same
programs:

| | Every render (before) | Once per VM (0013) |
|---|---|---|
| glmark2-es2-gbm score | 687 | 1120 |
| glmark2 `desktop` | 157 FPS | 268 FPS |
| `mix 5000` | 3.87 s | 3.10 s |
| `alu2` (one long compute job) | 84 ms | 84 ms |
| errors, dirty fixed sections | 0 | 0 in 70,458 jobs, `g15_persist_audit` clean |

`g15_persist_fixed=2` restores the old behaviour.

**More than one job in flight** (tried 2026-12-07, not adopted). Holding q4
+0x074 at 1 while a client lives (macOS's value: active clients, not
pending jobs) worked but gained nothing, so the per-job cost is not
firmware idling. Letting a second job of the same VM into the slot
(`g15_inflight=2`, branch `row15-q4hold`) did not crash, but no job
overlapped: a render cannot start while its queue's previous render is in
flight, because the TVB windows, user status and UMA coherency epoch exist
once per queue. Overlap needs per-render copies of that state. What
remains after 0013 is the firmware's ~160 µs pickup and ~70 µs completion
path, which only overlap would hide.

**What limits glmark2 now (2026-12-12, kernel 0019, mesa-0032).** On the
GPU desktop, glmark2-es2-wayland scores 3477 at 800x600 and 2887 at
1600x1200: four times the pixels cost only 17 %. Fitting the mean frame time
(0.288 ms and 0.346 ms) as a fixed part plus a part proportional to the
pixels gives about **0.27 ms fixed and 0.02 ms for the pixels** per frame at
800x600. Most scenes run at 0.2-0.25 ms per frame at either size
(`build`, `texture`, `shading`, `function`, `loop`: 1.0-1.4x slower at 4x
the pixels); only a few are bound by GPU work (`effect2d` 5x5 kernel 1.98x,
`terrain` 1.49x, `refract` 1.83x, `jellyfish` 1.96x). So at 800x600 about
90 % of a frame is a per-frame floor that does not scale with GPU work. The
clock throttle (row 17, 0.74x, fixed by 0025 after these measurements) only slowed the GPU-work part: removing it
would gain the GPU-bound scenes up to about 35 %, but the score at 800x600
only a few percent. The floor matches the per-render path measured above,
the firmware's ~160 µs pickup and ~70 µs completion, which two renders in
flight (0016) hide only partly. Row 19 is the work on it.

**Where the floor goes (row 19 step 1, 2026-12-12).** Off-screen
(`--off-screen`, no KWin) a scene that only clears still takes 0.17-0.18 ms
per frame, so presenting through KWin adds only 0.02-0.09 ms. Per frame,
glmark2 used ~100 µs of kernel CPU and ~25 µs in user space (`time`), and
`perf` put about a third of that CPU time in re-parsing and re-validating
the render profile, identical every frame (validated four times per
render), and ~3 % in Mesa's `getenv` calls. mesa-0033 reads the switches
once; kernel 0020 keeps each queue's parsed profile and validates it once.
With the parse cache, kernel CPU fell 5.65 → 4.72 s per 10 s of the clear
scene, **but the frame time stayed at 0.18 ms** and glmark2 moved only
within noise (3625, was 3477-3547): the CPU work already overlaps the wait
for the GPU, so the floor is the per-render firmware round trip, not CPU
time. The cache still saves CPU and power. Raising the frame rate needs
renders to overlap further (next pass's TA while the previous 3D runs,
two queue pairs, as macOS does in runs O and P).

**The firmware runs one queue pair's renders one after another (2026-12-12,
`g15_job_timing=1`, 0020).** Over ~38,000 glmark2 renders (off-screen clear,
windowed clear, off-screen build; stamps in GPU ticks, 24 per µs):

| | clear off-screen | clear windowed | build off-screen |
|---|---|---|---|
| period, 3D done to next 3D done | 167 µs | 168 µs | 152 µs |
| previous 3D done to next TA done | 103 µs | 106 µs | 107 µs |
| TA done to own 3D done | 74 µs | 61 µs | 45 µs |
| next render published before the previous 3D is done | 133 µs | 97 µs | 117 µs |
| next TA done before the previous 3D done | 21 of 12,336 | 6 of 12,111 | 22 of 13,689 |

The next render is already on the rings while the previous 3D runs
(0016), yet its TA finishes ~105 µs *after* that 3D, practically every
time: on one TA/3D queue pair the firmware does not start TA(N+1) until
3D(N) is done. A clear's GPU work is a few µs, so the period is firmware
time. macOS gets TA(N+1) beside 3D(N) by alternating two queue pairs per
app for independent passes (run O); that is the next step of row 19, with
the ordering rules it needs (passes that read or write the previous pass's
targets must stay ordered).

**Two queue pairs do not help; macOS is 3.5x faster on one queue
(2026-12-12).** Kernel branch `row19-pairs` (renders of two queues of a VM
in flight, the second queue's TVB at page IDs + 512 in VA windows 6-9) and
Mesa branch `row19-ctx-queue` (one kernel queue per context) ran two
threads of 64x64 render passes cleanly (73,000 jobs, all checks pass), but
at 169-202 µs per pass, as one queue (172 µs). The same passes natively in
macOS (`gpu-matmul rburst`, 3000 passes over 8 targets):

| | macOS | Linux |
|---|---|---|
| one command buffer per pass, no waits | 48 µs | ~170 µs |
| all passes in one command buffer | 56 µs | |
| two queues in turn | 50 µs | 169-202 µs |
| wait after each pass | 234 µs | ~235-350 µs |

A lone render costs about the same on both, but macOS overlaps
back-to-back passes on one queue and Linux does not: the floor is in what
Linux sends, not in the hardware. Pi run R's `rburst 50` phase traces how
macOS submits them.

**Two compute commands on one ring** (first try 2026-12-10, hung).
Ordinary GL compute has no per-queue state of that kind, so it can test the
firmware alone. Branch `row15-overlap` lets ordinary compute jobs of one VM
share the slot (debugfs `asahi/g15_inflight`, runtime limit). With
`g15-compute stream 2000 8` (independent dispatches, one submission each),
1,838 publications found the ring still holding an unfinished command, so
the firmware does take a second command. After about 0.5 s it raised a GPU
timeout with two events pending on the queue's event slot; the halt/resume
recovery let the run finish with 2 failed jobs, and the next run hung for
good (watchdog fail-stop). Something macOS sets for a command queued behind
a running one is still missing, so a capture of macOS with two commands on
one ring comes first. The same boot showed what the per-job compute log
lines cost; patch 0014 removed them: a small compute job ~240 → ~200 µs.

**Fixed the same day (patch 0015): compute jobs of one client up to 3 in
flight.** Run N on the Pi made macOS queue commands under the hypervisor
by giving each job ~200 ms of GPU time, longer than a traced kick takes
(~35 ms). macOS then had up to two compute commands waiting behind a
running one, with 1 µs gaps between jobs. A queued command looks exactly
like a lone one: one kick per command, no Barrier, its own event-control
state (count 1), the stamp +0x100 per command, and the work item and
microsequence identical apart from addresses, counters and job ids
(measured; analyses in `traces/pi/trace-20261210-*-queue-extra`). So the
hang came from the Linux side. The one value Linux writes for a new compute
command that the running one shares is the compute UMA pool's coherency
epoch: Linux wrote mirror + 1, and the firmware copies a command's value
into the mirror only when it completes, so a queued command repeated the
running one's value. With another reference held it is now
max(mirror, current) + 1, which a render pass's two commands already used.
Boot test with the desktop on the CPU, one boot, runtime limit:

| Jobs of one client in flight | 1 | 2 | 3 |
|---|---|---|---|
| `stream 2000 8` (small compute job) | 197-265 µs | 92-96 µs | 77-80 µs |
| `mix 500` | 0.40 s | 0.40 s | 0.32 s |
| errors | 0 | 0 in 28k queued | 0 |

A stress run at limit 3 (two compute clients, four `mix` runs and glmark2
at once) did 277,000 jobs, 117,000 of them queued behind a running one, with
no error. Only ordinary compute joins the slot; renders, other clients and
one-long-job workloads (`alu2`, glmark2) are unchanged. `g15_inflight`
(default 3) sets the limit, debugfs `asahi/g15_inflight` changes it at run
time, and `asahi.g15_inflight=1` restores one job device-wide. On the GPU
desktop with 0015 loaded at boot: `stream` 72-77 µs (20,000 jobs 74 µs),
`mix 500` 0.24-0.40 s, `alu2` 84.6 ms, glmark2-es2-gbm 1121-1319 at limit 3
and at limit 1 alike, 0 errors. Renders still
run one at a time: they need per-render copies of the queue state above.

**Renders in flight (patch 0016, 2026-12-11).** Pi runs O and P showed how
macOS overlaps renders: on one TA/3D queue pair it kicks the next pass's TA
while the previous 3D still runs, with a new event-control state, PM record,
SKU stream and UMA epoch per pass and the timing records rotating over 3-4.
0016 lets a render join the renders of its own queue that are in flight, up
to `g15_render_inflight` (default 2). Only Mesa renders with their own target
and the VM's persistent fixed sections join, never relinked or serial ones,
and nothing joins while a job of another client or kind waits. What was
per queue became per pass: the user status counts its holders, 5 timing
records rotate, each render pipe has 4 SKU slots (1 made every joined render
fail with ENOSPC), and the UMA coherency epoch is not rolled back while jobs
overlap (a rollback under a newer pass preceded every one of 4 firmware
timeouts). A joined render collects its own VM's garbage but leaves the
release of exited clients' memory to a render that runs alone.

The first working version killed the firmware whenever a program exited
after overlapped renders: the next program's first render faulted (MMU unit
0xd9, write) inside the exited client's render UMA page list. Logging the
UMA descriptor table showed the address 96 entries behind that pool's
return cursor at its teardown. After overlapped renders the GPU writes a
pool's last returned pages back into the page list only when the next pool
runs, about 85 ms later, and Linux had freed the list at teardown (its
descriptor was cleared correctly). Programs that dropped to one render at a
time for their last 2 s exited cleanly, 4 of 4. A retired render UMA pool
now goes to the dead-client reap and is freed `g15_reap_min_age_ms`
(1.1 s) later; macOS also frees a dead client's memory 1-3 s late.

| Desktop on the CPU, one boot | limit 1 | limit 2 | limit 3 |
|---|---|---|---|
| glmark2-es2-gbm score | ~1150 | 2508 | 2572 |
| build scene | 2096 FPS | 3734-4997 | 4080-4881 |
| `rstream 2000 8` (render pass) | 230-350 µs | 168 µs | |

That boot ran 25 program exits with overlapped renders, 735,000 jobs and
718,000 joined renders with 0 errors and no firmware timeout. With 0016
loaded at boot on the GPU desktop (KWin joins renders too): glmark2-es2-gbm
2184 beside the desktop (0015: 1121-1319), 0 errors. Limit 3 is barely
faster than 2, so the default is 2. `asahi.g15_render_inflight=1` restores
one render at a time; debugfs `asahi/g15_render_inflight` changes it at run
time.

**Dependent compute dispatches in one job (mesa-0015, 2026-12-11).** Mesa
already wrote compute dispatches into one CDM stream per job, each record
ending in the full CDM barrier (0x600fffff), and the kernel passes the
stream through. But `glMemoryBarrier` sent the job off, so a correct program
with a barrier between dependent dispatches paid a whole job (75-115 µs)
per dispatch, and no job had ever carried more than one dispatch. A boot
test with the desktop on the CPU (`compute-test` mode `chain N G B`,
v = v * 3 + 1 per dispatch, exact results checked) showed that the firmware
runs up to 1489 dependent dispatches in one job, about 6.5 µs each. 1489 is
where the stream reaches the kernel's 64 KiB limit (`G15_ORDINARY_MAX_CDM`):
the 1490th dispatch got EINVAL and Mesa aborted. mesa-0015 keeps compute
batches open across `glMemoryBarrier` on G15 (renders and the CPU still wait
for them through the writer tracking; `ASAHI_G15_COMPUTE_BARRIER_FLUSH=1`
restores the flush) and starts a new job when the stream reaches 64 KiB:

| 2000 dependent dispatches, barrier between | jobs | per dispatch |
|---|---|---|
| before | 2000 | 75 µs |
| mesa-0015 | 2 | 8 µs |

glmark2 does not change: its terrain scene spends its frame on per-level
mipmap renders, and a compute mipmap path would also need textures in G15
compute, which are still refused.

## 2. Render targets

**State at `232d2d8`.** Mesa renders only into one RGBA8 or BGRA8 target.
The format reaches the GPU through the descriptors of Mesa's own tile
programs; the kernel has no render-target register
(`docs/g15-spec/30-render.md`, section 5). The render command carries the
tile-buffer geometry (`utile_width_px`, `utile_height_px`, `sample_size_B`),
but the active G15 path programs the utile and sample registers from its
built-in profile (same file, section 4).

**Pieces.**

- **Formats of up to 4 bytes per pixel** (R8, RG8, A8, RGB10A2). They fit
  the tile-buffer size that the profile describes (inference), so Mesa can
  admit them in `agx_g15_render_target_supported` one by one, using the
  format handling Gravity Mesa has for the M4, each tested against llvmpipe.
  **Done 2026-12-02 (mesa-0004).** The tile buffer
  stores each as one 32-bit word, as RGBA8, and Mesa rounds a pixel up to 8
  bytes anyway, so the tile geometry and the kernel's profile are
  unchanged; only Mesa's two format gates (`agx_g15_render_target_supported`,
  `agx_apple9_prepare_draw`) refused them. Render and read back of R8, RG8
  and RGB10A2 match llvmpipe exactly; piglit's fbo-clear, -colormask,
  -blending and -alphatest-formats fix RGB10 and RGB10_A2 in all four with
  no format worse; Firefox and Chrome run without `ASAHI_G15_PROMOTE`,
  which the launcher no longer sets. The 10-bit desktop followed on a one-boot trial: the first one
  stayed black because KWin's 10-bit scanout buffers are linear and Mesa
  admitted the new formats only GPU-tiled; mesa-0004 now also admits linear
  targets with 4 bytes per pixel (RGB10A2). On the second trial KWin
  scanned out AR30 with no refused draw, and the desktop looked normal. The
  G15 entry no longer gets `appledrm.no_10bit_formats=1` (patch 0004), and
  the session generator sets `allow_rgb10_configs=false` and
  `KWIN_DRM_PREFER_COLOR_DEPTH=24` only when the kernel still has that
  option. The browser launcher set `allow_rgb10_configs=false` for Chrome
  unconditionally until 2026-12-12; without it Chrome uses half-float
  (AB4H) window buffers tagged for KWin, with the same colours. The Chrome
  test also found 2x2 shared targets that still failed the row-3 size check;
  mesa-0003 now pads those too. The packed 16-bit formats (565, 5551, 4444)
  should fit the same way and are not admitted yet.
- **Tile-buffer state from the command.** RGBA16F (8 bytes per pixel) and
  several render targets change the tile-buffer size, so the kernel has to
  program the utile and sample registers from the command. A macOS capture
  of such a render gives the values to check against. This removed Chrome's
  `--force-color-profile=srgb` (done: kernel 0018, mesa-0031; launcher
  without the switch since 2026-12-12).
- **Thin targets (done 2026-12-01, mesa-0003).** The kernel rejected a
  3x766 target with EINVAL, although its dimension check accepts 1 to 8192
  pixels per side. A size series on a 16 GB J613 showed the pattern: every
  target up to 16 px wide and taller than 128 px failed (3x256 failed,
  3x128 worked, 31x766 worked). The kernel checks the attachment size as if
  the target were linear, against its 128-byte-aligned row times its height
  (`G15UserRender::instantiate`), but Mesa lays out a GPU-tiled texture
  narrower than one tile in the small power-of-two layout, which is
  smaller (3x766 RGBA8: 16 KiB against 96 KiB). The kernel only gets the
  target's address and size, not its layout, so Mesa now pads such
  textures to the size the kernel checks; the layout is unchanged. 1x1 to
  2x4096, 3x766 and 16x766 all render. The browser launcher no longer sets
  `ASAHI_G15_MIN_DIM`.
- **Buffer layouts offered to KWin.** `agx_query_dmabuf_modifiers` offers
  `DRM_FORMAT_MOD_APPLE_GPU_TILED_COMPRESSED` on G15 too, while
  `agx_g15_render_target_supported` refuses compressed targets. Offering
  only the layouts G15 renders should make `KWIN_DRM_USE_MODIFIERS=0`
  unnecessary. **Done 2026-12-01** in this repository's
  [mesa-0002](https://github.com/Vorsokratiker/mesa/commits/g15-j613):
  on a trial boot without the variable, KWin on the Apple display driver
  chose linear AR24 scanout buffers (`modifier=0x0` in DRM debugfs), Mesa
  refused no targets, and the GPU reported `crashed=0`; the variable is no
  longer set. Framebuffer compression itself comes later: even
  Gravity Mesa's M4 test runs keep compression off.
- **Flat varyings and draw-parameter tables.** The M4 path has both. At
  `232d2d8` upstream's G15 path refuses shaders with flat varyings and admits
  no sysval tables; this repository's
  [mesa-0001](https://github.com/Vorsokratiker/mesa/commits/g15-j613) adds
  both as opt-ins (`ASAHI_G15_ALLOW_SYSVAL_TABLES`, `flat` in
  `ASAHI_G15_ALLOW`). **Done 2026-12-01: both on by default.** Piglit
  on a 16 GB J613 (glsl-1.10, glsl-1.20, GLES 3.0, base vertex,
  vertex/instance ID, flat and shade model; 3,550 tests, each with both off
  and on, against llvmpipe): 17 flat-shading tests fixed, 0 regressed, no
  crash or GPU error; G15 passes 2,468 tests to llvmpipe's 2,750 (GL 2.1
  against 4.6, so many skip). The browser launchers no longer set either
  variable; `ASAHI_G15_ALLOW_SYSVAL_TABLES=0` and `ASAHI_G15_ALLOW=none`
  turn them off. Offering them upstream is still open.
- **Transform feedback (done 2026-12-02, mesa-0007).**
  `gles-3.0-transform-feedback-uniform-buffer-object` read `0,1,1` where
  `0,0,0` is expected. Cause: Mesa captures transform feedback with a
  variant of the vertex shader that stores its outputs to the XFB buffers,
  and the G15 gate refuses every stage with buffer stores, so the capture
  draws were dropped and the buffer kept its old contents. mesa-0007 marks
  that variant and admits its stores; all other stores stay refused. Of 78
  transform-feedback and GLES 3.0 tests, 7 now pass, none got worse, no GPU
  fault. Still failing: primitive counting and `draw-auto`, `points`,
  `structs_gles3`, `overflow-edge-cases`. `ASAHI_G15_XFB=0` turns it off.

## 3. Depth and stencil

**State at `232d2d8`.**

- The kernel stores and loads stencil (`g15_render_stencil`, default 1),
  Mesa binds the stencil buffer (`ASAHI_G15_STENCIL`, default on), and
  stencil tests pass Mesa's draw gate: with `ASAHI_G15_ALLOW` unset, every
  gated feature is allowed, because "every gated feature passed the
  desktop-GL qualification" (comment in `agx_g15_allow`).
- A separate stencil buffer is no reason for refusal. Mesa skips every draw
  into a framebuffer whose depth-stencil attachment has no depth part (a
  stencil-only attachment), is not GPU-tiled, is compressed, has more than
  one level, differs in size from the colour target, or is **smaller than
  64x64** (Z16: narrower than 128). The kernel checks the same minimum
  (`g15_check_depth`).
- Mesa binds the stencil buffer only when both sides are **at least 128**
  (`agx_g15_stencil_storable`). Below that, stencil lives in tile memory,
  starts from the clear value in every render, and is lost when a partial
  render splits the render.

**What this means here.** plasmashell was moved to the CPU because its
pop-ups and OSDs came out as empty boxes on G15. The plan's guess was that
their depth targets were refused for being smaller than 64 pixels.

**Traced 2026-12-01** on a 16 GB J613, with plasmashell started on the G15
Mesa (`libgallium` from the G15 prefix mapped, `/dev/dri/renderD128` open)
and `AGX_G15_TRACE_TARGET=1` for 90 s while the volume OSD, tooltips, the
app menu and panel pop-ups were opened: no `G15 ` refusal lines, and every
one of them drew correctly, so this repository put plasmashell back on the
GPU.

**Corrected the same evening:** in a normal session the volume OSD was empty
again, and plasmashell's log showed the cause, 798 times the same line:
`G15 depth target refused: z24_unorm_s8_uint … 417x60 fb 417x60`. The OSD is
60 pixels high, under the 64-pixel minimum, so every draw into it is
skipped. The 90-second trace above had evidently not caught that case. So
the guess was right, and plasmashell went back to the CPU renderer until
row 5's small targets (patch 0006, mesa-0005) brought it back to the GPU on
2026-12-02: a 90 s run on the GPU with the trace on had no refused target
while the volume OSD, tooltips and the app menu drew.

To repeat the trace, for example after a Mesa update, run in a terminal of
the GPU session (save your work first: a GPU hang needs a reboot).
`G15_MESA` is the install prefix of the G15 Mesa, the value the installed
environment generator
(`/etc/systemd/user-environment-generators/70-g15-plasma`) sets:

```sh
G15_MESA=$(sed -n 's/^G15_MESA=//p' /etc/systemd/user-environment-generators/70-g15-plasma)
systemctl --user stop plasma-plasmashell
env -u QT_QUICK_BACKEND LD_LIBRARY_PATH=$G15_MESA/lib \
    GBM_BACKENDS_PATH=$G15_MESA/lib/gbm \
    __EGL_VENDOR_LIBRARY_FILENAMES=$G15_MESA/50_g15_mesa.json \
    ASAHI_G15_GRAPHICS=1 AGX_G15_TRACE_TARGET=1 plasmashell 2> /tmp/plasmashell-g15.log
# open the volume OSD, a tooltip and a few panel pop-ups, then press Ctrl+C
systemctl --user start plasma-plasmashell
grep 'G15 ' /tmp/plasmashell-g15.log | sort | uniq -c | sort -rn | head -20
```

The same trace shows whether Chrome's rasterizer attaches stencil without
depth.

**Pieces.**

- **Small depth and stencil targets.** The kernel's checks assume the tiling
  of large surfaces ("Smaller targets use another layout and are refused",
  `docs/g15-spec/30-render.md`, section 6). Mesa's layout code already
  computes the small layouts; whether the depth/stencil unit takes them
  needs a hardware test or a macOS capture of a small depth pass.
  **Done 2026-12-02 (kernel patch 0006, mesa-0005).** The hardware gets
  only the buffer's address and the render size (`ISP_ZLS_PIXELS`), and the
  kernel checks are bounds checks counted in 16 KiB pages. So Mesa pads
  every depth and stencil buffer to whole pages (it then holds either
  layout), admits targets under one page per side, and the kernel drops the
  minimums but keeps the bounds. A native test (D16, D24S8 and D32F from
  3x3 to 417x60 and 256x256, a depth test and a stencil mask written in one
  render and used in the next, so stored and loaded) came out right in all
  21 cases; the browser test page's 417x60 stencil test passes; and
  plasmashell ran 90 s on the GPU with no refused target while the volume
  OSD, tooltips and the app menu drew. The test also found that the kernel
  refused a 1x1 render with a depth buffer: `ISP_ZLS_PIXELS` holds width - 1
  and height - 1, so it is 0 there; patch 0006 allows that.
- **Stencil-only attachments.** The depth/stencil control word has separate
  stencil load and store bits (14 and 18), so Mesa has to admit a
  framebuffer without a depth part and set only those bits. Chrome's
  accelerated Canvas 2D clips with them: in `tests/g15-browser-test.html`
  (2026-12-02) everything drawn inside a `clip()` was missing from the GPU
  canvas (26 % of the pixels off, the rest identical to a CPU canvas), and
  Chrome logged 1,621 refused `s8_uint` targets up to 1131x510 in a normal
  browsing session. The launcher therefore adds
  `--disable-accelerated-2d-canvas` until this piece exists; with it the
  test page has no failure.
  **Done 2026-12-02 (mesa-0006).** Mesa now admits a bare S8 attachment
  (GPU-tiled, uncompressed, one level, the framebuffer's size); no kernel
  change was needed, since `g15_check_stencil` bounds the S8 buffer by
  itself and depth is checked only when bound. S8 targets from 1x1 to
  1131x510 keep a stencil mask across two renders; piglit's stencil tests
  fixed 19 (the `fbo-stencil-gl_stencil_index*` and three HiZ stencil-only
  tests) with none worse; and the test page passes its stencil-only and
  Canvas 2D checks with Chrome's GPU canvas and GPU rasterization on. A
  browsing session with both on (test page, websites, scrolling, video)
  went well, so the launcher dropped `--disable-gpu-rasterization` and
  `--disable-accelerated-2d-canvas`; its log had no refused target except 3
  RGBA16F ones (row 7).

The small targets brought plasmashell back to the GPU (its volume OSD
needs a 417x60 depth/stencil target), and with it the Qt Quick (Kirigami)
apps started from the panel. Stencil-only targets are still needed by
Chrome's rasterizer and canvas.

## 4. MSAA

**State.** G15 renders one sample: the multisample control
(`ppp_multisamplectl`, registers 0x10019 and 0x10139) is tested only at one
sample, and the sample registers come from the built-in profile
(`docs/g15-spec/30-render.md`, section 4). Gravity Mesa renders 1, 2 and 4
samples on the M4, with sample-sized tile allocations in its launch records
and resolves (Gravity Mesa, `src/gallium/drivers/asahi/README.apple9-es3.md`
and `README.apple9-launchers.md`).

**Piece.** A macOS capture of a 4x MSAA render on G15 shows the registers
that change with the sample count; the kernel then takes them from the
command, and Mesa's M4 path provides the rest. This removes
`ASAHI_G15_FAKE_MSAA`, and GL 3.0 requires it.

**Progress (2026-12-12).** Colour MSAA is **done** (kernel 0019,
mesa-0032, opt-in `ASAHI_G15_MSAA=1`): run Q's 2x/4x captures give the
utile configuration (3D 0x10009, TA 0x10149, 0x16068 bits 40-43), the
sample count in 0x10051, utile-counted region/TPC/macrotile sizes and the
3D command's sample words; 2x/4x RGBA8 and RGBA16F render and resolve
exactly. Multisampled depth/stencil is **done** in Mesa (mesa-0034, same
opt-in): Pi run R's zrender capture shows the ZLS control word (3D 0x15319)
does not change with 1, 2 or 4 samples; between 1x and 2x/4x only the Z
load/store bases (0x15329/0x15331) and their metadata bases move, and the
buffer grows with the sample count (256x256 Z32F: 256 KiB, 512 KiB at 2x,
1 MiB at 4x), the layout Mesa already allocates. `g15-compute zmsaa`
(2x/4x, Z32F, Z16, Z24S8, Z32FS8, S8, 32-2048 px, depth/stencil stored by
one render and reloaded by the next) is exact. Kernel 0021 bounds
the depth/stencil buffer by its sample count (before, it counted one
sample's pages and so under-checked multisampled buffers); 120 of 120
cases exact on it. **MSAA is on by default** since mesa-0037
(`ASAHI_G15_MSAA=0` turns it off; `ASAHI_G15_FAKE_MSAA` only applies
then, and the Chrome launcher no longer sets it). `GL_MAX_SAMPLES` is 4.
piglit's 1031 multisample tests on the G15 (one-boot run, then live after
the fixes): 232 pass, 641 skip, 156 fail, no crashes or GPU errors;
llvmpipe passes 624. The run found two Mesa bugs, fixed: a clear with
colour slot 0 unbound aborted (mesa-0035), and depth-only passes kept a
single-sampled scratch colour target (mesa-0036). Most remaining failures
are G15 limits that apply at one sample too (formats such as sRGB views,
SNORM, 4- and 5-bit packed and integer targets, and shader features).
`glDisable(GL_MULTISAMPLE)` on a multisampled framebuffer rasterized
per sample (GL wants pixel-centre coverage for all samples; 9 tests):
fixed in mesa-0038 with the draw record's CULL "Primitive MSAA" bit
(raster control bit 15), which Honeykrisp sets for Bresenham lines. With
it 241 of the 1031 pass and no failure is a wrong image any more.
4x RGBA32F (64 bytes per pixel) was over the 32-bytes-per-pixel budget,
and RGBA32F was not a G15 render format at all. The budget is really
32 KiB per utile (run Q's native maximum, 16 blocks in 3D 0x10051, is one
sample of 32 bytes or two of 16 in a 32x32 utile), and 4x MSAA's 32x16
utiles hold half the pixels, so kernel 0022 admits four samples of 16
bytes (0x10051 = 0x40010). mesa-0039 admits RGBA32F targets and the
per-utile budget. 2x/4x RGBA32F are exact at 32-2048 px, with and without
a tile reload; 243 of the 1031 multisample tests pass, plus the
`gl_rgba32f-*` render and float fast-clear tests.
`draw-buffers-alpha-to-one 4` now fails: its float target used to be
refused entirely, so its test and reference draws were both dropped and
matched. Then only the alpha-to-one draws were refused; mesa-0040 admits
alpha-to-one (the Apple9 epilogue already forces source alpha to 1 after
alpha-to-coverage; integer targets are left alone), and it and four more
alpha-to-one tests pass: 249 multisample tests pass. Alpha-to-coverage
itself was refused (mesa-0041): it demotes samples in the colour epilogue,
which the stage's discard flag did not count, so the G15 gate saw an
unqualified discard. Counted now; target 0's coverage mask also reaches
the other draw buffers (the epilogue stored them first), and alpha-to-one
sets the dual-source colour's alpha too. 12 more tests pass, including
dual-source blending with alpha-to-coverage or alpha-to-one.
Found on the way: piglit `occlusion-query-discard` hung the GPU and
crashed its firmware. Not discard: any draw counted by an occlusion query
faulted (ZLS read at address 0), because the G15 render path left 3D
0x15311 (ISP_OCLQRY_BASE) at the built-in profile's 0; none of the macOS
reference renders used a query. Kernel 0023 programs it from the command.
Queries around draws that discard nothing, half or all fragments, with or
without depth, now count exactly, and 8 of piglit's 12 occlusion tests
pass. Open: with several queries, some return 0 (`occlusion_query`: the
first query of a sequence counts, later ones in new renders read 0; with
all in one render only the last counts), `occlusion_query_meta_*`.

## 5. Compute

**State at `232d2d8`.**

- The kernel runs compute jobs that Mesa builds (`g15_ordinary_compute=1`,
  set by `g15-load`): the firmware executes a command stream of up to 64 KiB
  from a user buffer, with a fixed register set copied from a macOS
  application's compute job (`docs/g15-spec/40-compute-and-recovery.md`).
- Mesa runs compute only in a separate device mode (`ASAHI_G15_COMPUTE=1`),
  and `agx_g15_compute_shader_supported` admits one storage buffer, a 1x1x1
  workgroup and grid, and no threadgroup memory, spills, preamble or atomics.
  GL contexts refuse compute (`agx_launch_grid`), Vulkan returns
  `VK_ERROR_INCOMPATIBLE_DRIVER` on G15 (the patch's change to
  `hk_physical_device.c`), and `mesa/build.sh` builds neither Vulkan nor
  OpenCL.
- On the M4, Gravity Mesa's Apple9 compute ABI covers up to 18 buffers
  through direct arguments and up to 32 resources, textures and samplers
  included, through a table; threadgroup memory of 128 to 1024 bytes; spills
  and returned atomics; direct and indirect dispatch; and 64 compute plus 32
  render jobs in flight (Gravity Mesa,
  `src/gallium/drivers/asahi/README.apple9-launchers.md`).
- Gravity Mesa's Vulkan driver, Honeykrisp, has no Apple9 code; it covers the
  M1 and M2 generations only.

**Done 2026-12-02 (patch 0008, mesa-0008): compute and graphics in one
device mode.** With `ASAHI_G15_GL_COMPUTE=1`, GL contexts compile and
dispatch compute shaders, each dispatch its own compute-only submission.
The first try failed at the render after a compute: compute's kernel
objects (per-job buffers, the 10 x 4 MiB compute UMA pool, its 4 MiB page
list) sat under the render path's fixed user sections, so the render got
EBUSY or ENOSPC. Patch 0008 gives each VM four heaps of their own in the
unused 0x100_0c00_0000..0x100_1000_0000 (pool 46 MiB, lists 8 MiB, per-job
code and data 5 MiB each, about 80 jobs in flight). Tested: compute alone
and 50 rounds of compute -> draw (the draw reads the compute result as a
UBO), every pixel right, no kernel error. The compute gate is still the
minimal one (next piece). For large workloads (neural networks) the
per-job heaps will need to grow.

**Done 2026-12-02 (mesa-0009): the compute gate widened.** Grids up to
65535 workgroups per dimension, workgroups up to 1024 invocations (1D and
2D), several SSBOs and UBOs (uniforms), shader preambles, threadgroup
memory with barriers, and atomics including returned values; each checked
against the CPU on the GPU (largest: 4096 x 1024 invocations, a tiled
1024 x 1024 float matrix multiply exact in every element), no kernel
error. On by default within GL compute; `ASAHI_G15_COMPUTE_ALLOW=none`
returns to the minimal gate. Test program: `g15-compute` (modes for each
step). Limits that remain:

- Threadgroup memory: up to 32 KiB per workgroup since mesa-0012 (was
  1 KiB). The launch record's `(bytes << 2) | 0x80` size continues into
  byte 6; encoding a smaller size than a shader uses leaves exactly that
  many bytes correct, so the field really sets the per-workgroup size.
- Register spills (scratch): on by default since mesa-0011, up to the
  compiler's 32 KiB per thread (16 KB and 30 KB tested on kernel patch
  0009); larger private arrays are refused and the dispatch is skipped.
- Textures and images in compute, indirect dispatch and the
  descriptor-table ABI are still refused.
- GL compute is on by default since mesa-0014 (2026-12-11;
  `ASAHI_G15_GL_COMPUTE=0` turns it off). Mesa's own texture and buffer
  copies are compute shaders; while compute was opt-in, each copy fell back
  to the CPU with an "Experimental G15 mode rejects shader stage" message.
  ES 3.1 contexts still need `MESA_GLES_VERSION_OVERRIDE=3.1`.

**Fixed 2026-12-02 (kernel patch 0009): compute hung after 25 to 216
jobs.** Back-to-back compute submissions, even without any render, hung
the GPU (watchdog fail-stop, reboot needed), always at or after job 37,
the first reuse of one of the channel's 36 event-control states. The
cause is the render path's F2 on the compute channel: the firmware writes
a finished job's event control up to ~300 us after its completion
callback, and compute reseeded the state inside that window. Compute now
records its finish time and waits `g15_reseed_min_age_us` like renders
do. Since then 500 compute-only jobs and 200 compute -> draw rounds pass
from a fresh boot. The wait cost up to 300 us per back-to-back job
(about 3000 small jobs per second). Since patch 0010 (2026-12-04) compute
sets its event-control count as macOS does and needs no wait: 2,000
compute-only jobs take about 0.45 s, including process start.

**Measured 2026-12-02: compute performance, and why it is low.** Test
modes of `g15-compute` (all results checked against the CPU):

- Matrix multiply, N x N floats: 21 GFLOPS naive; best 105 GFLOPS at
  N = 2048 with 64 x 64 output tiles, 4 x 4 per invocation and 16 KiB of
  threadgroup memory.
- Pure FMA throughput: about 350 GFLOPS with a simple loop, up to about
  2100 GFLOPS (roughly 60 % of the M3's ~3.4 TFLOPS at 1338 MHz) with the
  loop unrolled, when the clock happens to be high.

`bench N V R` puts its R runs into one GPU job (one `glFinish`), so the job
lasts R times the per-run time. At N = 2048 and the lowest clock that is
0.3 to 0.8 s per run; 10 runs (3 to 8 s) tripped the former 5 s watchdog and
stopped the GPU (2026-12-04, not a hang: with 30 s all variants pass). A
result of 105 versus 58 GFLOPS for the same variant is the clock state, not
a code change. Rerun 2026-12-04 at state 1, N = 2048, 10 runs: variants 0-4
give 21.0, 26.6, 30.7, 27.5 and 57.9 GFLOPS, `alu` 190, `alu2` 601.

Two causes, each worth a factor of about 3 to 4:

1. **Compiler loop code.** The same arithmetic gives 237 GFLOPS with one
   block of 8 FMAs per loop iteration and 1756 with eight blocks
   (`AGX_APPLE9_ASM` shows why): every iteration reloads a uniform used in
   the loop from memory and waits for it, does 9 register copies at the
   loop boundary and about 7 loop-control instructions. Loop-invariant
   load hoisting and copy coalescing in the Apple9 compiler are the fixes
   (Mesa only, testable without a reboot).
   **Fixed 2026-12-04 (mesa-0013):** `nir_opt_licm` hoists the uniform,
   and the register allocator lets FMA/FADD/FMUL/IADD reuse a dying
   source's register (Apple9 otherwise frees sources only after an
   instruction), so loop-carried values stay in place and the 9 copies are
   gone: 15 instead of about 25 instructions per iteration. Best of 4 at
   equal clock: 8-FMA loop 5.99 -> 2.90 ms (about 700 -> 1450 GFLOPS);
   2048 matmul with 64 x 64 tiles 164 -> 137 ms (105 -> 125 GFLOPS); naive
   1024 matmul 52.7 -> 34.9 ms; memory-bound variant 1 unchanged. piglit
   glsl-1.10/1.20 unchanged. Left: loop control (about 6 instructions per
   iteration) and memory access in the matmul kernels.
2. **The GPU clock stays at its lowest state.** The firmware's perf state
   (`pstate_actual/tgt/cur` in debugfs `asahi/g15_accounting`, sampled
   every 20 ms) stays at state 1, 338 MHz, under full compute load and
   under full render load alike, with only brief jumps (to 3, 4, 7 or 8).
   The state indexes distinct voltage levels: 1 = 338 MHz, 8 = 1338 MHz.
   Identical jobs take either 34.8 ms (state 1) or 10.1 ms (near the top),
   nothing between; a single workgroup slows by the same factor, so it is
   the clock, not the core count. Not thermal: the SMC heatpipe power
   reads about 2 W under load. This also slows the desktop.

   Tried without effect (kernel parameter `g15_perf_boost`, off by
   default, not in the patches): writing the ADT boost words into q4 after
   init (+0x98 min util 90, +0x9c CE step 50, +0xa4 valid 1), and in
   addition +0x90 performance target 800. The firmware accepts them and
   everything keeps working, but the target stays at 1. These words match
   macOS at init (zero); whether macOS changes them at runtime is not
   known. That the firmware raises its target briefly when the GPU is
   nearly idle but not under load suggests it does not count our work as
   utilisation (counters not set up, a power model that believes it is at
   its limit, or a runtime message macOS sends and Linux does not).

   **Fixed 2026-12-05 (kernel 0012): the GPU reaches its top state.** The
   firmware's clock check (gated by q4 +0x7d0, "UT engagement") measures
   the GPU clock and only raises its cap while the measured clock reaches
   the table value. On Linux the measured clock is a constant 0.74x of
   nominal, so the cap froze at the state active when the load began.
   0012 turns the check off (macOS leaves it on): pstate 8 under load, a
   2048 matmul 331 -> 84 ms, idle draw unchanged at 3.4 W.
   `asahi.g15_ut_engagement=1` restores the old behaviour.

   **Left: the hardware skips about a quarter of the cycles.** The clock
   generator's pass mask stays at 0xeee (9 of 12 cycles); macOS measures
   the full clock with the same iBoot and firmware. Hypervisor traces show
   macOS passing through the same state for milliseconds after each GPU
   power-on, and Linux stuck in it at OPP 1. The word that would release
   it (0x290e1c800) belongs to the power-management (PMP) firmware, and
   CPU writes to it froze the laptop; the PMP's own GPU vote did not
   release it either.

   **Fixed 2026-12-14 (kernel 0025): the PMGR power domain `pms_c1ppt`.**
   macOS forces three PMGR domains on at boot that Linux turned off as
   unused: `dwi`, `pms_c1ppt` and `soc_rc`. Switching them on one at a
   time under load: `dwi` changed nothing; `pms_c1ppt` lifted the skip at
   once, without a clock change (993 -> 1338 MHz at pstate 8, skip ratio
   0.328 -> 0, ALU test job 85 -> 63 ms); switching it off brought the
   skip back. 0025 marks it `apple,always-on` in the device tree. After a
   boot with no register writes: 1338 MHz, matmul with the matrix
   instruction 2167 -> 2712 GFLOPS (bench v14, N=2048). With the full
   clock the firmware's clock check passes, so 0026 turns UT engagement
   back on by default (macOS's value): top state within ~40 ms of a load,
   same 63 ms ALU test job as with it off. The clock-generator
   status words (0x290e1c800 and the others) keep their values; they were
   status, not the cause.

   **Found 2026-12-15: a second limiter, "SE" (ADT `apple,se-*`).** It
   looks at the GPU's idle gaps and lowers the clock when there are many
   of them: HwDataA +0x10ec counts them, at 600 (`se-engagement-criteria`)
   the output at +0x1170 falls from 800 to 100, +0x50 reads 14, and the GPU
   goes from state 8 to state 1 while the perf controller still asks for
   state 8 (+0x81c) at 97-100 % utilisation (+0x7e8). llama.cpp on rusticl
   left one gap per token and hit it after about 600 tokens. Raising the
   criteria kept state 8 (1500 tokens: 33 -> 36 t/s); closing the gaps is
   better (44 t/s) and needs no kernel change: mesa-0060. That the values
   are gap lengths in microseconds is inferred from how they behave. A
   load without gaps holds state 8 and 89 GB/s for 72 s.

   Caution for anyone probing further: reading the
   GPU's MMIO (0x290xxxxxx) while the GPU is idle can hang the SoC.

**Pieces to add.**

| Piece | Where | Needs |
|---|---|---|
| (**done**, 0008, mesa-0008, mesa-0014) Compute and graphics in one device mode; compute in GL contexts as separate submissions ordered by sync objects (the kernel refuses compute and render in one submission until the G15 Barrier command is understood) | Mesa | tests on the laptop |
| (**partly done**, mesa-0009, mesa-0012: grids, workgroups up to 1024, buffers, 32 KiB threadgroup memory, atomics; textures and samplers left) The compute gate widened step by step to the M4 ABI: grid and workgroup sizes, more buffers, threadgroup memory, atomics, spills, indirect dispatch, textures and samplers, each step checked against the CPU | Mesa | tests on the laptop |
| (**done**, mesa-0010, mesa-0011: spills up to 32 KiB per thread, on by default) Memory for spills and atomics: G15 refuses helper programs (`helper.*` is ENODEV), while the M4 launch declares spill and atomic sizes in its launch record; find out which form G15 takes | kernel, Mesa | tests, maybe a macOS capture |
| The fixed compute register set, for example `0x12091 = 0x1c` ("likely a resource/uniform limit"), checked against macOS jobs with more resources and threadgroup memory | kernel | macOS capture |
| Recovery from compute jobs that the firmware never times out; today an endless compute shader needs a reboot | kernel | macOS capture of a long-running compute job and of what macOS does when its watchdog fires |
| (**partly done**, mesa-0016: GL timer queries from CPU timestamps; firmware timestamps not yet) Timestamps (`ts.*` is ENODEV), for GL timer queries and Vulkan timestamps | kernel, Mesa | macOS capture |
| OpenCL: rusticl on the Gallium driver | Mesa | tests on the laptop |
| Vulkan: Honeykrisp ported to Apple9, shared with the M4 | Mesa | port |

llama.cpp, for example, needs the first five rows and then one of the two
APIs: its Vulkan backend is the usual one on Linux GPUs; its OpenCL backend
is tuned for Qualcomm Adreno GPUs.

**Feasibility.** Possible: the compiler and the launch ABI exist and run on
the M4, and the G15 kernel already executes compute jobs. The risks are the
hang recovery, which needs captures, and the size of the Vulkan port.

## 6. Boot setup and machine-specific values

Patch 0001 exists because `g15_j613_overlay.h` holds the GPU memory regions
of one 24 GB J613. m1n1 already reads these regions from Apple's device tree
and writes them to `/reserved-memory/uat-handoff`, `uat-pagetables` and
`uat-ttbs` (`dt_set_gpu` in m1n1's `src/kboot_gpu.c`), for the M1 and M2
chips; for the T8122 it stops with "unsupported chip". The pieces:

- a GPU node and the three reserved-memory nodes in the T8122 device tree;
- T8122 support in `dt_set_gpu`, including the power tables; upstream's
  spec reports that a generator from the device tree's performance states,
  leakage fuses and a few T8122 constants reproduced every power word of a
  macOS capture (`docs/g15-spec/20-firmware-and-submission.md`, "Power and
  clock data").

[hw-macos-adt.md](hw-macos-adt.md) is the reference for this work: on this
16 GB J613 the `uat` regions that iBoot hands macOS match patch 0001's
addresses, so m1n1's output can be checked against them. Apple's device tree
also carries `gpu-region-base` and `gfx-data-base`, which patch 0001 does
not set; find out whether the T8122 path needs them.

**Done 2026-12-02 (memory regions):** `patches/m1n1-0001-t8122-gpu-regions.patch`
makes m1n1 copy the regions from `/arm-io/sgx` into `/chosen`
(`asahi,gpu-uat-handoff`, `-shared-l2`, `-pagetables`, `-ttbs`, plus
`asahi,gpu-gfx-data`), and patch 0007 puts them into the overlay. On this
16 GB J613 all four match the macOS values above, and `dmesg` reports
`g15_dt_overlay: GPU memory regions from the boot loader`. `gpu-region` is
the region the overlay calls `uat-ttbs`, so nothing was missing; `gfx-data`
is not used; its value under Linux (0x100_0188_0000 + 0xb_0000) differs
from the one read under macOS (0x100_0166_0000 + 0xf_0000), so iBoot places
it per boot or per OS. Patch 0001's values stay as the fallback for an older m1n1.

**Power tables: blocked on missing data (2026-12-02).** The kernel already
generates HwDataA/HwDataB's power words from device-tree inputs and checks
them against the native capture (`generated HwDataA matches R45
reference`, `PwrConfig PASS (14 OPPs, leak 1296/47 …)`). Those inputs are
fixed values for this one machine in the runtime overlay: the 14
operating points (`opp-hz`, `opp-microvolt`, `opp-microwatt`) and
`apple,core-leak-coef` / `apple,sram-leak-coef`. For M1 and M2, m1n1's
`calc_power_*` fills them from the live ADT: frequencies and voltages from
the performance states, max power and leakage from per-chip leakage fuses
and chip constants (`s_core`, `k_core`, `dk_core`, `s_sram`, `k_sram`,
`imax`, fuse addresses and bit fields) taken from macOS's GPU driver. For
the T8122 these are not in m1n1, m3_gpu, the kernel or the spec (the spec
only reports that such a generator reproduced a native capture).

- Missing: the T8122 fuse addresses and bit fields, and the constants.
- Source: static analysis of macOS's AGX kext for G15 (in the kernel
  collection), the way the M1/M2 values were found; no tracing needed.
  The operating points alone are readable with `ioreg -p IODeviceTree -lw0
  -n sgx`.
- Check: m1n1 reads the fuses and computes the tables; they must reproduce
  `leak 1296/47` and the 14 `opp-microwatt` values of this machine exactly.
- No partial step: live voltages from the ADT combined with this machine's
  fixed max-power and leakage values would be inconsistent on another chip,
  worse than today's consistent fixed set. The driver refuses other
  machines anyway, so this only pays off together with support for them.

Then one kernel works on 8, 16 and 24 GB machines, and the runtime overlay
loses its hard-coded addresses. The other built-in values (render profile,
firmware tables, init data) belong to the 14.7 GPU firmware of the Asahi
installer's stub, which stays the same on this machine; other firmware
versions would need tables per version, as the M1/M2 driver has.

## 7. Hangs, robustness and suspend

- **GPU memory leak per client (fixed 2026-12-04, kernel 0011).** Every
  process that rendered on G15 left about 4.5 MB pinned until reboot; the
  3,550 GL processes of a piglit run pinned about 14 GB and froze a 16 GB
  laptop. Cause: the tiling engine still writes into an exited client's TVB
  (eGartRange-1 window) after its last completion and exit ContextOp, so
  freeing it at once faulted the GPU; macOS unmaps those pages 1.1-2.7 s
  after the exit. 0011 frees the render UMA at teardown and the
  eGartRange-1 windows 1.1 s later (`g15_reap_min_age_ms`); since 0016 an
  exited client's render page pool waits the same time. 400 clients and
  3,580 piglit tests: no fault, about 0.4 MB per client left. Two earlier
  attempts that freed the windows at once fail-stopped the GPU after about
  1,000 and 1,660 processes (`MMU: G15 q22 drain timed out`); their diffs
  are kept outside the repository.
- **Hangs the firmware does not report** (endless shaders, some render
  hangs): the watchdog stops the GPU after 30 s (`g15_job_timeout_ms`,
  set by `files/g15-load`; 5 s until 2026-12-04), and the laptop needs a
  reboot. macOS recovers; upstream suspects the firmware's context-switch
  and kill limits (`docs/g15-spec/70-known-limits.md`, section 3). Piece: a
  macOS capture of such a hang and of what macOS does, then the same in the
  kernel. The compute work in section 5 depends on it.
- **Robust buffer access**, instead of `ASAHI_G15_FAKE_ROBUSTNESS`:
  bounds-checked buffer and vertex accesses in the Apple9 path, and a real
  reset status once hangs recover. Gravity Mesa advertises robustness on the
  M4 only as a "bring-up stub" (`agx_pipe.c`), so this is new work for both
  chips; Mesa's common `nir_lower_robust_access` pass is the starting point.
- **GPU suspend**: the driver keeps the GPU's power domain on through system
  sleep (`g15_dt_overlay.c` marks the GPU as a wakeup device, so the `gfx`
  domain stays on), because it cannot stop and restart the firmware.
  Suspend and resume themselves work (s2idle). Measured 2026-12-11 on
  battery (battery energy before and after each sleep): 1.42 W over
  1 h 49 min with the GPU driver loaded and the `gfx` domain on, 1.58 W
  over 3 h 45 min after a boot without the GPU driver, with `gfx` off. So
  the powered GPU costs nothing measurable in sleep; its firmware powers the
  cores down itself. The ~1.5 W are the platform's s2idle (macOS sleeps at a
  small fraction of that). During that sleep all cores also left their
  deepest idle state about 3.6 times per second, as often as the AOP
  mailbox interrupted (the light sensor is set to report every 200 ms and
  has no suspend handling, but unbinding it did not stop the messages).
  Piece, low priority after this measurement: the
  firmware's power-off and resume sequence from a macOS capture.

## 8. The pieces in order

Rows 1 to 7 remove most workarounds in this repository and need little or no
reverse engineering. Rows 8 to 11 are the compute path; they can start in
parallel, and row 9 has to come before an OpenCL or Vulkan stack is usable
day to day. Sizes are rough judgements, not time estimates.

| # | Piece | Where | Removes | Needs | Size |
|---|---|---|---|---|---|
| 1 | Offer KWin only the buffer layouts G15 renders (**done**, mesa-0002) | Mesa | `KWIN_DRM_USE_MODIFIERS=0` | tests | S |
| 2 | Flat varyings and draw-parameter tables tested, then on by default (**done**, piglit) | Mesa | two browser switches | tests | S |
| 3 | The EINVAL for thin targets (**done**, mesa-0003) | Mesa | `ASAHI_G15_MIN_DIM` | tests | S |
| 4 | R8, RG8, A8 and RGB10A2 render targets (**done**, mesa-0004, 10-bit desktop included) | Mesa | `ASAHI_G15_PROMOTE`, patch 0004, the 8-bit settings | tests | M |
| 5 | Small (**done**, patch 0006, mesa-0005) and stencil-only (**done**, mesa-0006) depth/stencil targets | kernel, Mesa | skipped draws into small or stencil-only targets (plasmashell's 417x60 OSD, section 3; Chrome's canvas clips) | tests or a macOS capture | M |
| 6 | GPU memory regions from Apple's device tree (**done**, m1n1-0001, patch 0007); power tables **blocked** on the T8122 fuse addresses and constants (section 6) | m1n1, device tree, overlay | kernel 0001's addresses (kept as fallback) | tests; for the power tables, static analysis of macOS's AGX kext | M |
| 7 | Tile-buffer state from the command: RGBA16F, several targets (**done**: kernel 0018, blocks per tile from the sample size, checked against macOS trace run Q; mesa-0031, up to 8 targets / 32 bytes per pixel and RGBA16F by default, multi-target clears; Chrome runs without `--force-color-profile=srgb` since 2026-12-12) | kernel, Mesa | Chrome's colour-profile switch | macOS capture | M |
| 8 | Compute in GL contexts (**done**, 0008, mesa-0008, on by default since mesa-0014), spill memory (**done**, mesa-0010/0011), most of the M4 compute ABI (**done**, mesa-0009/0012); textures in compute, compute registers | Mesa, kernel | no GPU compute, glmark2's terrain scene refused | tests, port | L |
| 9 | Recovery from hangs the firmware does not report | kernel | the reboot after a hang | macOS capture | L |
| 10 | OpenCL (rusticl): **runs**; llama.cpp's OpenCL backend runs models on the GPU (patch in `tests/opencl/llama.cpp`: Qwen2.5-0.5B Q4_0 918 t/s prompt, 48 t/s generation vs CPU 446/21.6; 1.5B Q4_K_M 313 t/s prompt vs CPU 102, 18 t/s generation vs CPU 24.8) (mesa-0043 queue priority, mesa-0044 gate, `__local` memory, write tracking; OpenCL 3.1, `tests/opencl/cltest.c` passes). OpenCL-CTS after mesa-0055 (narrow `__local` accesses, wide vectors, narrow integer compares, half rounding modes, subgroup shuffles): basic 74 pass / 0 fail / 0 crash (38 skip: images, fp64, optional), buffers 104/104, events 30/30, half 13/13, select 22/22, relationals 17/17, compiler 75/75, api 131 pass, subgroups 12 of 12 run (6 skip). Open: `__local` atomics (shared atomic encoding unknown; atomics and non-uniform atomics tests),  fast subgroup shuffles (now unrolled 32-lane loops; reductions are native since mesa-0059), half `sign(-0)`,  image support, the 32 KiB `__local` reservation (occupancy), a matrix extension for the simdgroup MAC | Mesa | no OpenCL | tests | M |
| 11 | Vulkan (Honeykrisp on Apple9) | Mesa | no Vulkan, so no llama.cpp on the GPU | port | L |
| 12 | MSAA (**done**: colour 0019, mesa-0032; depth/stencil 0021, mesa-0034; on by default mesa-0037; multisample disable mesa-0038; 4x RGBA32F 0022, mesa-0039; alpha-to-one mesa-0040; alpha-to-coverage mesa-0041) | kernel, Mesa | `ASAHI_G15_FAKE_MSAA` | macOS capture | L |
| 13 | Timestamps: GL timer queries (**done**, mesa-0016, from CPU timestamps); firmware timestamps | kernel, Mesa | no timer queries | macOS capture | M |
| 14 | Robust buffer access and reset status | Mesa, kernel | `ASAHI_G15_FAKE_ROBUSTNESS` | new work, after row 9 | M |
| 15 | ~~Wait for the firmware instead of 300 µs~~ (**done**, patch 0010: event-control counts, no wait); ~~the per-render fixed-section clear~~ (**done**, patch 0013, glmark2 +63 %); ~~more than one compute job in flight~~ (**done**, patch 0015, small compute job 2.5x faster); ~~more than one render in flight~~ (**done**, patch 0016, glmark2 about 2x); ~~dependent compute dispatches one job each~~ (**done**, mesa-0015, 9x); the firmware's ~160 µs pickup and ~70 µs completion remain | kernel | idle GPU time between renders | research, macOS capture | M-L |
| 16 | GPU suspend (measured: the powered GPU adds nothing to the ~1.5 W sleep drain, section 7; low priority) | kernel | power drawn in system sleep | macOS capture | L |
| 17 | (**done**) GPU clock: ~~the firmware stays at its lowest perf state~~ (**done**, 0012, about 4x); ~~the hardware cycle skip (0.74x of nominal)~~ (**done**, 0025: PMGR domain `pms_c1ppt` kept on, 1.33x) (section 5). It slows GPU-bound work (compute, glmark2's heavy scenes, high resolutions) but explains little of glmark2's score at 800x600 (row 19) | kernel | none; a quarter of the GPU's speed | macOS traces, PMP firmware analysis | M |
| 18 | Compiler loop code: ~~loop-invariant loads, copies at loop boundaries~~ (**done**, mesa-0013); ~~shared loads serialized on their index register~~ (**done**, mesa-0017, 268 → 289 GFLOPS); ~~shared loads on one completion slot~~ (**done**, mesa-0018, → 371 GFLOPS); ~~scalar shared loads~~ (**done**, vec2/vec4, mesa-0019, → 532 GFLOPS); ~~occupancy via a register count in the launch~~ (macOS has none either, trace run Q); ~~constant address arithmetic~~ (**done**, shared-load offsets, mesa-0020); ~~loop unrolling~~ (**done**, mesa-0021, → 680 GFLOPS); ~~the extra wait copies~~ (not the cost: Apple's wait instruction is no faster; the cost was exposed load latency, **done** with an early-load schedule, mesa-0022, → 802 GFLOPS); ~~shared-load results only in r0-r63~~ (**done**, mesa-0023, 8x8 per thread 888 → 925 GFLOPS); more than 96 registers per thread (not possible: r96+ times out in firmware); ~~tile-fill address arithmetic~~ (partly **done**, word indices, mesa-0024, → 964 GFLOPS; ~~store offset field~~ **done**, 13 bits at bit 77, mesa-0025, → 968 GFLOPS); ~~loop-end copies~~ **done**, mesa-0026/0027 (constants per block, evictions in use range, accumulator chains kept in place; loop end 45 → 4 instructions; 13-bit load offsets; → 991 GFLOPS); ~~tile-fill address arithmetic~~ **done**, strength-reduction pass, mesa-0028, → 1030 GFLOPS; ~~matrix multiply-add instruction~~ **done**, `GL_MESA_simdgroup_matrix`, mesa-0029, → 1954 GFLOPS; ~~scalar shared-memory tile fill~~ **done**, vec4 shared stores and canonical shared addresses, mesa-0030, shared-tiled multiply-add 914 → 1870 GFLOPS; ~~loads held behind each matrix multiply-add~~ **done**, scheduling, mesa-0042, → 2167 GFLOPS | Mesa | unrolled shaders | tests on the laptop | M |
| 19 | Per-frame floor: ~0.27 ms of every glmark2 frame at 800x600 does not scale with GPU work (section 1, 2026-12-12). Measured (step 1): KWin adds 0.02-0.09 ms; CPU waste removed (**done**, 0020 profile cache, mesa-0033 getenv once) without changing the frame time, so the rest is the firmware round trip per render. Still open: measure where it goes now (`g15_job_timing` with 0016's two renders in flight; Mesa flush to ioctl, kernel, firmware pickup, completion to fence, Wayland/KWin), and get the native macOS figure for the same kind of frame (back-to-back small render passes in Metal) as the target. Then candidates: TA of the next pass while the previous 3D runs on one queue pair (run P: macOS does this), two queue pairs per client as macOS alternates (run O), more renders in flight, and shorter pickup/completion paths | kernel, Mesa | none; the main limit of glmark2-style workloads (many small frames) | tests on the laptop, native macOS reference, existing runs O/P | M-L |

GL 3.x and 4.x, which Ghostty and other apps need, follow from rows 8, 12
and 13 plus geometry and tessellation shaders, which Asahi's Mesa runs as
compute.

Upstream captured macOS under the m1n1 hypervisor on a J613 for its own
work, so the "macOS capture" rows have a known method. The first steps need
none: the wait is measured (section 1), the plasmashell refusal is traced
(section 3), and rows 1 to 5 are done; Chrome draws page content and
canvases on the GPU again.

Outside the GPU, the same browsing session found a video-decoder problem:
seeking on arte.tv failed, with `avd … Frame processing timed out` and
`H0 00 error` in the kernel log and `vaBeginPicture failed` in Chrome's
log. Traced 2026-12-02: not H.264 and not the seek. On a seek ARTE's
player switches from H.264 to its 1080p HEVC stream, and every HEVC frame
timed out because libva-v4l2-request set the slice's `bit_size` to the
payload only, while the AVD driver reads it as the whole slice (header
included) and so got each slice cut short by its header length. GStreamer's
`v4l2slh265dec` decoded the same stream, which placed the bug in
libva-v4l2-request. Fixed in
`patches/libva-v4l2-request-0001-apple-avd-chrome.patch`: all 1002 frames
of a 40 s ARTE HEVC clip now match `v4l2slh265dec`, and Chrome plays HEVC
with seeks and an H.264 to HEVC switch without errors.

## 9. The display path

Without the Apple display driver (step 12), the panel is the boot
framebuffer, simpledrm, which cannot import GPU buffers, so KWin copies
every frame through the CPU: 2560 x 1664 x 4 bytes, 17 MB per frame, about
1 GB/s at 60 Hz. The CPU maps GPU buffers write-combined unless a buffer is
created otherwise (`docs/g15-spec/10-memory-map.md`, "Other memory facts").
If KWin's copy reads through such a mapping, it is slow: on an M1 under
Linux, allbilly/ane read 332.66 MB through a write-combined mapping in
379.37 ms, and at that rate one frame takes about 19 ms, longer than a 60 Hz
frame. This repository's numbers fit: `es2gears_wayland` runs at about
50 FPS on simpledrm and at 60 FPS on the Apple display driver. The M3's
read rate has not been measured.

The fix is the Apple display driver path, which scans out the GPU's linear
BGRA8 buffer without a copy. Its session runs on the CPU renderer by default
because a black GPU desktop there cannot be left; pieces 1 and 4 of
section 8 remove the two known causes (compressed layouts and 10-bit
targets), after which the GPU can be the default. Its other limits (replug,
plug orientation, HBR2 only, in the README) are display-driver work outside
this document.

## 10. The Neural Engine

### What m3_gpu does with it

m3_gpu does not use the ANE. It touches it in two places.

- **The GPU firmware maps an ANE doorbell.** Entry 25 of the firmware's
  I/O-mapping table is `ANE0Doorbell` at physical address `0x3_1145_c000`,
  16 KiB long (`J615_G15_IO_MAPPINGS` in
  `drivers/gpu/drm/asahi/hw/t8122.rs`, which the driver uses for
  `apple,agx-t8122`). Upstream reconstructed the table from Apple's AGX
  driver and the J615 device tree; the J613 has the same SoC. The name says
  the GPU firmware can signal the ANE directly; what macOS uses that for is
  unknown.
- **The ANE's power domain is off under Linux.** Nothing claims `ane_sys`,
  so the doorbell the GPU firmware maps is unpowered. Upstream suspected
  accesses to it behind firmware SErrors in long full-screen runs and added
  two experiments, both off by default: `keep_ane=1` holds `ane_sys` on
  (`g15_dt_overlay`), and `g15_omit_ane_doorbell=1` leaves the mapping out.
  The spec now attributes the SError under sustained load to an RGX counter
  read after power-down (HwDataB +0xa74), with the faulting address in the
  GPU's register block.

### What the ANE could take over on this laptop

The ANE runs fixed graphs of tensor operations, compiled ahead of time on
macOS. It has no rasterizer, texture sampler or blending, so it cannot take
over compositing, browser rendering or any piece above. It can take
machine-learning work, which today runs on the CPU only, because the G15
driver has no compute path yet (section 5):

| Work | Today | With an ANE driver, and compute in the G15 driver |
|---|---|---|
| Local LLM prefill | CPU | ANE, in fixed blocks of 64 to 128 tokens |
| Local LLM decode | CPU | GPU through Vulkan or OpenCL, or the ANE checking the draft tokens of speculative decoding |
| Speech to text (Whisper) | CPU | Unproven: in allbilly/ane's design on an M1, the ANE path took 723 ms against 307 ms on the CPU under Linux (379 ms of it reading results through a write-combined mapping) and 484 ms against 369 ms under macOS |
| Camera effects (background blur, framing) | not available | ANE, in a pipeline from the camera through the ANE to a virtual camera (v4l2loopback); the camera needs this repository's patch 0002 |

Linux has no ANE driver for M3 yet. The driver work is planned in
[m3-npu-research](https://github.com/Vorsokratiker/m3-npu-research), and its
plan takes the compute pieces of section 5 as a track of its own.

### What m3_gpu gives the ANE work

- The doorbell address narrows where the ANE's registers sit on T8122; the
  full ranges come from the `ane` node of Apple's device tree.
- `g15_dt_overlay.c` (GPL-2.0-only OR MIT) adds device-tree nodes at run
  time after checking the machine and firmware: a template for the ANE's
  runtime device-tree module.
- Rules for J613 hardware: the `/soc` bus is non-posted, so every
  hand-mapped register range needs `ioremap_np`, because posted writes to
  the power manager or the fabric reset the SoC. Reading the GPU's status
  page while the GPU is idle resets the SoC too, so a probe reads registers
  only with their power domain on.
- Whether the GPU firmware uses the ANE doorbell decides how the two
  drivers share `ane_sys`; once that is known, the dependency belongs in the
  device tree.
- Hard-coded physical addresses break on other RAM sizes (patch 0001), so
  the ANE module should read its resources from the running device tree.
- Upstream captured macOS under the m1n1 hypervisor on a J613 (the GPU on
  the 14.7 firmware, the display with macOS 14.8.9), so that route works on
  this machine if reading Apple's files falls short.
