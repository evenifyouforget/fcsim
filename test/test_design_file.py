"""Tests for the binary design file format (#179), docs/design-file-format.md.

The C implementation (fcd_tool) and an independent Python implementation
(test/fcd_ref.py, written from the specification alone) must agree:
  * on every good file: the same text dump, and the same bytes when writing;
  * on every bad file: both reject it.
Set FTLIB_INPUTS to a directory of ftlib-format designs (*.in) to also run
the whole corpus.
"""

import importlib.util
import math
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
RUST_BIN_ARGS = ["./fclib-rust"]
RUST_BIN_DIR = ROOT / "fclib-rust" / "target" / "release"
RUST_DATAERR = 65

pytestmark = pytest.mark.usefixtures("build_rust_binary")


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
        RUST_BIN_ARGS + [str(a) for a in args],
        stdin=stdin,
        capture_output=True,
        cwd=RUST_BIN_DIR,
    )


def with_crc(body: bytes) -> bytes:
    return body + struct.pack("<I", zlib.crc32(body))


def agree_on_good_file(tmp_path, fcd: Path, expected_dump: str):
    """C, Python and Rust all read `fcd` to `expected_dump`, and all write
    the same bytes back (Rust asserts re-encode == input internally)."""
    c = run(["dump", fcd])
    assert c.returncode == 0, c.stderr
    assert c.stdout == expected_dump
    p = run_ref(["dump", fcd])
    assert p.returncode == 0, p.stderr
    assert p.stdout == expected_dump
    with open(fcd, "rb") as file:
        r = run_rust([], file)
    assert r.returncode == 0, r.stderr
    assert r.stdout.decode("utf-8") == expected_dump

    again = tmp_path / "again.fcd"
    assert run(["reencode", fcd, again]).returncode == 0
    assert again.read_bytes() == fcd.read_bytes()

    dump_file = tmp_path / "dump.txt"
    dump_file.write_text(expected_dump)
    from_py = tmp_path / "from_py.fcd"
    assert run_ref(["encode", dump_file, from_py]).returncode == 0
    assert from_py.read_bytes() == fcd.read_bytes()


def agree_on_any_file(tmp_path, data: bytes, binary=TOOL):
    """C, Python and Rust all accept `data` (with the same dump) or all reject
    it (with nothing on stdout). Returns True if accepted."""
    f = tmp_path / "mutant.fcd"
    f.write_bytes(data)
    c = run(["dump", f], binary)
    p = run_ref(["dump", f])
    with open(f, "rb") as file:
        r = run_rust([], file)
    assert c.returncode in (0, 1), (c.returncode, c.stderr)  # not a crash
    assert p.returncode in (0, 1), (p.returncode, p.stderr)
    assert r.returncode in (0, RUST_DATAERR), (r.returncode, r.stderr)
    c_accepts = c.returncode == 0
    p_accepts = p.returncode == 0
    r_accepts = r.returncode == 0
    msg = (
        f"C {c.returncode} {c.stderr!r} / Python {p.returncode} {p.stderr!r} "
        f"/ Rust {r.returncode} {r.stderr!r}"
    )
    assert c_accepts == p_accepts == r_accepts, msg
    if c_accepts:
        assert c.stdout == p.stdout == r.stdout.decode("utf-8")
    else:
        assert c.stdout == "" and p.stdout == "" and r.stdout == b""
    return c_accepts


MUTATION_KINDS = ["bitflip", "byte", "truncate", "append", "u32", "f64"]


def mutations(data: bytes, rng: random.Random, count: int, kind: int | None = None):
    """Corrupted versions of a good file, half of them with the checksum
    repaired so the corruption reaches the rules behind it."""
    for _ in range(count):
        m = bytearray(data[:-4])
        k = rng.randrange(len(MUTATION_KINDS)) if kind is None else kind
        if k == 0 and m:
            m[rng.randrange(len(m))] ^= 1 << rng.randrange(8)
        elif k == 1 and m:
            m[rng.randrange(len(m))] = rng.randrange(256)
        elif k == 2 and len(m) > 4:
            del m[rng.randrange(len(m)) :]
        elif k == 3:
            m += bytes(rng.randrange(256) for _ in range(rng.randrange(1, 9)))
        elif k == 4 and len(m) > 8:
            i = rng.randrange(len(m) - 4)
            m[i : i + 4] = struct.pack(
                "<I", rng.choice([0, 1, 2, 255, 2**31, 2**32 - 1])
            )
        elif k == 5 and len(m) > 12:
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


