# Run U: matrix-vector kernels on macOS

Generating text was slower on Linux than on macOS when this test was written
(Qwen 1.5B: 18 ms per token instead of 13). Most of that time goes into
multiplying a vector by the model weights. This test records how macOS does it:

- the GPU code Apple's compiler makes from llama.cpp's kernels and from our own
- the time per launch for the matrix sizes of both Qwen models
- all matrix-vector launches of one 1.5B token
- read speed and instruction rates, to compare with Linux

Results: see [`docs/LLM-SPEED.md`](../../docs/LLM-SPEED.md) (Linux against macOS
with the same kernel, and the memory speed that the run turned up).

It needs a normal macOS start and no tracing, hypervisor or model files. It only
writes into its own folder.

## Steps

1. Plug in the charger. Shut the laptop down, hold the power button until the
   start options appear and choose macOS.
2. Close other programs that use the GPU (browser, video). Open Terminal and run:

       cd ~/Downloads
       curl -L https://github.com/Vorsokratiker/m3-air-fedora-asahi/archive/refs/heads/main.tar.gz | tar xz
       cd m3-air-fedora-asahi-main/tests/macos-gpu-matvec
       sh run-u.sh

   If it says that the command line tools are missing, run
   `xcode-select --install`, wait for it and start `sh run-u.sh` again.
3. At the end it says `All parts worked.` and names `run-u-out.tgz`. If some parts
   failed, the file is still useful.
4. Bring `run-u-out.tgz` back to Linux in one of these ways:
   - USB stick (FAT or exFAT): copy the file onto it.
   - Or any upload server on your network that you run yourself (the one used
     for run T, `serve.py`, is not in this repository).
5. Shut down, hold the power button again and choose Fedora.

Optional: `sh run-u.sh MODELDIR` also runs `llama-bench`, if it is installed and
MODELDIR holds the two GGUF files.

## Files

- `matvec.m`: the test program
- `llama-mv.metal`: llama.cpp's kernels, unchanged (MIT licence, The ggml authors)
- `own-mv.metal`: our Linux kernel in Metal, read speed and instruction rate loops
- `mvdata.h`: test data and the CPU reference for the results
