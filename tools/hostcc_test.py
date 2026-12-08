#!/usr/bin/env python3
"""hostcc_test.py: the core builds with compilers that stand for other hosts.
- gcc's x87 math: C evaluates floats as long double (FLT_EVAL_METHOD 2, the 68881's too). A double
  literal is a long double there, and pfpu.c's `constexpr double` DMAX from one stopped the m68k build.
- gcc for arm64 (aarch64-linux-gnu-gcc, when installed): gcc 15 crashed (aarch64_function_arg_alignment)
  on an argument read through an aligned(1) Word, and on an Le16 field of a PACKED record.
- gcc for m68k without an FPU (-m68000 -msoft-float, when installed): its <fenv.h> names no rounding
  mode, so pfpu.c did not build, and soft-float ignores fesetround: it must round in rndint instead."""

import os
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FLAGS = ["-D_DEFAULT_SOURCE", "-D__cdecl=", "-DARENA_AT_ZERO=0", "-DPFIL_PATH=4096", "-Isrc/plat/host/include",
         "-Isrc", "-Isrc/core"]


def build(cc, extra, source, out=os.devnull):
    run = subprocess.run([cc, "-std=c2x", "-O1", "-c", "-o", out, *extra, *FLAGS, source], cwd=ROOT,
                         capture_output=True, text=True)
    return None if run.returncode == 0 else run.stderr


def soft_m68k(cc):
    """pfpu.c for m68k without an FPU: None, or what is wrong."""
    with tempfile.TemporaryDirectory() as tmp:
        obj = os.path.join(tmp, "pfpu.o")
        err = build(cc, ["-m68000", "-msoft-float"], "src/plat/host/pfpu.c", obj)
        if err:
            return err
        nm = os.environ.get("NM_M68K", "m68k-linux-gnu-nm")
        undefined = subprocess.run([nm, "-u", obj], capture_output=True, text=True).stdout.split()
        return "calls fesetround, which soft-float ignores" if "fesetround" in undefined else None


def x87_gcc(cc: str) -> bool:
    """Whether cc is gcc for x86. clang has no -mfpmath=387 on arm64 and does not reproduce the bug on x86."""

    def ask(flag: str) -> str:
        return subprocess.run([cc, flag], capture_output=True, text=True).stdout

    return "clang" not in ask("--version") and ask("-dumpmachine").startswith(("x86_64", "i386", "i686"))


def main():
    bad = []
    gcc = os.environ.get("GCC", "gcc")
    if x87_gcc(gcc):
        err = build(gcc, ["-mfpmath=387"], "src/plat/host/pfpu.c")
        if err:
            bad.append("pfpu.c with long double evaluation:\n" + err)
    else:
        print(f"note: {gcc} is not gcc for x86, the long double build not tried")
    arm = os.environ.get("GCC_ARM64", "aarch64-linux-gnu-gcc")
    if shutil.which(arm):
        core = sorted(str(p.relative_to(ROOT)) for p in (ROOT / "src/core").rglob("*.c"))
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            for source, err in zip(core, pool.map(lambda c: build(arm, [], c), core)):
                if err:
                    bad.append(f"{source} with gcc for arm64:\n" + err)
    else:
        print(f"note: {arm} not installed, the arm64 build not tried")
    m68k = os.environ.get("GCC_M68K_CC", "m68k-linux-gnu-gcc")
    if shutil.which(m68k):
        err = soft_m68k(m68k)
        if err:
            bad.append("pfpu.c with gcc for m68k without an FPU:\n" + err)
    else:
        print(f"note: {m68k} not installed, the soft-float m68k build not tried")
    if bad:
        sys.exit("FAIL " + "\nFAIL ".join(bad))
    print("ok")


if __name__ == "__main__":
    main()
