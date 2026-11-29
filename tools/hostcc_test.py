#!/usr/bin/env python3
"""hostcc_test.py: the core builds with compilers that stand for other hosts.
- gcc's x87 math: C evaluates floats as long double (FLT_EVAL_METHOD 2, the 68881's too). A double
  literal is a long double there, and pfpu.c's `constexpr double` DMAX from one stopped the m68k build.
- gcc for arm64 (aarch64-linux-gnu-gcc, when installed): gcc 15 crashed (aarch64_function_arg_alignment)
  on an argument read through an aligned(1) Word, and on an Le16 field of a PACKED record."""

import os
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FLAGS = ["-D_DEFAULT_SOURCE", "-D__cdecl=", "-DARENA_AT_ZERO=0", "-DPFIL_PATH=4096", "-Isrc/plat/host/include",
         "-Isrc", "-Isrc/core"]


def build(cc, extra, source):
    run = subprocess.run([cc, "-std=c2x", "-O1", "-c", "-o", os.devnull, *extra, *FLAGS, source], cwd=ROOT,
                         capture_output=True, text=True)
    return None if run.returncode == 0 else run.stderr


def main():
    bad = []
    err = build(os.environ.get("GCC", "gcc"), ["-mfpmath=387"], "src/plat/host/pfpu.c")
    if err:
        bad.append("pfpu.c with long double evaluation:\n" + err)
    arm = os.environ.get("GCC_ARM64", "aarch64-linux-gnu-gcc")
    if shutil.which(arm):
        core = sorted(str(p.relative_to(ROOT)) for p in (ROOT / "src/core").rglob("*.c"))
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            for source, err in zip(core, pool.map(lambda c: build(arm, [], c), core)):
                if err:
                    bad.append(f"{source} with gcc for arm64:\n" + err)
    else:
        print(f"note: {arm} not installed, the arm64 build not tried")
    if bad:
        sys.exit("FAIL " + "\nFAIL ".join(bad))
    print("ok")


if __name__ == "__main__":
    main()
