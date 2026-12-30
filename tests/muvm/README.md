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
| `mon.sh` | with `MON=1`: what a stuck Wine setup does |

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
