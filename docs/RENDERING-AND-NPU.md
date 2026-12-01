# Rendering limits and the Neural Engine on the M3 Air

This is an analysis of [vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu)
at `232d2d8`, the revision this repository is tested with. It covers where
the G15 driver loses rendering speed or features on this Fedora/KDE setup,
which workaround in this repository each gap causes, and what the Neural
Engine (ANE) could take over. It comes from reading upstream's kernel patch,
Mesa patch and spec on 2026-12-01; nothing was run on the laptop for it.
Measured numbers come from upstream and from this repository's
[README](../README.md), and estimates say so.

Paths in `code` are files in
[m3_gpu at 232d2d8](https://github.com/vartia-ai/m3_gpu/tree/232d2d8eb645ee19ac0d25ec381c015440151def);
function and parameter names are in `kernel/g15.patch` or
`mesa/g15-render.patch`.

## Summary

- **The driver's largest structural cost is in job submission.** The GPU
  runs one job at a time for the whole device, and each render waits until
  300 µs after the previous render finished. A frame with one render pass
  does not notice; a browser or KWin effect with many passes per frame pays
  the wait for each pass. What it costs on this desktop is not measured yet,
  but the driver already counts it
  ([section 1](#1-one-job-at-a-time-and-the-wait-after-each-render)).
- **Three driver gaps cause most of the workarounds here:** colour formats
  other than RGBA8/BGRA8 (patch 0004, `allow_rgb10_configs=false`,
  `ASAHI_G15_PROMOTE`, Chrome's `--force-color-profile=srgb`), small depth
  and stencil targets (probably plasmashell), and MSAA
  (`ASAHI_G15_FAKE_MSAA`).
- **Stencil works upstream, with size limits.** At `232d2d8` the kernel and
  Mesa store, load and test stencil by default. Mesa skips draws into
  framebuffers whose depth-stencil attachment is smaller than 64x64 or has
  no depth part, and stores stencil only from 128x128 up. The reason this
  repository gives for keeping plasmashell on the CPU needs a re-check
  against these limits
  ([section 3](#3-small-depth-and-stencil-targets-plasmashell)).
- **Without the Apple display driver, KWin copies every 17 MB frame through
  the CPU**, which fits this repository's 50 FPS on simpledrm against 60 FPS
  on the Apple display driver ([section 4](#4-the-display-path)).
- **The ANE cannot take over rendering.** m3_gpu also gives the GPU no
  compute path for machine learning (GL contexts refuse compute; no Vulkan,
  no OpenCL), so machine-learning work on this laptop runs on the CPU until
  the ANE has a driver ([section 6](#6-the-neural-engine)).
- **m3_gpu helps the ANE work anyway:** its GPU firmware tables hold the only
  T8122 ANE register address I found in public sources, and its runtime
  device-tree module and its rules for J613 hardware carry over.

## The limits at a glance

| Limit | At `232d2d8` | Source |
|---|---|---|
| Jobs in flight | One for the whole device: one compute job, or one vertex-plus-fragment pair | `docs/g15-spec/20-firmware-and-submission.md`, "One job at a time" |
| Wait after each render | The next render starts no earlier than 300 µs after the previous render finished; the driver sleeps, then spins the last 50 µs | `g15_reseed_min_age_us`, `g15_retire_spin_us` |
| Colour targets | One target, RGBA8 or BGRA8 (or their X variants), linear or GPU-tiled, uncompressed, one sample | `agx_g15_render_target_supported` |
| Depth-stencil attachment | Needs a depth part (Z32F or Z16), GPU tiling, no compression, one level, the colour target's size, at least 64x64 (Z16: at least 128 wide); otherwise Mesa skips every draw into that framebuffer | same function; `g15_check_depth` in the kernel |
| Stencil | Stored and loaded when both sides are at least 128; smaller targets keep stencil in tile memory for one render only | `agx_g15_stencil_storable`, `g15_check_stencil`, `g15_render_stencil` (default 1) |
| MSAA, compression | None | `docs/g15-spec/70-known-limits.md` |
| API level | Desktop GL 2.1, GLES 3.0 | same |
| Compute | Refused in GL contexts; a separate compute mode accepts one 1x1x1 dispatch with one storage buffer; Mesa is built without Vulkan and OpenCL | `agx_launch_grid`; `docs/g15-spec/50-shaders.md`, section 5; `mesa/build.sh` |
| Scanout | LINEAR buffers only, no async page flip | `docs/g15-spec/60-display.md` |
| Hangs the firmware does not report | After 5 s the driver stops the GPU for the rest of the boot | `g15_job_timeout_ms=5000` in `kernel/g15-load` |
| System sleep | The GPU's power domain stays on through suspend, because the driver has no suspend support | header comment of `g15_dt_overlay.c` |

Upstream's spec lags its code in two places: it says the tiler buffer has
11 blocks (the code installs 40, `g15_tvb_blocks_native40=1`) and that the
render path refuses stencil (`g15_render_stencil=1` accepts it). Where the
spec and a module parameter's default disagree, the default is what runs.

## 1. One job at a time, and the wait after each render

**What happens.** The G15 firmware runs one job for the whole device.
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

**Measure it** with the driver's counters. This needs no module option and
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
renders live (`sudo g15top`). The load option `g15_job_timing=2` adds the
average time of each submission stage to the same file; it belongs on a
test boot, added to the `modprobe` line in `g15-load`.

**Improve it.** Lowering `g15_reseed_min_age_us` is not an option on a
daily system: retirement was seen to take up to 187 µs, upstream saw hangs
without the wait, and a hang needs a reboot. The fix is upstream research:
find a firmware word that marks the end of retirement and wait for it
instead of a fixed time (the diagnostics `g15_retire_trace` and
`g15_evctl_trace` log the candidates), and find out whether the firmware
takes more than one job in flight at all (the spec lists it as open; the
macOS captures showed one at a time). Until then, the lever is fewer render
passes per frame.

## 2. Colour formats

**What happens.** Mesa renders only into RGBA8 and BGRA8. The format
reaches the GPU only through the descriptors of Mesa's own tile programs,
the background load and the end-of-tile store; the kernel has no
render-target register (`docs/g15-spec/30-render.md`, section 5). The kernel
takes the utile and sample registers, which describe the tile buffer, from
its built-in profile and not from the command (same file, section 4).

**What each format would remove.**

| Format | Workaround it causes |
|---|---|
| RGB10A2 (10-bit) | patch 0004 (`appledrm.no_10bit_formats`) and `allow_rgb10_configs=false` in the session generator |
| R8, RG8, A8 | `ASAHI_G15_PROMOTE`, which stores these textures as RGBA8 and converts every CPU transfer |
| RGBA16F | Chrome's `--force-color-profile=srgb` |
| several of the above | upstream's `quickshell` wrapper, which runs Omarchy's Qt Quick shell on the CPU because of its render-target formats |

**Effort** (inference from the two facts above). R8, RG8 and RGB10A2 take at
most 4 bytes per pixel, like RGBA8, so they fit the tile-buffer size that
the fixed registers describe and may need only Mesa work: the format in the
end-of-tile program, then hardware tests. RGBA16F (8 bytes per pixel) and
more than one target change that size, so the kernel would have to take the
utile and sample registers from the command; a capture of such a render on
macOS would give the values.

## 3. Small depth and stencil targets (plasmashell)

**What the code does at `232d2d8`.**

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

**What this means here.** The commit that moved plasmashell to the CPU gives
"the G15 driver refuses depth/stencil targets with a separate stencil" as
the cause. A comment above the depth check still says that stencil tests are
refused, and the refusal trace prints `sep 1` for a separate stencil buffer,
but the check itself tests for neither. Pop-ups, OSDs and tooltips are small
windows: one side under 64 pixels is enough to get their depth target
refused, and then nothing of the window is drawn. Before relying on the
stencil explanation, start plasmashell once on the GPU with
`AGX_G15_TRACE_TARGET=1` and read the `G15 depth target refused:` lines;
each prints the attachment and framebuffer sizes (`... 300x50 fb 300x50 ...`).

Getting plasmashell back on the GPU pays twice: apps started from the panel
inherit its `QT_QUICK_BACKEND=software`, so every Qt Quick (Kirigami) app
started there, such as System Settings and Discover, renders on the CPU
today.

The README also gives missing stencil as the reason for Chrome's
`--disable-gpu-rasterization`. With stencil working, the deciding question
is whether Chrome's rasterizer attaches stencil without depth, which the
same trace shows.

**Improve it.** If the refused targets are small, upstream needs the layouts
for small depth and stencil buffers ("Smaller targets use another layout and
are refused", `docs/g15-spec/30-render.md`, section 6); a capture of a small
depth pass on macOS would show them. If they are not small, the trace line
names the failing condition, which is worth an upstream report.

## 4. The display path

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

The Apple display driver scans out the GPU's linear BGRA8 buffer without a
copy. Once the one-boot trial (`~/.config/g15-plasma-gpu-once`) has worked,
a permanent GPU session on the Apple display driver
(`~/.config/g15-plasma-gpu`) gives the most rendering headroom this
repository can offer without driver work. It keeps
`KWIN_DRM_USE_MODIFIERS=0` and 8-bit formats, because scanout is LINEAR
only and 10-bit targets are refused (section 2).

## 5. Other upstream gaps, by what they would unlock here

| Gap | Would unlock | State upstream |
|---|---|---|
| Compute in GL contexts, and more than a 1x1x1 dispatch | glmark2's terrain scene; geometry shaders, which Asahi's Mesa runs as compute (GL 3.2); GPU compute for machine learning; a base for Vulkan or OpenCL | The kernel runs Mesa's compute streams (`g15_ordinary_compute=1`); Mesa refuses compute in GL contexts (`agx_launch_grid`). Compute and render in one submission needs the G15 Barrier command, which is untested |
| MSAA | GL 3.0; anti-aliasing in Chrome instead of `ASAHI_G15_FAKE_MSAA` | Not implemented; the sample registers come from the built-in profile |
| Recovery from hangs the firmware does not report | No reboot after a hung shader | macOS recovers; upstream suspects the firmware's context-switch and kill limits, untested (`docs/g15-spec/70-known-limits.md`, section 3) |
| Fewer partial renders | Geometry-heavy scenes: the aquarium demo runs about one partial render per frame, a store and reload of the whole target | Upstream calls it "a known performance lever"; the tiler buffer is a fixed 40 blocks |
| GPU suspend | Less power drawn in system sleep | Not implemented; the GPU's power domain stays on |

## 6. The Neural Engine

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
over compositing, browser rendering or any gap above. It can take
machine-learning work, which on this laptop runs on the CPU only, because
the G15 GL path has no compute (section 5):

| Work | Today | With an ANE driver |
|---|---|---|
| Local LLM prefill | CPU | ANE, in fixed blocks of 64 to 128 tokens |
| Local LLM decode | CPU | CPU, or the ANE checking the draft tokens of speculative decoding; the GPU is no option without compute |
| Speech to text (Whisper) | CPU | Unproven: in allbilly/ane's design on an M1, the ANE path took 723 ms against 307 ms on the CPU under Linux (379 ms of it reading results through a write-combined mapping) and 484 ms against 369 ms under macOS |
| Camera effects (background blur, framing) | not available | ANE, in a pipeline from the camera through the ANE to a virtual camera (v4l2loopback); the camera needs this repository's patch 0002 |

Linux has no ANE driver for M3 yet. The driver work is planned in
[m3-npu-research](https://github.com/Vorsokratiker/m3-npu-research).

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
- An ANE driver that switches `ane_sys` changes what the GPU firmware's
  doorbell mapping points at, so the two drivers have to agree on that
  domain.
- Hard-coded physical addresses break on other RAM sizes (patch 0001 moves
  the GPU's regions 8 GB lower for 16 GB), so the ANE module should read its
  resources from the running device tree.
- Upstream captured macOS under the m1n1 hypervisor on a J613 (the GPU on
  the 14.7 firmware, the display with macOS 14.8.9), so that route works on
  this machine if reading Apple's files falls short.

## Next steps here

1. Measure the job rate and the time renders are held by the wait
   (section 1): idle desktop, YouTube in Firefox and in Chrome, and dragging
   a window with blur on.
2. Run plasmashell once on the GPU with `AGX_G15_TRACE_TARGET=1` and note
   the sizes of the refused targets (section 3).
3. Once the GPU session on the Apple display driver has proven stable, make
   it permanent (section 4).
4. Report the results of steps 1 and 2 upstream: colour formats (section 2)
   and small depth and stencil targets (section 3) would remove most of the
   workarounds here.
