"""Tests for the binary design file format (#179), docs/design-file-format.md.

The C implementation (fcd_tool) and an independent Python implementation
(test/fcd_ref.py, written from the specification alone) must agree:
  * on every good file: the same text dump, and the same bytes when writing;
  * on every bad file: both reject it.
Set FTLIB_INPUTS to a directory of ftlib-format designs (*.in) to also run
the whole corpus.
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


def run_ref(args):
    return subprocess.run(
        [sys.executable, "-I", str(REF)] + [str(a) for a in args],
        capture_output=True,
        text=True,
    )

def run_rust(args, stdin):
    return subprocess.run(
        RUST_ARGS + [str(a) for a in args],
        stdin=stdin,
        capture_output=True,
        cwd=RUST_DIR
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
        print(file.read())
    with open(fcd, "rb") as file:
        r = run_rust([], file)
    if c.returncode == 0:
        # Rust should also succeed, with same text output
        assert r.returncode == 0, r.stderr
        rust_output = r.stdout.decode('utf-8')
        assert c.stdout == rust_output
    if c.returncode == 1:
        # Rust should also reject
        assert r.returncode == RUST_DATAERR, r.stderr

def agree_on_good_file(tmp_path, fcd: Path, expected_dump: str):
    """Both implementations read `fcd` to `expected_dump`, and both write the
    same bytes back."""
    c = run(["dump", fcd])
    assert c.returncode == 0, c.stderr
    assert c.stdout == expected_dump
    p = run_ref(["dump", fcd])
    assert p.returncode == 0, p.stderr
    assert p.stdout == expected_dump

    again = tmp_path / "again.fcd"
    assert run(["reencode", fcd, again]).returncode == 0
    assert again.read_bytes() == fcd.read_bytes()

    dump_file = tmp_path / "dump.txt"
    dump_file.write_text(expected_dump)
    from_py = tmp_path / "from_py.fcd"
    assert run_ref(["encode", dump_file, from_py]).returncode == 0
    assert from_py.read_bytes() == fcd.read_bytes()


def agree_on_any_file(tmp_path, data: bytes, binary=TOOL):
    """Both implementations accept `data` (with the same dump) or both reject
    it. Returns True if accepted."""
    f = tmp_path / "mutant.fcd"
    f.write_bytes(data)
    c = run(["dump", f], binary)
    p = run_ref(["dump", f])
    assert c.returncode in (0, 1), (c.returncode, c.stderr)  # not a crash
    c_accepts = c.returncode == 0
    p_accepts = p.returncode == 0
    msg = f"C {c.returncode} {c.stderr!r} / Python {p.returncode} {p.stderr!r}"
    assert c_accepts == p_accepts, msg
    if c.returncode == 0:
        assert c.stdout == p.stdout
    else:
        assert c.stdout == "" and p.stdout == ""
    return c.returncode == 0


def mutations(data: bytes, rng: random.Random, count: int):
    """Corrupted versions of a good file, half of them with the checksum
    repaired so the corruption reaches the rules behind it."""
    for _ in range(count):
        m = bytearray(data[:-4])
        kind = rng.randrange(6)
        if kind == 0 and m:
            m[rng.randrange(len(m))] ^= 1 << rng.randrange(8)
        elif kind == 1 and m:
            m[rng.randrange(len(m))] = rng.randrange(256)
        elif kind == 2 and len(m) > 4:
            del m[rng.randrange(len(m)) :]
        elif kind == 3:
            m += bytes(rng.randrange(256) for _ in range(rng.randrange(1, 9)))
        elif kind == 4 and len(m) > 8:
            i = rng.randrange(len(m) - 4)
            m[i : i + 4] = struct.pack(
                "<I", rng.choice([0, 1, 2, 255, 2**31, 2**32 - 1])
            )
        elif kind == 5 and len(m) > 12:
            i = rng.randrange(len(m) - 8)
            m[i : i + 8] = struct.pack(
                "<Q",
                rng.choice(
                    [0x7FF0000000000000, 0xFFF8000000000000, 0x7FEFFFFFFFFFFFFF]
                ),
            )
        out = bytes(m)
        yield with_crc(out) if rng.random() < 0.5 else out + data[-4:]


@pytest.fixture(scope="module")
def xml_fcds(tmp_path_factory):
    out = {}
    d = tmp_path_factory.mktemp("fcd")
    for xml in XML_DESIGNS:
        fcd = d / (xml.stem + ".fcd")
        assert run(["from-xml", xml, fcd]).returncode == 0
        out[xml.stem] = (xml, fcd)
    return out


@pytest.mark.parametrize("xml", XML_DESIGNS, ids=[x.stem for x in XML_DESIGNS])
def test_xml_designs_agree(tmp_path, xml_fcds, xml):
    src, fcd = xml_fcds[xml.stem]
    expected = run(["xml-dump", src]).stdout
    assert expected.startswith("fcd 1\n")
    agree_on_good_file(tmp_path, fcd, expected)


@pytest.mark.parametrize("xml", XML_DESIGNS, ids=[x.stem for x in XML_DESIGNS])
def test_design_to_file_to_design_changes_nothing(xml):
    r = run(["check-xml", xml])
    assert r.returncode == 0, r.stderr


@pytest.mark.parametrize("xml", XML_DESIGNS, ids=[x.stem for x in XML_DESIGNS])
def test_mutated_files_agree(tmp_path, xml_fcds, xml):
    data = xml_fcds[xml.stem][1].read_bytes()
    rng = random.Random(xml.stem)
    accepted = rejected = 0
    for i, m in enumerate(mutations(data, rng, 150)):
        if agree_on_any_file(tmp_path, m):
            accepted += 1
        else:
            rejected += 1
        fcd = tmp_path / f'{i}.fcd'
        with open(fcd, 'wb') as file:
            file.write(m)
        rust_agree(tmp_path, fcd)
    assert rejected > 0


@pytest.mark.skipif(not TOOL_ASAN.exists(), reason="fcd_tool_asan not built")
def test_decoder_survives_mutations_under_asan(tmp_path, xml_fcds):
    data = next(iter(xml_fcds.values()))[1].read_bytes()
    rng = random.Random(2)
    for m in mutations(data, rng, 40):  # each ASan run takes over a second
        f = tmp_path / "m.fcd"
        f.write_bytes(m)
        r = run(["dump", f], TOOL_ASAN)
        assert r.returncode in (0, 1), r.stderr


def test_known_bad_files_are_rejected(tmp_path, xml_fcds):
    good = next(iter(xml_fcds.values()))[1].read_bytes()
    body = good[:-4]
    bad = {
        "empty": b"",
        "three bytes": b"FCD",
        "wrong magic": with_crc(b"XXXX" + body[4:]),
        "wrong version": with_crc(body[:4] + b"\x02\x00" + body[6:]),
        "bad crc": body + b"\0\0\0\0",
        "truncated": good[:-1],
        "trailing byte": good + b"\0",
        "huge joint count": with_crc(body[:74] + b"\xff\xff\xff\xff" + body[78:]),
    }
    for i, (name, data) in enumerate(bad.items()):
        assert not agree_on_any_file(tmp_path, data), name
        fcd = tmp_path / f'{i}.fcd'
        with open(fcd, 'wb') as file:
            file.write(data)
        rust_agree(tmp_path, fcd)


def test_writer_refuses_a_number_the_reader_would_reject(tmp_path):
    """A design with an infinite coordinate (XML "1e999") must not be written as
    a file that can never be read back."""
    xml = XML_DESIGNS[0].read_text().replace("<x>115.95</x>", "<x>1e999</x>", 1)
    src = tmp_path / "inf.xml"
    src.write_text(xml)
    r = run(["from-xml", src, tmp_path / "inf.fcd"])
    assert r.returncode != 0 and "not finite" in r.stderr


def _hx(x):
    return "%016x" % struct.unpack("<Q", struct.pack("<d", x))[0]


def test_golden_file_pins_the_format(tmp_path):
    """A file built by hand here, byte by byte from the spec (a third writer),
    with its expected dump written out. Fails if the encoder and the reference
    change together."""
    f = lambda *v: b"".join(struct.pack("<d", x) for x in v)  # noqa: E731
    u = lambda *v: struct.pack("<%dI" % len(v), *v)  # noqa: E731
    joints = [(float(i), float(-i)) for i in range(19)]
    lvl = [
        (0, (1.0, 2.0, 3.0, 4.0, 0.5)),
        (1, (5.0, 6.0, 7.0, 8.0, -0.5)),
        (2, (9.0, 10.0, 11.0)),
        (3, (12.0, 13.0, 14.0)),
    ]
    box = (100.0, 50.0, 20.0, 10.0, 0.25)
    rods = [
        (1, (1.0, 2.0, 3.0, 4.0, (5.0, 6.0, 7.0, 8.0), 1, 2)),
        (2, (9.0, 8.0, 7.0, 6.0, (5.0, 4.0, 3.0, 2.0), 9, 14)),
    ]
    wa = (25.0, 1.5, 1, 1, 5, (6, 7, 8, 9), (10, 11, 12, 13))
    wb = (10.0, -1.5, 2, 0, 14, (15, 16, 17, 18), None)
    b = b"FCDS" + struct.pack("<Hi", 1, 42) + f(0, 1, 2, 3) + f(4, 5, 6, 7)
    b += u(len(joints)) + b"".join(f(*j) for j in joints)
    b += u(len(lvl)) + b"".join(bytes([k]) + f(*v) for k, v in lvl)
    b += u(5)
    b += bytes([0]) + f(*box) + u(0, 1, 2, 3, 4)
    for k, (x, y, ln, an, e, fr, to) in rods:
        b += bytes([k]) + f(x, y, ln, an, *e) + u(fr, to)
    for r, an, sp, g, c, spk, inner in (wa, wb):
        b += bytes([3]) + f(r, an) + bytes([sp, g]) + u(c, *spk)
        b += bytes([0]) if inner is None else bytes([1]) + u(*inner)
    b += struct.pack("<I", zlib.crc32(b))
    d = [
        "fcd 1",
        "level_id 42",
        "build_area " + " ".join(_hx(x) for x in (0, 1, 2, 3)),
        "goal_area " + " ".join(_hx(x) for x in (4, 5, 6, 7)),
        "joints 19",
    ]
    d += [f"joint {i} {_hx(x)} {_hx(y)}" for i, (x, y) in enumerate(joints)]
    d.append("level_blocks 4")
    d += [
        f"level_block {i} {k} " + " ".join(_hx(x) for x in v)
        for i, (k, v) in enumerate(lvl)
    ]
    d.append("design_blocks 5")
    d.append("goal_box 0 " + " ".join(_hx(x) for x in box) + " 0 1 2 3 4")
    for i, (k, (x, y, ln, an, e, fr, to)) in enumerate(rods, 1):
        th = 8 if k == 1 else 4
        d.append(
            f"rod {i} {th} "
            + " ".join(_hx(v) for v in (x, y, ln, an, *e))
            + f" {fr} {to}"
        )
    for i, (r, an, sp, g, c, spk, inner) in enumerate((wa, wb), 3):
        tail = "-" if inner is None else " ".join(map(str, inner))
        d.append(
            f"wheel {i} {_hx(r)} {_hx(an)} {sp} {g} {c} "
            + " ".join(map(str, spk))
            + " "
            + tail
        )
    expected = "\n".join(d) + "\n"
    fcd = tmp_path / "golden.fcd"
    fcd.write_bytes(b)
    agree_on_good_file(tmp_path, fcd, expected)


def test_crc32_known_answer():
    assert zlib.crc32(b"123456789") == 0xCBF43926


FTLIB_INPUTS = os.environ.get("FTLIB_INPUTS")


@pytest.mark.skipif(not FTLIB_INPUTS, reason="set FTLIB_INPUTS to run the corpus")
def test_ftlib_corpus_agrees(tmp_path):
    files = sorted(Path(FTLIB_INPUTS).glob("*.in"))
    # FTLIB_SLICE=a:b runs part of the corpus
    a, _, b = os.environ.get("FTLIB_SLICE", "0:").partition(":")
    files = files[int(a or 0) : int(b) if b else None]
    limit = len(files)
    failures = []
    for src in files:
        fcd = tmp_path / "d.fcd"
        try:
            c = run(["check-ftlib", src])
            assert c.returncode == 0, c.stderr
            assert run(["from-ftlib", src, fcd]).returncode == 0
            expected = run(["ftlib-dump", src]).stdout
            agree_on_good_file(tmp_path, fcd, expected)
        except AssertionError as e:
            failures.append(f"{src.name}: {str(e)[:200]}")
    assert not failures, f"{len(failures)} of {limit} differ:\n" + "\n".join(
        failures[:20]
    )
