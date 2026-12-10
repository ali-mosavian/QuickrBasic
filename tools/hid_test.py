#!/usr/bin/env python3
"""hid_test.py: hid.qbx on DOS, the host's own INT 9 handler, keys given the 8042 (D2) as the
keyboard's. Each comes in order, a down then an up, and typed has each down's character: with
nothing reading INKEY$, the BIOS's key buffer filled at 15 keys and typed got nothing more. A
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

# each key down and up as the keyboard's byte, a tick apart: a D2 drops a byte not yet delivered
KEYS = f"""IMPORT hid
DIM SHARED scans(1 TO {len(SCANS)})
FOR i = 1 TO {len(SCANS)}: READ scans(i): NEXT
DATA {",".join(str(s) for s in SCANS)}
hid.update
FOR i = 1 TO {len(SCANS)}
    give scans(i)
    give scans(i) OR &H80
NEXT
PRINT changes$

' The changes at an update: a letter for each down, a . for each up, then | and the text typed.
FUNCTION changes$
    DIM e AS hid.HidEvent
    hid.update
    DO WHILE hid.poll(e)
        IF e.kind = hid.EVENT_KEY_DOWN THEN s$ = s$ + CHR$(97 + e.code - hid.KEY_A)
        IF e.kind = hid.EVENT_KEY_UP THEN s$ = s$ + "."
    LOOP
    changes$ = s$ + "|" + hid.typed
END FUNCTION

SUB give (b)
    OUT &H64, &HD2
    OUT &H60, b
    t! = TIMER
    DO: LOOP WHILE TIMER = t!
END SUB
"""


def main() -> None:
    files = {"hid.qbx": (dosrun.COM.parent / "lib/hid.qbx").read_bytes()}
    with tempfile.TemporaryDirectory() as tmp:
        r = dosrun.run({"keys": (KEYS, "", "", files), "after": 'PRINT "after"'}, Path(tmp) / "work", file=True)
    want = "".join(c + "." for c in LETTERS) + "|" + LETTERS
    ok = r["keys"].out.strip() == want and r["after"].out.strip() == "after"
    print("hid ok" if ok else f"FAIL keys {r['keys'].out!r} ({r['keys'].reason}), want {want!r}")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
