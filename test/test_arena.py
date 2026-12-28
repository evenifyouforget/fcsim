"""Editor regression tests: runs each scenario in arena_test_asan (built from
test/arena_test_main.cpp with ASan/UBSan) in its own process. The scenarios read
fixtures such as test/designs/*.xml relative to the repository root, so they run
from there whatever directory pytest was started in (#238)."""

import os
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).parent.parent
BINARY = ROOT / "arena_test_asan"
ENV = {
    **os.environ,
    "ASAN_OPTIONS": "halt_on_error=1:print_stacktrace=1",
    "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1",
}


def _scenarios():
    result = subprocess.run(
        [str(BINARY), "--list"],
        capture_output=True,
        text=True,
        check=True,
        cwd=ROOT,
    )
    return result.stdout.split()


@pytest.mark.parametrize("scenario", _scenarios())
def test_arena(scenario):
    result = subprocess.run(
        [str(BINARY), scenario],
        capture_output=True,
        text=True,
        env=ENV,
        timeout=60,
        cwd=ROOT,
    )
    assert result.returncode == 0, result.stdout + result.stderr
