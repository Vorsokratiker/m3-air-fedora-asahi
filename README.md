# Fedora Asahi on the 16 GB MacBook Air M3: GPU, camera, video decoding, external display and browsers

> [!WARNING]
> **Experimental, tested on one laptop.** This runs an early research GPU
> driver. A GPU hang freezes the desktop until you reboot. Keep Fedora's own
> kernel as the default boot entry (the scripts never change it), and don't
> use this on a machine you can't afford to reinstall.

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

| Change | Why |
|---|---|
| [patches/0001-g15-overlay-16gb-uat-regions.patch](patches/0001-g15-overlay-16gb-uat-regions.patch) | The GPU's four reserved memory regions sit at the top of RAM. Upstream hard-codes the 24 GB addresses (`0x105_fff7_0000…`); on 16 GB they are 8 GB lower (`0x103_fff7_0000…`). With the upstream values, loading the driver reset the laptop. |
| [patches/kernel-config-fedora-selinux.patch](patches/kernel-config-fedora-selinux.patch) | Fedora needs SELinux in the kernel. |
| [container/Containerfile](container/Containerfile) | A Fedora 45 build container with the exact Rust 1.98.1 the kernel needs. |
| [scripts/fix-mesa-runpath.sh](scripts/fix-mesa-runpath.sh) | KWin has the `cap_sys_nice` capability, so it ignores `LD_LIBRARY_PATH` and never found the G15 Mesa. This bakes the library path into the Mesa files. It also moves aside an old bundled `libexpat` that broke Python programs. |
| [scripts/install-kernel.sh](scripts/install-kernel.sh) | Installs the kernel, a dracut initramfs and a separate GRUB entry, *"Fedora Asahi – M3 GPU-Test"*. |
| [scripts/install-plasma-session.sh](scripts/install-plasma-session.sh) | Loads the driver at boot and runs your Plasma session on the GPU, plasmashell (panel, pop-ups, on-screen displays) included, while the login screen stays on the CPU. Removes the plasmashell CPU drop-in of earlier versions. |
| [scripts/g15-test-16gb.sh](scripts/g15-test-16gb.sh) | An optional step-by-step driver load on the text console, for the first test. |
| [patches/0002-isp-j613-camera-firmware-14.7.patch](patches/0002-isp-j613-camera-firmware-14.7.patch) | The camera was found but never delivered a picture ([AsahiLinux/linux#630](https://github.com/AsahiLinux/linux/issues/630)), on Fedora's kernel too. Two fixes from [omacom/linux-aurora](https://github.com/omacom/linux-aurora/pull/203): the M3's PMU address had an extra zero, and the device tree's temporal filter 1 yields no frames with firmware 14.7. |
| [patches/kernel-config-usb4.patch](patches/kernel-config-usb4.patch) | Builds the USB4/Thunderbolt and CIO reset drivers as modules, as Fedora's kernel does. Without them the USB-C port controllers wait forever for their `cio` supplier, so a monitor is never detected. |
| [patches/0003-drm-apple-dptx-hbr2-max-link-rate-t8122.patch](patches/0003-drm-apple-dptx-hbr2-max-link-rate-t8122.patch) | The M3's USB-C PHY only has a known HBR2 DisplayPort setup, but the display driver offered HBR3. With an HBR3-capable hub the link failed ("only HBR2 link setup is known (asked 3)"). |
| [patches/0004-drm-apple-no-10bit-formats-option.patch](patches/0004-drm-apple-no-10bit-formats-option.patch) | Adds `appledrm.no_10bit_formats`, which keeps the Apple display driver from offering 10-bit formats. No longer used: with mesa-0004 the G15 Mesa renders into the 10-bit buffers KWin picks, and `install-display.sh` no longer sets the option. Kept for a G15 Mesa without mesa-0004 (`KWIN_DRM_PREFER_COLOR_DEPTH` alone doesn't help: the driver has no "max bpc" property). |
| [patches/0005-brcmfmac-report-port-authorized-4way-offload.patch](patches/0005-brcmfmac-report-port-authorized-4way-offload.patch) | Backport of upstream's "wifi: brcmfmac: cfg80211: Report port_authorized for 4-way HS offload" (Janne Grunau). Fedora's wpa_supplicant 2.12 dropped the revert that kept Apple's Broadcom Wi-Fi working, so without it every WPA2 connection times out after associating. The stock Asahi kernel 7.3.4 already has it. |
| [patches/0006-drm-asahi-g15-small-depth-stencil-targets.patch](patches/0006-drm-asahi-g15-small-depth-stencil-targets.patch) | Lets the G15 driver take depth and stencil targets under one 16 KiB page per side (it refused depth under 64 px and stored stencil only from 128x128), together with mesa-0005. Qt Quick gives small windows such targets: plasmashell's 417x60 volume OSD stayed empty. Also accepts a 1x1 render with a depth buffer. |
| [patches/0007-drm-asahi-g15-uat-regions-from-boot-loader.patch](patches/0007-drm-asahi-g15-uat-regions-from-boot-loader.patch) | The overlay module takes the GPU's memory regions from the boot loader (m1n1-0001) instead of the hard-coded ones, so one kernel fits every RAM size. Without them it keeps patch 0001's 16 GB values; `dmesg` says which it used. |
| [patches/0008-drm-asahi-g15-compute-heaps.patch](patches/0008-drm-asahi-g15-compute-heaps.patch) | Puts compute's kernel objects (per-job buffers, the compute UMA pool and its page list) into heaps of their own, clear of the render path's fixed sections. Without it a render after a compute in the same process failed (EBUSY/ENOSPC). Needed by mesa-0008. |
| [patches/0009-drm-asahi-g15-compute-retire-window.patch](patches/0009-drm-asahi-g15-compute-retire-window.patch) | Compute waits out the firmware's retire window (300 us after the previous job) before reusing an event-control state, as renders already did. Without it back-to-back compute hung the GPU after 25 to 216 jobs. Needed by mesa-0008. |
| [patches/0010-drm-asahi-g15-event-control-counts.patch](patches/0010-drm-asahi-g15-event-control-counts.patch) | Sets each event-control state's count to its number of commands, as macOS does (1 for compute, 2 for a render's shared TA/3D state), and gives every count its own cache line. With that, renders and compute run back to back with no wait; the 300 us waits (`g15_reseed_min_age_us`, `g15_compute_reseed_min_age_us`) default to 0. glmark2 scores 1141 in a window on the GPU desktop. |
| [patches/0011-drm-asahi-g15-free-exited-clients-render-memory.patch](patches/0011-drm-asahi-g15-free-exited-clients-render-memory.patch) | Frees an exited render client's memory instead of leaking ~4.6 MB per process; its TVB windows only after 1.1 s, as macOS does (the tiling engine still writes there right after exit) |
| [patches/0012-drm-asahi-g15-ut-engagement-off.patch](patches/0012-drm-asahi-g15-ut-engagement-off.patch) | Turns off the firmware's UT engagement (q4 +0x7d0, macOS writes 1). With it on, the firmware's clock-check limiter kept the GPU at its lowest performance state on Linux; off, a 2048 matmul runs in 84 ms instead of 331 ms (about 4x), idle draw unchanged at 3.4 W. `asahi.g15_ut_engagement=1` restores the old behaviour. The GPU still runs at 0.74x its nominal clock (a hardware cycle skip, under investigation). |
| [patches/0013-drm-asahi-g15-fixed-sections-cleared-once.patch](patches/0013-drm-asahi-g15-fixed-sections-cleared-once.patch) | Clears a client's R9 fixed sections once instead of before every render (`g15_persist_fixed` 2 -> 1). The per-render clear zeroed ~7 MiB inside the device job slot, ~235 µs of a small render's ~650 µs. glmark2-es2-gbm 687 -> 1120; 0 errors in 70,458 jobs. `asahi.g15_persist_fixed=2` restores the old behaviour. |
| [patches/0014-drm-asahi-g15-compute-quiet-logs.patch](patches/0014-drm-asahi-g15-compute-quiet-logs.patch) | Ordinary compute jobs no longer print ~21 kernel log lines each (renders printed none). A small compute job takes ~190-210 µs instead of ~240 µs (12 log lines in 6,000 jobs instead of ~126,000), and the kernel log keeps real errors instead of only the last ~100 jobs. mix 500 0.39 s, glmark2-es2-gbm 1167, 0 errors in 69k jobs. `asahi.g15_render_trace=1` prints them again. |
| [patches/0015-drm-asahi-g15-compute-jobs-in-flight.patch](patches/0015-drm-asahi-g15-compute-jobs-in-flight.patch) | Lets up to 3 ordinary compute jobs of one client wait on the firmware ring behind the running one, as macOS does, instead of one GPU job at a time; fixes the UMA coherency epoch for a queued command (it repeated the running one's value and the firmware timed out). A small compute job takes ~80 µs instead of ~200 µs, `mix 500` 0.40 → 0.32 s; 277,000 jobs with four clients at once, 0 errors. Renders still run one at a time. `asahi.g15_inflight=1` restores the old behaviour; debugfs `asahi/g15_inflight` changes it at run time. |
| [patches/0016-drm-asahi-g15-renders-in-flight.patch](patches/0016-drm-asahi-g15-renders-in-flight.patch) | Lets the next render of a queue start while the previous one still runs (up to 2 in flight), as macOS does on one TA/3D queue pair, with per-render copies of the queue state that was shared. Also keeps an exited client's render page pool for about a second: after overlapped renders the GPU writes the pool's last returned pages back only when the next client renders, and freeing it at exit killed the firmware. glmark2-es2-gbm ~1150 → 2508 with the desktop on the CPU, 2184 beside the GPU desktop (0015: 1121-1319); 25 overlapped program exits, 735,000 jobs, 0 errors. `asahi.g15_render_inflight=1` restores the old behaviour; debugfs `asahi/g15_render_inflight` changes it at run time. |
| [patches/0017-drm-asahi-get-time-counter-frequency.patch](patches/0017-drm-asahi-get-time-counter-frequency.patch) | The GPU clock ioctl (`DRM_IOCTL_ASAHI_GET_TIME`) converted the CPU counter with the GPU's 24 MHz base clock, but the M3's counter runs at 1 GHz (`CNTFRQ_EL0`), so every timestamp was 41.67 times too large (94,643 s instead of 2,271 s). It now uses the counter's own frequency. The G15 timer queries of mesa-0016 don't need it. |
| [patches/m1n1-0001-t8122-gpu-regions.patch](patches/m1n1-0001-t8122-gpu-regions.patch) | m1n1 skipped the GPU on the M3 ("unsupported chip"). It now copies the GPU memory regions from Apple's device tree into `/chosen` (`asahi,gpu-uat-*`) for patch 0007. `build-m1n1-display.sh` includes it. |
| [patches/mesa-0002-g15-offer-renderable-modifiers.patch](patches/mesa-0002-g15-offer-renderable-modifiers.patch) | On G15, Mesa offers only the buffer layouts it renders to (linear and uncompressed GPU-tiled, not compressed), so KWin can use modifiers on the Apple display driver. Without it, set `touch ~/.config/g15-plasma-no-modifiers`. |
| [patches/mesa-0003-g15-pad-thin-tiled-targets.patch](patches/mesa-0003-g15-pad-thin-tiled-targets.patch) | Pads narrow GPU-tiled textures to the size the G15 kernel checks; rendering into a texture up to 16 px wide and taller than 128 px (Firefox draws such a 3x766 target) failed with EINVAL and aborted the program. |
| [patches/mesa-0004-g15-more-render-target-formats.patch](patches/mesa-0004-g15-more-render-target-formats.patch) | Lets G15 render into R8, RG8, A8 and RGB10A2 textures (it rendered only RGBA8/BGRA8); they keep RGBA8's tile layout, so only Mesa's format checks change. Replaces `ASAHI_G15_PROMOTE`. |
| [patches/mesa-0005-g15-small-depth-stencil-targets.patch](patches/mesa-0005-g15-small-depth-stencil-targets.patch) | Pads G15 depth and stencil buffers to whole 16 KiB pages and admits targets under one page per side; needs kernel patch 0006. |
| [patches/mesa-0006-g15-stencil-only-targets.patch](patches/mesa-0006-g15-stencil-only-targets.patch) | Admits stencil-only depth/stencil attachments (a bare S8 buffer) on G15. Chrome's accelerated canvas clips with them; without it everything drawn inside `clip()` went missing. |
| [patches/mesa-0007-g15-transform-feedback.patch](patches/mesa-0007-g15-transform-feedback.patch) | Admits Mesa's transform-feedback capture shader on G15. Without it the capture draws were dropped and transform feedback returned stale data. |
| [patches/mesa-0008-g15-compute-in-gl-contexts.patch](patches/mesa-0008-g15-compute-in-gl-contexts.patch) | Compute shaders in ordinary GL contexts (opt-in with `ASAHI_G15_GL_COMPUTE=1` until mesa-0014 made it the default); each dispatch is its own submission. Also fixes the separate compute mode, which failed at context creation. |
| [patches/mesa-0009-g15-wider-compute.patch](patches/mesa-0009-g15-wider-compute.patch) | Widens G15 compute: many workgroups, workgroups up to 1024 invocations, several buffers and uniforms, threadgroup memory up to 1 KiB with barriers, atomics. Tested with a tiled 1024x1024 matrix multiply. `ASAHI_G15_COMPUTE_ALLOW=none` returns to the minimal gate. |
| [patches/mesa-0010-g15-compute-spills.patch](patches/mesa-0010-g15-compute-spills.patch) | Admits compute shaders with register spills and private arrays, only with an explicit `scratch` in `ASAHI_G15_COMPUTE_ALLOW` (not in the defaults, not in `all`). |
| [patches/mesa-0011-g15-spills-default.patch](patches/mesa-0011-g15-spills-default.patch) | Spills on by default (up to 32 KiB per thread), retested on kernel patch 0009; a compute shader the compiler refuses no longer crashes the dispatch. |
| [patches/mesa-0012-g15-threadgroup-memory-32k.patch](patches/mesa-0012-g15-threadgroup-memory-32k.patch) | Threadgroup memory up to 32 KiB per workgroup (was 1 KiB); the launch record's size field continues into a third byte. Checked with a cross-invocation pattern test and a deliberately undersized negative control. |
| [patches/mesa-0013-g15-compiler-loops.patch](patches/mesa-0013-g15-compiler-loops.patch) | Faster compute loops: loop-invariant uniforms and constants are hoisted out of loops, and loop-carried values keep their register (FMA/FADD/FMUL/IADD may reuse a dying source), so the loop end needs no copies. An 8-FMA loop runs about twice as fast; piglit unchanged. Off with `AGX_APPLE9_NO_LICM=1` / `AGX_APPLE9_NO_EARLY_KILL=1`. |
| [patches/mesa-0014-g15-gl-compute-default.patch](patches/mesa-0014-g15-gl-compute-default.patch) | Compute in GL contexts is on by default (`ASAHI_G15_GL_COMPUTE=0` turns it off). Mesa copies textures and buffers with small compute shaders; without compute each copy printed "Experimental G15 mode rejects shader stage MESA_SHADER_COMPUTE" and fell back to the CPU (glmark2's terrain scene: five times in `glGenerateMipmap`). Advertised GL versions unchanged; 16 piglit copy and mipmap tests give the same results on and off. |
| [patches/mesa-0015-g15-compute-chains.patch](patches/mesa-0015-g15-compute-chains.patch) | Dependent compute dispatches share one job: `glMemoryBarrier` no longer sends a compute job off on G15 (each dispatch record already ends in a full GPU barrier; `ASAHI_G15_COMPUTE_BARRIER_FLUSH=1` restores it), and a job is split at the kernel's 64 KiB stream limit instead of failing with EINVAL after 1489 dispatches. 2000 dependent dispatches: 2000 jobs at 75 µs each before, now 2 jobs at 8 µs. |
| [patches/mesa-0016-g15-timer-queries.patch](patches/mesa-0016-g15-timer-queries.patch) | Timer queries on G15 (`GL_EXT_disjoint_timer_query`, `GL_ARB_timer_query`), timed from the submission to the moment the job's fence signals, on `CLOCK_MONOTONIC`; G15 jobs carry no firmware timestamps. Without them KWin timed compositing on the CPU, a few CPU hiccups pushed its estimate to 9-15 ms, and it composited up to a frame before vblank: windows and video reached the panel about one refresh late (31 ms from commit to scanout), so video in Chrome looked behind its audio. Piglit's five timer-query tests pass (were skipped), other tests unchanged. KWin uses it after the next login. |
| [patches/mesa-0001-g15-browser-emulation.patch](patches/mesa-0001-g15-browser-emulation.patch) | Mesa emulation so browsers render on G15. On by default, qualified with piglit: the draw-parameters table and flat varyings. Opt-in through environment variables: 1- and 2-channel 8-bit textures stored as RGBA8, a minimum render size, and fake robustness and multisampling for Chrome's ANGLE. |
| [scripts/install-browser-launchers.sh](scripts/install-browser-launchers.sh), [files/g15-browser.in](files/g15-browser.in) | Makes the normal Firefox and Google Chrome (menu entries and commands, normal profiles) start with the right variables and switches; on another kernel they start as usual. |
| [files/kbd-backlight-auto](files/kbd-backlight-auto), [files/kbd-backlight-auto.service](files/kbd-backlight-auto.service) | Keyboard backlight as on macOS. Linux kept it at brightness 0 (the M3 Air has no keyboard-light keys). The service follows the ambient light sensor (full level at 3 lux or less, off from about 150 lux), turns the light off after 30 s without input and while the screen is off; KDE's keyboard brightness slider sets the full level. Install: `install -m 755 files/kbd-backlight-auto /usr/local/libexec/`, `install -m 644 files/kbd-backlight-auto.service /etc/systemd/system/`, `systemctl enable --now kbd-backlight-auto`. Settings: `/etc/kbd-backlight-auto.conf` (`LUX_FULL`, `LUX_OFF`, `IDLE_S`, `DEFAULT`). |
| [patches/lsp-plugins-0001-loud-comp-latency.patch](patches/lsp-plugins-0001-loud-comp-latency.patch) | Audio ahead of the picture in Chrome on the speakers. asahi-audio's speaker filter uses LSP's loudness compensation, which after every start reported 7680 samples of latency instead of 1024: the speaker sink claimed 165 ms where the real delay is 26 ms, and Chrome, which subtracts it, showed video about 130 ms behind its audio, each time playback started after the speakers had gone idle (seeking re-synced it). With the patch the sink reports 1264 samples after every start; the sound itself is unchanged. Build: `dnf download --source lsp-plugins`, unpack, `git apply` the patch in `lsp-plugins/`, then in the build container (with `dnf builddep lsp-plugins.spec`) `make config FEATURES=lv2 PREFIX=/usr LIBDIR=/usr/lib64 && make`. Install for WirePlumber only, Fedora's files untouched: make `~/.local/lib/lv2-lsp-fix` with links to every bundle in `/usr/lib64/lv2` except `lsp-plugins.lv2`, and a `lsp-plugins.lv2` there with links to its files except `lsp-plugins-lv2.so`, plus the built `.build/target/lsp-plugin-fw/lsp-plugins-lv2.so`; add `~/.config/systemd/user/wireplumber.service.d/lv2-lsp-fix.conf` with `[Service]` and `Environment=LV2_PATH=/home/<you>/.local/lib/lv2-lsp-fix`; `systemctl --user daemon-reload && systemctl --user restart wireplumber`. Rebuild after a Fedora lsp-plugins update, or delete the drop-in. |
| [patches/libva-v4l2-request-0001-apple-avd-chrome.patch](patches/libva-v4l2-request-0001-apple-avd-chrome.patch), [scripts/build-libva-v4l2-request.sh](scripts/build-libva-v4l2-request.sh) | Fixes megi's VA-API driver for V4L2 stateless decoders so Chrome decodes video on the M3's AVD: frames Chrome imports before decoding stayed empty (green), AV1 buffers in Chrome's order were dropped, a teardown race crashed ffmpeg. Fedora's packaged version is from 2019 and doesn't work. |
| [scripts/install-module-fixes.sh](scripts/install-module-fixes.sh) | Puts the rebuilt camera, display and USB4 modules into a G15 kernel you already installed. |
| [scripts/build-m1n1-display.sh](scripts/build-m1n1-display.sh) | Builds Fedora's own m1n1 plus upstream's display patch and m1n1-0001 (GPU memory regions) in a throwaway container, with Fedora's spec and flags. |
| [scripts/backup-boot.sh](scripts/backup-boot.sh), [docs/RECOVERY.md](docs/RECOVERY.md) | Backs up the boot loader, including a copy that macOS or Recovery can restore without Linux, and the steps to do that. |
| [scripts/install-display.sh](scripts/install-display.sh) | The Fedora version of upstream's display installer (which targets Arch's mkinitcpio): the m1n1 and device trees via Fedora's `update-m1n1`, the startup service, and per-entry kernel options. |

## Status

Tested 2026-11-29 on a MacBook Air M3 13", 16 GB RAM, 512 GB, 10-core GPU,
Fedora Asahi Remix 45, Plasma 6.8:

- The driver loads with `crashed=0` and KWin composites on the GPU. KWin's
  support information reports `OpenGL ES 3.0 Mesa 26.3.0-devel`, renderer
  `Apple M3 (G15G C0)`. plasmashell renders on the GPU too.
- Without the display setup (step 12), the picture goes to the panel
  through `simpledrm`, the basic boot framebuffer, and KWin copies each frame
  from the GPU to it. There is no brightness control then.
- `es2gears_wayland` runs at about 50 FPS.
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
  Firefox and Chrome (step 13 points their normal entries at the GPU). The Chrome GPU process dropped
  from 94 % of one core (its CPU mode) to about 26 %, Firefox from about 140 %
  to 36 %. No GPU faults in testing, but two of the admitted features had
  never run on this hardware before; a GPU hang is possible. Some drawing is
  still skipped (tiled RGBA8 targets, very narrow depth buffers, compute), so
  some pages may show gaps.
- **Hardware video decoding in Chrome** (step 13): YouTube (VP9) is decoded
  on the AVD; Chrome's decoding process dropped from 35-39 % to 6 % of one
  core. YouTube's AV1 streams make the AVD fail ("H9 00 error"), so AV1 is
  not offered in hardware and YouTube is told to send VP9 (extension below).
- **External display limits:** the monitor is only detected on the **first**
  plug after each boot (before or after booting); after unplugging it takes a
  reboot. Only one USB-C plug orientation gives a picture; in the other one
  the hub's USB devices come up but no picture.
- **Known problems:** the G15 Mesa silently skips drawing it doesn't support,
  so some KWin effects may come out blank. Shutting down has hung once, after
  the system log had already stopped.

All of upstream's [known limits](https://github.com/vartia-ai/m3_gpu/blob/main/docs/g15-spec/70-known-limits.md)
apply too: GLES 3.0 / desktop GL 2.1, one GPU job at a time, no GPU suspend.

The pieces the G15 driver needs so that the workarounds here can go,
including a compute path, and what the Neural Engine could take over:
[docs/RENDERING-AND-NPU.md](docs/RENDERING-AND-NPU.md). Two checks help decide
which fixes come first, and neither changes a setting: the counter snippet
in [section 1](docs/RENDERING-AND-NPU.md#1-one-job-at-a-time-and-the-wait-after-each-render)
measures how long renders wait for the previous one, and the plasmashell
trace in [section 3](docs/RENDERING-AND-NPU.md#3-depth-and-stencil) shows
which targets the G15 Mesa refuses.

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

### 4. Apply the 16 GB, camera and display fixes and rebuild the modules

Upstream's `build.sh` checks that the source matches what was tested, so the
patches go in after the first build. Only `g15_dt_overlay.ko`, the camera
module `apple-isp.ko` and the display module `appledrm.ko` change. The device
trees are built too; the external display (step 12) needs them.

```sh
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0001-g15-overlay-16gb-uat-regions.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0002-isp-j613-camera-firmware-14.7.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0003-drm-apple-dptx-hbr2-max-link-rate-t8122.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0004-drm-apple-no-10bit-formats-option.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0005-brcmfmac-report-port-authorized-4way-offload.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0006-drm-asahi-g15-small-depth-stencil-targets.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0007-drm-asahi-g15-uat-regions-from-boot-loader.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0008-drm-asahi-g15-compute-heaps.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0009-drm-asahi-g15-compute-retire-window.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0010-drm-asahi-g15-event-control-counts.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0011-drm-asahi-g15-free-exited-clients-render-memory.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0012-drm-asahi-g15-ut-engagement-off.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0013-drm-asahi-g15-fixed-sections-cleared-once.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0014-drm-asahi-g15-compute-quiet-logs.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0015-drm-asahi-g15-compute-jobs-in-flight.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0016-drm-asahi-g15-renders-in-flight.patch
git -C ~/g15/kernel/linux apply ~/g15/m3-air-fedora-asahi/patches/0017-drm-asahi-get-time-counter-frequency.patch
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= -j\$(nproc) modules dtbs"
podman exec g15-compiler bash -c "make -C $HOME/g15/kernel/linux O=$HOME/g15/kernel/build \
    LOCALVERSION= INSTALL_MOD_PATH=$HOME/g15/module-stage modules_install"
```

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

Then add this repository's Mesa patches and rebuild: mesa-0002 lets KWin
use buffer modifiers on the Apple display driver (step 12), mesa-0003 lets
programs render into narrow textures, mesa-0001 lets browsers render on the
GPU (step 13). `build.sh` must not run again
afterwards: it re-applies its own patch and stops if the tree has other
changes, so rebuild with `ninja`:

```sh
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0002-g15-offer-renderable-modifiers.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0003-g15-pad-thin-tiled-targets.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0001-g15-browser-emulation.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0004-g15-more-render-target-formats.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0005-g15-small-depth-stencil-targets.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0006-g15-stencil-only-targets.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0007-g15-transform-feedback.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0008-g15-compute-in-gl-contexts.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0009-g15-wider-compute.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0010-g15-compute-spills.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0011-g15-spills-default.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0012-g15-threadgroup-memory-32k.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0013-g15-compiler-loops.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0014-g15-gl-compute-default.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0015-g15-compute-chains.patch
git -C ~/g15/mesa-src apply ~/g15/m3-air-fedora-asahi/patches/mesa-0016-g15-timer-queries.patch
podman exec g15-compiler ninja -C $HOME/g15/mesa-src/build install
~/g15/m3-air-fedora-asahi/scripts/fix-mesa-runpath.sh ~/g15/mesa
```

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
sudo grubby --update-kernel=/boot/g15/Image --remove-args="systemd.unit=graphical.target rhgb quiet" \
    --args="systemd.unit=multi-user.target ignore_loglevel"
# reboot, pick "Fedora Asahi – M3 GPU-Test", log in, then:
sudo ~/g15/m3-air-fedora-asahi/scripts/g15-test-16gb.sh
```

A line `G15 driver loaded` with `crashed=0` means the driver works. Reboot
into Fedora's normal entry afterwards.

### 8. Run Plasma on the GPU

Under the normal Fedora kernel:

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-plasma-session.sh ~/g15/mesa
```

Reboot, pick **"Fedora Asahi – M3 GPU-Test"** and log in with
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

If the monitor stays dark, flip the USB-C plug: the M3 PHY code only knows
one orientation. Then try the GPU session:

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

**Replugging** doesn't work yet: after the first unplug of a boot, the
external display controller's firmware never finds the hub's DP-to-HDMI
converter again (no `AppleDCPDP2HDMI` service), although the PHY, the
USB-C controller and the hot-plug signal all behave exactly as on the first
plug. With `appledrm.soft_poweroff_ext=0` the controller at least powers down
cleanly on unplug and reacts to the next plug, but still finds no sink.
Suspects: the PHY's DisplayPort block not being reset after the HBR2 setup,
or the USB 3 side of the hub (every unplug logs "Failed to lock
pipehandler"; upstream's test adapter had no USB 3).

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
| `ASAHI_G15_FAKE_MSAA=1` (Chrome) | ANGLE offers ES 3.0 only with `MAX_SAMPLES >= 4`; G15 has none, so multisampled buffers are created single-sampled (no anti-aliasing). |
| Firefox: `gfx.webrender.all`, `gfx.webrender.compositor=false` | GPU renderer, one window buffer. |
| Chrome: `--force-color-profile=srgb` | No half-float layers (G15 has no RGBA16F render target yet). Page content and canvases are drawn on the GPU since mesa-0006; before it, `--disable-gpu-rasterization` and `--disable-accelerated-2d-canvas` kept them on the CPU, because Skia's stencil paths and canvas clips need stencil-only targets. |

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

## Updating an existing install

If your G15 kernel was installed before the camera, display, USB4 or Wi-Fi fixes,
add them to the existing build and install only the changed modules:

```sh
cd ~/g15/kernel/linux
git apply ~/g15/m3-air-fedora-asahi/patches/0002-isp-j613-camera-firmware-14.7.patch
git apply ~/g15/m3-air-fedora-asahi/patches/0003-drm-apple-dptx-hbr2-max-link-rate-t8122.patch
git apply ~/g15/m3-air-fedora-asahi/patches/0004-drm-apple-no-10bit-formats-option.patch
git apply ~/g15/m3-air-fedora-asahi/patches/0005-brcmfmac-report-port-authorized-4way-offload.patch
git apply ~/g15/m3-air-fedora-asahi/patches/0006-drm-asahi-g15-small-depth-stencil-targets.patch
scripts/config --file ../build/.config -m USB4 -m USB4_APPLE_SOC -m RESET_APPLE_CIO
podman start g15-compiler
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= olddefconfig"
podman exec g15-compiler bash -c "PATH=/root/.rustup/toolchains/1.98.1-aarch64-unknown-linux-gnu/bin:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= -j\$(nproc) modules dtbs"
sudo ~/g15/m3-air-fedora-asahi/scripts/install-module-fixes.sh ~/g15/kernel
```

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
| The volume/brightness pop-up (or another Plasma pop-up) is an empty box | The G15 kernel or Mesa lacks patch 0006 / mesa-0005: G15 then refuses depth targets under 64 pixels on a side (the volume OSD is 417x60). Apply both, or as a stopgap put plasmashell on the CPU with a drop-in for `plasma-plasmashell.service` that sets `QT_QUICK_BACKEND=software` (see the git history for `files/g15-plasmashell-cpu.conf`). |
| An app started from the panel or menu shows `failed to create dri2 screen` / a blank window, but works from `env -u LIBGL_ALWAYS_SOFTWARE -u MESA_LOADER_DRIVER_OVERRIDE` | An older version of the plasmashell fix set `LIBGL_ALWAYS_SOFTWARE`, which every app launched from the panel inherits. Re-run `install-plasma-session.sh` (the fix now uses `QT_QUICK_BACKEND=software`) and reboot. |
| Wi-Fi associates but `Authentication with … timed out` (wpa_supplicant 2.12 or later) | The G15 kernel's brcmfmac lacks the upstream fix that reports `port_authorized` after the firmware's 4-way handshake. Apply patch 0005, rebuild modules and run `install-module-fixes.sh`. |
| A window stays empty | The G15 Mesa skipped its drawing. Run the app with `AGX_G15_TRACE_TARGET=1` to see why. |
| The desktop freezes | Probably a GPU hang. Only a reboot helps. |
| The camera app stays black; the kernel log shows `IO: timed out ... OPCODE 0x0101` | The camera fix isn't loaded (step 10). After a failed attempt the camera stays stuck until you reboot. |
| `Direct firmware load for apple/avd-fw-v4-t0.bin failed` | The decoder firmware is missing: `sudo dnf install avd-fw` (step 11). |
| No Linux entry starts after `install-display.sh` | Restore m1n1 from macOS or Recovery: [docs/RECOVERY.md](docs/RECOVERY.md). |
| Black desktop after login, login screen fine (display setup) | Hold the power button and start again: without `~/.config/g15-plasma-gpu` the next boot is on the CPU (Ctrl+Alt+F3 doesn't work there). In the log: "G15 colour target refused: b10g10r10a2" means the G15 Mesa lacks mesa-0004 (rebuild with it, or boot with `appledrm.no_10bit_formats=1` from patch 0004); refused tiled/compressed targets mean the G15 Mesa lacks mesa-0002 (rebuild with it, or `touch ~/.config/g15-plasma-no-modifiers` and reboot); "Failed to create gbm device" means you switched renderers by logging out instead of rebooting. |
| Monitor works once, not after replugging | Known limit (step 12): reboot with the hub connected. |
| A browser window stays empty and the desktop gets mouse trails | The browser renders on G15 without the emulation, e.g. started as `/usr/bin/firefox` instead of the launcher (step 13). |
| YouTube's picture lags behind the sound | CPU rendering can't keep up at 2560x1600: install the browser launcher (step 13). |
| Video in Chrome is green | The VA-API driver isn't patched (Chrome's frames stay empty): use `build-libva-v4l2-request.sh`, not Fedora's `libva-v4l2-request` package. |
| Video in Chrome breaks up into blocks at the start, `H9 00 error` in `journalctl -k` | AV1 reached the AVD: keep `V4L2R_DISABLE_AV1=1` in the launcher and block AV1 with enhanced-h264ify. |
| A page looks broken in Firefox or Chrome | Some drawing is still skipped on G15: `touch ~/.config/g15-browsers-cpu` and restart the browser to render on the CPU. |
| Monitor stays dark, `card*-DP-1` says `disconnected`, `spmi 1-0a: deferred probe pending` | The USB4/CIO modules are missing: `kernel-config-usb4.patch`, then `install-module-fixes.sh`. |
| `t8122: only HBR2 link setup is known (asked 3)` | Patch 0003 isn't in `appledrm.ko`. |
| Monitor dark, no link messages after `dcp_dptx_connect` | Flip the USB-C plug (only one orientation works). |
| No brightness control, `/sys/class/backlight` empty | The panel is on the boot framebuffer; brightness needs the display setup (step 12). |

**Use the CPU renderer for a while:** run `touch ~/.config/g15-plasma-cpu`
and reboot. Remove the file and reboot to go back to the GPU. Logging out and
in is not enough: the user services keep the old variables, and a GPU session
then fails with "Failed to create gbm device" for every device.

**Undo the GPU session:**

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-plasma-session.sh --undo
```

To remove everything, also delete `/boot/g15`,
`/usr/lib/modules/7.2.2-display-driver-g15`, `/etc/modprobe.d/g15.conf` and
the `*7.2.2-display-driver-g15.conf` entry in `/boot/loader/entries`.

## Credits and license

The G15 kernel driver, the Mesa patch, `files/g15-load` and
`files/modprobe-g15.conf` come from
[vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu) (MIT, see
[NOTICE](NOTICE)). The display setup uses upstream's `display/` files
(`m1n1.patch`, `start`, `check-reservations.py`, `j613-display.service`) from
your m3_gpu checkout. The camera patch is based on work in
[omacom/linux-aurora](https://github.com/omacom/linux-aurora) (#134, #199,
#203) and, like the kernel file it changes, is GPL-2.0. Patches 0003 and
0004 are GPL-2.0 OR MIT, like `dptxep.c` and `apple_drv.c`; the Mesa patch is
MIT, like Mesa. The libva-v4l2_request patch is GPL-3.0-or-later, like that
driver. The lsp-plugins patch is LGPL-3.0-or-later, like
lsp-plugins. Everything else here is MIT licensed, see
[LICENSE](LICENSE).
