#!/usr/bin/env python3
"""input_test.py: stdlib's input on DOS, its own INT 9 handler, keys given the 8042 (D2) as the
keyboard's. Each comes in order, a down then an up, and typed() has each down's character: with
nothing reading INKEY$, the BIOS's key buffer filled at 15 keys and typed() got nothing more. A
program run after it, the BIOS's handler back, still runs."""

import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).parent))
import dosrun

LETTERS = "qwertyuiopasdfghjklz"
SCANS = [0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1E, 0x1F, 0x20, 0x21, 0x22,
         0x23, 0x24, 0x25, 0x26, 0x2C]  # LETTERS' make codes

# changes(): the changes since the last call, a letter for each down, then | and the text typed
SEEN = """option dialect quickr
import input
import text
from input import InputEvent, InputKind

function changes() as string
    input.update()
    var e as InputEvent
    var s = ""
    while input.next(e)
        if e.kind = InputKind.key_down then s += text.chr(97 + int(e.key))
        if e.kind = InputKind.key_up then s += "."
    wend
    return s + "|" + input.typed()
end function
"""

# each key down and up as the keyboard's byte, a tick apart: a D2 drops a byte not yet delivered
KEYS = f"""IMPORT seen
DIM SHARED scans(1 TO {len(SCANS)})
FOR i = 1 TO {len(SCANS)}: READ scans(i): NEXT
DATA {",".join(str(s) for s in SCANS)}
x$ = seen.changes$()
FOR i = 1 TO {len(SCANS)}
    give scans(i)
    give scans(i) OR &H80
NEXT
PRINT seen.changes$()

SUB give (b)
    OUT &H64, &HD2
    OUT &H60, b
    t! = TIMER
    DO: LOOP WHILE TIMER = t!
END SUB
"""


def main() -> None:
    files = {f"{m}.bas": (ROOT / f"stdlib/{m}.bas").read_bytes() for m in ("input", "text")}
    files["seen.bas"] = SEEN.encode()
    with tempfile.TemporaryDirectory() as tmp:
        r = dosrun.run({"keys": (KEYS, "", "", files), "after": 'PRINT "after"'}, Path(tmp) / "work", file=True)
    want = "".join(c + "." for c in LETTERS) + "|" + LETTERS
    ok = r["keys"].out.strip() == want and r["after"].out.strip() == "after"
    print("input ok" if ok else f"FAIL keys {r['keys'].out!r} ({r['keys'].reason}), want {want!r}")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
