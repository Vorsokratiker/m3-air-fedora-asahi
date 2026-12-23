"""Generate a separate Fedora BLS test entry from the currently booted entry."""
import argparse
import os
import re
import shlex
import shutil
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser()
actions = parser.add_mutually_exclusive_group()
actions.add_argument("--verify", action="store_true")
actions.add_argument("--write", action="store_true")
actions.add_argument("--check-desktop", action="store_true")
actions.add_argument("--update-desktop", action="store_true")
args = parser.parse_args()
release = os.uname().release
entries = Path("/boot/loader/entries")
test_release = "7.2.15-display-driver-g15"
sources = []
for path in entries.glob("*.conf"):
    lines = path.read_text().splitlines()
    if any(line.split() == ["linux", "/vmlinuz-" + release] for line in lines):
        sources.append((path, lines))
if len(sources) != 1:
    raise SystemExit("Der laufende Fedora-Kernel hat keinen eindeutigen Starteintrag.")
source, lines = sources[0]
if not source.stem.endswith(release):
    raise SystemExit("Unerwarteter Name des Fedora-Starteintrags.")
target = entries / (source.stem.removesuffix(release) + test_release + ".conf")


def graphical_options(line):
    options = shlex.split(line)
    units = [option for option in options[1:] if option.startswith("systemd.unit=")]
    if units == ["systemd.unit=graphical.target"]:
        return line
    if units == ["systemd.unit=multi-user.target"]:
        options_line, count = re.subn(
            r"(?<!\S)systemd\.unit=multi-user\.target(?=\s|$)",
            "systemd.unit=graphical.target",
            line,
        )
        if count == 1:
            return options_line
    if not units:
        return line + " systemd.unit=graphical.target"
    raise SystemExit("Unerwartetes systemd-Startziel im Boot-Eintrag.")


if args.check_desktop or args.update_desktop:
    if target.is_symlink() or not target.is_file():
        raise SystemExit("Der installierte G15-Starteintrag fehlt.")
    previous = target.read_text()
    installed = previous.splitlines(keepends=True)
    boot_images = [line.split()[1:] for line in installed if line.split()[:1] == ["linux"]]
    if boot_images != [["/g15-7.2.15/Image"]] or not any(
        line.split() == ["version", test_release] for line in installed
    ):
        raise SystemExit("Der installierte Starteintrag ist kein G15-Testeintrag.")
    option_indices = [i for i, line in enumerate(installed) if line.split()[:1] == ["options"]]
    if len(option_indices) != 1:
        raise SystemExit("Der G15-Starteintrag hat keine eindeutige options-Zeile.")
    index = option_indices[0]
    original_options = installed[index].rstrip("\n")
    ending = installed[index][len(original_options):]
    installed[index] = graphical_options(original_options) + ending
    updated = "".join(installed)
    if args.update_desktop and updated != previous:
        backup = target.with_suffix(".conf.g15-console.bak")
        if not backup.exists():
            os.link(target, backup)
        with tempfile.NamedTemporaryFile(dir=entries, mode="w", delete=False) as out:
            temporary = Path(out.name)
            try:
                out.write(updated)
                out.flush()
                shutil.copystat(target, temporary)
                os.fsync(out.fileno())
                os.replace(temporary, target)
            finally:
                temporary.unlink(missing_ok=True)
    raise SystemExit(0)

fields = {}
for index, line in enumerate(lines):
    parts = line.split(None, 1)
    if len(parts) == 2:
        fields.setdefault(parts[0], []).append(index)
for key in ("title", "version", "linux", "initrd", "options"):
    if len(fields.get(key, [])) != 1:
        raise SystemExit("Unbekanntes Fedora-Eintragsformat bei " + key)
old_initrd = "/initramfs-" + release + ".img"
initrd_paths = lines[fields["initrd"][0]].split()[1:]
if initrd_paths.count(old_initrd) != 1:
    raise SystemExit("Das Initramfs des laufenden Kernels ist nicht eindeutig.")
initrd_paths[initrd_paths.index(old_initrd)] = "/g15-7.2.15/initramfs.img"
for key, value in dict(title="Fedora Asahi – M3 GPU-Test 7.2.15", version=test_release,
                       linux="/g15-7.2.15/Image", initrd=" ".join(initrd_paths)).items():
    lines[fields[key][0]] = key + " " + value
test_options = "modprobe.blacklist=asahi"
option_index = fields["options"][0]
# install-display.sh keeps Fedora's kernels off the Apple display driver with
# this option; the G15 kernel needs the driver.
lines[option_index] = re.sub(r"\s+module_blacklist=appledrm(?=\s|$)", "", lines[option_index])
lines[option_index] = graphical_options(lines[option_index] + " " + test_options)
data = "\n".join(lines) + "\n"
if args.verify:
    if target.read_text() != data:
        raise SystemExit("Der Testeintrag stimmt nicht mit der Vorschau überein.")
elif args.write:
    with tempfile.NamedTemporaryFile(dir=entries, mode="w") as out:
        out.write(data)
        out.flush()
        os.fsync(out.fileno())
        os.link(out.name, target)
    try:
        default = subprocess.check_output(["/usr/bin/grubby", "--default-kernel"], text=True).strip()
        if default != "/boot/vmlinuz-" + release:
            raise RuntimeError("Der Testeintrag würde die Standardauswahl ändern.")
    except BaseException:
        target.unlink()
        raise
else:
    print("Testeintrag:", target.name)
    for key in ("title", "version", "linux", "initrd"):
        print(lines[fields[key][0]])
    print("options [Fedora-Startparameter übernommen]", test_options, "systemd.unit=graphical.target")
