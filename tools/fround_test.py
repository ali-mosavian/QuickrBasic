"""fround_test.py: the DOS VM rounds a SINGLE product to 32 bits before adding to it, as F.MUL and F.ADD apart do. An
x87 keeps a product at 64 bits until it is stored: F.LD.L.MAD fused the two, and a sum could round otherwise."""

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OBJDUMP = os.environ.get("OBJDUMP", "objdump")
FN, OBJ = "_exec_loop", "build/c/obj/core/vm/exec.obj"


def main() -> int:
    subprocess.run(["make", OBJ], cwd=ROOT, check=True, capture_output=True)
    gnu = "GNU" in subprocess.run([OBJDUMP, "--version"], capture_output=True, text=True).stdout
    coff = ["-b", "pe-i386"] if gnu else []  # GNU's cannot tell COFF's flavours apart
    one = f"--disassemble={FN}" if gnu else f"--disassemble-symbols={FN}"
    listing = subprocess.run([OBJDUMP, *coff, "-d", "--no-show-raw-insn", one, OBJ],
                             cwd=ROOT, check=True, capture_output=True, text=True).stdout
    assert f"<{FN}>:" in listing, f"{FN} not in {OBJ}"
    multiplied = None  # the last fmul's line, while it is not stored
    for line in listing.splitlines():
        op = re.match(r"\s*[0-9a-f]+:\s+(\S+)", line)
        if not op:
            continue
        if op[1].startswith("fmul"):
            multiplied = line
        elif op[1].startswith("fst"):
            multiplied = None
        elif op[1].startswith("fadd") and multiplied:
            sys.exit(f"a product added at 64 bits:\n{multiplied}\n{line}")
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
