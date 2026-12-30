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
