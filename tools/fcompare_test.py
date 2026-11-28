"""fcompare_test.py: the DOS draw path compares a corner's floats as integers. A P5's fucom, fnstsw and sahf take
about 10 cycles a compare: TEMPLE's corners spent 137k cycles of a P100's frame clamping depth in the driver, and 97k
on the player's band check."""

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OBJDUMP = os.environ.get("OBJDUMP", "objdump")
# each function and the object it is in: no x87 compare
COMPARED = {
    "_tdfx_corners": "build/c/drivers/3dfx/setup.obj",
    "_cut_inside": "build/c/obj/plat/dos32/accel/cut.obj",
}


def main() -> int:
    subprocess.run(["make", *sorted(set(COMPARED.values()))], cwd=ROOT, check=True, capture_output=True)
    version = subprocess.run([OBJDUMP, "--version"], capture_output=True, text=True).stdout
    gnu = "GNU" in version
    coff = ["-b", "pe-i386"] if gnu else []  # GNU's cannot tell COFF's flavours apart
    for fn, obj in COMPARED.items():
        one = f"--disassemble={fn}" if gnu else f"--disassemble-symbols={fn}"
        listing = subprocess.run([OBJDUMP, *coff, "-d", "--no-show-raw-insn", one, obj],
                                 cwd=ROOT, check=True, capture_output=True, text=True).stdout
        assert f"<{fn}>:" in listing, f"{fn} not in {obj}"
        assert "fnstsw" not in listing, f"{fn} compares floats on the FPU"
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
