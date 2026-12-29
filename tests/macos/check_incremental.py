"""Exercise the real object graphs without touching the timestamps of any sources.

Run after building the application. make -W models a newer input, including
transitive header dependencies discovered through Clang's .d files.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]


def check(folder, targets, changed=None, expected=(), *, links=None, label=None):
    cmd = ["make", "-j4", f"PYTHON={sys.executable}", *targets]
    if changed:
        cmd.extend(["-W", changed])
    start = time.monotonic()
    result = subprocess.run(cmd, cwd=ROOT/folder, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    elapsed = time.monotonic() - start
    sources = sorted(Path(p).name for p in re.findall(r' -c "([^"]+)"', result.stdout))
    linked = sum(" -o " in line and " -c " not in line for line in result.stdout.splitlines())
    if links is None:
        links = int(bool(expected))
    if result.returncode or sources != sorted(expected) or linked != links:
        print(result.stdout, file=sys.stderr)
        raise RuntimeError(f"{cmd} compiled {sources}, linked={linked}, expected {expected}, links={links}")
    case = label or changed or "no changes"
    print(f"PASS {folder} {case} -> {len(sources)} compiled, {linked} linked ({elapsed:.3f}s)")


def check_subsecond_build():
    # Exercise the actual timestamp check. -W bypasses it, and a fast build
    # crossing a whole-second boundary would otherwise hide the regression.
    with tempfile.TemporaryDirectory(prefix="koma incremental ") as tmp:
        folder = Path(tmp)
        shutil.copyfile(ROOT/"mk/compile.mk", folder/"compile.mk")
        (folder/"Makefile").write_text("""CXX := clang++
BUILD_DIR := build
OBJS := build/obj/probe.o
include compile.mk
$(OBJ_DIR)/%.o: %.cpp
\t$(COMPILE)
build/probe: $(OBJS) force-precise
\t$(LINK)
""")
        (folder/"probe.cpp").write_text('#include "value.hpp"\nint main() { return VALUE; }\n')
        header = folder/"value.hpp"
        header.write_text("#define VALUE 1\n")
        targets = ["build/probe"]
        check(folder, targets, expected=["probe.cpp"], label="clean")
        header.write_text("#define VALUE 0\n")
        obj = folder/"build/obj/probe.o"
        exe = folder/"build/probe"
        base = (int(time.time()) - 5) * 1_000_000_000
        for path in folder.rglob("*"):
            if path.is_file():
                os.utime(path, ns=(base, base))
        later = base + 500_000_000
        os.utime(header, ns=(later, later))
        check(folder, targets, expected=["probe.cpp"], label="same-second header")
        subprocess.run([exe], check=True)
        os.utime(header, ns=(base, base))
        os.utime(exe, ns=(base, base))
        os.utime(obj, ns=(later, later))
        check(folder, targets, links=1, label="same-second object")
        obj.with_suffix(".d").rename(obj.with_suffix(".saved"))
        check(folder, targets, expected=["probe.cpp"], label="missing dependency file")
        check(folder, targets)


def main():
    app = ["binary"]
    engine = ["all"]
    cache = ROOT/"build/raw-helper/obj/config"
    match = re.search(r"-I(\.\./\.\./build/raw-helper/LibRaw-[0-9a-f]+)", cache.read_text())
    if not match:
        raise RuntimeError("Run core/raw/build.sh before the incremental tests.")
    raw = ["-f", "Makefile.macos", f"LIBRAW_DIR={match[1]}", "helper"]
    check("apps/macos", app)
    check("engine", engine)
    check("core/raw", raw)
    check("apps/macos", app, "src/KomaWebRender.mm", ["KomaWebRender.mm"])
    check("apps/macos", app, "src/KomaAgentSchema.hpp", ["KomaAgent.mm", "KomaAgentMasks.mm"])
    check("core/raw", raw, "main.cpp", ["main.cpp"])
    raw_sources = ["main.cpp", "KomaRawResize.cpp"]
    override = [*raw, "CXXFLAGS=-std=c++17 -O1 -Wall -Wextra"]
    check("core/raw", override, expected=raw_sources, label="changed compiler flags")
    check("core/raw", override)
    check("core/raw", raw, expected=raw_sources, label="restored compiler flags")
    check("core/raw", raw)
    check("engine", ["lib"], "recipes/cf_recipe.hpp", ["cf_recipe.cpp", "cf_metal_engine.mm"])
    # A changed dylib relinks its clients, without recompiling their sources.
    check("engine", engine, links=1, label="updated library")
    check("apps/macos", app, links=1, label="updated library")
    check("core/raw", raw)
    check("engine", engine)
    check("apps/macos", app)
    check_subsecond_build()


if __name__ == "__main__":
    main()
