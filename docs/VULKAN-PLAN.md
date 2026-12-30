# Plan: our own Vulkan driver for the M3 GPU (row 11)

Written 2026-12-29 as a work order for an agent session. Read it whole before
the first change. Where it says "read first", do that before writing code:
the plan names the places, it does not replace reading them.

## 1. Goal and decisions already made

- **Goal:** a Vulkan driver for the G15 (M3, J613) inside our own Mesa fork,
  good enough for DXVK and native Vulkan games. The user's target titles are
  Doom (2016), Doom Eternal and BioShock Infinite.
- **Decided by the user (2026-12-29), do not reopen:** we build it ourselves,
  from Honeykrisp (`src/asahi/vulkan`, prefix `hk_`) on top of our Apple9
  compiler and our kernel driver. We do not install Aurora Silicon and do not
  port its driver (Borealis) wholesale.
- **Aurora is the blueprint.** Its Vulkan driver runs on the same shader
  instruction set (their name: AGX3B = G15/G16/G17P). Use it to learn
  encodings, state layouts, feature gates and test ideas (section 5). Its
  kernel interface, its compiler and its firmware base (27.2; ours is 14.8.3)
  differ from ours, so its code does not drop in.
- **Not part of this plan:** ray tracing, mesh shaders, video, sparse
  resources, the M4/M5 chips, upstreaming.

## 2. State on 2026-12-29 (checked)

| Fact | Where |
|---|---|
| No Vulkan work exists. Branch `g15-vulkan` points at the same commit as `g15-j613` (349f56d, mesa-0083). The worktree `mesa-vk` does not exist yet. | `~/codex/g15-build/mesa-src` |
| Honeykrisp refuses the G15: `VK_ERROR_INCOMPATIBLE_DRIVER` when `g15_compute` or `g15_graphics` is set. | `src/asahi/vulkan/hk_physical_device.c:1260` |
| Honeykrisp is about 19,000 lines and uses only the older generation's interfaces: `agx_usc_*` (42 uses), `agx_ppp_*` (38), `libagx_*` helper programs (50), `agx_bg_eot` (8), `agx_compile_shader_nir` (2). None of it calls Apple9 code. | `src/asahi/vulkan/*.c` |
| The Apple9 compiler is in the shared library already: about 24,000 lines, entry points `agx_compile_apple9_tiny` (compute), `agx_compile_apple9_vertex_inputs`, `agx_compile_apple9_fragment_mrt`. | `src/asahi/compiler/agx_compile_apple9.h` |
| The Apple9 draw, launch and compute-dispatch encoders are **in the GL driver's directory**, not in the shared library, so Honeykrisp cannot link them yet. | `src/gallium/drivers/asahi/agx_apple9.c` (1323 lines), `agx_apple9_launch.c`, `agx_apple9.h` |
| The GL driver's G15 logic around them (resource tables, texture and sampler upload, tile reload/store draws, draw gating, submission) is mixed into the GL state code. | `agx_state.c` lines 1599-2150, 4086-4200, 6073-6560, 6555-7560; `agx_blit.c:980-1060`; `agx_batch.c:776-1060`; `agx_pipe.c:1438-1530` |
| Helper programs (libagx) already compile for Apple9 at run time, but only when the chip is G16G; on G15 the GL driver refuses them ("Experimental G15 cannot execute precompiled helpers"). | `src/asahi/lib/agx_bg_eot.c:253-305`, `agx_state.c:4149-4156` |
| The GL driver on G15 refuses: indirect draws, geometry and tessellation shaders, pipeline-statistics and primitives-generated queries, advanced blend. | `agx_g15_draw_unsupported`, `agx_state.c:6588-6645` |
| Textures on G15: no compressed layouts, no view with `first_layer != 0`, no cube arrays, no block-compressed (BC/ETC/ASTC) formats in the supported list. | `agx_apple9_texture_view_supported` (`agx_state.c:6086`), `agx_apple9_texture_format_supported` (`agx_apple9.c:~595`) |
| Kernel: one render = one layer (`shape.layers = 1`); a submission holds either a render or a compute job, never both; all contexts of a device share one kernel queue; timestamps are not available; an endless shader needs a reboot (row 9). | `drivers/gpu/drm/asahi/queue/g15_render_job.rs:2607`, `agx_batch.c:786`, `src/asahi/lib/agx_device.c:979` |
| The Mesa build has `vulkan-drivers=[]`. The loader, `vulkaninfo`, `vkcube` and lavapipe (`lvp_icd`) are installed; `deqp-vk` is not. | `mesa-src/build/meson-info`, `/usr/share/vulkan/icd.d` |
| Fedora's own `asahi_icd.aarch64.json` is installed and fails on our kernel. Tests must select our driver file explicitly. | `/usr/share/vulkan/icd.d` |
| Aurora reference checkout (blob-less clone; reading a file fetches it from GitHub): Mesa at c981b85, Linux at 5ebe6c2. | `~/codex/g15-build/aurora-ref/{mesa,linux}` |

**Progress**

