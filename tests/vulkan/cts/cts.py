#!/usr/bin/env python3
"""Run groups of the Vulkan conformance tests (deqp-vk) on our driver.

  cts.py [--gpu] [-b N] [-n MAX] [-s STEP] [-x REGEX] OUT PATTERN...

PATTERN is a shell pattern of case names without "dEQP-VK.", e.g.
'api.smoke.*'. Without --gpu the driver runs on the fake G15 of vkshim.sh:
nothing is drawn, so only crashes, errors and hangs mean something there.

Cases run in batches, each in its own process with a memory limit. A crash or
a hang costs one case; the rest of the batch goes on in a new process. With
--gpu the kernel's error counters are read after every batch, and the run
stops at the first change or lost device. OUT gets one "RESULT case" line per
case and is read back, so the same command continues an interrupted run.
"""
import argparse, collections, fnmatch, os, pathlib, re, signal, subprocess
import sys, tempfile, time

HOME = pathlib.Path.home()
G15 = HOME / "codex/g15-build"
INSTALL = G15 / "mesa-vk-install"
BIN = G15 / "cts-build/external/vulkancts/modules/vulkan"
LISTS = G15 / "vk-gl-cts/external/vulkancts/mustpass/main"
# Known to kill the GPU on this machine, or made to provoke hangs and faults.
NEVER = r"device_lost|infinite|graphicsfuzz|postmortem"
# Only with --queries: our driver counts in the shader, not in hardware.
QUERIES = r"|occlusion|query_pool|(?<!no)_queries|\.queries"
# These read out of bounds on purpose: only with --robustness, after vkrobust
# has passed. What leaves the memory itself is never run.
ROBUST = r"|robustness"
NEVER += r"|out_of_alloc"
# GPU timeout 2026-12-29 in the first of these with a vertex shader that writes
# a whole image; cause not proven (its length, or two devices at once).
NEVER += r"|cross_instance|write_image_(vertex|tess|geom).*64x64x8"


def cases(patterns, exclude):
    files = [LISTS / l for l in (LISTS / "vk-default.txt").read_text().split()]
    groups = {p.split(".")[0].replace("_", "-") for p in patterns}
    exact = {"dEQP-VK." + p for p in patterns if not re.search(r"[*?[]", p)}
    pats = [re.compile(fnmatch.translate("dEQP-VK." + p)) for p in patterns
            if "dEQP-VK." + p not in exact]
    for f in files:
        rel = str(f.relative_to(LISTS / "vk-default")).replace(".txt", "")
        if rel.split("/")[0] not in groups and not any("*" in g for g in groups):
            continue
        for line in f.read_text().split():
            if (line in exact or any(p.match(line) for p in pats)) and not exclude.search(line):
                yield line


def errors():
    text = subprocess.run(
        ["sudo", "-n", "cat", "/sys/kernel/debug/asahi/g15_accounting"],
        capture_output=True, text=True).stdout
    found = re.findall(r"(crashed|completion_errors|recoveries)=(\d+)", text)
    if not found:
        sys.exit("cannot read the GPU error counters")
    return found


SHADERS = collections.Counter()


def environment(gpu):
    env = {k: v for k, v in os.environ.items()
           if k not in ("LIBGL_ALWAYS_SOFTWARE", "GBM_ALWAYS_SOFTWARE",
                        "LD_PRELOAD")}
    icd = next(INSTALL.rglob("asahi_icd*.json"))
    env |= {"HK_G15": "1", "ASAHI_G15_GRAPHICS": "1",
            "MESA_SHADER_CACHE_DISABLE": "1", "VK_DRIVER_FILES": str(icd),
            "LD_LIBRARY_PATH": f"{INSTALL}/lib:{INSTALL}/lib64"}
    if not gpu:
        env["LD_PRELOAD"] = str(
            next(INSTALL.rglob("libasahi_g15_noop_drm_shim.so")))
    return env