@pytest.mark.parametrize("trial", range(25))
@pytest.mark.parametrize("kind", range(len(MUTATION_KINDS)), ids=MUTATION_KINDS)
@pytest.mark.parametrize("xml", XML_DESIGNS, ids=[x.stem for x in XML_DESIGNS])
def test_mutated_files_agree(tmp_path, xml_fcds, xml, kind, trial):
    data = xml_fcds[xml.stem][1].read_bytes()
    rng = random.Random(f"{xml.stem}:{kind}:{trial}")
    m = next(mutations(data, rng, 1, kind=kind))
    agree_on_any_file(tmp_path, m)


def test_mutations_actually_reject_some_files(xml_fcds):
    spec = importlib.util.spec_from_file_location("fcd_ref", REF)
    fcd_ref = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fcd_ref)

    data = xml_fcds[XML_DESIGNS[0].stem][1].read_bytes()
    for kind in range(len(MUTATION_KINDS)):
        rejected = 0
        for trial in range(25):
            rng = random.Random(f"{XML_DESIGNS[0].stem}:{kind}:{trial}")
            m = next(mutations(data, rng, 1, kind=kind))
            try:
                fcd_ref.parse(m)
            except fcd_ref.Bad:
                rejected += 1
        assert rejected > 0, MUTATION_KINDS[kind]


@pytest.mark.skipif(not TOOL_ASAN.exists(), reason="fcd_tool_asan not built")
@pytest.mark.parametrize("trial", range(40))
def test_decoder_survives_mutations_under_asan(tmp_path, xml_fcds, trial):
    data = next(iter(xml_fcds.values()))[1].read_bytes()
    rng = random.Random(f"asan:{trial}")
    m = next(mutations(data, rng, 1))
    f = tmp_path / "m.fcd"
    f.write_bytes(m)
    r = run(["dump", f], TOOL_ASAN)
    assert r.returncode in (0, 1), r.stderr


@pytest.mark.parametrize(
    "name",
    [
        "empty",
        "three bytes",
        "wrong magic",
        "wrong version",
        "bad crc",
        "truncated",
        "trailing byte",
        "huge joint count",
    ],
)
def test_known_bad_files_are_rejected(tmp_path, xml_fcds, name):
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
    assert not agree_on_any_file(tmp_path, bad[name]), name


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


class RawF64:
    """Explicit IEEE-754 bit pattern for edge/non-finite double tests."""

    def __init__(self, bits: int):
        self.bits = bits


def _f64_bits(val) -> int:
    if isinstance(val, RawF64):
        return val.bits
    return struct.unpack("<Q", struct.pack("<d", val))[0]


def _pack_f64(*vals) -> bytes:
    return b"".join(struct.pack("<Q", _f64_bits(v)) for v in vals)


def _hex_f64(*vals) -> str:
    return " ".join(f"{_f64_bits(v):016x}" for v in vals)


def _build_spec_fcd(
    *,
    level_id=-1,
    build_area=(0.0, 0.0, 100.0, 100.0),
    goal_area=(10.0, 20.0, 30.0, 40.0),
    joints=(),
    level_blocks=(),
    design_blocks=(),
    version=1,
    counts=None,
):
    """Build a .fcd binary blob directly from spec fields and render its
    expected text dump when all tags are standard."""
    jc, lc, dc = counts or (len(joints), len(level_blocks), len(design_blocks))
    body = bytearray(b"FCDS")
    body += struct.pack("<Hi", version, level_id)
    body += _pack_f64(*build_area, *goal_area)
    body += struct.pack("<I", jc)
    for x, y in joints:
        body += _pack_f64(x, y)

    dump = [
        "fcd 1",
        f"level_id {level_id}",
        f"build_area {_hex_f64(*build_area)}",
        f"goal_area {_hex_f64(*goal_area)}",
        f"joints {len(joints)}",
    ] + [f"joint {i} {_hex_f64(x, y)}" for i, (x, y) in enumerate(joints)]

    body += struct.pack("<I", lc)
    dump.append(f"level_blocks {len(level_blocks)}")
    for i, blk in enumerate(level_blocks):
        _, kind, x, y, *rest = blk
        body += bytes([kind]) + _pack_f64(x, y, *rest)
        dump.append(f"level_block {i} {kind} {_hex_f64(x, y, *rest)}")

    body += struct.pack("<I", dc)
    dump.append(f"design_blocks {len(design_blocks)}")
    for i, blk in enumerate(design_blocks):
        tag = blk[0]
        if tag == "goal_box":
            _, x, y, w, h, ang, center, corners = blk
            body += bytes([0]) + _pack_f64(x, y, w, h, ang)
            body += struct.pack("<5I", center, *corners)
            c_str = " ".join(str(c) for c in (center, *corners))
            dump.append(f"goal_box {i} {_hex_f64(x, y, w, h, ang)} {c_str}")
        elif tag == "rod":
            _, kind, x, y, ln, ang, ends, fr, to = blk
            body += bytes([kind]) + _pack_f64(x, y, ln, ang, *ends)
            body += struct.pack("<2I", fr, to)
            th = 8 if kind == 1 else 4
            dump.append(f"rod {i} {th} {_hex_f64(x, y, ln, ang, *ends)} {fr} {to}")
        elif tag == "wheel":
            _, rad, ang, spin, isg, center, spokes, inner, *opt = blk
            pres = opt[0] if opt else (0 if inner is None else 1)
            body += bytes([3]) + _pack_f64(rad, ang) + bytes([spin, isg])
            body += struct.pack("<5I", center, *spokes)
            body += bytes([pres])
            if inner is not None:
                body += struct.pack("<4I", *inner)
            sp_str = " ".join(str(s) for s in spokes)
            tail = "-" if inner is None else " ".join(str(x) for x in inner)
            dump.append(
                f"wheel {i} {_hex_f64(rad, ang)} {spin} {isg} {center} {sp_str} {tail}"
            )
        elif tag == "raw_kind":
            body += bytes([blk[1]])

    return with_crc(bytes(body)), "\n".join(dump) + "\n"


