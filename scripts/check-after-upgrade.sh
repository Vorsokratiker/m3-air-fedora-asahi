#!/usr/bin/env bash
# Run after `sudo dnf upgrade` (before rebooting) to see whether the update
# broke anything this repository installed. It only reads; it changes nothing.
#
#   scripts/check-after-upgrade.sh          # as your user; asks for sudo once
#   scripts/check-after-upgrade.sh --before # before the upgrade: would it break
#                                           # something? (no sudo needed)
#   check-after-upgrade.sh --user NAME --quiet   # as root, e.g. from the dnf hook
#
# As root it checks the files of --user (default: $SUDO_USER, else the owner
# of the G15 Mesa). --quiet prints one line when nothing is wrong, the full
# report otherwise. scripts/install-upgrade-hook.sh runs it after every dnf
# transaction.
#
# Exit code 0: all fine. 1: something needs a rebuild or a fix; each FAIL line
# says what and how. WARN lines are worth a look but do not break the desktop.
#
# --before asks dnf what `dnf upgrade` would do (--assumeno: nothing is
# installed) and looks up whether each Fedora library our drivers link is still
# there afterwards. It cannot see everything, so the check after it still counts.
# Exit code there: 0 no conflict found, 1 do not upgrade yet, 2 dnf failed.
#
# What a Fedora update can break, and what this checks:
#   - the G15 Mesa links Fedora libraries (LLVM above all: libLLVM.so.N goes
#     away with every LLVM major update), so KWin can no longer load it;
#     the same for its copy for the login screen and for the Vulkan driver;
#   - the VA-API driver for Chrome's hardware video decoding, likewise;
#   - m1n1/U-Boot updates rewrite boot.bin; it must keep the J613 m1n1;
#   - kernel updates rewrite the boot entries; the G15 entry must survive;
#   - a grub2 update can replace the kernel options of every boot entry with
#     Fedora's defaults (seen 2026-12-23, grub2 2.12-84): text mode then
#     starts the desktop, and Fedora's kernels load the display driver;
#   - an lsp-plugins update makes the patched speaker plugin stale;
#   - an updated browser package may bring new .desktop entries.
set -uo pipefail

fails=0 warns=0
entries=${G15_ENTRIES:-/boot/loader/entries}    # another folder only for testing
ok()   { printf '  ok    %s\n' "$*"; }
warn() { printf '  WARN  %s\n' "$*"; warns=$((warns + 1)); }
fail() { printf '  FAIL  %s\n' "$*"; fails=$((fails + 1)); }
section() { printf '\n%s\n' "$*"; }

user= quiet= before=
while (($#)); do
    case $1 in
    --user) user=${2:?--user NAME}; shift ;;
    --quiet) quiet=1 ;;
    --before) before=1 ;;
    *) echo "usage: $0 [--before] [--user NAME] [--quiet]" >&2; exit 2 ;;
    esac
    shift
done

# The paths the install scripts recorded.
gen=/etc/systemd/user-environment-generators/70-g15-plasma
mesa=$(sed -n 's/^G15_MESA=//p' "$gen" 2>/dev/null | head -1)

if ((EUID == 0)); then
    SUDO=
    user=${user:-${SUDO_USER:-}}
    [[ -n $user || -z $mesa ]] || user=$(stat -c %U "$mesa" 2>/dev/null)
    [[ -n $user && $user != root ]] || { echo "check-after-upgrade: which user? pass --user NAME" >&2; exit 2; }
    HOME=$(getent passwd "$user" | cut -d: -f6)
    unset XDG_DATA_HOME
elif [[ -n $before ]]; then
    SUDO=
else
    SUDO=sudo
    sudo true || { echo "needs sudo for /boot and the boot loader" >&2; exit 2; }
fi
if [[ -n $quiet && -z $before ]]; then
    report=$(mktemp); exec 3>&1 >"$report"
    trap 'exec >&3; if ((fails + warns)); then cat "$report"; else echo "G15 check after dnf: nothing broken (scripts/check-after-upgrade.sh)"; fi; rm -f "$report"' EXIT
fi
va=$(sed -n 's/^VA_DRIVER_DIR=//p' "$HOME/.local/bin/g15-browser" 2>/dev/null | head -1)

