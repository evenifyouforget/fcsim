"""
Like test_design_file.py but the fuzzer is more evil
"""
from __future__ import annotations
import abc
import functools
from collections.abc import Callable
import random
import struct
import subprocess
import sys
import zlib
import math
from pathlib import Path
import typing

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
# tuned based on 100 level blocks and 100 design blocks -> 8694 randomizations, 9981 total weight
# this should make about half the designs invalid
UNCOMMON = 100
DEFAULT_PROBABILITY = 1 / 3000

T = typing.TypeVar("T", bound="Poisonable")
U = typing.TypeVar("U", bound="Variant")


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


class FrozenDesign(Poisonable):
    def __init__(
        self,
        version: pu8,
        magic: pbytes,
        level_id: pi32,
        build_area: Area,
        goal_area: Area,
        joints: pvec[Joint],
        level_blocks: pvec[LevelBlock],
        design_blocks: pvec[DesignBlock],
        crc: pbytes,
    ):
        Poisonable.__init__(self, None)
        self.version = version
        self.magic = magic
        self.level_id = level_id
        self.build_area = build_area
        self.goal_area = goal_area
        self.joints = joints
        self.level_blocks = level_blocks
        self.design_blocks = design_blocks
        self.crc = crc

    def serialize_normally(self) -> bytes:
        return b"".join(
            value.serialize()
            for value in (
                self.version,
                self.magic,
                self.level_id,
                self.build_area,
                self.goal_area,
                self.joints,
                self.level_blocks,
                self.design_blocks,
                self.crc,
            )
        )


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
    elif rng.with_probability(weight=UNCOMMON):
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
    try:
        value = rng.uniform(-1, 1) * 10 ** rng.uniform(-325, 309)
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
        # nan
        override_with = rng.choice([b"\xff\xff\xff\xff", pf64(math.nan)])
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
    return make_pvec(rng, rng.randrange(1), make_LevelBlock)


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
    if kind == 0:
        owned_joints = [RefJoint() for _ in range(5)]
        inner = DesignShape(parray([make_pf64(rng) for _ in range(5)] + owned_joints))
    elif kind == 1 or kind == 2:
        unowned_joints = [RefJoint() for _ in range(2)]
        inner = DesignShape(parray([make_pf64(rng) for _ in range(8)] + unowned_joints))
    else:
        radius = make_pf64(rng)
        should_have_inner = radius.value > 20
        if rng.with_probability(weight=1):
            should_have_inner = not should_have_inner
        owned_joints = [RefJoint() for _ in range(5)]
        inner_joints = None
        if should_have_inner:
            inner_joints = [RefJoint() for _ in range(4)]
            owned_joints += owned_joints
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
                ]
                + owned_joints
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
        rng, rng.randrange(1), functools.partial(make_DesignBlock, tracker)
    )


def make_Joint_pvec(tracker: RefJointTracker, rng: EasyRandom) -> pvec[Joint]:
    """
    Constructs a list of joints that is valid with high probability
    """
    actual_len_owned = len(tracker.owned_refjoint)
    owned_refjoint_mut = list(tracker.owned_refjoint)
    unowned_refjoint_mut = [
        refjoint
        for refjoint in tracker.all_refjoint
        if refjoint not in owned_refjoint_mut
    ]
    if unowned_refjoint_mut and rng.with_probability(weight=UNCOMMON):
        # pretend some or all of unowned joints are owned
        owned_refjoint_mut += (
            unowned_refjoint_mut
            if rng.with_probability(0.5)
            else unowned_refjoint_mut[: rng.randrange(len(unowned_refjoint_mut)) + 1]
        )
    owned_refjoint_shuffled = list(owned_refjoint_mut)
    rng.shuffle(owned_refjoint_shuffled)
    # assign initial indices (most of these are changed later)
    for i, refjoint in enumerate(owned_refjoint_shuffled):
        refjoint.index.value = i
    rng.shuffle(owned_refjoint_shuffled)
    if actual_len_owned >= 1 and rng.with_probability(weight=UNCOMMON):
        # remove one refjoint so it never receives a correct index later
        popped_refjoint = owned_refjoint_shuffled.pop()
        if rng.with_probability(0.5):
            # also make its index 1 higher than is possible
            popped_refjoint.index.value = actual_len_owned
    if actual_len_owned >= 3 and rng.with_probability(weight=UNCOMMON):
        # remove two refjoint and double stack their index
        popped_refjoint = owned_refjoint_shuffled.pop()
        popped_refjoint_2 = owned_refjoint_shuffled.pop()
        popped_refjoint_2.index.value = popped_refjoint.index.value
    # actual joints can be anything at this point
    canonical_order = (
        [
            refjoint
            for refjoint in owned_refjoint_mut
            if refjoint in owned_refjoint_shuffled
        ]
        if rng.with_probability(0.5)
        else owned_refjoint_shuffled
    )
    num_joints_generated = num_joints_range_stop = len(canonical_order)
    num_joints_range_stop = max(1, num_joints_range_stop)
    if rng.with_probability(weight=UNCOMMON):
        # becomes shorter or longer
        num_joints_generated = rng.randint(
            max(0, num_joints_generated - 2), num_joints_generated + 2
        )
    joints = make_pvec(rng, num_joints_generated, make_Joint)
    # unowned joints can be anything
    num_joints_range_start = 0
    if rng.with_probability(weight=UNCOMMON):
        # the range is much smaller
        num_joints_range_stop = int(rng.random() * num_joints_range_stop)
        num_joints_range_start = max(
            0, min(num_joints_range_stop - 1, int(num_joints_range_stop * rng.random()))
        )
        num_joints_range_stop = max(num_joints_range_start + 1, num_joints_range_stop)
    for refjoint in tracker.all_refjoint:
        refjoint.index.value = rng.randrange(
            num_joints_range_start, num_joints_range_stop
        )
    # reindex all the joints
    for i, refjoint in enumerate(canonical_order):
        refjoint.index.value = i
    # let some refjoints get poisoned anyway
    for refjoint in tracker.all_refjoint:
        refjoint.override_with = make_RefJoint(rng, refjoint.index.value)
    return joints


def make_fcd_blob(rng: EasyRandom) -> bytes:
    parts = [
        make_pbytes(rng, b"FCDS"),
        make_pu16(rng, 1),
        make_pi32(rng, rng.randint(-9999999, 99999999)),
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
    if c.returncode == 1:
        # Ref should also reject
        assert p.returncode == 1, p.stderr
        # Rust should also reject
        assert r.returncode == RUST_DATAERR, r.stderr
        # pytest.skip("uncomment this to make invalid files show differently in results")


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
