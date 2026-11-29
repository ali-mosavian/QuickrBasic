#!/usr/bin/env python3
"""perfbuild_test.py: MEM_CHECK, the test build's trap on a host pointer taken for an Addr, stays in the
test build (build/host). It came through HOST_CFLAGS into build/hostperf, which tools/bench.py and the
size bars measure, and into the GUI build: a bounds check in every addr_of, read as the LE port's cost."""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def commands(target):
    return subprocess.run(["make", "-n", "-B", target], cwd=ROOT, capture_output=True, text=True).stdout


def test_only_the_test_build_checks_addresses():
    assert "-DMEM_CHECK" not in commands("build/hostperf/basic"), "the perf build has the test build's check"
    assert "-DMEM_CHECK" in commands("build/host/basic"), "the test build lost its check"


if __name__ == "__main__":
    test_only_the_test_build_checks_addresses()
    print("ok")
