# macOS-side device-tree check (16 GB J613)

Read 2026-12-01 on a MacBook Air M3 (`Mac15,12`, 16 GB, macOS 15.7.4 24G517, system firmware 13822.81.10) with `ioreg -p IODeviceTree -lw0`.

## GPU (`sgx@80000000`) memory regions vs. patch 0001

| ADT property | Value | Patch 0001 (16 GB) |
|---|---|---|
| gfx-handoff-base / size | 0x103_fff7_0000 / 0x4000 | 0x103_fff7_0000 ✔ |
| gfx-shared-l2-region-base / size | 0x103_fff7_4000 / 0x4000 | 0x103_fff7_4000 ✔ |
| gfx-shared-region-base / size | 0x103_fff7_8000 / 0x4_0000 | 0x103_fff7_8000 ✔ |
| gpu-region-base / size | 0x103_fffb_8000 / 0x4000 | – |
| gfx-data-base / size | 0x100_0166_0000 / 0xf_0000 | – |

The uat regions in patch 0001 match what iBoot hands macOS on this 16 GB machine.
Other sgx values: power-gates 0x165, 0x166; gpu-num-perf-states 13; perf-state-count 14.

## ANE

`ane@0`: main MMIO 0x3_1000_0000 + 32 MiB, so the GPU firmware's `ANE0Doorbell` (0x3_1145_c000) is inside the ANE block (offset 0x145_c000). Power gate 0x185, IRQ 524, DART `dart,t8110` at 0x3_1180_0000.
Full table: [m3-npu-research docs/hw/adt-ane.md](https://github.com/Vorsokratiker/m3-npu-research/blob/main/docs/hw/adt-ane.md).
