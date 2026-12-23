# Restore the boot loader without Linux

`install-display.sh` replaces m1n1 (the boot stage shared by every Linux entry).
If neither Linux entry starts afterwards, put the backup that
`backup-boot.sh` left on the EFI partition back. You need no other computer,
and your files are not affected. Keep these steps on your phone.

Before you start, note your Linux EFI partition's label: `backup-boot.sh`
prints it (for example `EFI - FEDORA`; Linux shows it as `nvme0n1p4`).

## 1. Start macOS or Recovery

- Shut the Mac down (hold the power button about 10 s if it hangs).
- Press and **hold** the power button until "Loading startup options"
  appears.
- Pick **Macintosh HD** to use macOS and open Terminal, or **Options** for
  Recovery and open *Utilities → Terminal*.

## 2. Mount the Linux EFI partition

```sh
diskutil list                  # find the line with your "EFI - …" label, e.g. disk0s4
sudo diskutil mount disk0s4    # in Recovery: without sudo
ls /Volumes                    # it shows up as /Volumes/EFI - …
```

## 3. Put the old boot.bin back

```sh
cd "/Volumes/EFI - FEDORA/m1n1"     # your label
ls -l                              # boot.bin.before-j613-display must be there
cp boot.bin.before-j613-display boot.bin.restore-new
sync
mv boot.bin.restore-new boot.bin
sync
cd /
diskutil unmount "/Volumes/EFI - FEDORA"
```

Keep `boot.bin.before-j613-display`.

## 4. Back to Linux

Shut down, hold the power button, pick your Linux volume (optionally
"Always use"). In Linux, undo the rest so a package update doesn't bring the
display m1n1 back:

```sh
sudo ~/g15/m3-air-fedora-asahi/scripts/install-display.sh --undo
```

## If only the desktop stays black

That is not a boot problem and needs no Recovery. Ctrl+Alt+F3 does not bring
up a text console on the Apple display driver, so:

- Hold the power button until the Mac turns off and start it again. If you
  tried the GPU with `~/.config/g15-plasma-gpu-once`, this boot is back on the
  CPU renderer by itself.
- If you had made the GPU permanent (`~/.config/g15-plasma-gpu`), pick
  Fedora's normal entry in the boot menu instead, remove that file there, and
  reboot into the GPU-Test entry.