def run(batch, env, idle_limit):
    """Returns ({case: result}, lost device?)."""
    results, current, lost = {}, None, False
    with tempfile.TemporaryDirectory() as tmp:
        lst = pathlib.Path(tmp, "list")
        lst.write_text("\n".join(batch) + "\n")
        sets = [f"--setenv={k}={env[k]}" for k in env
                if k.startswith(("HK_", "ASAHI_", "MESA_", "VK_", "LD_"))]
        cmd = ["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=4G",
               "-p", "MemorySwapMax=0", "nice", "-n", "10", "env",
               *[s.removeprefix("--setenv=") for s in sets],
               "./deqp-vk", f"--deqp-caselist-file={lst}",
               f"--deqp-log-filename={tmp}/log.qpa", "--deqp-log-images=disable",
               "--deqp-log-shader-sources=disable", "--deqp-shadercache=disable",
               "--deqp-terminate-on-device-lost=enable"]
        clean = {k: v for k, v in env.items() if not k.startswith("LD_")}
        out = open(pathlib.Path(tmp, "out"), "w+", errors="replace")
        p = subprocess.Popen(cmd, cwd=BIN, env=clean, stdout=out,
                             stderr=subprocess.STDOUT, start_new_session=True)
        size, since, hung = 0, time.time(), False
        while p.poll() is None:
            time.sleep(0.05)
            now = os.fstat(out.fileno()).st_size
            if now != size:
                size, since = now, time.time()
            elif time.time() - since > idle_limit:
                hung = True
                os.killpg(p.pid, signal.SIGKILL)
                p.wait()
        out.seek(0)
        for line in out:
            # With AGX_APPLE9_STATS=1: how many shaders spilled registers
            m = re.search(r"APPLE9_CODEGEN .* saves=(\d+)", line)
            if m:
                SHADERS["spilled" if int(m[1]) else "not spilled"] += 1
                continue
            m = re.match(r"Test case '(.*)'\.\.", line)
            if m:
                current = m[1]
                continue
            # Some tests print text without a newline in front of it.
            m = re.search(r"  (Pass|Fail|NotSupported|QualityWarning|"
                         r"CompatibilityWarning|InternalError|ResourceError|"
                         r"Waiver|Timeout|Crash|Pending|DeviceLost) \((.*)", line)
            if m and current:
                note = m[2].rstrip().rstrip(")")
                results[current] = m[1] + ("" if m[1] == "Pass" else f" # {note}")
                lost |= "DEVICE_LOST" in line
                current = None
            elif "DEVICE_LOST" in line:
                lost = True
        if current:
            results[current] = "Hang" if hung else f"Crash # rc {p.returncode}"
        elif not results:
            out.seek(0)
            sys.exit(f"deqp-vk did not start (rc {p.returncode}):\n"
                     + out.read()[-2000:])
    return results, lost


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--robustness", action="store_true",
                    help="admit the out-of-bounds tests, see NEVER")
    a.add_argument("--gpu", action="store_true")
    a.add_argument("--queries", action="store_true",
                    help="admit occlusion and other queries on the GPU")
    a.add_argument("-b", type=int, default=200, help="cases per process")
    a.add_argument("-n", type=int, default=0, help="at most so many cases")
    a.add_argument("-s", type=int, default=1, help="only every STEPth case")
    a.add_argument("-x", default="", help="also leave out this pattern")
    a.add_argument("-t", type=int, default=30, help="hang after so many s")
    a.add_argument("out")
    a.add_argument("pattern", nargs="+")
    a = a.parse_args()
    # @FILE: one case per line
    a.pattern = [c for p in a.pattern for c in
                 (pathlib.Path(p[1:]).read_text().split() if p[0] == "@" else [p])]
    exclude = re.compile(NEVER + (QUERIES if a.gpu and not a.queries else "") + ("" if a.robustness else ROBUST) + (f"|{a.x}" if a.x else ""))
    todo = list(cases(a.pattern, exclude))[::a.s]
    if a.n:
        todo = todo[:a.n]
    out = pathlib.Path(a.out)
    done = {}
    if out.exists():
        for line in out.read_text().splitlines():
            result, case, *note = line.split(" ", 2)
            done[case] = result
    todo = [c for c in todo if c not in done]
    print(f"{len(todo)} cases to run, {len(done)} already done", flush=True)
    env = environment(a.gpu)
    before = errors() if a.gpu else None
    if before and any(int(n) for _, n in before):
        sys.exit(f"the GPU already had errors since the last boot: {before}")
    status = 0
    with out.open("a") as f:
        while todo:
            results, lost = run(todo[:a.b], env, a.t)
            for c, r in results.items():
                kind, _, note = r.partition(" ")
                f.write(f"{kind} {c} {note}".rstrip() + "\n")
                done[c] = kind
            f.flush()
            todo = [c for c in todo if c not in results]
            if a.gpu and (lost or errors() != before):
                print(f"STOP: GPU error, before {before}, now {errors()}, "
                      f"device lost: {lost}\nlast batch: "
                      + " ".join(list(results)[-3:]))
                status = 1
                break
            if lost:
                print("device lost near " + " ".join(list(results)[-2:]))
    count = collections.Counter(done.values())
    print(", ".join(f"{k} {v}" for k, v in count.most_common()))
    if SHADERS:
        print("shaders:", dict(SHADERS))
    sys.exit(status)


main()
