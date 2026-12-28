"""
Like test_design_file.py but the fuzzer is more evil
"""
from __future__ import annotations
import abc
import functools
import importlib.util
import math
import os
import random
import struct
import subprocess
import sys
import typing
import zlib
from collections.abc import Callable
from pathlib import Path

import pytest

ROOT = Path(__file__).parent.parent
TOOL = Path(os.environ.get("FCD_TOOL", ROOT / "fcd_tool"))
TOOL_ASAN = ROOT / "fcd_tool_asan"
REF = ROOT / "test" / "fcd_ref.py"
XML_DESIGNS = sorted((ROOT / "test" / "designs").glob("*.xml"))
# partial args for rust
RUST_BIN_ARGS = ["./fclib-rust"]
RUST_BIN_DIR = ROOT / "fclib-rust" / "target" / "release"
RUST_DATAERR = 65
# Tuned for 0..130 level blocks and 0..130 design blocks (UNCOMMON=100 gives O(1)
# whole-file mutations ~1.4% each vs ~1/7000 per O(N) field roll, with
# make_pf64 exponent capped at 308 so random floats don't accidentally overflow
# into inf ~55% of the time). Measured on 500 seeds: mean_times_used=4344,
# mean_total_weight=5698, mean_bytes=8849, 267/500 (53.4%) valid (262 nonempty)
# and 233/500 invalid; on the 100 test seeds: 51/100 valid (50 nonempty).
UNCOMMON = 100
DEFAULT_PROBABILITY = 1 / 7000

pytestmark = pytest.mark.usefixtures("build_rust_binary")

T = typing.TypeVar("T", bound="Poisonable")
U = typing.TypeVar("U", bound="Variant")


def run(args, binary=TOOL):
    return subprocess.run(
        [str(binary)] + [str(a) for a in args], capture_output=True, text=True
    )


def run_ref(args):
    cov_data = os.environ.get("FCD_PY_COV_DATA")
    if cov_data:
        cmd = [
            sys.executable,
            "-m",
            "coverage",
            "run",
            "--branch",
            "--parallel-mode",
            f"--data-file={cov_data}",
            str(REF),
        ]
    else:
        cmd = [sys.executable, "-I", str(REF)]
    return subprocess.run(
        cmd + [str(a) for a in args],
        capture_output=True,
        text=True,
    )


def run_rust(args, stdin):
    override = os.environ.get("FCD_RUST_BIN")
    if override:
        cmd = [str(Path(override).resolve())] + [str(a) for a in args]
        cwd = None
    else:
        cmd = RUST_BIN_ARGS + [str(a) for a in args]
        cwd = RUST_BIN_DIR
    return subprocess.run(
        cmd,
        stdin=stdin,
        capture_output=True,
        cwd=cwd,
    )


def crc32(body: bytes) -> bytes:
    return struct.pack("<I", zlib.crc32(body))


class Poisonable(abc.ABC):
    """
    A field that might be poisoned (overridden with a specific value)
    """

    def __init__(self, override_with: bytes | Poisonable | None = None):
        self.override_with = override_with

    @abc.abstractmethod
    def serialize_normally(self) -> bytes:
        pass

    def serialize(self) -> bytes:
        if self.override_with is not None:
            return (
                self.override_with
                if isinstance(self.override_with, bytes)
                else self.override_with.serialize()
            )
        return self.serialize_normally()


