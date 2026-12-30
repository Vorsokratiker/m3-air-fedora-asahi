# Our Vulkan driver in a muvm virtual machine

The scripts live in `~/codex/g15-build/muvm`; these are copies (`@HOME@` is the
home directory).

| File | Use |
|---|---|
| `virglrenderer-g15.patch` | virglrenderer 1.3.0: passes the G15 opt-in to the kernel. Loaded for muvm only, with `LD_LIBRARY_PATH` |
| `vm.sh PROGRAM` | runs an ARM program in the VM, checks the GPU error counters |
| `vmx.sh PROGRAM` | the same for an x86 program (FEX) |
| `mksysroot.sh`, `cross-*.ini`, `build-x86.sh` | cross-build of the driver for x86_64 and i686 |
| `layout-dump.py` | record layouts per architecture, to compare what the GPU reads |
| `fps.sh`, `xgrab.c` | unthrottled vkcube; the contents of one X window |

2026-12-30: regression list 170/170 (ARM, in the VM); compute, buffers, copies,
renders and timestamps pass as ARM, x86_64 and i686 programs; vkcube shows the
right picture. vkcube 1280x800 unthrottled: host 4950 fps, VM 907 (ARM) and 917
(x86_64), about 0.9 ms more per frame.

## Windows programs: Wine and DXVK

| File | Use |
|---|---|
| `d3dtest.c` | Direct3D 11: compute, a textured, blended and depth-tested draw, both checked; then frames in a window |
| `winerun.sh PROGRAM.exe` | runs a Windows program in the VM (FEX, Wine, DXVK, our driver) |
| `wt.sh SECONDS PROGRAM.exe` | the same as a systemd unit, and stops the VM afterwards |
| `mon.sh` | with `MON=1`: profile of the game's threads |

Fedora's x86_64 packages of Wine 11.23 and DXVK 2.7.1 are unpacked in
`muvm/wine/root`, nothing is installed. Pitfalls:

- `wine-common` is necessary. Without its `*.winmd` files the setup ("Wine
  configuration is being updated") tries to copy them forever.
- Fedora marks its DXVK DLLs as built into Wine, and then Wine does not accept
  them as native ones. The copies in `wine/dxvk64` have the mark removed.
- muvm hands a command to a VM that still runs, without the new settings.
- `/tmp` in the VM is the `/tmp` of the host.

2026-12-30: d3dtest passes at feature level 11_1, 640x480 at about 1240 fps,
picture checked. Fedora has no 32-bit DXVK for x86_64, so 32-bit Direct3D is not
tested.

## DOOM (2016)

The GOG version, Vulkan renderer (`DOOMx64vk.exe`), expected in
`~/Games/doom2016/{game,prefix}`.

| File | Use |
|---|---|
| `play-doom.sh` | for playing (menu entry): copies the save games, keeps the window on the external monitor, sets the larger vertex buffer while the game starts, limits the CPU clock and the frame rate |
| `doom.sh`, `doomjobs.sh SECONDS` | the game alone; the same with a list of all GPU jobs and their times |
| `cpulimit.sh KHZ\|off` | clock of the fast CPU cores; lifted by the systemd unit when the game ends |
| `fpstest.sh` | switches the frame limit every 5 minutes and logs clock and temperature |
| `framecost.py`, `playframes.py`, `waves.py`, `smp.sh` | GPU time per frame and kind of pass; clock, power and temperature |
| `replay.sh` | compiles recorded shaders again, without the GPU |
| `tomonitor.sh`, `keepmonitor.js`, `xkey.c` | window placement, key presses |

Findings, 2026-12-30:

- The Wine prefix needs `mfc140u.dll`, and sound needs Fedora's
  `wine-pulseaudio`.
- **Heat decides the frame rate.** The MacBook Air has no fan. At about 60 C (the
  sensor next to the Wi-Fi chip) the GPU falls to its lowest clocks and stays
  there until 57 C: 31 fps for 35 seconds, then 15 fps for 25 seconds. With the
  fast CPU cores at 2.4 GHz the GPU keeps its full clock longer. With a limit of
  24 fps on a warm machine: median 24.0, lowest 23.1 in 5 minutes; without it 29.1
  and 12.9. Compare runs only at the same clock.
- A game that loses the focus minimises itself and then waits for the GPU after
  every frame; such recordings say nothing about playing.
