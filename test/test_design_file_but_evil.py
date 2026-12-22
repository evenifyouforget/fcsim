"""
Like test_design_file.py but the fuzzer is more evil
"""

import os
import random
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import pytest

ROOT = Path(__file__).parent.parent
TOOL = ROOT / "fcd_tool"
TOOL_ASAN = ROOT / "fcd_tool_asan"
REF = ROOT / "test" / "fcd_ref.py"
XML_DESIGNS = sorted((ROOT / "test" / "designs").glob("*.xml"))
# partial args for rust
RUST_ARGS = ["cargo", "run"]
RUST_DIR = ROOT / "fclib-rust"
RUST_DATAERR = 65


def run(args, binary=TOOL):
    return subprocess.run(
        [str(binary)] + [str(a) for a in args], capture_output=True, text=True
    )


def run_rust(args, stdin):
    return subprocess.run(
        RUST_ARGS + [str(a) for a in args],
        stdin=stdin,
        capture_output=True,
        cwd=RUST_DIR,
    )


def with_crc(body: bytes) -> bytes:
    return body + struct.pack("<I", zlib.crc32(body))


def rust_agree(tmp_path, fcd: Path):
    """
    Both implementations consider the file valid and produce the same text output,
    or both implementations consider the file invalid.
    """
    c = run(["dump", fcd])
    assert c.returncode in (0, 1), (c.returncode, c.stderr)  # not a crash
    with open(fcd, "rb") as file:
        r = run_rust([], file)
    if c.returncode == 0:
        # Rust should also succeed, with same text output
        assert r.returncode == 0, r.stderr
        rust_output = r.stdout.decode("utf-8")
        assert c.stdout == rust_output
    if c.returncode == 1:
        # Rust should also reject
        assert r.returncode == RUST_DATAERR, r.stderr

@pytest.mark.parametrize("seed", range(100))
def test_fcd_c_vs_rust_evil_fuzzer(tmp_path, seed: int):
    fcd_path = tmp_path / f'{seed}.fcd'
    rng = random.Random(seed)
    # TODO generate the file
    fcd_blob = b''
    with open(fcd_path, 'wb') as file:
        file.write(fcd_blob)
    rust_agree(tmp_path, fcd_path)