greeter=/usr/local/lib/g15-mesa     # scripts/install-greeter-gpu.sh
[[ -e $greeter ]] || greeter=
# the Vulkan driver of the session: the file its ICD description names
icd=$mesa/share/vulkan/icd.d/asahi_icd.aarch64.json vk=
if [[ -n $mesa && -r $icd ]]; then
    vk=$(sed -n 's/.*"library_path"[^"]*"\([^"]*\)".*/\1/p' "$icd")
    [[ $vk == /* ]] || vk=$(dirname "$icd")/$vk
fi

# ldd every shared object under a directory (not the backups
# fix-mesa-runpath.sh keeps); print the missing libraries. Without
# LD_LIBRARY_PATH: KWin ignores it (cap_sys_nice), so the RUNPATH must do.
missing_libs() {
    find "$1" -name '*backup*' -prune -o -name '*.so*' -type f -print 2>/dev/null | while read -r so; do
        env -u LD_LIBRARY_PATH ldd "$so" 2>/dev/null | awk -v so="${so#"$1"/}" '/not found/ {print so ": " $1}'
    done | sort -u
}

# --before: what would the next `dnf upgrade` do to us?
# G15_DNF_OUT: a saved `LC_ALL=C dnf upgrade --assumeno` output, for testing.
check_before() {
    local out line so p n leaving stays spec
    local -A old=() new=() gone=()          # package name -> version-release
    local -a incoming=()
    section "What dnf upgrade would do"
    if [[ -n ${G15_DNF_OUT:-} ]]; then out=$(cat "$G15_DNF_OUT")
    else out=$(LC_ALL=C dnf upgrade --refresh --assumeno 2>&1); fi
    if grep -q '^Nothing to do' <<<"$out"; then ok "no updates"; return 0; fi
    if ! grep -q '^Transaction Summary' <<<"$out"; then
        printf '%s\n' "$out" | tail -15
        echo "  dnf could not work out the upgrade; nothing was checked."
        return 2
    fi
    local part=
    while read -r line; do
        case $line in
        "Transaction Summary"*) break ;;
        Removing*:) part=gone; continue ;;
        Skipping*:) part=skip; continue ;;
        *:) part=new; continue ;;
        esac
        set -- $line
        if [[ ${1:-} == replacing && $# -ge 5 ]]; then old[$2]=$4
        elif (($# < 5)) || [[ ! $2 =~ ^(aarch64|noarch|i686|x86_64)$ ]]; then continue
        elif [[ $part == gone ]]; then gone[$1]=$3; old[$1]=$3
        elif [[ $part == new ]]; then new[$1]=$3; incoming+=("$1-$3.$2")
        fi
    done <<<"$out"
    ok "${#new[@]} packages to install or update, ${#gone[@]} to remove"
    ((${#gone[@]} == 0)) || warn "packages that would be removed: ${!gone[*]}"

    section "Fedora libraries our drivers link"
    # soname -> which of our parts need it; libraries we bring ourselves do not count
    local -A need=()
    local name dir
    while IFS='|' read -r name dir; do
        [[ -e $dir ]] || continue
        while read -r so; do
            [[ -n $(find "$dir" -name "$so" -print -quit 2>/dev/null) ]] || need[$so]+="${need[$so]:+, }$name"
        done < <(find "$dir" -name '*backup*' -prune -o -name '*.so*' -type f -exec objdump -p {} \; 2>/dev/null |
                 awk '/NEEDED/ {print $2}' | sort -u)
    done <<<"desktop OpenGL|${mesa:-/nonexistent}
login screen|${greeter:-/nonexistent}
Vulkan|${vk:-/nonexistent}
Chrome video|${va:-/nonexistent}"
    local -a ask=()
    for so in "${!need[@]}"; do
        leaving= stays=
        while read -r p; do
            [[ -n $p ]] || continue
            if [[ -n ${old[$p]:-} ]]; then leaving+=" $p"; else stays=1; fi
        done < <(rpm -q --qf '%{NAME}\n' --whatprovides "$so()(64bit)" 2>/dev/null | grep -v ' ')
        [[ -n $stays || -z $leaving ]] || ask+=("$so|$leaving")
    done
    local provides= bad=
    if ((${#ask[@]} && ${#incoming[@]})); then
        provides=$(LC_ALL=C dnf -q repoquery --provides "${incoming[@]}" 2>/dev/null)
        if [[ -z $provides ]]; then
            fail "dnf did not say which libraries the new packages contain; try again"
            bad=1 ask=()
        fi
    fi
    for line in "${ask[@]}"; do
        so=${line%%|*}
        grep -qxF "$so()(64bit)" <<<"$provides" && continue
        bad=1
        fail "$so would be gone (update of${line#*|}); needed by: ${need[$so]}"
    done
    if [[ -n $bad ]]; then
        echo "        Do not upgrade yet: rebuild our drivers against the new packages first, or"
        echo "        leave the packages out: sudo dnf upgrade --exclude=NAME"
    elif ((${#need[@]} == 0)); then warn "found none of our drivers"
    else ok "all ${#need[@]} stay available (${#ask[@]} of them in updated packages)"; fi

    section "Other parts this repository changed"
    local hits=
    hit() { # PATTERN MESSAGE: warn if a package matches
        local m; m=$(printf '%s\n' "${!old[@]}" "${!new[@]}" | sort -u | grep -E "^($1)\$" | paste -sd' ')
        [[ -z $m ]] || { warn "$m: $2"; hits=1; }
    }
    hit 'm1n1|uboot-.*|update-m1n1|asahi-scripts' 'rewrites the boot loader file; read the boot loader lines of the check afterwards, before you restart'
    hit 'grub2-.*|grubby' "can reset the kernel options of the boot entries; read those lines afterwards, before you restart"
    hit 'kernel(-16k)?(-core)?' 'a new Fedora kernel; the G15 kernel stays, check afterwards that it is still the default'
    hit 'lsp-plugins-lv2' 'the patched speaker plugin has to be rebuilt afterwards (README, lsp-plugins-0001)'
    hit 'plasma-login-manager' 'can change the login screen; save your work before the first logout'
    [[ -n $hits ]] || ok "not touched"
    n=$(printf '%s\n' "${!new[@]}" | grep -cE '^(kwin|plasma-(workspace|desktop)|qt6-qtbase)$')
    ((n == 0)) || echo "  info  desktop packages are included: restart after the upgrade"
    [[ -z ${new[mesa-dri-drivers]:-} ]] || echo "  info  Fedora's Mesa is included; it is separate from ours and does not replace it"

    section "Result"
    if ((fails)); then echo "  $fails conflict(s), $warns warning(s): do not upgrade yet."; return 1; fi
    echo "  no conflict found ($warns warning(s)). After the upgrade, run this again without --before"
    echo "  (the dnf hook does it by itself) before you restart."
}
if [[ -n $before ]]; then check_before; exit $?; fi

section "G15 Mesa ($mesa)"
if [[ -z $mesa ]]; then
    warn "no G15 Mesa recorded in $gen (install-plasma-session.sh not run?)"
elif [[ ! -r $mesa/50_g15_mesa.json ]]; then
    fail "$mesa/50_g15_mesa.json missing: the session falls back to the CPU renderer"
else
    m=$(missing_libs "$mesa")
    if [[ -n $m ]]; then
        fail "the G15 Mesa needs libraries that are gone; KWin will not start on the GPU:"
        printf '%s\n' "$m" | sed 's/^/          /'
        echo "        Until it is rebuilt, boot Fedora's kernel or touch ~/.config/g15-plasma-cpu."
        echo "        Rebuild: recreate the build container so it has the same Fedora"
        echo "        packages (after a release upgrade, first change FROM fedora:NN in"
        echo "        container/Containerfile), then README step 5's 'Updating' commands."
    else
        ok "all libraries resolve"
    fi
    gal=$(find "$mesa" -name 'libgallium*.so' | head -1)
    want=$(objdump -p "$gal" 2>/dev/null | awk '/NEEDED.*libLLVM/ {print $2}')
    have=$(rpm -q --qf '%{VERSION}' llvm-libs 2>/dev/null)
    [[ -n $want ]] && printf '  info  built against %s, Fedora has llvm-libs %s\n' "$want" "$have"
fi

section "Login screen's copy of the G15 Mesa ($greeter)"
build_id() { readelf -n "$1" 2>/dev/null | awk '/Build ID/ {print $3; exit}'; }
if [[ -z $greeter ]]; then
    ok "not installed"
else
    gal2=$(find "$greeter" -name 'libgallium*.so' 2>/dev/null | head -1)
    m=$(missing_libs "$greeter")
    if [[ -z $gal2 || ! -r $greeter/50_g15_mesa.json ]]; then
        fail "$greeter is incomplete: rerun scripts/install-greeter-gpu.sh"
    elif [[ -n $m ]]; then
        fail "the login screen's Mesa needs libraries that are gone; the login screen may stay black:"
        printf '%s\n' "$m" | sed 's/^/          /'
        echo "        Put it on the CPU until then: sudo touch /etc/g15/greeter-cpu"
        echo "        After rebuilding the G15 Mesa: scripts/install-greeter-gpu.sh, and remove that file."
    else
        ok "all libraries resolve"
        if [[ -n ${gal:-} && $(build_id "$gal") != "$(build_id "$gal2")" ]]; then
            warn "it is another build than the desktop's Mesa: rerun scripts/install-greeter-gpu.sh"
        fi
    fi
fi

section "Vulkan driver ($vk)"
if [[ -z $vk ]]; then
    ok "not installed"
elif [[ ! -s $vk ]]; then
    fail "$vk missing: rerun scripts/install-vulkan.sh, or touch ~/.config/g15-no-vulkan"
else
    m=$(env -u LD_LIBRARY_PATH ldd "$vk" 2>/dev/null | awk '/not found/ {print $1}' | sort -u | paste -sd' ')
    if [[ -n $m ]]; then
        fail "the Vulkan driver needs libraries that are gone: $m"
        echo "        Rebuild it, then scripts/install-vulkan.sh. Until then: touch ~/.config/g15-no-vulkan"
    else ok "all libraries resolve"; fi
fi

section "VA-API driver for Chrome ($va)"
if [[ -z $va ]]; then
    ok "not installed"
elif [[ ! -s $va/v4l2_request_drv_video.so ]]; then
    fail "$va/v4l2_request_drv_video.so missing (scripts/build-libva-v4l2-request.sh)"
else
    m=$(missing_libs "$va")
    if [[ -n $m ]]; then fail "missing libraries: $m; rebuild with scripts/build-libva-v4l2-request.sh"
    else ok "all libraries resolve"; fi
fi

section "Boot loader (m1n1, U-Boot, device trees)"
conf=/etc/sysconfig/update-m1n1
if grep -q '^M1N1="/usr/local/lib/j613-display/m1n1.bin"' "$conf" 2>/dev/null; then
    ok "$conf still points at the J613 m1n1"
    [[ -e $conf.rpmnew ]] && warn "$conf.rpmnew exists: the package shipped a new default; compare it with $conf"
    m1n1=/usr/local/lib/j613-display/m1n1.bin
    boot=/boot/efi/m1n1/boot.bin
    n=$(stat -c %s "$m1n1")
    if $SUDO cmp -s -n "$n" "$m1n1" "$boot"; then
        ok "$boot starts with the J613 m1n1"
    else
        fail "$boot does not start with the J613 m1n1: run 'sudo update-m1n1' (it uses $conf)"
    fi
elif [[ -e /usr/local/lib/j613-display/m1n1.bin ]]; then
    fail "$conf no longer points at the J613 m1n1 (overwritten by an update?): rerun scripts/install-display.sh"
else
    ok "external-display setup not installed"
fi

section "G15 kernel and its boot entry"
found=
while read -r entry; do
    [[ -n $entry ]] || continue
    found=1
    kver=$(basename "$entry" .conf); kver=${kver#*-}
    ok "boot entry $(basename "$entry")"
    # each G15 kernel has its own folder under /boot; the entry names it
    image=/boot$($SUDO sed -n 's/^linux[[:space:]]*//p' "$entry")
    initrd=/boot$($SUDO sed -n 's/^initrd[[:space:]]*\([^[:space:]]*\).*/\1/p' "$entry")
    $SUDO test -s "$image" || fail "$image missing: reinstall kernel $kver (scripts/install-kernel.sh)"
    [[ -d /lib/modules/$kver/kernel ]] || fail "/lib/modules/$kver missing: reinstall kernel $kver (scripts/install-kernel.sh)"
    $SUDO test -s "$initrd" || warn "no initramfs $initrd"
done < <($SUDO sh -c 'ls "$1"/*-display-driver-g15.conf 2>/dev/null' sh "$entries")
[[ -n $found ]] || fail "the G15 boot entry is gone: rerun scripts/install-kernel.sh"
default=$($SUDO grubby --default-kernel 2>/dev/null)
newest=$(rpm -q --last kernel-16k-core kernel-core 2>/dev/null | head -1 | awk '{print $1}')
ok "default boot: $default (newest Fedora kernel: ${newest:-?})"
if [[ $(uname -r) == *-display-driver-g15 ]]; then
    ok "running the G15 kernel"
fi

section "Kernel options in the boot entries"
display=; [[ -e /usr/local/lib/j613-display/m1n1.bin ]] && display=1
options() { $SUDO sed -n 's/^options[[:space:]]*//p' "$1" | tr '\n' ' '; }
has() { [[ " $1 " == *" $2 "* ]]; }
# running: options the running G15 kernel was started with that no G15 entry has any more
running=; [[ $(uname -r) == *-display-driver-g15 ]] && running=$(sed 's/BOOT_IMAGE=[^ ]* *//' /proc/cmdline)
best= bestfile=
while read -r f; do
    [[ -n $f ]] || continue
    n=$(basename "$f" .conf); n=${n#*-} o=$(options "$f") bad=
    title=$($SUDO sed -n 's/^title[[:space:]]*//p' "$f")
    case $n in
    *-display-driver-g15*)
        if [[ $n == *-text ]]; then
            has "$o" systemd.unit=multi-user.target || bad+=" systemd.unit=multi-user.target"
        elif ! has "$o" systemd.unit=graphical.target && ! has "$o" systemd.unit=multi-user.target; then
            bad+=" systemd.unit=graphical.target"
        fi
        [[ -z $display ]] || has "$o" modprobe.blacklist=sn201202x || bad+=" modprobe.blacklist=sn201202x"
        if [[ -n $bad ]]; then
            fail "\"$title\" lost kernel options:$bad"
            echo "        Put them (and any of your own) back at the end of the options line in"
            echo "        $f"
        else
            ok "\"$title\""
        fi
        if [[ -n $running ]]; then
            gone=; for a in $running; do has "$o" "$a" || gone+=" $a"; done
            if [[ -z $bestfile ]] || (( ${#gone} < ${#best} )); then best=$gone bestfile=$f; fi
        fi ;;
    *rescue*) ;;
    *)
        [[ -n $display ]] || continue
        if has "$o" module_blacklist=appledrm; then ok "\"$title\""
        else
            warn "\"$title\" has no module_blacklist=appledrm (Fedora's kernel would load the display driver):"
            echo "        sudo grubby --update-kernel=/boot$($SUDO sed -n 's/^linux[[:space:]]*//p' "$f") --args=module_blacklist=appledrm"
        fi ;;
    esac
done < <($SUDO sh -c 'ls "$1"/*.conf 2>/dev/null' sh "$entries")
if [[ -n $best ]]; then
    warn "the running kernel was started with options that no G15 entry has now:"
    printf '%s\n' $best | sed 's/^/          /'
    echo "        If you did not remove them yourself, an update did. Nearest entry:"
    echo "        $bestfile"
fi

section "Speakers (patched LSP loudness compensation)"
fix=$HOME/.local/lib/lv2-lsp-fix
dropin=$HOME/.config/systemd/user/wireplumber.service.d/lv2-lsp-fix.conf
if [[ ! -e $dropin ]]; then
    ok "not installed"
else
    so=$fix/lsp-plugins.lv2/lsp-plugins-lv2.so
    inst=$(rpm -q --qf '%{INSTALLTIME}' lsp-plugins-lv2 2>/dev/null)
    built=$(stat -c %Y "$so" 2>/dev/null || echo 0)
    if [[ ! -s $so ]]; then
        fail "$so missing; delete $dropin or rebuild (README, lsp-plugins-0001)"
    elif [[ -n $inst && $inst -gt $built ]]; then
        warn "lsp-plugins-lv2 $(rpm -q --qf '%{VERSION}-%{RELEASE}' lsp-plugins-lv2) was updated after the patched build:"
        echo "        rebuild it (README, lsp-plugins-0001), or delete $dropin"
    else
        ok "patched build is newer than Fedora's lsp-plugins-lv2"
    fi
    dangling=$(find "$fix" -xtype l 2>/dev/null)
    [[ -z $dangling ]] || fail "dangling links in $fix (Fedora removed bundles): $(echo $dangling)"
    for b in /usr/lib64/lv2/*.lv2; do
        [[ -e $fix/$(basename "$b") ]] || warn "new LV2 bundle $(basename "$b") not linked into $fix"
    done
fi

section "Browser launchers"
apps=${XDG_DATA_HOME:-$HOME/.local/share}/applications
if [[ ! -e $HOME/.local/bin/g15-browser ]]; then
    ok "not installed"
else
    for d in firefox.desktop google-chrome.desktop; do
        sys=/usr/share/applications/$d
        [[ -e $sys && -e $apps/$d ]] || continue
        if [[ $sys -nt $apps/$d ]]; then
            warn "$sys is newer than your copy: rerun scripts/install-browser-launchers.sh"
        else
            ok "$d"
        fi
    done
fi

section "Result"
if (( fails )); then
    echo "  $fails problem(s), $warns warning(s): fix the FAIL lines before rebooting into the G15 kernel."
    exit 1
fi
echo "  nothing broken ($warns warning(s))."