def _joint_grid(n):
    return [(float(i), float(-i)) for i in range(n)]


VALID_EDGE_CASES = [
    ("empty_design", {}),
    (
        "two_wheels_shared_free_center",
        {
            "joints": _joint_grid(9),
            "design_blocks": [
                ("wheel", 10.0, 0.0, 0, 0, 0, (1, 2, 3, 4), None),
                ("wheel", 10.0, 0.5, 1, 1, 0, (5, 6, 7, 8), None),
            ],
        },
    ),
    (
        "wheel_centered_on_goal_box_corner",
        {
            "joints": _joint_grid(9),
            "design_blocks": [
                ("goal_box", 0.0, 0.0, 20.0, 20.0, 0.0, 0, (1, 2, 3, 4)),
                ("wheel", 10.0, 0.0, 2, 0, 1, (5, 6, 7, 8), None),
            ],
        },
    ),
    (
        "wheel_centered_on_own_spoke",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("wheel", 10.0, 0.0, 0, 0, 0, (0, 1, 2, 3), None)],
        },
    ),
    (
        "wheel_radius_20_exact_no_inner",
        {
            "joints": _joint_grid(5),
            "design_blocks": [("wheel", 20.0, 0.0, 0, 0, 0, (1, 2, 3, 4), None)],
        },
    ),
    (
        "wheel_radius_just_below_20_no_inner",
        {
            "joints": _joint_grid(5),
            "design_blocks": [
                (
                    "wheel",
                    math.nextafter(20.0, -math.inf),
                    0.0,
                    0,
                    0,
                    0,
                    (1, 2, 3, 4),
                    None,
                )
            ],
        },
    ),
    (
        "wheel_radius_just_above_20_with_inner",
        {
            "joints": _joint_grid(9),
            "design_blocks": [
                (
                    "wheel",
                    math.nextafter(20.0, math.inf),
                    0.0,
                    0,
                    0,
                    0,
                    (1, 2, 3, 4),
                    (5, 6, 7, 8),
                )
            ],
        },
    ),
    (
        "wheel_radius_zero_no_inner",
        {
            "joints": _joint_grid(5),
            "design_blocks": [("wheel", 0.0, 0.0, 0, 0, 0, (1, 2, 3, 4), None)],
        },
    ),
    (
        "wheel_radius_negative_no_inner",
        {
            "joints": _joint_grid(5),
            "design_blocks": [("wheel", -25.0, 0.0, 0, 0, 0, (1, 2, 3, 4), None)],
        },
    ),
    (
        "rod_self_loop_with_stale_ends",
        {
            "joints": [(3.0, 4.0)],
            "design_blocks": [
                ("rod", 1, 99.0, -50.0, 42.0, 1.25, (1.0, 2.0, 3.0, 4.0), 0, 0),
                ("rod", 2, -99.0, 50.0, 0.0, -1.25, (-1.0, -2.0, -3.0, -4.0), 0, 0),
            ],
        },
    ),
    (
        "special_finite_f64_bits",
        {
            "joints": [
                (RawF64(0x8000000000000000), RawF64(0x0000000000000001)),
                (RawF64(0x8000000000000001), RawF64(0x7FEFFFFFFFFFFFFF)),
            ],
            "design_blocks": [
                (
                    "rod",
                    1,
                    RawF64(0xFFEFFFFFFFFFFFFF),
                    RawF64(0x8000000000000000),
                    1.0,
                    0.0,
                    (0.0, 0.0, 1.0, 1.0),
                    0,
                    1,
                )
            ],
        },
    ),
    ("level_id_min_i32", {"level_id": -(2**31)}),
    ("level_id_max_i32", {"level_id": 2**31 - 1}),
    ("level_id_zero", {"level_id": 0}),
    (
        "wheel_all_spin_and_goal_variants",
        {
            "joints": _joint_grid(1 + 4 * 6),
            "design_blocks": [
                (
                    "wheel",
                    15.0,
                    0.0,
                    spin,
                    isg,
                    0,
                    tuple(range(1 + 4 * idx, 5 + 4 * idx)),
                    None,
                )
                for idx, (spin, isg) in enumerate(
                    (s, g) for s in (0, 1, 2) for g in (0, 1)
                )
            ],
        },
    ),
]