class pbytes(Poisonable):
    def __init__(self, value: bytes, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return self.value


class pu8(Poisonable):
    def __init__(self, value: int, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return struct.pack("<B", self.value % 2**8)


class pu16(Poisonable):
    def __init__(self, value: int, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return struct.pack("<H", self.value % 2**16)


class pu32(Poisonable):
    def __init__(self, value: int, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return struct.pack("<I", self.value % 2**32)


class pi32(Poisonable):
    def __init__(self, value: int, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        value = self.value % 2**32
        if value >= 2**31:
            value -= 2**32
        return struct.pack("<i", value)


class pf64(Poisonable):
    def __init__(self, value: float, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return struct.pack("<d", self.value)


class pbool(Poisonable):
    def __init__(self, value: bool, override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return struct.pack("<B", int(self.value % 2**8))


class parray(typing.Generic[T], Poisonable):
    def __init__(self, value: list[T], override_with: bytes | None = None):
        Poisonable.__init__(self, override_with)
        self.value = value

    def serialize_normally(self) -> bytes:
        return b"".join(item.serialize() for item in self.value)


class pvec(typing.Generic[T], Poisonable):
    def __init__(self, len_: pu32, items: parray[T]):
        Poisonable.__init__(self, None)
        self.len_ = len_
        self.items = items

    def serialize_normally(self) -> bytes:
        return self.len_.serialize() + b"".join(
            item.serialize() for item in self.items.value
        )


class poption(typing.Generic[T], Poisonable):
    def __init__(self, is_some: pbool, inner: T | None):
        Poisonable.__init__(self, None)
        self.is_some = is_some
        self.inner = inner

    def serialize_normally(self) -> bytes:
        return self.is_some.serialize() + (
            self.inner.serialize() if self.inner is not None else b""
        )


class Position(Poisonable):
    def __init__(self, x: pf64, y: pf64):
        Poisonable.__init__(self, None)
        self.x = x
        self.y = y

    def serialize_normally(self) -> bytes:
        return self.x.serialize() + self.y.serialize()


class RectSize(Poisonable):
    def __init__(self, width: pf64, height: pf64):
        Poisonable.__init__(self, None)
        self.width = width
        self.height = height

    def serialize_normally(self) -> bytes:
        return self.width.serialize() + self.height.serialize()


class Area(Poisonable):
    def __init__(self, center: Position, size: RectSize):
        Poisonable.__init__(self, None)
        self.center = center
        self.size = size

    def serialize_normally(self) -> bytes:
        return self.center.serialize() + self.size.serialize()


class Joint(Poisonable):
    def __init__(self, position: Position):
        Poisonable.__init__(self, None)
        self.position = position

    def serialize_normally(self) -> bytes:
        return self.position.serialize()


class RefJoint(Poisonable):
    def __init__(self, index: pu32 | None = None):
        Poisonable.__init__(self, None)
        self.index = index if index is not None else pu32(0)

    def serialize_normally(self) -> bytes:
        return self.index.serialize()


class Variant(Poisonable):
    def __init__(self, inner: parray[Poisonable]):
        Poisonable.__init__(self, None)
        self.inner = inner

    def serialize_normally(self) -> bytes:
        return self.inner.serialize()


class TaggedVariant(typing.Generic[U], Poisonable):
    def __init__(self, kind: pu8, inner: U):
        Poisonable.__init__(self, None)
        self.kind = kind
        self.inner = inner

    def serialize_normally(self) -> bytes:
        return self.kind.serialize() + self.inner.serialize()


class LevelShape(Variant):
    pass


class LevelBlock(Poisonable):
    def __init__(self, kind: pu8, center: Position, shape: LevelShape):
        Poisonable.__init__(self, None)
        self.kind = kind
        self.center = center
        self.shape = shape

    def serialize_normally(self) -> bytes:
        return self.kind.serialize() + self.center.serialize() + self.shape.serialize()


class WheelDirection(pu8):
    def __init__(self, other: pu8):
        self.value = other.value
        self.override_with = other.override_with


class DesignShape(Variant):
    pass


class DesignBlock(TaggedVariant[DesignShape]):
    pass


class EasyRandom(random.Random):
    def __init__(self, *args, **kwargs):
        random.Random.__init__(self, *args, **kwargs)
        self.debug_times_used_counter = 0
        self.debug_total_weight_counter = 0

    def with_probability(
        self, x: float | None = None, weight: float | None = None
    ) -> bool:
        self.debug_times_used_counter += 1
        self.debug_total_weight_counter += weight if weight is not None else 1
        if x is None:
            x = DEFAULT_PROBABILITY
        if weight is not None:
            x *= weight
        return self.random() < x


def make_pbytes(rng: EasyRandom, value: bytes) -> pbytes:
    override_with = None
    if rng.with_probability(weight=UNCOMMON):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=UNCOMMON):
        # random bytes, shorter or longer
        min_bytes = max(0, len(value) - 2)
        max_bytes = len(value) + 2
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif value and rng.with_probability(weight=UNCOMMON):
        # off by one value
        value_mut = bytearray(value)
        index = rng.randrange(len(value))
        value_mut[index] = (value_mut[index] + rng.choice([-1, 1])) % 256
        override_with = bytes(value_mut)
    return pbytes(value, override_with)


def make_pu8(rng: EasyRandom, value: int) -> pu8:
    override_with = None
    if rng.with_probability(weight=1):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=1):
        # random bytes, shorter or longer
        min_bytes = 0
        max_bytes = 2
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif rng.with_probability(weight=1):
        # off by one value
        override_with = pu8(value + rng.choice([-1, 1]), None)
    return pu8(value, override_with)


def make_pu16(rng: EasyRandom, value: int) -> pu16:
    override_with = None
    if rng.with_probability(weight=1):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=1):
        # random bytes, shorter or longer
        min_bytes = 1
        max_bytes = 3
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif rng.with_probability(weight=1):
        # off by one value
        override_with = pu16(value + rng.choice([-1, 1]), None)
    return pu16(value, override_with)


def make_pu32(rng: EasyRandom, value: int) -> pu32:
    override_with = None
    if rng.with_probability(weight=1):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=1):
        # random bytes, shorter or longer
        min_bytes = 3
        max_bytes = 5
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif rng.with_probability(weight=1):
        # off by one value
        override_with = pu32(value + rng.choice([-1, 1]), None)
    return pu32(value, override_with)


def make_pi32(rng: EasyRandom, value: int) -> pi32:
    override_with = None
    if rng.with_probability(weight=1):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=1):
        # random bytes, shorter or longer
        min_bytes = 3
        max_bytes = 5
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif rng.with_probability(weight=1):
        # off by one value
        override_with = pi32(value + rng.choice([-1, 1]), None)
    return pi32(value, override_with)


def make_pf64(rng: EasyRandom) -> pf64:
    if rng.random() < 0.01:
        value = rng.choice(
            [
                0.0,
                -0.0,
                20.0,
                math.nextafter(20.0, math.inf),
                math.nextafter(20.0, -math.inf),
                1e308,
                -1e308,
                5e-324,
            ]
        )
    else:
        try:
            value = rng.uniform(-1, 1) * 10 ** rng.uniform(-325, 308)
        except OverflowError:
            value = rng.choice([-math.inf, math.inf])
    override_with = None
    if rng.with_probability(weight=1):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=1):
        # random bytes, shorter or longer
        min_bytes = 3
        max_bytes = 5
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif rng.with_probability(weight=1):
        # nan / non-finite / truncated
        override_with = rng.choice(
            [
                b"\xff\xff\xff\xff",
                struct.pack("<Q", 0x7FF0000000000001),
                pf64(math.inf),
                pf64(-math.inf),
                pf64(math.nan),
            ]
        )
    return pf64(value, override_with)


def make_pbool(rng: EasyRandom, value: bool) -> pbool:
    override_with = None
    if rng.with_probability(weight=1):
        # becomes empty string
        override_with = b""
    elif rng.with_probability(weight=1):
        # random bytes, shorter or longer
        min_bytes = 0
        max_bytes = 2
        num_bytes = rng.randint(min_bytes, max_bytes)
        override_with = rng.randbytes(num_bytes)
    elif rng.with_probability(weight=1):
        # off by one value
        override_with = pbool(value + rng.choice([-1, 1]), None)
    return pbool(value, override_with)


def make_Position(rng: EasyRandom) -> Position:
    # no point fudging this struct when all its members can already fudge
    return Position(make_pf64(rng), make_pf64(rng))


def make_RectSize(rng: EasyRandom) -> RectSize:
    # no point fudging this struct when all its members can already fudge
    return RectSize(make_pf64(rng), make_pf64(rng))


def make_Area(rng: EasyRandom) -> Area:
    # no point fudging this struct when all its members can already fudge
    return Area(make_Position(rng), make_RectSize(rng))


def make_Joint(rng: EasyRandom) -> Joint:
    # no point fudging this struct when all its members can already fudge
    return Joint(make_Position(rng))


def make_RefJoint(rng: EasyRandom, value: int) -> RefJoint:
    # no point fudging this struct when all its members can already fudge
    return RefJoint(make_pu32(rng, value))


def make_LevelBlock(rng: EasyRandom) -> LevelBlock:
    actual_kind = rng.randint(0, 3)
    kind = make_pu8(rng, actual_kind)
    center = make_Position(rng)
    shape = LevelShape(
        parray([make_RectSize(rng), make_pf64(rng)])
        if actual_kind < 2
        else parray([make_pf64(rng)])
    )
    return LevelBlock(kind, center, shape)


def make_pvec(
    rng: EasyRandom, actual_len: int, make_item: Callable[[EasyRandom], T]
) -> pvec[T]:
    len_ = make_pu32(rng, actual_len)
    return pvec(len_, parray([make_item(rng) for _ in range(actual_len)]))


def make_LevelBlock_pvec(rng: EasyRandom) -> pvec[LevelBlock]:
    return make_pvec(rng, rng.randint(0, 130), make_LevelBlock)


def make_WheelDirection(rng: EasyRandom) -> WheelDirection:
    return WheelDirection(make_pu8(rng, rng.randrange(3)))


class RefJointTracker(object):
    def __init__(self):
        self.all_refjoint = []
        self.owned_refjoint = []


def make_DesignBlock(tracker: RefJointTracker, rng: EasyRandom) -> DesignBlock:
    """
    This is a little more complicated, because we need to fill in the joints later.
    """
    actual_kind = rng.randint(0, 3)
    kind = make_pu8(rng, actual_kind)
    inner = None
    unowned_joints = []
    owned_joints = []
    if actual_kind == 0:
        owned_joints = [RefJoint() for _ in range(5)]
        if rng.with_probability(weight=2):
            i, j = rng.sample(range(len(owned_joints)), 2)
            owned_joints[j] = owned_joints[i]
        inner = DesignShape(parray([make_pf64(rng) for _ in range(5)] + owned_joints))
    elif actual_kind in (1, 2):
        unowned_joints = [RefJoint() for _ in range(2)]
        if rng.with_probability(weight=2):
            unowned_joints[1] = unowned_joints[0]
        inner = DesignShape(parray([make_pf64(rng) for _ in range(8)] + unowned_joints))
    else:
        radius = make_pf64(rng)
        should_have_inner = radius.value > 20
        if rng.with_probability(weight=1):
            should_have_inner = not should_have_inner
        center_joint = RefJoint()
        spoke_joints = [RefJoint() for _ in range(4)]
        inner_joints = [RefJoint() for _ in range(4)] if should_have_inner else None
        slots = [center_joint] + spoke_joints + (inner_joints or [])
        if rng.with_probability(weight=2):
            i, j = rng.sample(range(len(slots)), 2)
            slots[j] = slots[i]
        center_joint = slots[0]
        spoke_joints = slots[1:5]
        if should_have_inner:
            inner_joints = slots[5:]
        owned_joints = list(spoke_joints) + (inner_joints or [])
        if rng.with_probability(weight=2):
            owned_joints.append(center_joint)
        else:
            unowned_joints = [center_joint]
        inner_option = poption(
            make_pbool(rng, should_have_inner),
            (parray(inner_joints) if should_have_inner else None),
        )
        inner = DesignShape(
            parray(
                [
                    radius,
                    make_pf64(rng),
                    make_WheelDirection(rng),
                    make_pu8(rng, rng.randint(0, 1)),
                    center_joint,
                ]
                + spoke_joints
                + [inner_option]
            )
        )
    all_joints = unowned_joints + owned_joints
    # mutates external state
    tracker.all_refjoint += all_joints
    tracker.owned_refjoint += owned_joints
    return DesignBlock(kind, inner)


def make_DesignBlock_pvec(
    tracker: RefJointTracker, rng: EasyRandom
) -> pvec[DesignBlock]:
    return make_pvec(
        rng, rng.randint(0, 130), functools.partial(make_DesignBlock, tracker)
    )


def make_Joint_pvec(tracker: RefJointTracker, rng: EasyRandom) -> pvec[Joint]:
    """
    Constructs a list of joints that is usually valid, while exercising shared
    unowned joints as well as targeted ownership and bounds violations.
    """
    owned_refs = list({id(r): r for r in tracker.owned_refjoint}.values())
    owned_ids = {id(r) for r in owned_refs}
    unowned_refs = list(
        {id(r): r for r in tracker.all_refjoint if id(r) not in owned_ids}.values()
    )

    min_extra = 1 if (unowned_refs and not owned_refs) else 0
    extra_free = (
        rng.randint(min_extra, min(len(unowned_refs), max(4, len(unowned_refs) // 4)))
        if len(unowned_refs) >= min_extra
        else 0
    )
    num_valid_joints = len(owned_refs) + extra_free

    perm = list(range(num_valid_joints))
    rng.shuffle(perm)
    for refjoint, idx in zip(owned_refs, perm[: len(owned_refs)]):
        refjoint.index.value = idx

    extra_indices = perm[len(owned_refs) :]
    rng.shuffle(unowned_refs)
    for i, refjoint in enumerate(unowned_refs):
        if i < len(extra_indices):
            refjoint.index.value = extra_indices[i]
        else:
            refjoint.index.value = rng.randrange(num_valid_joints)

    num_joints_generated = num_valid_joints
    if rng.with_probability(weight=UNCOMMON):
        # unused joint or truncated joint table
        num_joints_generated = rng.randint(
            max(0, num_joints_generated - 2), num_joints_generated + 2
        )
    if len(owned_refs) >= 2 and rng.with_probability(weight=UNCOMMON):
        # duplicate owned joint
        a, b = rng.sample(owned_refs, 2)
        b.index.value = a.index.value
    if tracker.all_refjoint and rng.with_probability(weight=UNCOMMON):
        # out-of-range joint ref
        bad_ref = rng.choice(tracker.all_refjoint)
        bad_ref.index.value = rng.choice(
            [num_joints_generated, num_joints_generated + 1, 2**32 - 1]
        )

    joints = make_pvec(rng, num_joints_generated, make_Joint)
    for refjoint in {id(r): r for r in tracker.all_refjoint}.values():
        refjoint.override_with = make_RefJoint(rng, refjoint.index.value)
    return joints


def make_fcd_blob(rng: EasyRandom) -> bytes:
    level_id = (
        rng.choice([-(2**31), -1, 0, 2**31 - 1])
        if rng.with_probability(weight=UNCOMMON)
        else rng.randint(-9999999, 99999999)
    )
    parts = [
        make_pbytes(rng, b"FCDS"),
        make_pu16(rng, 1),
        make_pi32(rng, level_id),
        make_Area(rng),
        make_Area(rng),
    ]
    tracker = RefJointTracker()
    level_blocks = make_LevelBlock_pvec(rng)
    design_blocks = make_DesignBlock_pvec(tracker, rng)
    joints = make_Joint_pvec(tracker, rng)
    parts += [joints, level_blocks, design_blocks]
    main_part = parray(parts).serialize()
    crc = crc32(main_part)
    return parray([make_pbytes(rng, main_part), make_pbytes(rng, crc)]).serialize()


def rust_agree(tmp_path, fcd: Path):
    """
    Both implementations consider the file valid and produce the same text output,
    or both implementations consider the file invalid.
    """
    c = run(["dump", fcd])
    assert c.returncode in (0, 1), (c.returncode, c.stderr)  # not a crash
    p = run_ref(["dump", fcd])
    assert p.returncode in (0, 1), (p.returncode, p.stderr)  # not a crash
    with open(fcd, "rb") as file:
        r = run_rust([], file)
    if c.returncode == 0:
        # Ref should also succeed, with same text output
        assert p.returncode == 0, p.stderr
        assert c.stdout == p.stdout
        # Rust should also succeed, with same text output
        assert r.returncode == 0, r.stderr
        rust_output = r.stdout.decode("utf-8")
        assert c.stdout == rust_output
    else:
        # Ref should also reject
        assert p.returncode == 1, p.stderr
        assert c.stdout == "" and p.stdout == ""
        # Rust should also reject
        assert r.returncode == RUST_DATAERR, r.stderr
        assert r.stdout == b""


def test_evil_fuzzer_hits_valid_and_invalid_nonempty_designs():
    """Guard against fuzzer regressions that collapse everything to empty or invalid."""
    spec = importlib.util.spec_from_file_location("fcd_ref", REF)
    assert spec and spec.loader
    fcd_ref = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fcd_ref)

    valid_nonempty = 0
    invalid = 0
    seen_box = seen_rod = seen_wheel = seen_level = False
    for seed in range(50):
        blob = make_fcd_blob(EasyRandom(seed))
        try:
            parsed = fcd_ref.parse(blob)
        except fcd_ref.Bad:
            invalid += 1
            continue
        if parsed["level_blocks"]:
            seen_level = True
        if parsed["design_blocks"]:
            valid_nonempty += 1
            for blk in parsed["design_blocks"]:
                if blk[0] == "goal_box":
                    seen_box = True
                elif blk[0] == "rod":
                    seen_rod = True
                elif blk[0] == "wheel":
                    seen_wheel = True
    assert valid_nonempty >= 10
    assert invalid >= 10
    assert seen_box and seen_rod and seen_wheel and seen_level


@pytest.mark.parametrize("seed", range(100))
def test_rng_is_consistent(seed):
    rng_1 = EasyRandom(seed)
    rng_2 = EasyRandom(seed)
    fcd_blob_1 = make_fcd_blob(rng_1)
    fcd_blob_2 = make_fcd_blob(rng_2)
    assert fcd_blob_1 == fcd_blob_2
    assert rng_1.randbytes(100) == rng_2.randbytes(100)


# not hard enough? try more seeds
@pytest.mark.parametrize("seed", range(100))
def test_fcd_c_vs_rust_evil_fuzzer(tmp_path, seed: int):
    fcd_path = tmp_path / f"{seed}.fcd"
    rng = EasyRandom(seed)
    fcd_blob = make_fcd_blob(rng)
    with open(fcd_path, "wb") as file:
        file.write(fcd_blob)
    rust_agree(tmp_path, fcd_path)
    # print(f'rng.debug_times_used_counter =', rng.debug_times_used_counter)
    # print(f'rng.debug_total_weight_counter =', rng.debug_total_weight_counter)
