# Fedora Asahi on the 16 GB MacBook Air M3: GPU, camera, video decoding, external display and browsers

> [!WARNING]
> **Experimental, tested on one laptop.** This runs an early research GPU
> driver. A GPU hang freezes the desktop until you reboot. Keep Fedora's own
> kernel as the default boot entry (the scripts never change it), and don't
> use this on a machine you can't afford to reinstall.

An independent hobby project, not affiliated with or endorsed by Apple Inc.

This repository adds what it takes to run the
[vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu) G15 GPU driver on a
**16 GB** MacBook Air 13" M3 (J613) under **Fedora Asahi Remix** with the
normal **KDE Plasma (KWin Wayland)** desktop. Upstream was built for the 24 GB
model on Arch Linux with Hyprland. It also gets the **camera** working (a
driver fix for a known Asahi bug), turns on **hardware video decoding**, and
ports upstream's optional **external display** (front USB-C port) to Fedora,
which also brings back the **screen brightness keys**. An experimental Mesa
patch lets **Firefox and Chrome render on the G15 GPU**.

What it adds on top of upstream:

The kernel is Linux **7.2.15**. The kernel fixes are commits on branch
`g15-j613-7.2.15` of [Vorsokratiker/linux](https://github.com/Vorsokratiker/linux/commits/g15-j613-7.2.15), the Mesa fixes on branch
`g15-j613` of [Vorsokratiker/mesa](https://github.com/Vorsokratiker/mesa/commits/g15-j613), one per fix, with
its number in the subject ("… (0006)", "… (mesa-0004)"); README steps 4 and 5
fetch them. The other changes are files in this repository.

| Change | Why |
|---|---|
| Kernel 0001 | The GPU's four reserved memory regions sit at the top of RAM. Upstream hard-codes the 24 GB addresses (`0x105_fff7_0000…`); on 16 GB they are 8 GB lower (`0x103_fff7_0000…`). With the upstream values, loading the driver reset the laptop. |
| Kernel 0002 | The camera was found but never delivered a picture ([AsahiLinux/linux#630](https://github.com/AsahiLinux/linux/issues/630)), on Fedora's kernel too. Two fixes from [omacom/linux-aurora](https://github.com/omacom/linux-aurora/pull/203): the M3's PMU address had an extra zero, and the device tree's temporal filter 1 yields no frames with firmware 14.7. |
| Kernel 0003 | The M3's USB-C PHY only has a known HBR2 DisplayPort setup, but the display driver offered HBR3. With an HBR3-capable hub the link failed ("only HBR2 link setup is known (asked 3)"). |
| Kernel 0004 | Adds `appledrm.no_10bit_formats`, which keeps the Apple display driver from offering 10-bit formats. No longer used since mesa-0004. |
| Kernel 0005 | Backport of upstream's "wifi: brcmfmac: cfg80211: Report port_authorized for 4-way HS offload" (Janne Grunau). Fedora's wpa_supplicant 2.12 dropped the revert that kept Apple's Broadcom Wi-Fi working, so without it every WPA2 connection times out after associating. The stock Asahi kernel 7.3.4 already has it. |
| Kernel 0006 | Lets the G15 driver take depth and stencil targets under one 16 KiB page per side (it refused depth under 64 px and stored stencil only from 128x128), together with mesa-0005. Qt Quick gives small windows such targets: plasmashell's 417x60 volume OSD stayed empty. Also accepts a 1x1 render with a depth buffer. |
| Kernel 0007 | The overlay module takes the GPU's memory regions from the boot loader (m1n1-0001) instead of the hard-coded ones, so one kernel fits every RAM size. Without them it keeps patch 0001's 16 GB values; `dmesg` says which it used. |
| Kernel 0008 | Puts compute's kernel objects (per-job buffers, the compute UMA pool and its page list) into heaps of their own, clear of the render path's fixed sections. Without it a render after a compute in the same process failed (EBUSY/ENOSPC). Needed by mesa-0008. |
| Kernel 0009 | Compute waits out the firmware's retire window (300 us after the previous job) before reusing an event-control state, as renders already did. Without it back-to-back compute hung the GPU after 25 to 216 jobs. Needed by mesa-0008. |
| Kernel 0010 | Sets each event-control state's count to its number of commands, as macOS does (1 for compute, 2 for a render's shared TA/3D state), and gives every count its own cache line. With that, renders and compute run back to back with no wait; the 300 us waits (`g15_reseed_min_age_us`, `g15_compute_reseed_min_age_us`) default to 0. glmark2 scores 1141 in a window on the GPU desktop. |
| Kernel 0011 | Frees an exited render client's memory instead of leaking ~4.6 MB per process; its TVB windows only after 1.1 s, as macOS does (the tiling engine still writes there right after exit) |
| Kernel 0012 | Turned the firmware's UT engagement (clock check) off by default, because it kept the GPU at its lowest clock state. Superseded by 0026. |
| Kernel 0013 | Clears a client's R9 fixed sections once instead of before every render (`g15_persist_fixed` 2 -> 1). The per-render clear zeroed ~7 MiB inside the device job slot, ~235 µs of a small render's ~650 µs. glmark2-es2-gbm 687 -> 1120; 0 errors in 70,458 jobs. `asahi.g15_persist_fixed=2` restores the old behaviour. |
| Kernel 0014 | Ordinary compute jobs no longer print ~21 kernel log lines each (renders printed none). A small compute job takes ~190-210 µs instead of ~240 µs (12 log lines in 6,000 jobs instead of ~126,000), and the kernel log keeps real errors instead of only the last ~100 jobs. mix 500 0.39 s, glmark2-es2-gbm 1167, 0 errors in 69k jobs. `asahi.g15_render_trace=1` prints them again. |
| Kernel 0015 | Lets up to 3 ordinary compute jobs of one client wait on the firmware ring behind the running one, as macOS does, instead of one GPU job at a time; fixes the UMA coherency epoch for a queued command (it repeated the running one's value and the firmware timed out). A small compute job takes ~80 µs instead of ~200 µs, `mix 500` 0.40 → 0.32 s; 277,000 jobs with four clients at once, 0 errors. Renders still run one at a time. `asahi.g15_inflight=1` restores the old behaviour; debugfs `asahi/g15_inflight` changes it at run time. |
| Kernel 0016 | Lets the next render of a queue start while the previous one still runs (up to 2 in flight), as macOS does on one TA/3D queue pair, with per-render copies of the queue state that was shared. Also keeps an exited client's render page pool for about a second: after overlapped renders the GPU writes the pool's last returned pages back only when the next client renders, and freeing it at exit killed the firmware. glmark2-es2-gbm ~1150 → 2508 with the desktop on the CPU, 2184 beside the GPU desktop (0015: 1121-1319); 25 overlapped program exits, 735,000 jobs, 0 errors. `asahi.g15_render_inflight=1` restores the old behaviour; debugfs `asahi/g15_render_inflight` changes it at run time. |
| Kernel 0017 | The GPU clock ioctl (`DRM_IOCTL_ASAHI_GET_TIME`) converted the CPU counter with the GPU's 24 MHz base clock, but the M3's counter runs at 1 GHz (`CNTFRQ_EL0`), so every timestamp was 41.67 times too large (94,643 s instead of 2,271 s). It now uses the counter's own frequency. The G15 timer queries of mesa-0016 don't need it. |
| Kernel 0018 | The tile-buffer size per tile (3D register `0x10051`) was fixed at the single-target value and the command's sample size was ignored, so renders with more than 8 bytes per pixel (three or more colour targets) would overrun their tile memory. It now follows the command, as ten macOS render captures show (4, 8 or 16 blocks for 8, 16 or 32 bytes per pixel). Today's single-target renders are unchanged. Mesa uses several targets by default since mesa-0031. |
| Kernel 0019 | 2x and 4x MSAA renders. The kernel took one sample in 32x32 utiles from its built-in profile; it now follows the command's sample count and utile (32x16 at 4x) as macOS render captures show: the utile configuration, the sample count next to the tile-buffer size, region, TPC and macrotile sizes counted in utiles, and the sample words of the 3D command; the pass's tile map and TPC grow with the utile. Single-sample renders get the same values as before. More than 32 bytes per pixel over all samples is refused. |
| Kernel 0020 | Each queue keeps its parsed render profile and reuses it while Mesa sends the same bytes, instead of parsing it and validating it four times per render. Kernel CPU time in glmark2's off-screen clear scene 5.65 → 4.72 s per 10 s; the frame time stays the same, because the CPU work already overlapped the wait for the GPU. `asahi.g15_profile_cache=0` restores the old behaviour. |
| Kernel 0021 | Depth and stencil buffers are bounds-checked by their sample count: a multisampled buffer keeps a pixel's samples together (256x256 Z32F is 1 MiB at 4x, as on macOS), and the old one-sample count let a too-small buffer through. With mesa-0034: 120 of 120 multisampled depth/stencil cases exact, glmark2 unchanged, no GPU errors. |
| Kernel 0022 | The tile-buffer limit is 32 KiB per utile, as the native captures show, instead of 32 bytes per pixel: 4x MSAA's 32x16 utiles take 16 bytes per sample (4x RGBA32F). |
| Kernel 0023 | Occlusion queries no longer fault the GPU: the query result base register (3D 0x15311) is taken from the command; the built-in profile had it at 0, so every draw counted by a query updated address 0 (ZLS fault, draw lost; piglit `occlusion-query-discard` crashed the GPU firmware and the desktop). Single queries count exactly; several queries per render or across renders still return 0 for some (4 piglit tests). |
| Kernel 0024 | Small non-square depth/stencil buffers are no longer rejected: the 0021 size check now follows Mesa's layout for images smaller than one tile, which uses less memory than whole pages. Before, a 4x MSAA 32x128 stencil buffer (16 KiB) was checked against 32 KiB, the submit failed, and Chrome's GPU process aborted (YouTube). |
| Kernel 0025 | Device tree: keeps the PMGR power domain `pms_c1ppt` on (`apple,always-on`), as macOS does. Linux turned it off after boot as unused, and with it off the GPU clock generator skipped one cycle in four at every clock state: the GPU ran at 0.74x of its nominal clock (993 instead of 1338 MHz at the top state). An ALU test job takes 63 ms instead of 85 ms; a 2048 matrix multiply with the matrix instruction runs at 2712 GFLOPS instead of 2167. Needs the device trees rebuilt and installed (step 12). |
| Kernel 0026 | Turns the firmware's UT engagement back on by default (macOS's value, reverting 0012's default). Its clock check passes now that the GPU runs at its full clock (0025): the GPU reaches its top state within about 40 ms of a load, and an ALU test job takes 63 ms with 1 as with 0. `asahi.g15_ut_engagement=0` still turns the check off. |
| Kernel 0027 | Parameter buffer slots are handed out in rotation. Before, a new program got the slot of the one that had just exited, and if other work had kept the GPU awake in between, its first render could fault; such a fault can crash the GPU firmware and with it the desktop. With rotation 80 of 80 programs in a row pass where every second one failed. |
| Kernel 0028 | The GPU driver waits up to 2 s for the PMP to be ready before it reports to it. Before, it could be too early, and the laptop came up without a GPU. |
| Kernel 0029 | New module `g15_pmp_cpu`: tells the power management processor (PMP) how much memory speed the CPUs need, as macOS does. With it the PMP can run all the time (started by `files/g15-load`), which switches on the 8 MB system level cache: the GPU reads 4 MB at 112 instead of 80 GB/s and 256 MB at 94 instead of 84. Without these requests the PMP slowed the CPUs to 21 GB/s; now they read at 98 (PMP off: 77). Idle power 6.3 instead of 7.1 W; sleep works. `sudo touch /etc/g15-load.no-pmp` and a reboot leave the PMP off. |
| Kernel 0030 | The kernel's own text console was drawn but invisible: the display controller treats pixels with alpha 0 as black, and the console left that byte at 0. `appledrm` now gives the console an ARGB8888 buffer, so the kernel fills in an opaque alpha. Measured on a free console: all pixels opaque, none of the colored ones invisible. |
| Kernel 0031 | `g15_pmp_cpu` also tells the PMP that the external display controller is powered (the DISPEXT bit of its powered-devices word), as macOS does. Without it, with the PMP running (0028, 0029), the external monitor was detected but stayed black: the controller's firmware never finished the mode switch (`set_digital_out_mode timed out`). The parameter `disp_report` chooses the bits. |
| Kernel 0032 | The display driver did not recognise the display firmware's replies to its commands (firmware 14.7 marks them differently), so every command timed out and kept one of 16 slots. The first replug of a USB-C hub used them up, and the monitor stayed undetected until the next boot. The monitor now comes back after a replug, and its EDID can be read. |
| Kernel 0033 | Doom 3 (dhewm3) killed the GPU: when a scene is too big for the tile memory the firmware renders it in parts, and it was not told where the stencil buffer is, so it wrote to address 0. 25 minutes of play with 12658 such renders since, no GPU error. |
| Kernel 0034 | A constant depth bias (polygon offset) had no effect on 16-bit depth buffers: the driver ignored the command's flag for it. Needs mesa-0092: without it such offsets are far too large in OpenGL. |
| Kernel 0035 | Renders with up to 2048 layers, for the Vulkan driver (multiview, layered clears). One-layer renders are unchanged. The kernel reports the limit after the existing GPU parameters; `g15_render_layers=0` turns it off. |
| Kernel 0036 | Renders with more than 32 bytes per pixel (up to 128, over all samples), with smaller tiles. For the Vulkan driver; other renders are unchanged. |
| Kernel 0037 | GPU timestamps for the Vulkan driver: the end time of a render or compute job, in nanoseconds of the clock of `DRM_IOCTL_ASAHI_GET_TIME`, written before the job's fence signals. The kernel reports it after the existing GPU parameters. OpenGL keeps its CPU times. |
| Kernel 0038 | Long vertex shaders no longer count as hung. The firmware gives a vertex phase 10 polls without visible progress (fragment 40, compute 250); a loop over 16,384 texels in one vertex shader is slower, and the timeout ended in a firmware crash until the next boot. Now 100, the value Aurora uses; module parameter `g15_ta_progress`. The conformance case that crashed the GPU passes 9 of 9 times |
| Kernel 0039 | Size of the GPU's buffer for vertex data (TVB), for programs with a lot of geometry: `/sys/kernel/debug/asahi/g15_tvb_blocks` (40 to 360) sets it for render queues created afterwards. The hardware used only 1.4 MB, so large passes were rendered in parts: 200,000 triangles on an 8192x8192 depth target take 8.5 ms with 160 blocks instead of 33.4 ms, a frame of DOOM (2016) 48 ms of GPU time instead of 72 ms. The default is unchanged. |
| [patches/kernel-config-fedora-selinux.patch](patches/kernel-config-fedora-selinux.patch) | Fedora needs SELinux in the kernel. |
| [patches/kernel-config-usb4.patch](patches/kernel-config-usb4.patch) | Builds the USB4/Thunderbolt and CIO reset drivers as modules, as Fedora's kernel does. Without them the USB-C port controllers wait forever for their `cio` supplier, so a monitor is never detected. |
| [patches/m1n1-0001-t8122-gpu-regions.patch](patches/m1n1-0001-t8122-gpu-regions.patch) | m1n1 skipped the GPU on the M3 ("unsupported chip"). It now copies the GPU memory regions from Apple's device tree into `/chosen` (`asahi,gpu-uat-*`) for patch 0007. `build-m1n1-display.sh` includes it. |
| Mesa mesa-0001 | Mesa emulation so browsers render on G15. On by default, qualified with piglit: the draw-parameters table and flat varyings. Opt-in through environment variables: 1- and 2-channel 8-bit textures stored as RGBA8, a minimum render size, and fake robustness and multisampling for Chrome's ANGLE. |
| Mesa mesa-0002 | On G15, Mesa offers only the buffer layouts it renders to (linear and uncompressed GPU-tiled, not compressed), so KWin can use modifiers on the Apple display driver. Without it, set `touch ~/.config/g15-plasma-no-modifiers`. |
| Mesa mesa-0003 | Pads narrow GPU-tiled textures to the size the G15 kernel checks; rendering into a texture up to 16 px wide and taller than 128 px (Firefox draws such a 3x766 target) failed with EINVAL and aborted the program. |
| Mesa mesa-0004 | Lets G15 render into R8, RG8, A8 and RGB10A2 textures (it rendered only RGBA8/BGRA8); they keep RGBA8's tile layout, so only Mesa's format checks change. Replaces `ASAHI_G15_PROMOTE`. |
| Mesa mesa-0005 | Pads G15 depth and stencil buffers to whole 16 KiB pages and admits targets under one page per side; needs kernel patch 0006. |
| Mesa mesa-0006 | Admits stencil-only depth/stencil attachments (a bare S8 buffer) on G15. Chrome's accelerated canvas clips with them; without it everything drawn inside `clip()` went missing. |
| Mesa mesa-0007 | Admits Mesa's transform-feedback capture shader on G15. Without it the capture draws were dropped and transform feedback returned stale data. |
| Mesa mesa-0008 | Compute shaders in ordinary GL contexts (opt-in with `ASAHI_G15_GL_COMPUTE=1` until mesa-0014 made it the default); each dispatch is its own submission. Also fixes the separate compute mode, which failed at context creation. |
| Mesa mesa-0009 | Widens G15 compute: many workgroups, workgroups up to 1024 invocations, several buffers and uniforms, threadgroup memory up to 1 KiB with barriers, atomics. Tested with a tiled 1024x1024 matrix multiply. `ASAHI_G15_COMPUTE_ALLOW=none` returns to the minimal gate. |
| Mesa mesa-0010 | Admits compute shaders with register spills and private arrays, only with an explicit `scratch` in `ASAHI_G15_COMPUTE_ALLOW` (not in the defaults, not in `all`). |
| Mesa mesa-0011 | Spills on by default (up to 32 KiB per thread), retested on kernel patch 0009; a compute shader the compiler refuses no longer crashes the dispatch. |
| Mesa mesa-0012 | Threadgroup memory up to 32 KiB per workgroup (was 1 KiB); the launch record's size field continues into a third byte. Checked with a cross-invocation pattern test and a deliberately undersized negative control. |
| Mesa mesa-0013 | Faster compute loops: loop-invariant uniforms and constants are hoisted out of loops, and loop-carried values keep their register (FMA/FADD/FMUL/IADD may reuse a dying source), so the loop end needs no copies. An 8-FMA loop runs about twice as fast; piglit unchanged. Off with `AGX_APPLE9_NO_LICM=1` / `AGX_APPLE9_NO_EARLY_KILL=1`. |
| Mesa mesa-0014 | Compute in GL contexts is on by default (`ASAHI_G15_GL_COMPUTE=0` turns it off). Mesa copies textures and buffers with small compute shaders; without compute each copy printed "Experimental G15 mode rejects shader stage MESA_SHADER_COMPUTE" and fell back to the CPU (glmark2's terrain scene: five times in `glGenerateMipmap`). Advertised GL versions unchanged; 16 piglit copy and mipmap tests give the same results on and off. |
| Mesa mesa-0015 | Dependent compute dispatches share one job: `glMemoryBarrier` no longer sends a compute job off on G15 (each dispatch record already ends in a full GPU barrier; `ASAHI_G15_COMPUTE_BARRIER_FLUSH=1` restores it), and a job is split at the kernel's 64 KiB stream limit instead of failing with EINVAL after 1489 dispatches. 2000 dependent dispatches: 2000 jobs at 75 µs each before, now 2 jobs at 8 µs. |
| Mesa mesa-0016 | Timer queries on G15 (`GL_EXT_disjoint_timer_query`, `GL_ARB_timer_query`), timed from the submission to the moment the job's fence signals, on `CLOCK_MONOTONIC`; G15 jobs carry no firmware timestamps. Without them KWin timed compositing on the CPU, a few CPU hiccups pushed its estimate to 9-15 ms, and it composited up to a frame before vblank: windows and video reached the panel about one refresh late (31 ms from commit to scanout), so video in Chrome looked behind its audio. Piglit's five timer-query tests pass (were skipped), other tests unchanged. KWin uses it after the next login. |
| Mesa mesa-0017 | Back-to-back threadgroup (shared) memory loads ran one at a time: the compiler waited for each load before reusing its address register, but the load reads that register when it issues. Tiled matrix multiply 268 → 289 GFLOPS (N=2048); matmul, reduction, 32 KiB threadgroup memory and atomics tests stay exact. `ASAHI_G15_LOAD_WAR=0` restores the old behaviour. |
| Mesa mesa-0018 | Threadgroup loads were tied to one of the six completion slots, so each one still waited for the one before. Their slot bits follow the device-load layout shifted by two bits; now up to six are in flight. Tiled matrix multiply 289 → 371 GFLOPS (N=2048), all tests exact. `ASAHI_G15_SHARED_SLOTS=0` restores the single slot. |
| Mesa mesa-0019 | Adjacent threadgroup loads are merged into one vec2/vec4 load (width bits found by a probe that reads back marked words). Tiled matrix multiply 371 → 532 GFLOPS (N=2048), smaller tiles 138 → 168; all tests exact. `ASAHI_G15_SHARED_VEC=1` keeps single loads. |
| Mesa mesa-0020 | Threadgroup loads carry a constant word offset (10-bit field, decoded from macOS binaries in trace run Q); constant parts of an address go there instead of into adds, and an address `x << 2` uses `x` directly as the index. Matmul N=2048: 8x8 tiles 140 → 209, 16x16 169 → 287, 32x32 158 → 260, 64x64 with K step 16 404 → 598 GFLOPS; all tests exact. `ASAHI_G15_SHARED_OFFSET=0` restores the old address code. |
| Mesa mesa-0021 | Compute loops that read threadgroup memory and have a known trip count are unrolled (within a size budget), so their addresses become constant load offsets and the loop control goes. Tiled matrix multiply 534 → 680 GFLOPS (N=2048), conflict-free layout 376 → 516; all tests exact. `ASAHI_G15_UNROLL_SHARED=0` turns it off. |
| Mesa mesa-0022 | Compute shaders issue threadgroup loads well before their results are used, so the load latency is hidden behind arithmetic. The compiler now keeps that schedule when it costs some registers, and picks between candidate programs by estimated cycles (instructions + stalls + 4 per register). Tiled matrix multiply 689 → 802 GFLOPS (N=2048), conflict-free layout 515 → 542; other kernels unchanged; all tests exact. `ASAHI_G15_SCHED_PRESSURE=0` turns it off. Also adds Apple's wait instruction, opt-in (`ASAHI_G15_WAIT_OP=1/2`): correct, but no faster than the copies it replaces. |
| Mesa mesa-0023 | Threadgroup loads write their result to registers r64-r95 too (same 7-bit field as device loads); before, each result landed in r0-r63 and was copied. Matrix multiply with 8x8 outputs per thread 888 → 925 GFLOPS (N=2048), 57 fewer instructions per K step; other kernels unchanged; all tests exact. Measured on the way: a compute thread cannot use registers above r95 (r96+ times out in firmware). |
| Mesa mesa-0024 | Shared-memory and buffer addresses use word indices directly: a threadgroup address like `row*512 + col*4` becomes `(row*128 + col) << 2`, and threadgroup stores index like loads; buffer loads drop a 32-bit wrap mask that only matters out of bounds. Matrix multiply 8x8 per thread 926 → 964 GFLOPS (N=2048), 64x64 tiles 814 → 833, smaller tiles +9 to +32 %; one layout variant 930 → 912; all tests exact. `ASAHI_G15_SHARED_WORDS=0` and `ASAHI_G15_DEVICE_INDEX=0` turn the parts off. |
| Mesa mesa-0025 | Threadgroup stores carry a constant word offset: a 13-bit field at bit 77, two bits below the loads' field (found with a probe that reports where each store lands; 0-8191 words, all of 32 KiB). Constant parts of store addresses go there instead of an add. Matrix multiply 965 → 968 GFLOPS (N=2048), other variants +0.3 to +1.7 %; all tests exact. `ASAHI_G15_STORE_OFFSET=0` turns it off. |
| Mesa mesa-0026 | Fewer copies in loops at the 96-register limit: constants are set in each block that uses them instead of staying live through the loop, and a value moved aside to free registers stays where its uses can read it (a threadgroup-load index went above r63 and was copied back on every step). Matrix multiply variants +1 to +23 % (2048 x 2048, 8x8 per thread with a wider tile: 915 → 966 GFLOPS); the fastest variant (968) loses 0.5 %. `ASAHI_G15_BLOCK_CONST=0`, `ASAHI_G15_EVICT_RANGE=0` turn them off. |
| Mesa mesa-0027 | Accumulators stay in their registers through a loop: one shared zero no longer ties all 64 together, and each multiply-add result takes the register of the accumulator it consumes. The loop end of the fastest matrix multiply shrinks from 25 instructions to 4, and threadgroup loads now use their full 13-bit offset field (found with a load probe like the store one). Matrix multiply 963 → 991 GFLOPS; with hand-simplified tile-fill addressing 1002 GFLOPS (2048 x 2048). `ASAHI_G15_PHI_WEB=0`, `ASAHI_G15_ACC_CHAIN=0`, `ASAHI_G15_LOAD_OFFSET_MAX=1023` turn the parts off. |
| Mesa mesa-0028 | Address strength reduction: in unrolled loops each memory address becomes a shared base plus a constant times a value, and loads with the same base step from the previous one (one add each instead of about 12 instructions of shifts, masks and multiplies). Matrix multiply 991 → 1027 GFLOPS, 1030 with 8 contiguous outputs per thread (2048 x 2048), faster than the hand-simplified shader (1002); other tiled variants +1.5 to +3.5 %. `ASAHI_G15_ADDRESS_SR=0` turns it off. |
| Mesa mesa-0029 | Matrix multiply-add instruction: the GPU has an instruction that multiplies two 8x8 float matrices held by the 32 threads of a subgroup and adds a third (decoded from Apple's MPS binaries and probed on the GPU). Shaders reach it through a new GLSL extension, `GL_MESA_simdgroup_matrix` (`vec2 simdgroupMatrixFmaMESA(vec2 a, vec2 b, vec2 c)`, compute shaders), and the register allocator keeps the accumulators in place. Matrix multiply 1030 → 1954 GFLOPS (2048 x 2048). |
| Mesa mesa-0030 | Vector shared-memory stores: adjacent threadgroup stores become one vec2/vec4 store (the width field of the loads, as in Apple's MPS kernel), and threadgroup addresses keep their constant part in the offset field, so accesses differing only in constants share one index register. Matrix multiply that stages tiles in shared memory for the matrix multiply-add: 914 → about 1870 GFLOPS (2048 x 2048). |
| Mesa mesa-0031 | Several colour targets per render (up to 8, as long as they fit the 32 bytes per pixel kernel 0018 sizes) and RGBA16F targets (8 bytes each, so up to 4 per render) are on by default. A clear of all targets at the start of a render is one background clear program; a clear of only some is a draw over the reloaded contents. RGBA8 with 1, 2, 4 and 8 targets and RGBA16F with 1–4 targets, with no clear, a clear of all and a clear of some, at 256 and 1024 px: exact, no GPU errors; glmark2-es2 3441 → 3547. `ASAHI_G15_MRT=1` restores single-target rendering, `ASAHI_G15_RT_FORMATS` without `rgba16f` refuses RGBA16F. |
| Mesa mesa-0032 | Real 2x and 4x multisampled colour targets with `ASAHI_G15_MSAA=1` (kernel 0019), resolved with Mesa's compute resolve. 2x and 4x RGBA8/RGBA16F at 256–2048 px, in one render and across two, resolved with `glBlitFramebuffer`: exact, with the same edge coverage as llvmpipe, no GPU errors. Opt-in because multisampled depth/stencil targets are still refused (their draws would be skipped); without it, nothing changes. |
| Mesa mesa-0033 | The `ASAHI_G15_*` and `AGX_*` switches on the draw and flush paths are read once instead of with `getenv()` on every call (about 3 % of glmark2's CPU time). The frame rate is unchanged. |
| Mesa mesa-0034 | Multisampled depth and stencil buffers with `ASAHI_G15_MSAA=1` (Z32F, Z16, S8, Z32F with a separate S8). macOS's capture (Pi run R) shows the ZLS control word is the same for 1, 2 and 4 samples; only the buffer addresses and sizes change, which Mesa already lays out as macOS does. 2x/4x, all five formats, 32–2048 px, in one render and across two (depth/stencil stored and reloaded): exact, same pixel counts as llvmpipe, no GPU errors. On by default since mesa-0037. |
| Mesa mesa-0035 | Clearing several colour targets with target 0 unbound aborted (clear colour clamped with an empty format); it now compares with the first cleared target. |
| Mesa mesa-0036 | A depth-only pass's scratch colour target gets the depth buffer's sample count; it was always single-sampled, so multisampled depth-only passes were refused. |
| Mesa mesa-0037 | MSAA on by default: real 2x and 4x colour, depth and stencil targets; `ASAHI_G15_MSAA=0` turns them off, and `ASAHI_G15_FAKE_MSAA` applies only then. `GL_MAX_SAMPLES` stays 4, so Chrome keeps ES 3.0 and now gets real anti-aliasing (the launcher no longer sets `ASAHI_G15_FAKE_MSAA`). piglit's 1031 multisample tests on the G15: 232 pass, no crashes, no GPU errors; what fails is mostly G15 limits that apply at one sample too. |
| Mesa mesa-0038 | `glDisable(GL_MULTISAMPLE)` on a multisampled framebuffer: coverage now comes from the pixel centre for every sample, as GL requires (the draw's "Primitive MSAA" raster bit, which the Vulkan driver uses for Bresenham lines). 9 piglit tests fixed, the other multisample tests unchanged. |
| Mesa mesa-0039 | RGBA32F colour targets (GPU-tiled, four tile words), and 4x MSAA with up to 16 bytes per sample (with kernel 0022), so 4x RGBA32F renders. piglit: the `gl_rgba32f-*` render tests, float fast clears and large float multisample textures now pass. |
| Mesa mesa-0040 | Alpha-to-one (`GL_SAMPLE_ALPHA_TO_ONE`): the G15 gate no longer refuses it; the shader epilogue already supported it. 5 piglit tests fixed. |
| Mesa mesa-0041 | Alpha-to-coverage works: it was refused on G15 (its sample discard was not counted as a qualified discard), with several draw buffers only buffer 0 got the coverage mask, and alpha-to-one left the dual-source colour's alpha alone. 12 piglit tests fixed (incl. dual-source blending with alpha-to-coverage/-one), none regressed. |
| Mesa mesa-0042 | Loads are scheduled across the matrix multiply-add: the compiler treated each `simdgroupMatrixFmaMESA` as a full barrier, so every load sat right before its use. 2048 x 2048 multiply with the matrix instruction 1955 → 2167 GFLOPS (several subgroups 1910 → 2150). `ASAHI_G15_MATRIX_SCHED=0` restores the old order. |
| Mesa mesa-0043 | Compute-only contexts got a low-priority queue: the driver tested the screen's priority cap bits against the context flags, and bit 0 there means compute-only. The G15 kernel refuses low priority, so every OpenCL submit failed with EINVAL. |
| Mesa mesa-0044 | OpenCL (rusticl) kernels run: the G15 compute gate admits pointer-addressed buffers and launch-time workgroup sizes, `__local` arguments reserve 32 KiB, and buffers bound by address are tracked as written so a read waits for the kernel. vadd, saxpy, reductions, atomics, 64-bit integers and a tiled 512 x 512 matmul (149 GFLOPS) pass. |
| Mesa mesa-0045 | OpenCL conformance fixes: conversions to 8/16-bit integers and 16-bit packing compile, and half to int no longer gives 0 (a folded conversion read the half as a 32-bit float). OpenCL-CTS `test_basic`: 68 pass, 0 fail, 38 skip (images, fp64, optional). `ASAHI_G15_REJECT_DEBUG=1` names the instruction a rejected shader stopped at. |
| Mesa mesa-0046 | More OpenCL: `b2i8/b2i16/b2f16` and `fcanonicalize` (llama.cpp's kernels use them) compile; a kernel without stores compiles to a no-op instead of being refused (15 CTS api tests); a refused kernel no longer crashes rusticl. |
| Mesa mesa-0047 | A refused kernel reports 1024 threads instead of 0, so callers that shrink a work-group size until it fits no longer loop forever. |
| Mesa mesa-0048 | OpenCL subgroups: `sub_group_barrier`, 8/16-bit subgroup operations, `sub_group_broadcast` of the first lane, subgroup masks, `inverse_ballot`, `vote_any/all`, and reductions/scans of every operation (an unrolled 32-lane loop, correct with inactive lanes but slow). CTS subgroups core, barrier and ballot tests pass. |
| Mesa mesa-0049 | OpenCL `mix()` (`flrp`) compiles. |
| Mesa mesa-0050 | 8/16-bit integers are extended before compares, shifts, min/max and division: OpenCL `char`/`short` `any()`, `all()`, `select()` and `v < 0` on a loaded `short` gave wrong results (stale upper register bits). |
| Mesa mesa-0051 | 8/16-bit loads and stores to `__local` memory. The narrow shared-store encoding was measured on the GPU (format byte, a word index, a byte offset from bit 75); a store with an unknown address branches on its low address bits into stores with a constant byte offset, so neighbouring lanes never race. |
| Mesa mesa-0052 | Narrow `__local` stores at a known misalignment (the third byte of a `char3`) land on the right byte. |
| Mesa mesa-0053 | `vstore_half_rtz`/`_rte`: half conversions rounding toward zero or to nearest even. |
| Mesa mesa-0054 | OpenCL subgroup shuffles, rotate, clustered reductions, `elect` and non-uniform votes (the hardware broadcast reads one lane for the whole subgroup, so shuffles broadcast each lane and keep the requested one: correct, not fast). |
| Mesa mesa-0055 | OpenCL `char16`/`short8` vectors and 16-component constants compile (CTS relationals shuffles); all 17 relationals tests pass. |
| Mesa mesa-0056 | Saturating integer add/sub (`add_sat`, used by llama.cpp's OpenCL kernels), and rusticl no longer crashes deleting a kernel that failed to build. |
| Mesa mesa-0057 | rusticl writes the whole 4-byte printf buffer header; with one byte, a recycled buffer gave a garbage length and rusticl panicked after kernels that contain `printf` (llama.cpp decode). |
| Mesa mesa-0058 | Compute loops are unrolled up to 64 iterations, so tiled OpenCL matmul kernels keep their accumulator arrays in registers instead of scratch memory (llama.cpp Q4_K_M prompt 3x faster; GL tiled matmul -1%). `ASAHI_G15_COMPUTE_UNROLL=32` restores the old limit. |
| Mesa mesa-0059 | Subgroup reductions (add, min, max) and float scans use single GPU instructions, decoded from macOS code, instead of unrolled 32-lane loops: 3.8x on a reduction benchmark; llama.cpp 1.5B Q4_K_M generation 14.8 to 17.8 t/s. `ASAHI_G15_NATIVE_REDUCE=0` restores the loops. |
| Mesa mesa-0060 | rusticl submits work once 32 commands are pending instead of waiting for the application to flush. The GPU no longer idles while llama.cpp queues a token, and the firmware no longer drops the clock to 338 MHz after about 600 tokens: 0.5B generation over 512 tokens 31 to 48 t/s. `RUSTICL_FLUSH_EVERY` changes the number, 0 turns it off. |
| Mesa mesa-0061 | `rotate()` and `mul_hi()` on 8/16-bit integers returned wrong values; kernels that mix integer division and bitfield extracts were rejected. OpenCL-CTS `integer_ops`: 67 of 67 pass. Test: `tests/opencl/narrow.c`. |
| Mesa mesa-0062 | 64-bit integer divisions: by constants they become multiplies, otherwise a 32-bit division runs when both values fit in 32 bits, instead of a loop over 64 quotient bits. |
| Mesa mesa-0063 | Global memory accesses in OpenCL use vector loads and the index operand of the load and store instructions instead of computing each 64-bit address. The llama.cpp `q4_K` matrix-vector loop drops from 2272 to 1712 instructions. `ASAHI_G15_GLOBAL_INDEX=0` turns the indexing off. Test: `tests/opencl/gidx.c`. |
| Mesa mesa-0064 | `cl_mesa_simdgroup_matrix`: the GPU's 8x8 matrix multiply-add in OpenCL C, `float2 simdgroup_matrix_fma_mesa(float2 a, float2 b, float2 c)`. 3041 GFLOPS peak. Test: `tests/opencl/smat.c`. |
| Mesa mesa-0065 | `nir_serialize` wrote the address of `info.spec` into the serialized shader, so the hash of an OpenCL kernel was different in every process and no disk cache could hit. A bug in Mesa's common code. |
| Mesa mesa-0066 | Compiled compute shaders are kept in Mesa's disk cache. llama.cpp with the 1.5B model starts in 4.0 s instead of 19.4 s from the second start on. |
| Mesa mesa-0067 | OpenCL launches end with the light barrier macOS uses between launches instead of the full one; the last launch of a job keeps the full barrier. Small matrix-vector launches take 20 instead of 37 us. `ASAHI_G15_CDM_TAIL=600fffff` restores the full barrier. Test: `tests/opencl/barr.c`. |
| Mesa mesa-0068 | rusticl no longer copies the names and descriptions of all kernel arguments on every launch. The copying kept the CPU from feeding the GPU in time: llama.cpp 0.5B generation 62 to 78 t/s, 1.5B 39 to 44 t/s, and repeated runs now agree within 3%. |
| Mesa mesa-0069 | Launches on an OpenCL out-of-order queue can overlap on the GPU. They only wait at barriers and event dependencies. In-order queues behave as before. Test: `tests/opencl/barr.c` (`ooo`). |
| Mesa mesa-0070 | OpenCL buffers are CPU-cached, so reading results back is faster: llama.cpp 1.5B generation 47.9 to 48.9 t/s. |
| Mesa mesa-0071 | Register allocator: a stale table entry could make it move a dead value on top of a live vector. Such shaders failed to compile. |
| Mesa mesa-0072 | Neighbouring local memory accesses in OpenCL kernels are joined into vector loads and stores. The 64-bit index arithmetic of OpenCL C hid that they are neighbours. The llama.cpp matrix kernel goes from 1650 to 2190 GFLOPS, prompt processing from 507 to 643 t/s (1.5B) and 1447 to 1777 t/s (0.5B). |
| Mesa mesa-0073 | Atomics on shared memory (`__local` in OpenCL C): add, sub, min, max, and, or, xor, exchange and compare-exchange. OpenCL CTS atomics 13/13, c11_atomics 33 of 34 (1 skipped). Does not build without mesa-0074. |
| Mesa mesa-0074 | Accesses to volatile buffers are accepted. |
| Mesa mesa-0075 | Launching a kernel that the driver could not compile returns `CL_OUT_OF_RESOURCES` and names the kernel. Before, it silently did nothing. |
| Mesa mesa-0076 | `mem_fence(CLK_LOCAL_MEM_FENCE)` is accepted. |
| Mesa mesa-0077 | `sign(-0.0)` keeps its sign. |
| Mesa mesa-0078 | OpenCL `printf` prints vectors of signed 8 and 16-bit and of 64-bit integers correctly. |
| Mesa mesa-0079 | OpenCL buffers no longer share the 3.75 GB address range of the index buffers: models larger than that can be loaded onto the GPU (Qwen4-35B, 11 GB). |
| Mesa mesa-0080 | Memory accesses with the same 64-bit base address share one register pair instead of copying it for every load. Matrix-vector kernels run 5 to 20 % faster, llama.cpp 0.5B generation 116.5 to 122.3 t/s, 1.5B 56.6 to 59.7. `ASAHI_G15_ADDRESS_PAIRS=0` turns it off. |
| Mesa mesa-0081 | Fixes a memory leak: every copy done by a compute shader kept a reference to an upload buffer. llama.cpp with an expert model lost 0.5 MB per generated token. |
| Mesa mesa-0082 | Converting the upper 16 bits of a word from half to full float needs no shift any more. OpenCL kernels with packed half-float tables run up to 9 % faster. `ASAHI_G15_UPPER_HALF=0` turns it off. |
| Mesa mesa-0083 | The Alt+Tab window switcher was only a blurred panel after some logins. Mesa offered two 8-bit formats (DRM RGBA8888 and BGRA8888) that the G15 path refuses to render to, and KWin picks one of the offered formats at random for its own windows. The two are no longer offered. |
| Mesa mesa-0092 | The OpenGL side of kernel 0034: a polygon offset on a 16-bit depth buffer is scaled the way the hardware expects it. Polygon, depth and shadow tests of piglit unchanged. The numbers 0084 to 0091 are Vulkan work. |
| Mesa mesa-0093 to mesa-0103 | Fixes found while building the Vulkan driver, in the compiler and libraries that OpenGL shares with it. The important ones: a register that was reused too early and could crash the GPU firmware (0097), spilled values that overwrote results of atomics (0096), depth 0 for everything in some shaders (0098). Also coarse derivatives, `textureGather`, texel offsets, gradients of cube maps, R11G11B10 vertices, and colours with an interpolation qualifier under flat shading. About 13,000 piglit tests: no regression. |
| Mesa mesa-0106 | Google Maps was black. It draws the map in the colour format R11G11B10 with 2x anti-aliasing; Mesa offered that format but then refused to draw to it. The OpenGL driver now draws to all the colour formats it offers (half, full and packed float, 16-bit, snorm, integer, 565, sRGB with mipmaps) and no longer offers the others. Test page: [tests/webgl/rtformats.html](tests/webgl/rtformats.html), 67 of 67. About 13,000 piglit tests: 202 fixed, no regression. The numbers 0104 and 0105 are Vulkan work. |
| [container/Containerfile](container/Containerfile) | A Fedora 45 build container with the exact Rust 1.98.1 the kernel needs. |
| [scripts/fix-mesa-runpath.sh](scripts/fix-mesa-runpath.sh) | KWin has the `cap_sys_nice` capability, so it ignores `LD_LIBRARY_PATH` and never found the G15 Mesa. This bakes the library path into the Mesa files. It also moves aside an old bundled `libexpat` that broke Python programs. |
| [scripts/install-kernel.sh](scripts/install-kernel.sh) | Installs the kernel, a dracut initramfs and a separate GRUB entry, *"Fedora Asahi – M3 GPU-Test 7.2.15"*. |
| [scripts/install-plasma-session.sh](scripts/install-plasma-session.sh) | Loads the driver at boot and runs your Plasma session on the GPU, plasmashell (panel, pop-ups, on-screen displays) included, while the login screen stays on the CPU. Removes the plasmashell CPU drop-in of earlier versions. |
| [scripts/g15-test-16gb.sh](scripts/g15-test-16gb.sh) | An optional step-by-step driver load on the text console, for the first test. |
| [scripts/install-browser-launchers.sh](scripts/install-browser-launchers.sh), [files/g15-browser.in](files/g15-browser.in) | Makes the normal Firefox and Google Chrome (menu entries and commands, normal profiles) start with the right variables and switches; on another kernel they start as usual. |
| [files/kwin-mirrorbars](files/kwin-mirrorbars) | Workaround for KWin 6.8.3: an external monitor that mirrors the laptop screen (16:10 on 16:9, black bars left and right) could show a flickering right bar after the lid was opened. One of the monitor's screen buffers kept the old full-screen picture there. The effect repaints the whole screen when the screen layout changes and again 0.7 and 2 s later. Install and check: [step 14](#14-optional-mirrored-monitor-and-speaker-latency). |
| [files/org.kde.KSplash.service](files/org.kde.KSplash.service) | Stops the failed `dbus-…org.kde.KSplash@N.service` units in the user journal. After every screen layout change Plasma tells the login splash screen that the desktop is ready; the splash screen is gone by then, and the placeholder that D-Bus starts for it exits with an error after 60 s. This copy ends without one. Install: `cp files/org.kde.KSplash.service ~/.local/share/dbus-1/services/`, `systemctl --user reload dbus-broker`. |
| [files/kbd-backlight-auto](files/kbd-backlight-auto), [files/kbd-backlight-auto.service](files/kbd-backlight-auto.service) | Keyboard backlight as on macOS. Linux kept it at brightness 0 (the M3 Air has no keyboard-light keys). The service follows the ambient light sensor (full level at 3 lux or less, off from about 150 lux), turns the light off after 30 s without input and while the screen is off; KDE's keyboard brightness slider sets the full level. Install: `install -m 755 files/kbd-backlight-auto /usr/local/libexec/`, `install -m 644 files/kbd-backlight-auto.service /etc/systemd/system/`, `systemctl enable --now kbd-backlight-auto`. Settings: `/etc/kbd-backlight-auto.conf` (`LUX_FULL`, `LUX_OFF`, `IDLE_S`, `DEFAULT`). |
| [files/console-keys](files/console-keys), [files/console-keys.service](files/console-keys.service) | Brightness and volume keys on the text console (KDE handles them on the desktop, nothing did in text mode). Reads the built-in keyboard without grabbing it; does nothing while `kwin_wayland` runs. Brightness in 16 log-scale steps via sysfs; mute/volume via `wpctl` as each logged-in user (5 % steps, max 100 %). Feedback: the volume-change sound (after a pause often lost: `speakersafetyd` 2.0.1 panics at random when the speakers wake, "Negative power, bad ivsense data?", and they stay locked ~1.2 s until it restarts) and the kmscon on-screen box. Install: `install -m 755 files/console-keys /usr/local/libexec/`, `install -m 644 files/console-keys.service /etc/systemd/system/`, `systemctl enable --now console-keys`. |
| kmscon (`files/text-console`) | The text console showed only black: the M3 display controller treats pixels with alpha 0 as invisible, and kmscon writes XRGB pixels without alpha. The patch for kmscon 10.1.3 writes alpha 255; install it as `/usr/local/bin/kmscon` (SELinux type `kmscon_exec_t`) with the unit drop-in. Kernel 0030 fixes the same problem in the kernel's own console. `kmscon-osd.patch` (on top) adds an on-screen box for the volume and brightness keys: kmscon listens on the abstract datagram socket `@kmscon-osd/vt<N>` (abstract because SELinux gives `kmscon_t` no place in `/run`; messages from other users than root are ignored), takes `volume <percent> [muted]` or `brightness <percent>`, draws a label and a 16-segment bar at the bottom and removes it after 1.5 s; `console-keys` sends the messages. |
| [patches/lsp-plugins-0001-loud-comp-latency.patch](patches/lsp-plugins-0001-loud-comp-latency.patch) | Audio ahead of the picture in Chrome on the speakers. asahi-audio's speaker filter uses LSP's loudness compensation, which after every start reported 7680 samples of latency instead of 1024: the speaker sink claimed 165 ms where the real delay is 26 ms, and Chrome, which subtracts it, showed video about 130 ms behind its audio, each time playback started after the speakers had gone idle (seeking re-synced it). With the patch the sink reports 1264 samples after every start; the sound itself is unchanged. Build and install: [step 14](#14-optional-mirrored-monitor-and-speaker-latency). |
| [patches/libva-v4l2-request-0001-apple-avd-chrome.patch](patches/libva-v4l2-request-0001-apple-avd-chrome.patch), [scripts/build-libva-v4l2-request.sh](scripts/build-libva-v4l2-request.sh) | Fixes megi's VA-API driver for V4L2 stateless decoders so Chrome decodes video on the M3's AVD: frames Chrome imports before decoding stayed empty (green), AV1 buffers in Chrome's order were dropped, a teardown race crashed ffmpeg. Fedora's packaged version is from 2019 and doesn't work. |
| [scripts/install-module-fixes.sh](scripts/install-module-fixes.sh) | Puts the rebuilt camera, display and USB4 modules into a G15 kernel you already installed. |
| [scripts/check-after-upgrade.sh](scripts/check-after-upgrade.sh) | With `--before`: would the next `dnf upgrade` break something? Without: run after `dnf upgrade`, before rebooting: checks that the G15 Mesa, its copy for the login screen, the Vulkan driver and the VA-API driver still find their Fedora libraries (an LLVM update removes `libLLVM.so.N`), that `boot.bin` still has the J613 m1n1, that the G15 boot entry and modules survived, and whether the patched speaker plugin or the browser entries are stale. Reads only; says what to rebuild. |
| [scripts/install-upgrade-hook.sh](scripts/install-upgrade-hook.sh) | Makes dnf run the check above after every transaction (dnf5 actions plugin, `libdnf5-plugin-actions`). The hook only reads and never fails a transaction. |
| [scripts/build-m1n1-display.sh](scripts/build-m1n1-display.sh) | Builds Fedora's own m1n1 plus upstream's display patch and m1n1-0001 (GPU memory regions) in a throwaway container, with Fedora's spec and flags. |
| [scripts/backup-boot.sh](scripts/backup-boot.sh), [docs/RECOVERY.md](docs/RECOVERY.md) | Backs up the boot loader, including a copy that macOS or Recovery can restore without Linux, and the steps to do that. |
| [scripts/install-display.sh](scripts/install-display.sh) | The Fedora version of upstream's display installer (which targets Arch's mkinitcpio): the m1n1 and device trees via Fedora's `update-m1n1`, the startup service, and per-entry kernel options. |
| [files/qwen-host-g15](files/qwen-host-g15/README.md) | The local LLM: Qwen4-35B-A3B on the GPU through OpenCL in text mode. The model server, Signal bridge, chat page with login, memory and install scripts are their own repository, [qwen-home](https://github.com/Vorsokratiker/qwen-home); this folder is its host profile for this machine (llama.cpp and Mesa build paths, GPU variables, the unit's G15 dependencies, `text-mode`). |

## Status

First tested 2026-11-29, last updated 2026-12-23, on a MacBook Air M3 13",
16 GB RAM, 512 GB, 10-core GPU, Fedora Asahi Remix 45, Plasma 6.8:

- The driver loads with `crashed=0` and KWin composites on the GPU. KWin's
  support information reports `OpenGL ES 3.0 Mesa 26.3.0-devel`, renderer
  `Apple M3 (G15G C0)`. plasmashell renders on the GPU too.
- Without the display setup (step 12), the picture goes to the panel
  through `simpledrm`, the basic boot framebuffer, and KWin copies each frame
  from the GPU to it. There is no brightness control then.
- **Performance:** glmark2-es2-wayland (800x600, on the GPU desktop) scores
  3625 (kernel 0020, measured before 0025; about 690 before the submission
  fixes 0010, 0013, 0015 and 0016), and the GPU reaches its top clock state
  under load at its full nominal clock (0025, 0026; 1338 MHz).
- **GPU compute** works in ordinary GL contexts and is on by default
  (mesa-0008 to mesa-0042); a 2048 x 2048 matrix multiply takes about
  19.6 ms (876 GFLOPS), 16.7 ms (1030 GFLOPS) with 8x8 outputs per
  thread (both measured before 0025), or 6.3 ms (2712 GFLOPS) with the
  GPU's matrix multiply-add instruction (`GL_MESA_simdgroup_matrix`). OpenCL 3.1 through rusticl runs
  (mesa-0043 to mesa-0082, optional build, step 5), and llama.cpp's OpenCL
  backend runs models on the GPU with a small patch
  ([tests/opencl/llama.cpp](tests/opencl/llama.cpp/README.md)).
- **Vulkan:** works, from the same Mesa branch `g15-j613`; optional build in
  step 5, then the default for the Plasma session. It reports Vulkan 1.3 but is
  not conformant (samples of the conformance tests pass, not a complete run).
  Windows games run in a small VM (muvm, FEX, Wine): DOOM (2016) at a steady
  24 fps at about 1280x768, limited by heat
  ([tests/muvm](tests/muvm/README.md)). State and open points in
  [docs/VULKAN-PLAN.md](docs/VULKAN-PLAN.md).
- **Local LLM:** Qwen4-35B-A3B generates about 22.9 tokens/s on the GPU in
  text mode (empty context)
  ([qwen-home](https://github.com/Vorsokratiker/qwen-home) with [files/qwen-host-g15](files/qwen-host-g15/README.md),
  [docs/LLM-SPEED.md](docs/LLM-SPEED.md)).
- **Camera:** works in Kamoso with the camera patch. The kernel log says
  `using temporal filter 0 on J613/J615 firmware 14.7`.
- **Video decoding:** the hardware decoder works once the `avd-fw` package is
  installed. H.264, VP9 and AV1 decode bit-exactly against software, at about
  400–600 frames per second for 1080p. HEVC wasn't tested.
- **External display and brightness** (step 12): an Anker USB-C hub with
  HDMI in the front USB-C port drives a monitor at 2560x1440. The internal
  panel runs on the Apple display driver and the brightness keys work
  (`apple-panel-bl`). KWin composites on the G15 GPU there too (renderer
  `Apple M3 (G15G C0)`, 10-bit AR30 scanout since mesa-0004, no refused draws), and
  `es2gears_wayland` runs at 60 FPS (the refresh rate).
- **Browsers on the GPU** (step 13, experimental): YouTube plays in sync in
  Firefox and Chrome (step 13 points their normal entries at the GPU). The
  Chrome GPU process dropped from 94 % of one core (its CPU mode) to about
  26 %, Firefox from about 140 % to 36 %. RGBA16F, several colour targets
  (mesa-0031) and real 2x/4x MSAA (mesa-0037) work. Drawing with more than
  32 bytes of colour targets per pixel (e.g. five RGBA16F targets) is still
  skipped, so some pages may show gaps. A GPU hang is possible.
- **Hardware video decoding in Chrome** (step 13): YouTube (VP9) is decoded
  on the AVD; Chrome's decoding process dropped from 35-39 % to 6 % of one
  core. YouTube's AV1 streams make the AVD fail ("H9 00 error"), so AV1 is
  not offered in hardware and YouTube is told to send VP9 (extension below).
- **External display limits:** only the first plug after a boot and only one
  plug orientation work ([step 12](#12-external-display-and-brightness-optional-changes-the-boot-loader)).
- **Audio and video in sync:** KWin times its compositing with GPU timer
  queries (mesa-0016), and the speaker filter reports its real latency
  (lsp-plugins-0001), so video in Chrome no longer lags its sound.
- **Kernel 7.2.15** (since 2026-12-23; before, 7.2.2): desktop on the GPU,
  Wi-Fi and the display service start cleanly. The btrfs error of 7.2.2
  ([details](#from-kernel-722-to-7215)) has not come back in first use with
  Chrome; that is not proof yet. Not tested on it so far: the camera, an
  external monitor, sleep and the text mode with the local LLM; the results
  above are from 7.2.2. The 7.2 series gets no more updates from kernel.org.
- **Known problems:** the G15 Mesa silently skips drawing it doesn't support,
  so some KWin effects may come out blank. A GPU hang the firmware does not
  report stops the GPU after 30 s and needs a reboot. Sleep (s2idle) draws
  about 1.5 W from the battery, about 3 % per hour; the GPU, which
  stays powered, adds nothing measurable to that. Shutting
  down has hung once, after the system log had already stopped.

Of upstream's [known limits](https://github.com/vartia-ai/m3_gpu/blob/main/docs/g15-spec/70-known-limits.md),
these still apply: GLES 3.0 / desktop GL 2.1, no GPU suspend, no recovery
from unreported hangs. One GPU job at a time no longer does (0015, 0016),
except between different clients.

The pieces the G15 driver needs so that the workarounds here can go,
including a compute path, and what the Neural Engine could take over:
[docs/RENDERING-AND-NPU.md](docs/RENDERING-AND-NPU.md).

## Requirements

All of upstream's checks must pass (its
[AGENTS.md, section 1](https://github.com/vartia-ai/m3_gpu/blob/main/AGENTS.md)):
a J613 MacBook Air M3 installed with the Asahi installer's macOS 14.8.3 stub,
so the stub firmware reads `14.7`. In addition:

```sh
awk '/MemTotal/{printf "%.0f GB\n", $2/1048576}' /proc/meminfo   # must say 16 GB
uname -r          # a Fedora Asahi kernel, e.g. 7.2.12-402.asahi.fc45.aarch64+16k
echo $XDG_CURRENT_DESKTOP   # KDE
```

For an 8 GB or 24 GB machine, this overlay patch is wrong. 24 GB needs
upstream's addresses as they are. 8 GB would need its own, untested values.

## Step by step

All paths below use `~/g15` as the work folder. Use the same absolute path
inside and outside the container, because the Mesa install records it.

### 1. Get the sources

```sh
mkdir -p ~/g15 && cd ~/g15
git clone https://github.com/vartia-ai/m3_gpu.git m3_gpu
git -C m3_gpu checkout 232d2d8          # the upstream revision this was tested with
git clone https://github.com/Vorsokratiker/m3-air-fedora-asahi.git
git -C m3_gpu apply ../m3-air-fedora-asahi/patches/kernel-config-fedora-selinux.patch
git -C m3_gpu apply ../m3-air-fedora-asahi/patches/kernel-config-usb4.patch
```

### 2. Build container

```sh
podman build -t g15-builder m3-air-fedora-asahi/container
podman run -d --name g15-compiler -v "$HOME/g15:$HOME/g15:z" g15-builder
```

### 3. Build the kernel (takes a while)

```sh
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH $HOME/g15/m3_gpu/kernel/build.sh $HOME/g15/kernel"
```

### 4. Switch to the J613 kernel branch and rebuild

Upstream's `build.sh` checks that the source matches what was tested, so the
J613 changes go in after the first build. They live as one commit per fix on
branch `g15-j613-7.2.15` of [Vorsokratiker/linux](https://github.com/Vorsokratiker/linux/tree/g15-j613-7.2.15),
on top of the same upstream base and `g15.patch` that `build.sh` sets up; the
fetch downloads only those commits. The last commit takes the kernel from
upstream's 7.2.2 to 7.2.15 (the official stable fixes, among them many
security fixes and a btrfs fix, see [Status](#status)), so the kernel image,
all modules and the device trees are built again. The external display
(step 12) needs the device trees.

```sh
git -C ~/g15/kernel/linux fetch https://github.com/Vorsokratiker/linux.git g15-j613-7.2.15
git -C ~/g15/kernel/linux checkout -f -B g15-j613-7.2.15 FETCH_HEAD   # -f: drops build.sh's uncommitted host build fix, which the branch contains
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= olddefconfig"
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= -j\$(nproc) Image modules dtbs"
podman exec g15-compiler bash -c "make -C $HOME/g15/kernel/linux O=$HOME/g15/kernel/build \
    LOCALVERSION= INSTALL_MOD_STRIP=1 INSTALL_MOD_PATH=$HOME/g15/module-stage modules_install"
```

Each fix is one commit with its number in the subject (`git -C
~/g15/kernel/linux log --oneline` lists them, "(0001)" to "(0035)").

To check that the new addresses are in the module (it should print a line
containing `0103fff7`):

```sh
od -An -tx1 -v ~/g15/kernel/build/drivers/gpu/drm/asahi/g15_dt_overlay.ko | tr -d ' \n' | grep -o '00000103fff7' | head -1
```

### 5. Build Mesa

```sh
podman exec g15-compiler $HOME/g15/m3_gpu/mesa/build.sh $HOME/g15/mesa-src $HOME/g15/mesa
sudo dnf install patchelf
~/g15/m3-air-fedora-asahi/scripts/fix-mesa-runpath.sh ~/g15/mesa
```

Then switch to the J613 Mesa branch and rebuild: branch `g15-j613` of
[Vorsokratiker/mesa](https://github.com/Vorsokratiker/mesa/tree/g15-j613) is
the same upstream Mesa with upstream's `g15-render.patch` as one commit and
then one commit per fix (mesa-0002 lets KWin use buffer modifiers on the
Apple display driver, step 12; mesa-0003 lets programs render into narrow
textures; mesa-0001 lets browsers render on the GPU, step 13; and so on).
`build.sh` must not run again afterwards: it re-applies its own patch and
stops if the tree has other changes, so rebuild with `ninja`:

```sh
git -C ~/g15/mesa-src fetch https://github.com/Vorsokratiker/mesa.git g15-j613
git -C ~/g15/mesa-src checkout -f -B g15-j613 FETCH_HEAD   # -f: drops build.sh's uncommitted copy of g15-render.patch, which the branch contains
podman exec g15-compiler ninja -C $HOME/g15/mesa-src/build install
~/g15/m3-air-fedora-asahi/scripts/fix-mesa-runpath.sh ~/g15/mesa
```

Each fix is one commit with its number in the subject, "(mesa-0001)" to
"(mesa-0103)"; "vk-" numbers are the Vulkan driver (a few of them also change
the shared shader compiler).

Optional, Vulkan: a second build of the same source, copied next to the OpenGL
driver:

```sh
podman exec g15-compiler sh -c "cd $HOME/g15/mesa-src && meson setup build-vk \
    -Dprefix=$HOME/g15/mesa-vk -Dlibdir=lib -Dvulkan-drivers=asahi -Dgallium-drivers= \
    -Dplatforms=x11,wayland -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false \
    -Dgles1=disabled -Dgles2=disabled -Dllvm=enabled && ninja -C build-vk install"
~/g15/m3-air-fedora-asahi/scripts/install-vulkan.sh ~/g15/mesa-vk ~/g15/mesa
```

The session of step 8 then uses it for every Vulkan program;
`touch ~/.config/g15-no-vulkan` turns that off at the next login.

Optional, OpenCL (rusticl, mesa-0043/0044): Fedora has no `libclc-devel`
for LLVM 23, so give Mesa's build the SPIR-V libclc through a small
pkg-config file, and build into a separate directory:

```sh
podman exec g15-compiler dnf -y install libclc libclc-spirv opencl-headers OpenCL-ICD-Loader-devel
S=$HOME/g15/clc-shim; mkdir -p $S/pc
cp /usr/lib/clang/23/lib/spirv32-unknown-unknown/libclc.spv $S/spirv-mesa3d-.spv
cp /usr/lib/clang/23/lib/spirv64-unknown-unknown/libclc.spv $S/spirv64-mesa3d-.spv
printf 'libexecdir=%s\nName: libclc\nDescription: shim\nVersion: 23\n' $S > $S/pc/libclc.pc
podman exec g15-compiler bash -c "cd $HOME/g15/mesa-src && PKG_CONFIG_PATH=$S/pc meson setup build-cl \
    -Dprefix=$HOME/g15/mesa-cl -Dlibdir=lib -Dgallium-drivers=asahi -Dvulkan-drivers= \
    -Dplatforms=wayland -Dglx=disabled -Dllvm=enabled -Dgallium-rusticl=true -Dstatic-libclc=all \
    && ninja -C build-cl install"
~/g15/m3-air-fedora-asahi/scripts/fix-mesa-runpath.sh ~/g15/mesa-cl
RUSTICL_ENABLE=asahi OCL_ICD_FILENAMES=~/g15/mesa-cl/lib/libRusticlOpenCL.so.1 clinfo -l
```

`tests/opencl/cltest.c` checks it (build it in the container with
`gcc -O2 -o cltest cltest.c -lOpenCL -lm`, run it with the two variables
above). The library is self-contained and does not touch the desktop's Mesa.

mesa-0002 and mesa-0003 apply to every program. Of mesa-0001, the
draw-parameter tables and flat varyings are on by default (qualified with
piglit); every other feature is off unless a program sets its variable.

### 6. Install the kernel and the GRUB entry

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-kernel.sh ~/g15/kernel ~/g15/module-stage
```

It ends by printing the default kernel, which must still be your Fedora one.

### 7. Optional: test the driver on the text console first

The new entry boots to the graphical login. For a careful first test, switch
it to the text console, reboot into it, and run the test script while filming
the screen with a phone:

```sh
sudo grubby --update-kernel="TITLE=Fedora Asahi – M3 GPU-Test 7.2.15" --remove-args="systemd.unit=graphical.target rhgb quiet" \
    --args="systemd.unit=multi-user.target ignore_loglevel"
# reboot, pick "Fedora Asahi – M3 GPU-Test 7.2.15", log in, then:
sudo ~/g15/m3-air-fedora-asahi/scripts/g15-test-16gb.sh
```

A line `G15 driver loaded` with `crashed=0` means the driver works. Reboot
into Fedora's normal entry afterwards.

### 8. Run Plasma on the GPU

Under the normal Fedora kernel:

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-plasma-session.sh ~/g15/mesa
```

Reboot, pick **"Fedora Asahi – M3 GPU-Test 7.2.15"** and log in with
**Plasma (Wayland)**. If you've tried other sessions, check the session
choice on the login screen.

### 9. Check that it runs on the GPU

```sh
qdbus-qt6 org.kde.KWin /KWin org.kde.KWin.supportInformation | grep -E 'Compositing Type|OpenGL (renderer|version)'
```

It should report `OpenGL ES` and `Apple M3 (G15G C0)`. To watch the GPU's job
counters live, run
`sudo watch -n1 cat /sys/kernel/debug/asahi/g15_accounting`. The
`submissions` number climbs as you move windows, and `crashed` stays at `0`.

### 10. Camera

If you followed step 4, the camera fix is already in the kernel. Open Kamoso
(or any camera app) under the GPU-Test entry. To check that the fix is active:

```sh
journalctl -k -b | grep -iE 'temporal filter 0|isp.*timed out'
```

You want `using temporal filter 0 on J613/J615 firmware 14.7` and no
`timed out` lines.

**If you installed the G15 kernel before this fix**, see
[Updating an existing install](#updating-an-existing-install).

Fedora's own kernel still has the bug (checked with
`7.2.12-402.asahi.fc45`), so the camera only works on the patched kernel until
the fix lands in Asahi.

### 11. Hardware video decoding

This works on both kernels and needs no patch, only the firmware for the
decoder (Asahi's own open firmware, MIT licensed):

```sh
sudo dnf install avd-fw
sudo modprobe -r apple_avd && sudo modprobe apple_avd    # or reboot
journalctl -k -b | grep -i avd    # should end with "booting hw version: 40000"
```

The decoder then appears as a second video device named `avd`
(`cat /sys/class/video4linux/video*/name`). GStreamer's `v4l2codecs` plugin
(in `gstreamer1-plugins-bad-free`) provides `v4l2slh264dec`, `v4l2slh265dec`,
`v4l2slvp9dec` and `v4l2slav1dec`. They rank above the software decoders, so
GStreamer players (`gst-play-1.0`, Showtime, Clapper) use them on their own.
A quick test, which should print a frame rate far above real time:

```sh
ffmpeg -f lavfi -i testsrc2=size=1920x1080:rate=30 -t 10 -c:v libvpx-vp9 \
    -deadline realtime -cpu-used 8 /tmp/test.webm
gst-launch-1.0 filesrc location=/tmp/test.webm ! matroskademux ! vp9parse ! \
    v4l2slvp9dec ! fpsdisplaysink video-sink=fakesink text-overlay=false sync=false -v \
    | grep -m3 average
```

FFmpeg-based programs (mpv, VLC, Firefox, Chromium) still decode in software:
Fedora packages neither FFmpeg's V4L2 request support nor the VA-API bridge
`libva-v4l2-request`.

### 12. External display and brightness (optional, changes the boot loader)

The front USB-C port (the one nearer to you) can drive a monitor, through a
USB-C to HDMI adapter or a hub with HDMI. This is upstream's
[display/](https://github.com/vartia-ai/m3_gpu/blob/main/display/README.md)
feature, ported to Fedora. It also moves the internal panel to the Apple
display driver, which is what makes the **brightness keys** work.

> [!CAUTION]
> This replaces **m1n1**, the boot stage every Linux entry shares, and both
> kernels then boot with the G15 device trees. If m1n1 breaks, no Linux entry
> starts and you restore it from macOS or Recovery
> ([docs/RECOVERY.md](docs/RECOVERY.md)). Read that page first and check that
> holding the power button at startup shows "Options".

Why each part is needed:

- m1n1 must reserve the external display controller's firmware memory before
  Linux starts. It only does that if its device tree has that controller, and
  Fedora's device trees have no display controllers at all, so the G15
  kernel's device trees go into the boot image.
- Fedora's entries get `module_blacklist=appledrm`, so Fedora's kernel stays
  on the boot framebuffer as before, now with the G15 device trees.
- The G15 entry gets `modprobe.blacklist=sn201202x`: the USB-C controller
  driver may only load after the display route exists. Fedora's kernel also
  has this driver, so it can't be blacklisted system-wide.

Steps (the kernel from steps 3–6 must include `kernel-config-usb4.patch` and
patch 0003, and `make dtbs` must have run):

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/backup-boot.sh
~/g15/m3-air-fedora-asahi/scripts/build-m1n1-display.sh ~/g15/m3_gpu ~/g15/m1n1-display
sudo ~/g15/m3-air-fedora-asahi/scripts/install-display.sh ~/g15/m1n1-display/m1n1.bin ~/g15/kernel ~/g15/m3_gpu
```

`install-plasma-session.sh` (step 8) installs the session generator. If you
set up the session before updating this repository, run it again with the
same Mesa path (`sudo ~/g15/m3-air-fedora-asahi/scripts/install-plasma-session.sh ~/g15/mesa`),
so the generator has the settings for the Apple display driver.

On the Apple display driver the generator puts the session on the **CPU
renderer** by default, because a black GPU desktop there can't be left with
Ctrl+Alt+F3 (no text console comes up). The GPU is opt-in:

| File | Effect |
|---|---|
| `~/.config/g15-plasma-gpu-once` | GPU for the next boot only. Any later boot, also after holding the power button, is back on the CPU. Use this to try the GPU. |
| `~/.config/g15-plasma-gpu` | GPU on every boot, once the trial worked. |
| `~/.config/g15-plasma-cpu` | CPU always, overrides both. |

Each change takes effect at the next **boot**: logging out is not enough,
because the user services keep the previous variables, and a GPU session then
fails with "Failed to create gbm device".

Connect the monitor or hub to the front port, boot the GPU-Test entry, and
check:

```sh
sudo /usr/local/libexec/j613-display-check-reservations   # PASS: all four ... reserved
systemctl status j613-display.service                     # External display controller ready
cat /sys/class/drm/card*-DP-1/status                      # connected
ls /sys/class/backlight                                   # apple-panel-bl
```

If the monitor stays dark, flip the USB-C plug (see **Limits** below). Then
try the GPU session:

```sh
touch ~/.config/g15-plasma-gpu-once
reboot
# black? hold the power button, start again: you're back on the CPU
qdbus-qt6 org.kde.KWin /KWin org.kde.KWin.supportInformation | grep 'OpenGL renderer'   # Apple M3 (G15G C0)
touch ~/.config/g15-plasma-gpu     # keep the GPU
```

To make the boot menu always show (so Fedora's entry is one key away), run
`sudo grub2-editenv - unset menu_auto_hide` once.

Upstream's limits apply: front port only, no Thunderbolt docks, HBR2 (enough
for 2560x1440 at 60 Hz or 4K at 30 Hz), and a harmless `atcphy_mux_set`
warning when plugging. Hubs that use DisplayLink or MST won't work.

If the monitor is detected (`kscreen-doctor -o` lists DP-1) but stays black and
`dmesg` says `set_digital_out_mode timed out`, the PMP has not been told about
the external display (kernel 0031): check that
`cat /sys/module/g15_pmp_cpu/parameters/state` shows bit 12 (`1000`) under
`powered` and `acknowledged`.

**Limits.** Only one USB-C plug orientation gives a picture: the M3 PHY code
only knows one, and in the other the hub's USB devices come up but no
picture. **Replugging** the hub works since kernel 0032 (tested three times in
a row, the picture is back about 10 seconds after plugging in). The driver
never reuses the entries of closed firmware services, and each connect takes
2 of 16. From the ninth connect after a boot (`too many enabled services!` in
`dmesg`) the monitor's EDID should be missing; whether the picture still comes
is untested. A reboot resets the count. Rarely, the hub's **USB devices** don't
come up when it is plugged in while the system runs (cause unknown): plug the
hub in again.

**Undo:** `sudo ~/g15/m3-air-fedora-asahi/scripts/install-display.sh --undo`
restores the m1n1 settings, rebuilds `boot.bin` from them and removes the
service and the kernel options.

### 13. Browsers on the GPU (experimental)

Without this, browsers can't use G15: Firefox's GPU renderer shows an empty
window (and the desktop gets mouse trails), Chrome can't even create its GL
context, and both fall back to CPU rendering, where YouTube's picture lags
behind the sound. With the Mesa patch from step 5:

```sh
~/g15/m3-air-fedora-asahi/scripts/install-browser-launchers.sh ~/g15/mesa
```

After that the normal **Firefox** and **Google Chrome** render on the GPU:
the script installs a launcher as `~/.local/bin/firefox` and
`~/.local/bin/google-chrome` (ahead of `/usr/bin` in the search path) and
per-user copies of their menu entries that run it. They keep their normal
profiles. On Fedora's kernel, or when the GPU driver isn't loaded, they start
as usual. Quit both browsers completely once after installing.

Firefox keeps its renderer choice in the profile, so the launcher rewrites a
marked block in the default profile's `user.js` at every start (GPU renderer
on G15, Firefox's software renderer otherwise). To put both browsers back on
the CPU without uninstalling, `touch ~/.config/g15-browsers-cpu`; `--undo`
removes the launcher and the menu copies.

What the launchers set, and why:

| Setting | Why |
|---|---|
| `ASAHI_G15_FAKE_ROBUSTNESS=1` (Chrome) | Chrome only takes robust contexts. |
| Firefox: `gfx.webrender.all`, `gfx.webrender.compositor=false` | GPU renderer, one window buffer. |

**Hardware video decoding in Chrome (optional).** Build the VA-API bridge
and pass its folder as a second argument:

```sh
~/g15/m3-air-fedora-asahi/scripts/build-libva-v4l2-request.sh ~/g15/libva-v4l2-request
~/g15/m3-air-fedora-asahi/scripts/install-browser-launchers.sh ~/g15/mesa ~/g15/libva-v4l2-request/build/src
```

Chrome then decodes VP9, H.264 and HEVC on the AVD (the decoder firmware
from step 11 must be installed). AV1 is hidden from the hardware path
(`V4L2R_DISABLE_AV1=1`): the AVD rejects frames of YouTube's AV1 streams,
also outside Chrome, and the picture breaks up until the next keyframe.
Chrome still decodes AV1 in software, and YouTube prefers AV1 whenever the
browser supports it, so install the Chrome extension **enhanced-h264ify**
and tick **only "Block AV1"**. YouTube then sends VP9, which the AVD decodes
bit-exactly. HEVC (ARTE switches to it on seek) decodes too; before the
fix in the libva patch it timed out on the first frame
(`avd … Frame processing timed out`, `vaBeginPicture failed`).
HLS video such as tagesschau.de's (H.264 in MPEG-TS) decodes too; before
the same patch dropped trailing zero bytes from each slice, it showed a
green area at the start (`H4 00 error`).
Check with `sudo fuser /dev/video0` during playback (Chrome's
GPU process should hold it) or in `chrome://media-internals`
(`kVideoDecoderName: VaapiVideoDecoder`). Firefox keeps decoding in
software: its decoding process is sandboxed away from `/dev/video0`.

If a page looks wrong in one of them, use the normal browser for it. To see
what G15 skipped, start the launcher from a terminal with
`AGX_G15_TRACE_TARGET=1`.

### 14. Optional: mirrored monitor and speaker latency

**Flickering bar on a mirrored monitor** (KWin 6.8.3,
[files/kwin-mirrorbars](files/kwin-mirrorbars)). Install the effect:

```sh
cp -r files/kwin-mirrorbars ~/.local/share/kwin/effects/mirrorbars
rm ~/.local/share/kwin/effects/mirrorbars/peek2.c
kwriteconfig6 --file kwinrc --group Plugins --key mirrorbarsEnabled true
qdbus-qt6 org.kde.KWin /Effects loadEffect mirrorbars
```

`peek2.c` is the check. Build it with
`gcc -O1 -o peek2 peek2.c $(pkg-config --cflags --libs libdrm)`;
`sudo ./peek2 /dev/dri/card0 150` reads the monitor's live buffers and counts
the pixels in both bars that are not cleared (it also writes the right edge
of each buffer to `/tmp/fb<N>.ppm`). To reproduce without the lid:
`kscreen-doctor output.eDP-1.disable`, then `enable`, while
`es2gears_wayland` runs.

**Speaker latency** ([patches/lsp-plugins-0001-loud-comp-latency.patch](patches/lsp-plugins-0001-loud-comp-latency.patch)).
Build: `dnf download --source lsp-plugins`, unpack, `git apply` the patch in
`lsp-plugins/`, then in the build container (with `dnf builddep
lsp-plugins.spec`) `make config FEATURES=lv2 PREFIX=/usr LIBDIR=/usr/lib64 &&
make`. Install it for WirePlumber only, Fedora's files untouched:

1. Make `~/.local/lib/lv2-lsp-fix` with links to every bundle in
   `/usr/lib64/lv2` except `lsp-plugins.lv2`.
2. Make a `lsp-plugins.lv2` folder there with links to its files except
   `lsp-plugins-lv2.so`, plus the built
   `.build/target/lsp-plugin-fw/lsp-plugins-lv2.so`.
3. Add `~/.config/systemd/user/wireplumber.service.d/lv2-lsp-fix.conf` with
   `[Service]` and `Environment=LV2_PATH=/home/<you>/.local/lib/lv2-lsp-fix`.
4. `systemctl --user daemon-reload && systemctl --user restart wireplumber`.

Rebuild after a Fedora lsp-plugins update, or delete the drop-in.

## Updating an existing install

### After `dnf upgrade`

Fedora updates leave the G15 kernel alone, and `update-m1n1` keeps the J613
m1n1, but the G15 Mesa and the VA-API driver link Fedora libraries (LLVM's
`libLLVM.so.N` disappears with every LLVM major version), and an lsp-plugins
update makes the patched speaker plugin stale. A grub2 update can also
replace the kernel options of every boot entry with Fedora's defaults: the
text-mode entry then starts the desktop, and Fedora's kernels load the display
driver. Before rebooting, run:

```sh
~/g15/m3-air-fedora-asahi/scripts/check-after-upgrade.sh
```

To find out *before* an upgrade whether it would break something:

```sh
~/g15/m3-air-fedora-asahi/scripts/check-after-upgrade.sh --before
```

It asks dnf what the upgrade would do, installs nothing, and names every
library that our drivers need and that would be gone, and updates that touch
the boot loader, the kernel or the speaker plugin.

The check only reads, and says for each FAIL what to rebuild. To have dnf run it
after every transaction instead (dnf5's actions plugin; dnf then ends with
one line, or with the full report when something broke):

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-upgrade-hook.sh   # --undo removes it
```

When you pull a newer version of this repository, run it again so the hook
uses the new check. Until the G15 Mesa is
rebuilt, `touch ~/.config/g15-plasma-cpu` keeps the session on the CPU
renderer (or boot Fedora's kernel). After a Fedora release upgrade, change
`FROM fedora:NN` in [container/Containerfile](container/Containerfile) and
rebuild the container before rebuilding Mesa (`podman rm -f g15-compiler`,
step 2, then in the container `meson setup --reconfigure` and `ninja install`
in `~/g15/mesa-src/build`, then `scripts/fix-mesa-runpath.sh`).

### From kernel 7.2.2 to 7.2.15

Earlier versions of this repository installed Linux 7.2.2. Its btrfs could
stop saving files: `is fixup with an empty fixup bitmap` in
`journalctl -k`, `Structure needs cleaning` from `sync`, each time after
Chrome had written its GPU cache. 7.2.15 is installed next to it, in
`/boot/g15-7.2.15` (about 70 MB free space needed in `/boot`) and with its own
boot entry. The Mesa build stays as it is.

1. Do [step 4](#4-switch-to-the-j613-kernel-branch-and-rebuild): fetch, build
   and install the modules into `~/g15/module-stage`.
2. Boot Fedora's own kernel. It must be the default entry; if you changed
   that: `sudo grubby --set-default=/boot/vmlinuz-$(uname -r)`.
3. Run the installers again (the last one only if you use the display setup,
   step 12):

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-kernel.sh ~/g15/kernel ~/g15/module-stage
sudo ~/g15/m3-air-fedora-asahi/scripts/install-plasma-session.sh ~/g15/mesa
sudo ~/g15/m3-air-fedora-asahi/scripts/install-display.sh ~/g15/m1n1-display/m1n1.bin ~/g15/kernel ~/g15/m3_gpu
```

The services now start on either kernel, so the 7.2.2 entry keeps working.
Kernel options you added to it yourself, and a text-mode entry, are not
carried over: copy them to the new entry. Once 7.2.15 has run well, remove
the old kernel: `/boot/g15`, `/usr/lib/modules/7.2.2-display-driver-g15`,
`/etc/g15/greeter-7.2.2-display-driver-g15.env` and the
`*-7.2.2-display-driver-g15*.conf` entries in `/boot/loader/entries`.

### Login screen on the GPU

After a logout the login screen (plasmalogin) draws on the CPU, which
stutters badly with two large screens. This puts it on the GPU:

```sh
~/g15/m3-air-fedora-asahi/scripts/install-greeter-gpu.sh ~/g15/mesa
```

It copies the OpenGL driver to `/usr/local/lib/g15-mesa`, because the login
screen cannot read your home folder. Run it again after every Mesa update and
after `install-plasma-session.sh`, which puts the CPU setting back. Back to
the CPU: `sudo touch /etc/g15/greeter-cpu`.

### New fixes from this repository

With kernel 7.2.15 installed, fetch the branches again and rebuild (steps 4 and 5), then install only the
changed modules:

```sh
git -C ~/g15/kernel/linux fetch https://github.com/Vorsokratiker/linux.git g15-j613-7.2.15
git -C ~/g15/kernel/linux checkout -f -B g15-j613-7.2.15 FETCH_HEAD
git -C ~/g15/mesa-src fetch https://github.com/Vorsokratiker/mesa.git g15-j613
git -C ~/g15/mesa-src checkout -f -B g15-j613 FETCH_HEAD
podman start g15-compiler
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= -j\$(nproc) modules dtbs"
sudo ~/g15/m3-air-fedora-asahi/scripts/install-module-fixes.sh ~/g15/kernel
podman exec g15-compiler ninja -C $HOME/g15/mesa-src/build install
~/g15/m3-air-fedora-asahi/scripts/fix-mesa-runpath.sh ~/g15/mesa
```

### Moving to a newer upstream

The branches make this a rebase: fetch the new upstream base, rebuild the
upstream part as `build.sh` does, then `git rebase --onto NEW_DISPLAY_COMMIT
OLD_DISPLAY_COMMIT g15-j613` (kernel; the display commit is "J613 external
display") or `--onto NEW_RENDER_COMMIT` (Mesa, "G15 render support"); git
shows conflicts in place.

For a stable release of the same series it is enough to merge the official
changes, as was done for 7.2.15: fetch the tags `v7.2.2` and `v7.2.15` from
kernel.org's stable tree and run `git merge-tree --write-tree
--merge-base=v7.2.2 g15-j613 v7.2.15`. Where it conflicts, compare with
Asahi's tag of the same version (`asahi-7.2.15-2`): Asahi's branch already had
some of the fixes in another form.

Always build with the rustc 1.98.1 toolchain on `PATH`, as above (the
container's `$RUST_1981` is not set in every `podman exec` session, so the
commands name the path): without it, `olddefconfig` records
the container's newer rustc in `.config`, and the Rust modules (the GPU
driver) are rebuilt with a compiler the installed kernel wasn't built with.
`install-module-fixes.sh --undo` restores the original modules.

To check what the GPU renders correctly in a browser, open
[tests/g15-browser-test.html](tests/g15-browser-test.html) (no network
needed). It renders into each target format and size, tests flat varyings,
draw parameters, stencil, transform feedback and MSAA by reading pixels back,
compares a GPU canvas with a CPU canvas, and shows CSS effects to check by
eye. Known gaps show as KNOWN with their row of the
[plan](docs/RENDERING-AND-NPU.md); "Copy results" copies the table.

## When something goes wrong

The normal Fedora entry keeps working (with the display setup it only gets
`module_blacklist=appledrm`), so you can boot it and read the failed boot's
logs from there:

```sh
journalctl --user -b -1 -u plasma-kwin_wayland     # your session's KWin
journalctl -b -1 -u g15-load                       # the driver load
journalctl -b -1 _UID=$(id -u plasmalogin)         # the login screen
```

| What you see | Cause and fix |
|---|---|
| The laptop resets before the login screen | The driver load crashed. Check the RAM size and the overlay addresses (step 4). |
| A small `_` cursor top left after logging in | KWin quit. "Found no render device" in its log: run `fix-mesa-runpath.sh` (step 5). "There are no outputs": KWin was sent to the GPU's own device instead of the screen; the generator in `files/` picks the right one. |
| Mouse trails on the login screen | The login wallpaper ran on the GPU and drew nothing. `install-plasma-session.sh` keeps it on the CPU. |
| One black bar on a mirrored external monitor flickers after opening the lid | KWin leaves the old picture in one screen buffer; install the effect in `files/kwin-mirrorbars`. |
| The laptop freezes while starting, after an update to kernel 0029 | Perhaps the power management processor: from the Fedora kernel, `sudo touch /etc/g15-load.no-pmp` leaves it off. `journalctl -b -1 -u g15-load` shows how far the start got. |
| A window stays empty | The G15 Mesa skipped its drawing. Run the app with `AGX_G15_TRACE_TARGET=1` to see why. |
| The desktop freezes | Probably a GPU hang. Only a reboot helps. |
| The camera app stays black; the kernel log shows `IO: timed out ... OPCODE 0x0101` | The camera fix isn't loaded (step 10). After a failed attempt the camera stays stuck until you reboot. |
| `Direct firmware load for apple/avd-fw-v4-t0.bin failed` | The decoder firmware is missing: `sudo dnf install avd-fw` (step 11). |
| No Linux entry starts after `install-display.sh` | Restore m1n1 from macOS or Recovery: [docs/RECOVERY.md](docs/RECOVERY.md). |
| Black desktop after login, login screen fine (display setup) | Hold the power button and start again: without `~/.config/g15-plasma-gpu` the next boot is on the CPU (Ctrl+Alt+F3 doesn't work there). "Failed to create gbm device" in the log means you switched renderers by logging out instead of rebooting. |
| Monitor works once, not after replugging | Kernel 0032 is missing (`dmesg` shows `received unhandled standard service message: 0 / 20`): update the kernel, or reboot with the hub connected. |
| A browser window stays empty and the desktop gets mouse trails | The browser renders on G15 without the emulation, e.g. started as `/usr/bin/firefox` instead of the launcher (step 13). |
| YouTube's picture lags behind the sound | CPU rendering can't keep up at 2560x1664: install the browser launcher (step 13). |
| Video in Chrome is green | The VA-API driver isn't patched (Chrome's frames stay empty): use `build-libva-v4l2-request.sh`, not Fedora's `libva-v4l2-request` package. |
| Video in Chrome breaks up into blocks at the start, `H9 00 error` in `journalctl -k` | AV1 reached the AVD: keep `V4L2R_DISABLE_AV1=1` in the launcher and block AV1 with enhanced-h264ify. |
| A page looks broken in Firefox or Chrome | Some drawing is still skipped on G15: `touch ~/.config/g15-browsers-cpu` and restart the browser to render on the CPU. |
| Monitor stays dark, `card*-DP-1` says `disconnected`, `spmi 1-0a: deferred probe pending` | The USB4/CIO modules are missing: `kernel-config-usb4.patch`, then `install-module-fixes.sh`. |
| `t8122: only HBR2 link setup is known (asked 3)` | Patch 0003 isn't in `appledrm.ko`. |
| Monitor dark, no link messages after `dcp_dptx_connect` | Flip the USB-C plug ([step 12](#12-external-display-and-brightness-optional-changes-the-boot-loader)). |
| No brightness control, `/sys/class/backlight` empty | The panel is on the boot framebuffer; brightness needs the display setup (step 12). |

**Use the CPU renderer for a while:** run `touch ~/.config/g15-plasma-cpu`
and reboot. Remove the file and reboot to go back to the GPU. Logging out and
in is not enough: the user services keep the old variables, and a GPU session
then fails with "Failed to create gbm device" for every device.

**Undo the GPU session:**

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-plasma-session.sh --undo
```

To remove everything, also delete `/boot/g15-7.2.15`,
`/usr/lib/modules/7.2.15-display-driver-g15`, `/etc/modprobe.d/g15.conf`,
`/etc/systemd/system/g15-load.service`, `/usr/local/sbin/g15-load`, `/etc/g15`
and the `*7.2.15-display-driver-g15.conf` entry in `/boot/loader/entries`
(`--undo` already removed the session generator
`/etc/systemd/user-environment-generators/70-g15-plasma`).

## Credits and license

The G15 kernel driver, the Mesa patch, `files/g15-load` and
`files/modprobe-g15.conf` come from
[vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu) (MIT, see
[NOTICE](NOTICE)). The display setup uses upstream's `display/` files
(`m1n1.patch`, `start`, `check-reservations.py`, `j613-display.service`) from
your m3_gpu checkout. The camera patch is based on work in
[omacom/linux-aurora](https://github.com/omacom/linux-aurora) (#134, #199,
#203) and, like the kernel file it changes, is GPL-2.0. Kernel fixes 0003
and 0004 are GPL-2.0 OR MIT, like `dptxep.c` and `apple_drv.c`; the Mesa fixes
are MIT, like Mesa. The libva-v4l2_request patch is GPL-3.0-or-later, like that
driver. The lsp-plugins patch is LGPL-3.0-or-later, like
lsp-plugins. Everything else here is MIT licensed, see
[LICENSE](LICENSE).

This project is not affiliated with, authorized or endorsed by Apple Inc.
Apple, Mac, MacBook Air, macOS and Apple Silicon are trademarks of Apple
Inc., registered in the U.S. and other countries; they are used here only to
name the hardware this software runs on. This repository contains no Apple
software or firmware: the firmware the drivers use is loaded from your own
macOS installation.
