# Host profile: qwen-home on this MacBook Air M3

The local model setup (model server, Signal bridge, chat page with login, memory, install scripts) is its own repository:
[qwen-home](https://github.com/Vorsokratiker/qwen-home). This folder holds what only this machine needs, as a host profile for its
`install/install-laptop.sh` (`HOST_PROFILE=` this folder):

- `qwen-server.sh` (installed as `/etc/qwen-server.d/host.sh`): llama.cpp built with the G15 OpenCL patch
  ([tests/opencl/llama.cpp](../../tests/opencl/llama.cpp/README.md)) in `~/codex/g15-build/llama.cpp/build-cl` (`G15_BUILD=`
  for another folder), Mesa's OpenCL (rusticl) from the G15 Mesa build, Qwen4-35B-A3B 2.6 bpw as the default model, flash
  attention off, `LLAMA_MTMD_FA=on` and a 13900 MB limit when `qwen-local` starts the model itself.
- `qwen-server.service.d/g15.conf`: the service needs `g15-load.service` and the G15 kernel, and may use at most 14500 MB.
  Do not enable it: the text-mode boot entry starts it (`systemd.wants=qwen-server.service` in its options); next to the desktop
  there is not enough memory for the model.
- `bin/text-mode`: choose the text console for the next start only (the boot entry whose file ends in `-text`).

Less running next to the model: `systemd.mask=UNIT` options on the text-mode boot entry switch services off for that entry only. I
mask the crash reporter (`abrt*`), printing (`cups*`), `ModemManager`, `avahi-daemon`, `switcheroo-control` (together about 27 MB)
and the timers `dnf-makecache` and `plocate-updatedb`, which otherwise start in the middle of a session.

Pictures need two changes in llama-server, both in the G15 patch: `LLAMA_MTMD_FA=on` (lean attention for the vision part only,
else up to 1 GB more) and initialising OpenCL before its buffer alignment is asked (else a crash at the start). Speed figures and
what was tried: [docs/LLM-SPEED.md](../../docs/LLM-SPEED.md).