| Step | State |
|---|---|
| M0 setup | done 2026-12-29. Driver builds, the three programs pass on lavapipe, ours is refused at the G15 check (seen in gdb). |
| M1 step 1 (move the encoders) | done, mesa-0086; GL objects unchanged except assertion paths |
| M1 step 2 (extract from the GL state code) | done: texture, image and sampler records (mesa-0085), tile reload/store shaders (mesa-0087), system values, buffer table, dispatch emission (mesa-0088). The GL clear is Gallium's generic blitter shader; Vulkan needs its own clear shader (M3). |
| M1 exit test (GL on the GPU) | done 2026-12-29: 0 of 5920 piglit tests differ, OpenCL `cltest` passes, 0 GPU errors. `g15-j613` moved to mesa-0088 (source only, not built or installed). |
| M2 code | done: mesa-0089 (compiler fix, also for GL), vk-0001 (fake G15), vk-0002 (compute driver). 1231 of 1259 llama.cpp shaders compile and submit on the fake G15. |
| M2 exit test (first Vulkan jobs on the GPU) | done 2026-12-29: `vkinfo`, `vkcompute`, `vkbuffer` pass, no GPU errors. `~/codex/g15-build/vkreal.sh PROGRAM` runs on the real GPU and reports errors. |
| M3 code | done 2026-12-29: vk-0003 (render passes, draws, submission; the fake G15 checks renders like the kernel). The triangle of `vktri` gives the same records as the OpenGL driver (`gltri`, compare with `dumpcmp.py`) except for addresses and API conventions. One RGBA8 target, optional D32F depth, triangles; no textures, blending, stencil, MSAA or indirect draws yet. |
| M3 exit test (first render on the GPU) | done 2026-12-29: `vktri -l` plain, indexed, with depth, clear only and with 4000 draws in one render matches lavapipe (at most 1 of 255 off); 4600 more rounds identical, memory stable, no GPU errors. Triangle fans are untested. |
| M4 (windows) | done on the CPU-rendered desktop, 2026-12-29: vk-0004 (swapchains). `vkwin` 600 frames and 10 swapchains; `vkcube` 10 minutes with a new window size every 4 s, memory constant, no GPU errors; also with `--use_staging`. Open: the same on the GPU-rendered desktop (**ask**). |
| M5 (first parts, before the conformance suite) | done 2026-12-29, all run on the GPU and equal to lavapipe: vk-0005 textures and samplers (RGBA8/BGRA8 UNORM+SRGB, D32F, D16; constant indices, up to 16 per stage), D16 depth; vk-0006 copies buffer/image in both directions and image/image (a compute kernel that computes tiled addresses, byte-exact in `vkcopy`: mips, layers, 3D, offsets); vk-0007 blending, colour masks, logic ops, sRGB targets. mesa-0090: sampler border colour and cube seam bits were at their M4 place, so borders were always transparent black on M3, in OpenGL too (source only, not in the installed driver). |
| M5 (render targets) | done 2026-12-29, run on the GPU and equal to lavapipe (`vkmrt`): vk-0008 up to 8 colour targets (32 bytes per pixel together) in R8, RG8, RGBA8, BGRA8, RGB10A2, RGBA16F, RGBA32F; vk-0009 depth-only renders, pipelines without a fragment shader; vk-0010 any mip level and layer as a target; vk-0011 stencil (S8, D32F S8); vk-0012 blits and clears of a part of the target. |
| M5 (for games) | done 2026-12-29, run on the GPU: mesa-0091, vk-0013; vk-0014 2 and 4 samples, resolves, alpha to coverage; vk-0015 32 more target formats (integer, 16-bit normalized, float); vk-0016 BC1 to BC7; vk-0017 textures and storage images in compute shaders; vk-0018 indirect draws and dispatches, also with counts written by a shader (`vkindirect`); vk-0021 texel buffers; vk-0022 storage images without a format |
| M6 (conformance suite) | started 2026-12-29: `tests/vulkan/cts/cts.py [--gpu] OUT PATTERN...`, groups per extension in `g15-build/ctsext.sh`. vk-0019 input attachments and image barriers (found by the suite), vk-0020 secondary command buffers, resumed renders and 20 more extensions, each kept only after its group ran. `HK_G15_TEST_API_MINOR=3` reports Vulkan 1.3 for the suite only; without it most tests are skipped |
| Open, refused with an error | stencil export, YCbCr formats, sparse resources, 64-bit floats, depth bounds, occlusion queries around shaders that write depth, shadow samplers with a custom border colour, more than 65535 instances with geometry or tessellation shaders, very long vertex shaders (compile time) |
| Kernel 0034, mesa-0092 | done 2026-12-29: `DBIAS_IS_INT` was accepted but ignored on G15, so a constant depth bias on D16 had no effect. The two belong together: with 0034 alone, a polygon offset of one unit moves Z16 to 0 or 1 in OpenGL. All 9 depth bias cases that apply pass. OpenGL build with only this fix: `g15-build/mesa-gl-d16-install`. Spill memory for vertex and fragment shaders needed no kernel change: vk-0023 only lifts our own gate |
| mesa-0093 | done 2026-12-29: coarse derivatives (480 cases of `glsl.derivate` pass) |
| mesa-0094 | done 2026-12-29: `textureGather` in all forms (762 cases pass) and multisampled input attachments (189 pass). Multisampled texture reads already worked |
| mesa-0095 | done 2026-12-29: constant texel offsets in the sample instruction instead of an expansion that was wrong with mirrored wrapping (532 cases pass); crash of level queries on array textures. Shared with OpenGL, not tested there yet |
| M5/M6 (vk-0025 to vk-0043) | done 2026-12-29, each step run on the GPU with its conformance groups: more target formats, shaders that read the depth they write, stores and returned atomics in vertex and fragment shaders, cube arrays, dual-source blending, per-sample shading, depth/stencil resolve, up to 128 bytes per pixel (needs kernel 0036), small types, subgroups, 16 viewports, custom border colours, robustness2 and null descriptors, maintenance5 to 8, descriptor indexing |
| Geometry, tessellation, transform feedback, queries | done 2026-12-29: vk-0045 to vk-0050, vk-0056. Occlusion queries are counted by the shaders, not by the hardware counter that hangs the GPU |
| Vulkan 1.3 | reported since vk-0051 (pipeline libraries, maintenance9, conditional rendering, nested command buffers, Bresenham lines: vk-0058 to vk-0063, vk-0066) |
| mesa-0096, mesa-0097, mesa-0098 | shared compiler fixes found on the way: spills over atomic results; an interpolation register that was reused too early and crashed the GPU firmware (`interpolateAtSample`); depth 0 for everything when a shader with left-over output variables converts from OpenGL's depth range. The desktop's OpenGL driver has them since 2026-12-30 (built from `g15-vulkan` at vk-0075, merged into `g15-j613` the same day; about 13,000 piglit tests and a private KWin, no regression against mesa-0092) |
| Timestamps (kernel 0037, vk-0064) | done 2026-12-29: the kernel writes the firmware's completion time into the query buffer before the fence signals. `vktime`: 512 MB fill in 6.6 ms, times in order over 200 rounds; 620 conformance cases pass, 26 do not apply. A timestamp now ends its compute stream; before, later work was added to the earlier timestamp |
| Primitives generated query (vk-0065) | done 2026-12-29: a sample of 438 of the 107,866 cases passes |
| Zink (step 3 of M6) | started 2026-12-29: OpenGL on this driver, compared with the native driver by piglit (`g15-build/zinkrun`), without query and stress tests. First group of 121: 86 pass on Zink, 80 natively. Found vk-0067 (index buffers of large geometry shader draws outside of the hardware's window) and mesa-0098 |
| M6 (vk-0068 to vk-0071, mesa-0099 to 0101) | done 2026-12-29: copies between multisampled images; pipeline robustness, 2D views of 3D images, non-seamless cubes, pipeline binaries, quad control, shader objects (a sample of about 500 conformance cases, all applicable ones pass); depth buffers of another size than the colour targets (`tests/vulkan/vksize`). Regression set 170/170 |
| Zink, larger groups | 2026-12-29: 6755 GLSL execution tests: 6743 pass, 8 skipped, 4 fail: 2 fixed by mesa-0101 (point size of geometry shaders), one is Zink's 24-bit depth, one needs 124 output components (limit 116). Framebuffer and texture groups (437 and 1435 tests): what is left fails on Zink itself or needs smooth lines, targets above 8192, more varyings |
| Native programs (step 4 of M6) | `vkmark` 2025.01, off-screen, 800x600: all 13 scenes run, score 6991 (another test ran at the same time). vkQuake and SuperTuxKart: not yet, large download |
| Float controls (vk-0072) | done 2026-12-29: NaN, infinity, signed zero, rounding to even, half precision denormals, and `VK_KHR_shader_float_controls2`; flushing 32-bit denormals is not offered, because minimum, maximum and sign changes keep them |
| Tessellation, queries (vk-0073, vk-0074, mesa-0102, mesa-0103) | 2026-12-29, found by 3756 Piglit tests on Zink (29 not passing, 2 of them also on lavapipe): tessellation levels and evaluation inputs by a variable index, the patch number in fragment shaders, cull distances with transform feedback, a query that was copied before it was available. Regression list 170/170 |
| Second random conformance sample, vk-0075 | done 2026-12-30: blocks 1 to 6 of 6: 1589 pass, 1256 do not apply, 1 fails on purpose: `api.driver_properties.conformance_version`, because the driver reports 0.0.0.0 as long as it is not certified. 20 transform feedback cases were refused because a pipeline with rasterizer discard was taken for one that draws when its geometry shader has several streams (vk-0075); they pass now, and so do the 49 query cases. 69 cases that share memory between devices abort on the fake G15, which cannot export buffers, and were never tested before: all 69 pass on the GPU. Regression list 170/170, Mesa's unit tests 32/32 |
| Long vertex shaders (kernel 0038) | 2026-12-29: a random sample of the suite crashed the GPU firmware with a tessellation shader that writes a 128x128 image. Cause: the firmware's progress check for vertex work is too short (10 polls, now 100). That is probably also the cause of the earlier crash with 64x64x8 images; those cases stay excluded |
| Kernel 0035, vk-0024 | done 2026-12-29, verified on the GPU: renders with 2 to 2048 layers, and multiview as one draw per view. Kernel: tilemap and TPC per layer, the layer table in the heap metadata, layer count and strides in the registers. The kernel reports the limit in `render_max_layers` behind the parameters (not a feature bit: the installed OpenGL driver wants exactly the bits it knows); Mesa offers multiview only with it. Conformance: multiview 403 pass, 0 fail (147 need features we do not offer; query tests left out), layered clears 0 fail. `vklayers`: up to 6 layers with colour, D32 and S8 and split (partial) renders, every pixel right. `g15_render_layers=0` turns it off. |
| Open, unexplained | lines with 4 samples differ from lavapipe (`mrtcmp.sh 0 -M -L`, 540 channels) |

Testing without the GPU: `~/codex/g15-build/vkshim.sh PROGRAM` runs a program
on our driver with a fake G15 that applies the kernel's submission checks;
`vkcorpus.sh piglit|ggml` does it for the shader corpus in `vk-corpus/`;
`vkbuild.sh [-i]` builds (and installs into `mesa-vk-install`).
With the GPU: `vkcmp.sh [vktri options]` renders with lavapipe and on the GPU
and compares; `soak/soak.sh` is the 10-minute `vkcube` run with resizing.

Left for later: every pipeline barrier ends a compute stream, so dependent
dispatches cost one submission each (GL chains them, mesa-0015); images in
compute shaders and indirect dispatch are refused until M5.

## 3. Rules for the work

1. **Where to work.** All Vulkan work happens in the worktree
   `~/codex/g15-build/mesa-vk`. The branch `g15-vulkan` was merged into
   `g15-j613` and deleted on 2026-12-30. `g15-j613` is checked out in
   `mesa-src`, so `mesa-vk` has no branch of its own (detached); if it is
   missing: `git -C ~/codex/g15-build/mesa-src worktree add --detach ../mesa-vk g15-j613`. Never build or
   install into `mesa-src/build` or `mesa-install`: the running desktop loads
   that Mesa.
2. **Build** in the container (`podman start g15-compiler`; it mounts
   `~/codex/g15-build` at the same path) into a build directory and prefix of
   its own:
   ```sh
   podman exec g15-compiler bash -c "cd ~/codex/g15-build/mesa-vk && \
     PKG_CONFIG_PATH=$HOME/codex/g15-build/clc-shim/pc \
     meson setup build-vk -Dprefix=$HOME/codex/g15-build/mesa-vk-install -Dlibdir=lib \
       -Dgallium-drivers= -Dvulkan-drivers=asahi -Dplatforms=wayland -Dglx=disabled \
       -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled \
       -Dllvm=enabled -Dstatic-libclc=all -Dbuild-tests=true -Dbuildtype=debugoptimized && \
     ninja -C build-vk install"
   ```
   `scripts/fix-mesa-runpath.sh` does not apply: it is for the GL libraries,
   and this prefix holds only the Vulkan driver. The GL driver of the same
   worktree builds in `build-gl` (prefix `mesa-vk-gltest`); `mesa-vk-base` is
   a second worktree with the state before the move, for comparisons.
3. **Run tests** with only our driver visible:
   `VK_DRIVER_FILES=~/codex/g15-build/mesa-vk-install/share/vulkan/icd.d/asahi_icd.aarch64.json`.
   Reference images come from lavapipe (`VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.aarch64.json`).
4. **GPU safety.** A wrong render or compute job can hang the GPU, and a hung
   GPU takes the desktop with it until reboot.
   - Ask the user before the first run of new Vulkan code on the GPU (once
     per milestone that adds a new kind of job: first compute dispatch, first
     render, first indirect or geometry job).
   - Before any test series, switch the desktop to the CPU renderer
     (`touch ~/.config/g15-plasma-cpu`, then log out and in), so a hang costs
     a reboot but no work. Shells in that session force llvmpipe for GL; the
     Vulkan variable above is not affected.
   - Never run a shader that can loop forever, never launch a kernel with zero
     arguments, never provoke faults on purpose.
   - After every test series read `journalctl -k -b | grep -i asahi`. A
     firmware fault or timeout line is a failed test even if the image is right.
   - Keep a `systemd-inhibit` sleep lock while working; poll long jobs and
     kill stuck ones.
5. **Compile-only first.** Whatever can be checked without the GPU is checked
   without it: unit tests (`meson test -C build-vk --suite asahi`), shader
   compilation of a test corpus, encoder output compared byte for byte with
   what the GL driver emits for the same state.
6. **No silent fallbacks.** If a feature is not implemented, do not advertise
   it. A draw that cannot be encoded sets the device lost
   (`vk_device_set_lost` with the reason); it is never dropped and never sent
   half-built.
7. **Commits.** One commit per step in `mesa-vk`, with the next number
   `vk-00NN` in the subject, or `mesa-00NN` for compiler or library fixes that
   also help GL. After the tests, move `g15-j613` forward to it:
   `git -C ~/codex/g15-build/mesa-src merge --ff-only COMMIT`. Code or tables taken from Aurora: say so in the commit message and
   add the credit to `NOTICE` in this repository (Aurora's Mesa is MIT).
   Kernel changes are numbered commits on the kernel's `g15-j613-7.2.15`, built with
   rustc 1.98.1 (see README), and need the user's OK plus a reboot.
8. **Downloads** over a few hundred MB (the Vulkan conformance suite with its
   data, games, Steam) need the user's OK first.
9. **Record results** in `docs/RENDERING-AND-NPU.md` row 11 and in the README
   fix table when a milestone is reached, not in new status files.

## 4. Design

### 4.1 One Apple9 back end shared by GL and Vulkan

Honeykrisp on the older chips builds a draw from: a linked shader (main part
plus prolog/epilog), USC words (uniform and resource bindings), PPP state
updates, VDM draw commands, and background/end-of-tile programs. On Apple9
none of these encodings apply. What exists instead, in the GL driver:

| Older generation (Honeykrisp today) | Apple9 (GL driver today) |
|---|---|
| `agx_compile_shader_nir`, fast link with prolog/epilog (`hk_fast_link`, `hk_get_prolog_epilog`) | whole-shader variants: vertex fetch is compiled into the vertex shader (`agx_compile_apple9_vertex_inputs`, key `agx_apple9_vertex_layout`), blending and the target formats into the fragment shader (`agx_compile_apple9_fragment_mrt`, key `agx_apple9_blend` per target) |
| USC words built with `agx_usc_builder` (`hk_upload_usc_words`) | a 256-byte launch record per stage (`agx_apple9_launch_build`) plus a table of buffer addresses the shader loads from, and per-stage texture and sampler tables of 32-byte records |
| incremental PPP updates (`hk_flush_ppp_state`) | one complete 256-byte PPP record per state change (`agx_apple9_prepare_draw`, `struct agx_apple9_uniform_draw`) |
| VDM draw commands from genxml | native draw packets (`agx_apple9_emit_direct_draw`, `agx_apple9_emit_indirect_draw`) |
| background/end-of-tile shaders (`agx_bg_eot`) | reload and store done as helper draws inside the batch (`agx_apple9_reload_color`, `apple9_color_store_launch`, `agx_blit.c:980-1060`) |
| sampler heap owned by the device, passed to the kernel | per-stage sampler table; the kernel's G15 path takes no sampler heap |
| many queues | one kernel queue per device |

**Decision:** move the Apple9 encoders out of the GL driver into
`src/asahi/lib` and give them an interface with no `pipe_*` or `agx_context`
types in it; both drivers then call the same code. Do not copy the code into
Honeykrisp: every G15 fix so far (83 of them) went into this code, and two
copies would drift.

**Decision:** in Honeykrisp, branch once per object, not per line. Add
`hk_apple9_*.c` files next to the existing ones (shader, draw, dispatch,
render pass, queue) and select them with one device flag
(`agx_apple9_direct_render_enabled(&dev->dev)`). The older-generation paths
stay untouched and must still build. This is also how Aurora splits it
(`hk_agx3b_*.h`, `agx_*_hal200/hal300_*` in their library).

### 4.2 Shaders and descriptors

- `hk_compile_nir` keeps the lowered NIR (serialized) in `hk_shader` for
  vertex and fragment stages, because the machine code depends on state:
  vertex input layout; per target format, blend state, write mask; sample
  count; alpha-to-coverage. A variant cache per shader, keyed by exactly the
  fields the compiler entry points take, produces the code at pipeline
  creation when the state is static and at draw time when it is dynamic. The
  GL driver's variant keys (`agx_state.c:2100-2150`, `agx_apple9_sampler_key`,
  `agx_apple9_varying_key`) show which fields matter.
- Descriptors: `hk_nir_lower_descriptors.c` turns set/binding accesses into
  loads from a root table and from descriptor-set memory by address. The
  Apple9 compiler reaches buffers through a table of addresses indexed by
  binding (uniform buffers 0-31, vertex buffers 32-63, internal values at 64;
  `agx_compile_apple9.h:66-75`). **First design task (M2):** write down, for
  each intrinsic the lowering emits (`load_ubo`, `load_global_constant`,
  64-bit address arithmetic, texture and sampler handles, image intrinsics),
  whether `agx_compile_apple9.c` accepts it. Expected result: the root table
  becomes binding 0 of the address table, descriptor sets are reached by
  64-bit addresses loaded from it (the OpenCL path does this for global
  buffers since mesa-0079), and textures/samplers need a new step that fills
  the per-stage 32-byte tables from descriptor contents at draw time. Read
  Aurora's `hk_native_descriptor.h`, `hk_agx3b_storage_image.h` and
  `hk_nir_lower_descriptors.c` for how they lay out native texture, sampler
  and storage-image records in descriptor memory so that no per-draw copy is
  needed; adopt that layout if our compiler can address it.
- Helper programs (libagx): enable the existing run-time Apple9 compile
  (`agx_compile_apple9_precompiled`) for G15 and make `hk_dispatch_precomp`
  use the Apple9 compute launch. Each helper has to compile; list the ones
  that do not and fix the compiler or rewrite the helper.

### 4.3 Render passes and submission

- A Honeykrisp control stream (`struct hk_cs`) on G15 holds: the VDM stream
  and PPP records in the render-context window (`AGX_BO_CONTEXT`, base
  `AGX_APPLE9_RENDER_CONTEXT_BASE`), launch records and code in the USC
  window, and the attachment list. Read `README.apple9-state.md` in the GL
  driver for the ownership rules; they apply unchanged.
- Load and store: implement `VK_ATTACHMENT_LOAD_OP_LOAD/CLEAR/DONT_CARE` and
  the store ops with the GL driver's helper draws and fast clears, moved to
  the shared library together with the encoders.
- Submission: `hk_queue.c` fills `drm_asahi_cmd_render` and
  `drm_asahi_cmd_compute`. For G15, fill them exactly as `agx_batch.c` and
  the flush code in `agx_pipe.c`/`agx_state.c` do (field by field; write the
  comparison down before coding). Render and compute go in separate
  submissions; a command buffer that mixes them is split in order.
- All Vulkan queues of a device map to the one kernel queue; advertise one
  queue family with one queue.

### 4.4 What needs the kernel

Known now; each is its own numbered kernel fix, each needs evidence (a macOS
trace from `traces/`, or the Aurora kernel's `drivers/gpu/drm/asahi/m3` as a
hint) and the user's OK for the reboot:

| Need | For | Evidence |
|---|---|---|
| Renders with more than one layer | layered rendering, cube and array targets, multiview | macOS trace; Aurora `hk_agx3b_zls.h` and their kernel's layer handling |
| Helper programs in a render (spilled registers) | large fragment shaders | check what the render path refuses today; compute already has spill memory (mesa-0010/0011) |
| Recovery from a job the firmware never ends (row 9) | running the conformance suite without rebooting | macOS trace |
| Firmware timestamps | `VK_QUERY_TYPE_TIMESTAMP` (start with CPU time, as GL does) | macOS trace |

Do not start kernel work before milestone M3 shows which of these block.

## 5. How to use the Aurora checkout

`~/codex/g15-build/aurora-ref/mesa`, read with
`git -C ... show HEAD:<path>` (fetches the file) or `git grep` after a
`git checkout` of single directories. Treat it as documentation.

| Question | Look at |
|---|---|
| Which features are real hardware limits on this generation | `docs/drivers/asahi-capability-gates.rst` (has a section on the G15) |
| Feature and limit tables for the M3 generation | `src/aurora/vulkan/hk_physical_device.c` (search `g15`, `agx3b`, `G17P`) |
| Texture, sampler and storage-image record layouts | `src/aurora/lib/agx_native_descriptor.{c,h}`, `src/aurora/vulkan/hk_native_descriptor.h`, `hk_native_sampler.h`, `hk_agx3b_storage_image.h` |
| PPP, viewport, scissor, depth-bias state | `src/aurora/lib/agx_ppp_hal200_*`, `agx_ppp_hal300_*`, `agx3b_draw_state_upload.h`, `hk_agx3b_full_frame_scissor.h` |
| Draw packets, index lists, restart, indirect draws | `src/aurora/lib/agx_vdm_hal200_*`, `agx_vdm_index_list_core.c`, `hk_agx3b_restart_state.h`, `src/aurora/vulkan/tests/robust-indexed-indirect.md` |
| Depth/stencil attachments, layers, compression | `hk_agx3b_zls.h`, `hk_agx3b_compression.h`, `hk_agx3b_decompress.h` |
| Varying linkage | `hk_agx3b_varyings.h` |
| Geometry and tessellation on this generation | `hk_nir_lower_gs.c`, `hk_tess_batch.c`, `hk_meta_gs_cache.h` |
| Ordering of renders and compute, barriers | `docs/drivers/borealis-kernel-render-ordering.rst`, `borealis-tile-pass-ordering.rst`, `hk_barrier.c` |
| Steam without a VM (4 KiB pages per process) | `aurora-ref/linux`, search `userpages`; their site repo for the user-side steps |

Names differ: their `g17p_*` helpers are the shared AGX3B code and usually
apply to the G15; "HAL200/HAL300" are firmware interface generations, so
check which one our 14.8.3 firmware speaks before taking a layout from there.
Anything taken from Aurora is first compared with what our GL driver emits or
with a macOS trace; if they disagree, our evidence wins.

## 6. Milestones

Each milestone ends with its exit test passing, a commit series, and one line
in row 11 of `docs/RENDERING-AND-NPU.md`. Do them in order. Stop and report
to the user at the points marked **ask**.

### M0. Setup (no GPU)
1. Worktree, container build with `-Dvulkan-drivers=asahi` (rule 2). Fix what
   the build breaks on; the Vulkan driver has not been built in this tree
   since the G15 patches went in.
2. `tests/vulkan/` in this repository: a `Makefile` and three small C
   programs, written now, used through all milestones: `vkinfo` (create
   instance and device, print name and limits), `vkcompute` (one dispatch
   that writes `index * 3 + 1` into a buffer, check on the CPU), `vktri`
   (render one triangle into a 256x256 image without a window, read it back,
   write a PPM). A script `run-ref.sh` runs a program on lavapipe and on our
   driver and compares outputs (images: max channel difference <= 1).
3. Exit: build succeeds; the three programs pass on lavapipe; on our driver
   `vkinfo` fails with `VK_ERROR_INCOMPATIBLE_DRIVER` (expected).

### M1. Shared Apple9 library (no behaviour change, GL only)
1. Move `agx_apple9.c`, `agx_apple9_launch.c`, `agx_apple9_geometry.c` and
   their headers to `src/asahi/lib`, with their unit tests. Remove
   `pipe_*` types from the interface where they are more than format enums.
2. Extract from `agx_state.c`/`agx_blit.c` into the library, as functions
   taking plain structs: graphics system-value upload, texture and sampler
   record packing, resource-table building, colour/depth reload-store-clear
   helper draws, the compute dispatch preparation. The GL driver calls the
   extracted functions.
3. Exit: GL driver built from the worktree into a **test prefix** renders
   identically: the piglit subset and `tests/opencl/cltest` used for
   mesa-0083 show no change, run with `LD_LIBRARY_PATH` on that prefix, desktop
   on CPU. This lands on `g15-j613` as ordinary `(mesa-00NN)` commits, since
   it is a GL refactor. **Ask** before installing it on the desktop; it can
   wait until M8.

### M2. Device and compute
1. Replace the refusal at `hk_physical_device.c:1260` by an opt-in
   (`HK_G15=1` in the environment) until M8.
2. Device creation on G15: go through `hk_device.c` and `hk_physical_device.c`
   and switch off or replace what assumes the older generation: sampler heap
   (`hk_init_sampler_heap`), the zero/heap pages used by geometry helpers,
   memory layout assumptions (`agx_open_device` already sets up the G15
   address windows). Features and limits: start from the minimum Vulkan 1.0
   needs and enable only what a later milestone proves. One queue.
3. Descriptor design task from 4.2, written into the commit message of the
   step that implements it.
4. Compute shaders through `agx_compile_apple9_tiny`; dispatch through the
   shared compute launch; `hk_queue.c` G15 compute submission. Buffers only
   (uniform, storage, push constants).
5. Exit, compile-only: every compute shader of a small corpus compiles (take
   the GLSL compute shaders already under `~/codex/g15-build/compute-test`
   and `row8`, build them to SPIR-V with `glslangValidator`).
   **Ask**, then on the GPU: `vkinfo` and `vkcompute` pass; kernel log clean.

### M3. First render
1. Vertex and fragment variants (4.2), linkage with
   `agx_apple9_link_render_pipeline`, draw encoding with
   `agx_apple9_prepare_draw` and `agx_apple9_emit_direct_draw`, render pass
   begin/end with clear, load and store (4.3), render submission.
2. Only: triangle lists/strips/fans, non-indexed and indexed, one colour
   target RGBA8/BGRA8, optional D32 depth, viewport and scissor, no blending,
   no textures.
3. Exit, compile-only: for the `vktri` state, the VDM stream, PPP record and
   launch records are byte-identical to what the GL driver emits for the same
   triangle (add a debug dump to both, compare in a script).
   **Ask**, then on the GPU: `vktri` matches lavapipe; kernel log clean; run
   it 200 times in a loop and check that GPU memory use is stable.

### M4. Window system
1. `hk_wsi.c` on G15: offer only the formats and buffer layouts the G15
   renders and KWin accepts (see mesa-0002, mesa-0083 and
   `agx_g15_render_target_supported`).
2. Exit: `vkcube` runs in a window for 10 minutes on the CPU-rendered
   desktop, then (**ask**) on the GPU-rendered desktop; resize works.

### M5. The Vulkan 1.0 feature set, by conformance groups
Needs the conformance suite (`deqp-vk` from VK-GL-CTS; **ask** before the
download; build it in the container). Always run through a runner that
isolates each group in its own process with a timeout and stops at the first
kernel-log fault (`deqp-runner` if it builds, else a script). Keep the lists
of passing tests under `tests/vulkan/cts/` and never let a later step lose
one. Order (each bullet: implement, run its `dEQP-VK.*` group, fix):

1. `api.*` basics, memory, buffers, command buffers, `synchronization.basic`.
2. Textures and samplers: all view types incl. base layer/level offsets and
   cube arrays, all sampler modes, combined and separate image/sampler,
   texel buffers, storage images (`texture.*`, `image.*`, `binding_model.*`).
3. Draw variety: instancing, base vertex/instance, primitive restart, all
   topologies, indirect and multi-draw indirect (`draw.*`). Indirect draws
   exist in the encoder but the GL driver never enabled them on G15: treat as
   new hardware behaviour, **ask** first.
4. Fragment operations and pipeline state: blending incl. dual source, logic
   ops, colour masks, depth/stencil/bias/bounds, MSAA with resolve and sample
   shading, several colour targets, input attachments
   (`pipeline.*`, `fragment_operations.*`, `renderpass*.*`, `dynamic_state.*`).
5. Shader coverage (`glsl.*`, `spirv_assembly.*`, `ubo.*`, `ssbo.*`): expect
   many compiler findings; each fix goes to `g15-j613` (rule 7).
6. Queries: occlusion, then pipeline statistics and timestamps (CPU time).
7. Block-compressed textures (BC1-7), required by DXVK. First find out
   whether the texture unit decodes them on our path (Aurora's format table,
   then one probe texture, **ask**). There is no software fallback in Vulkan;
   if the hardware path cannot be made to work, report to the user.
8. Layered rendering and multiview (kernel, 4.4), geometry and tessellation
   shaders (compute pre-pass plus indirect draw; GL path
   `agx_apple9_compile_geometry`, `agx_apple9_launch_prerast`; Aurora
   `hk_nir_lower_gs.c`, `hk_tess_batch.c`), transform feedback.

Exit: no crash, hang or kernel fault in a full `dEQP-VK` 1.0 mustpass run on
the features we advertise; failures listed with a cause each. A complete pass
is not required to go on, but a failing test must not be a wrong image the
driver could have refused.

### M6. What DXVK and the target games need
1. Build the requirement list from the sources, not from memory: DXVK's
   device feature check (`src/dxvk/dxvk_device_info.*` / `dxvk_adapter.cpp`
   in the DXVK release the user will run), and what Doom (2016) and Doom
   Eternal request (run them later with
   `VK_LOADER_DEBUG`/`vulkaninfo` comparison, or take the lists from public
   reports). Expect Vulkan 1.3 with, among others, BC textures, geometry
   and tessellation shaders, multi-draw indirect, cube arrays, sample-rate
   shading, depth clamp, anisotropic filtering, robust buffer access.
2. Raise the advertised version step by step (1.1, 1.2, 1.3), each with its
   conformance groups as in M5.
3. Second, independent check of the whole driver: Zink. Run the GL piglit
   subset used for the GL driver through `MESA_LOADER_DRIVER_OVERRIDE=zink`
   on our Vulkan driver and compare with native GL results.
4. Native arm64 Vulkan programs as load tests, in this order: `vkmark`,
   vkQuake, SuperTuxKart (Vulkan renderer). Compare frame rates with the GL
   driver's numbers for the same scenes.
5. Exit: DXVK's own test programs (`d3d11-triangle`, `d3d11-compute`) run
   under Wine arm64ec or FEX, whichever M7 picks; this exit can move into M7.

### M7. Games (own plan when M6 is reached)
All three target games are x86-64 programs. They need an x86 emulator (FEX)
and Steam, and FEX needs 4 KiB memory pages while our kernel uses 16 KiB.
Two routes: a small VM (muvm, as Fedora Asahi does), or per-process 4 KiB
pages as Aurora's kernel has. This is a decision for the user, with a
write-up of both routes at that point; it is not driver work and is not
started earlier. Doom (2016) uses Vulkan directly, Doom Eternal Vulkan only,
BioShock Infinite Direct3D 11 through DXVK (or its Linux OpenGL version).

State 2026-12-30: route muvm chosen. ARM, x86_64 and i686 programs run in the VM
on our driver, with windows, and a Direct3D 11 test with Wine and DXVK
(`tests/muvm/README.md`). DOOM (2016, GOG) is playable: 9 fps at first, now a
steady 24 fps at about 1280x768. What helped: the size of the vertex buffer
(kernel 0039), a submit thread (vk-0083), masked code that no lane needs is
skipped (vk-0079), and a frame limit against overheating (vk-0087). Merging of
render passes (vk-0086) makes a merged pass almost free, but its gain in the
game is not proven. Next: Steam, Doom Eternal, BioShock Infinite.

#### The two routes (checked 2026-12-29, decision open)

| | Small VM (`muvm`) | 4 KiB pages per process |
|---|---|---|
| What it is | Fedora's way for Apple laptops: a VM with a 4 KiB kernel, the GPU passed through as a "native context" | Our own kernel gives single processes 4 KiB pages, as Aurora's does |
| Exists | `/dev/kvm` works here; `muvm`, `fex-emu`, `libkrun`, `virglrenderer`, `steam` are Fedora packages (under 10 MB together) plus an x86 root file system of 1 GB | nothing here yet; a deep change in the memory management of a kernel we maintain ourselves |
| Work for us | the VM side of our driver: Honeykrisp has the code, but `agx_device.c` lets G15 only through on the real device, and our own kernel interface (G15 parameters, timestamps, layers) has to pass through virglrenderer | port and maintain the kernel patch, and check the GPU driver's mappings with 4 KiB buffers |
| Risk | low for the laptop: errors stay in the VM, except GPU crashes | high: errors hit every program and possibly file data |
| Cost while playing | memory: the VM shares the 16 GB with the desktop | none |

Recommendation: the VM. Downloads needed: about 1 GB for the root file system,
then Steam itself and the games.

### M8. Default on, install, publish
State 2026-12-30: the Plasma session sets `HK_G15=1` and our driver file
(`scripts/install-vulkan.sh`, `files/g15-plasma-env-generator.in`); off with
`~/.config/g15-no-vulkan`. The opt-in in the code stays, so programs outside the
session do not get the driver by accident.

1. Remove the `HK_G15` opt-in; install the Vulkan driver file system-wide the
   same way the GL driver is installed (extend `scripts/` and
   `scripts/check-after-upgrade.sh`; Fedora's `asahi_icd` must not win).
   Install with copy-then-rename, never in place while the desktop runs.
2. README section and fix table, row 11 marked done with the measured state,
   `NOTICE` credits, push `g15-j613` to the fork.

## 7. Risks, in order of weight

1. **Hangs during conformance runs.** Without row 9 every hang is a reboot.
   Mitigation: rule 4, small groups, refuse unknown states. If hangs come
   more often than about once per hundred tests, do row 9 first.
2. **Descriptor model against our compiler.** If the compiler cannot load
   textures and samplers from descriptor memory by address, every draw has
   to copy records into per-stage tables, which is slow with many bindings.
   Decide in M2 with numbers.
3. **Variant compiles at draw time** cause stutter in games. Mitigation:
   compile at pipeline creation whenever state is static, cache on disk
   (Honeykrisp has shader serialization, `hk_shader_serialize`).
4. **Kernel features** (layers, helper programs in renders) need traces we
   may not have. Aurora's kernel shows the M3 can do them on 27.2 firmware;
   whether 14.8.3 can is open.
5. **BC textures.** If our path cannot sample them, DXVK does not start.
   Check early (M5 step 7 can be pulled forward to right after M3).
6. **Size.** A guess from this project's pace (OpenCL took about three days,
   the GL work four weeks): M0-M4 a few days, M5 and M6 one to two weeks
   each. Conformance run time, reboots after hangs and the three items of
   unknown size (layers, BC textures, geometry/tessellation) set the pace.

## 8. First session checklist

1. Read this file, `README.apple9-state.md`, `agx_apple9.h`,
   `agx_compile_apple9.h`, `hk_cmd_draw.c` (functions `hk_draw`,
   `hk_flush_gfx_state`, `hk_build_bg_eot`), `hk_queue.c`.
2. Start the container, create the worktree, do M0.
3. Report to the user: build result, the three test programs on lavapipe,
   and the list of files M1 will move.
