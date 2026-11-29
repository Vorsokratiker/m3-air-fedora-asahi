# M3 GPU on the 16 GB MacBook Air, with Fedora and KDE Plasma

> [!WARNING]
> **Experimental, tested on one laptop.** This runs an early research GPU
> driver. A GPU hang freezes the desktop until you reboot. Keep Fedora's own
> kernel as the default boot entry (the scripts never change it), and don't
> use this on a machine you can't afford to reinstall.

This repository adds what it takes to run the
[vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu) G15 GPU driver on a
**16 GB** MacBook Air 13" M3 (J613) under **Fedora Asahi Remix** with the
normal **KDE Plasma (KWin Wayland)** desktop. Upstream was built for the 24 GB
model on Arch Linux with Hyprland.

What it adds on top of upstream:

| Change | Why |
|---|---|
| [patches/0001-g15-overlay-16gb-uat-regions.patch](patches/0001-g15-overlay-16gb-uat-regions.patch) | The GPU's four reserved memory regions sit at the top of RAM. Upstream hard-codes the 24 GB addresses (`0x105_fff7_0000…`); on 16 GB they are 8 GB lower (`0x103_fff7_0000…`). With the upstream values, loading the driver reset the laptop. |
| [patches/kernel-config-fedora-selinux.patch](patches/kernel-config-fedora-selinux.patch) | Fedora needs SELinux in the kernel. |
| [container/Containerfile](container/Containerfile) | A Fedora 45 build container with the exact Rust 1.98.1 the kernel needs. |
| [scripts/fix-mesa-runpath.sh](scripts/fix-mesa-runpath.sh) | KWin has the `cap_sys_nice` capability, so it ignores `LD_LIBRARY_PATH` and never found the G15 Mesa. This bakes the library path into the Mesa files. It also moves aside an old bundled `libexpat` that broke Python programs. |
| [scripts/install-kernel.sh](scripts/install-kernel.sh) | Installs the kernel, a dracut initramfs and a separate GRUB entry, *"Fedora Asahi – M3 GPU-Test"*. |
| [scripts/install-plasma-session.sh](scripts/install-plasma-session.sh) | Loads the driver at boot and runs your Plasma session on the GPU, while the login screen stays on the CPU. |
| [scripts/g15-test-16gb.sh](scripts/g15-test-16gb.sh) | An optional step-by-step driver load on the text console, for the first test. |

## Status

Tested 2026-11-29 on a MacBook Air M3 13", 16 GB RAM, 512 GB, 10-core GPU,
Fedora Asahi Remix 45, Plasma 6.8:

- The driver loads with `crashed=0` and KWin composites on the GPU. KWin's
  support information reports `OpenGL ES 3.0 Mesa 26.3.0-devel`, renderer
  `Apple M3 (G15G C0)`. plasmashell renders on the GPU too.
- The picture goes to the panel through `simpledrm`, the basic boot
  framebuffer, because the Apple display driver from upstream's `display/`
  isn't used. KWin copies each frame from the GPU to it.
- `es2gears_wayland` runs at about 50 FPS.
- **Known problems:** the G15 Mesa silently skips drawing it doesn't support,
  so some KWin effects may come out blank. Shutting down has hung once, after
  the system log had already stopped.

All of upstream's [known limits](https://github.com/vartia-ai/m3_gpu/blob/main/docs/g15-spec/70-known-limits.md)
apply too: GLES 3.0 / desktop GL 2.1, one GPU job at a time, no GPU suspend.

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
git clone https://github.com/Vorsokratiker/m3-gpu-16gb.git
git -C m3_gpu apply ../m3-gpu-16gb/patches/kernel-config-fedora-selinux.patch
```

### 2. Build container

```sh
podman build -t g15-builder m3-gpu-16gb/container
podman run -d --name g15-compiler -v "$HOME/g15:$HOME/g15:z" g15-builder
```

### 3. Build the kernel (takes a while)

```sh
podman exec g15-compiler bash -c "PATH=\$RUST_1981:\$PATH $HOME/g15/m3_gpu/kernel/build.sh $HOME/g15/kernel"
```

### 4. Apply the 16 GB fix and rebuild the modules

Upstream's `build.sh` checks that the source matches what was tested, so the
16 GB patch goes in after the first build. Only `g15_dt_overlay.ko` changes.

```sh
git -C ~/g15/kernel/linux apply ~/g15/m3-gpu-16gb/patches/0001-g15-overlay-16gb-uat-regions.patch
podman exec g15-compiler bash -c "PATH=\$RUST_1981:\$PATH make -C $HOME/g15/kernel/linux \
    O=$HOME/g15/kernel/build LOCALVERSION= -j\$(nproc) modules"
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
~/g15/m3-gpu-16gb/scripts/fix-mesa-runpath.sh ~/g15/mesa
```

### 6. Install the kernel and the GRUB entry

```sh
sudo ~/g15/m3-gpu-16gb/scripts/install-kernel.sh ~/g15/kernel ~/g15/module-stage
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
sudo ~/g15/m3-gpu-16gb/scripts/g15-test-16gb.sh
```

A line `G15 driver loaded` with `crashed=0` means the driver works. Reboot
into Fedora's normal entry afterwards.

### 8. Run Plasma on the GPU

Under the normal Fedora kernel:

```sh
sudo ~/g15/m3-gpu-16gb/scripts/install-plasma-session.sh ~/g15/mesa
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

## When something goes wrong

The normal Fedora entry is never changed, so you can always boot it and read
the failed boot's logs from there:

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
| A window stays empty | The G15 Mesa skipped its drawing. Run the app with `AGX_G15_TRACE_TARGET=1` to see why. |
| The desktop freezes | Probably a GPU hang. Only a reboot helps. |

**Use the CPU renderer for a while:** run `touch ~/.config/g15-plasma-cpu`
and log in again. Remove the file to go back to the GPU.

**Undo the GPU session:**

```sh
sudo ~/g15/m3-gpu-16gb/scripts/install-plasma-session.sh --undo
```

To remove everything, also delete `/boot/g15`,
`/usr/lib/modules/7.2.2-display-driver-g15`, `/etc/modprobe.d/g15.conf` and
the `*7.2.2-display-driver-g15.conf` entry in `/boot/loader/entries`.

## Credits and license

The G15 kernel driver, the Mesa patch, `files/g15-load` and
`files/modprobe-g15.conf` come from
[vartia-ai/m3_gpu](https://github.com/vartia-ai/m3_gpu) (MIT, see
[NOTICE](NOTICE)). Everything else here is MIT licensed, see
[LICENSE](LICENSE).
