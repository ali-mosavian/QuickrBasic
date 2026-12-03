#!/usr/bin/env python3
"""unit_inputs_test.py: making build/host/unit_tests makes the files the unit tests read. A fresh
checkout's lacked build/host/lib's gfx.qbx and stdlib modules: three tests crashed, one failed."""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INPUTS = ("build/host/lib/gfx.qbx", "build/host/lib/.stdlib", "build/host/test.hlp")


def unit_tests_recipes() -> str:
    """The commands making build/host/unit_tests from nothing would run."""
    return subprocess.run(
        ["make", "-n", "-B", "build/host/unit_tests"], cwd=ROOT, capture_output=True, text=True, check=True
    ).stdout


def main() -> None:
    made = unit_tests_recipes()
    missing = [f for f in INPUTS if f not in made]
    assert not missing, f"build/host/unit_tests does not make {missing}"
    print("ok")


if __name__ == "__main__":
    main()