@pytest.mark.parametrize(
    "name,spec", VALID_EDGE_CASES, ids=[name for name, _ in VALID_EDGE_CASES]
)
def test_valid_edge_cases_agree(tmp_path, name, spec):
    blob, expected = _build_spec_fcd(**spec)
    fcd = tmp_path / f"{name}.fcd"
    fcd.write_bytes(blob)
    agree_on_good_file(tmp_path, fcd, expected)


INVALID_SPEC_CASES = [
    # Same-block and cross-block duplicate ownership
    (
        "goal_box_center_eq_corner0",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("goal_box", 0, 0, 10, 10, 0, 0, (0, 1, 2, 3))],
        },
    ),
    (
        "goal_box_corner0_eq_corner1",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("goal_box", 0, 0, 10, 10, 0, 0, (1, 1, 2, 3))],
        },
    ),
    (
        "wheel_duplicate_spoke",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("wheel", 10.0, 0, 0, 0, 0, (1, 1, 2, 3), None)],
        },
    ),
    (
        "wheel_spoke_eq_inner",
        {
            "joints": _joint_grid(8),
            "design_blocks": [("wheel", 25.0, 0, 0, 0, 0, (1, 2, 3, 4), (4, 5, 6, 7))],
        },
    ),
    (
        "wheel_duplicate_inner",
        {
            "joints": _joint_grid(8),
            "design_blocks": [("wheel", 25.0, 0, 0, 0, 0, (1, 2, 3, 4), (5, 5, 6, 7))],
        },
    ),
    (
        "cross_block_goal_box_and_wheel_spoke",
        {
            "joints": _joint_grid(9),
            "design_blocks": [
                ("goal_box", 0, 0, 10, 10, 0, 0, (1, 2, 3, 4)),
                ("wheel", 10.0, 0, 0, 0, 5, (4, 6, 7, 8), None),
            ],
        },
    ),
    (
        "cross_block_two_wheels_shared_spoke",
        {
            "joints": _joint_grid(8),
            "design_blocks": [
                ("wheel", 10.0, 0, 0, 0, 0, (1, 2, 3, 4), None),
                ("wheel", 10.0, 0, 0, 0, 0, (1, 5, 6, 7), None),
            ],
        },
    ),
    # Unused joints
    ("unused_joint_alone", {"joints": [(0.0, 0.0)]}),
    (
        "unused_joint_with_blocks",
        {
            "joints": _joint_grid(3),
            "design_blocks": [("rod", 1, 0, 0, 1, 0, (0, 0, 1, 1), 0, 1)],
        },
    ),
    # Out-of-range joint refs
    (
        "oob_ref_goal_box_center",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("goal_box", 0, 0, 10, 10, 0, 4, (0, 1, 2, 3))],
        },
    ),
    (
        "oob_ref_rod_to",
        {
            "joints": _joint_grid(1),
            "design_blocks": [("rod", 1, 0, 0, 1, 0, (0, 0, 1, 1), 0, 1)],
        },
    ),
    (
        "oob_ref_wheel_center",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("wheel", 10.0, 0, 0, 0, 4, (0, 1, 2, 3), None)],
        },
    ),
    (
        "oob_ref_wheel_spoke",
        {
            "joints": _joint_grid(4),
            "design_blocks": [("wheel", 10.0, 0, 0, 0, 0, (1, 2, 3, 4), None)],
        },
    ),
    (
        "oob_ref_wheel_inner",
        {
            "joints": _joint_grid(8),
            "design_blocks": [("wheel", 25.0, 0, 0, 0, 0, (1, 2, 3, 4), (5, 6, 7, 8))],
        },
    ),
    (
        "oob_ref_u32_max",
        {
            "joints": _joint_grid(1),
            "design_blocks": [("rod", 1, 0, 0, 1, 0, (0, 0, 1, 1), 0, 0xFFFFFFFF)],
        },
    ),
    # Non-finite f64 values
    ("nonfinite_pos_inf", {"build_area": (RawF64(0x7FF0000000000000), 0.0, 1.0, 1.0)}),
    ("nonfinite_neg_inf", {"goal_area": (0.0, RawF64(0xFFF0000000000000), 1.0, 1.0)}),
    (
        "nonfinite_qnan",
        {
            "joints": [(RawF64(0x7FF8000000000000), 0.0)],
            "design_blocks": [("rod", 1, 0, 0, 1, 0, (0, 0, 0, 0), 0, 0)],
        },
    ),
    (
        "nonfinite_neg_qnan",
        {"level_blocks": [("circ", 2, 0.0, 0.0, RawF64(0xFFF8000000000000))]},
    ),
    ("nonfinite_snan", {"build_area": (0.0, 0.0, 1.0, RawF64(0x7FF0000000000001))}),
    # Invalid enums / flags
    ("bad_level_block_kind_4", {"level_blocks": [("circ", 4, 0.0, 0.0, 5.0)]}),
    (
        "bad_level_block_kind_255",
        {"level_blocks": [("rect", 255, 0.0, 0.0, 5.0, 5.0, 0.0)]},
    ),
    ("bad_design_block_kind_4", {"design_blocks": [("raw_kind", 4)]}),
    ("bad_design_block_kind_255", {"design_blocks": [("raw_kind", 255)]}),
    (
        "bad_wheel_spin_3",
        {
            "joints": _joint_grid(5),
            "design_blocks": [("wheel", 10.0, 0, 3, 0, 0, (1, 2, 3, 4), None)],
        },
    ),
    (
        "bad_wheel_is_goal_2",
        {
            "joints": _joint_grid(5),
            "design_blocks": [("wheel", 10.0, 0, 0, 2, 0, (1, 2, 3, 4), None)],
        },
    ),
    (
        "bad_wheel_inner_present_2",
        {
            "joints": _joint_grid(9),
            "design_blocks": [
                ("wheel", 25.0, 0, 0, 0, 0, (1, 2, 3, 4), (5, 6, 7, 8), 2)
            ],
        },
    ),
    # Wheel inner / radius rule
    (
        "wheel_radius_20_with_inner",
        {
            "joints": _joint_grid(9),
            "design_blocks": [("wheel", 20.0, 0, 0, 0, 0, (1, 2, 3, 4), (5, 6, 7, 8))],
        },
    ),
    (
        "wheel_radius_above_20_without_inner",
        {
            "joints": _joint_grid(5),
            "design_blocks": [
                (
                    "wheel",
                    math.nextafter(20.0, math.inf),
                    0,
                    0,
                    0,
                    0,
                    (1, 2, 3, 4),
                    None,
                )
            ],
        },
    ),
    (
        "wheel_radius_negative_with_inner",
        {
            "joints": _joint_grid(9),
            "design_blocks": [("wheel", -25.0, 0, 0, 0, 0, (1, 2, 3, 4), (5, 6, 7, 8))],
        },
    ),
    # Framing / version / count off-by-one
    ("bad_version_0", {"version": 0}),
    ("bad_version_endian_swap", {"version": 0x0100}),
    ("count_exceeds_bytes_joints", {"counts": (1, 0, 0)}),
    ("count_exceeds_bytes_level_blocks", {"counts": (0, 1, 0)}),
    ("count_exceeds_bytes_design_blocks", {"counts": (0, 0, 1)}),
]


@pytest.mark.parametrize(
    "name,spec", INVALID_SPEC_CASES, ids=[name for name, _ in INVALID_SPEC_CASES]
)
def test_invalid_spec_rules_are_rejected(tmp_path, name, spec):
    blob, _ = _build_spec_fcd(**spec)
    assert not agree_on_any_file(tmp_path, blob), name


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
