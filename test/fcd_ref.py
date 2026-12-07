#!/usr/bin/env python3
"""Independent reference reader/writer for the fcsim .fcd design file format v1.

Written from docs/design-file-format.md only.
  fcd_ref.py dump FILE.fcd
  fcd_ref.py encode DUMP.txt OUT.fcd
"""

import struct
import sys
import zlib


class Bad(Exception):
    pass


MAGIC = b"FCDS"


class Reader:
    def __init__(self, data):
        self.d = data
        self.p = 0
        self.end = len(data)

    def left(self):
        return self.end - self.p

    def take(self, n):
        if n < 0 or n > self.left():
            raise Bad("out of bytes")
        b = self.d[self.p : self.p + n]
        self.p += n
        return b

    def u8(self):
        return self.take(1)[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def i32(self):
        return struct.unpack("<i", self.take(4))[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def f64(self):
        """Return the raw 8 bytes as an unsigned int bit pattern (finite checked)."""
        u = struct.unpack("<Q", self.take(8))[0]
        if (u >> 52) & 0x7FF == 0x7FF:
            raise Bad("non-finite f64")
        return u

    def count(self, minsize):
        n = self.u32()
        if n * minsize > self.left():
            raise Bad("count does not fit")
        return n

    def ref(self, tlen):
        i = self.u32()
        if i >= tlen:
            raise Bad("ref out of range")
        return i


def f64_val(bits):
    return struct.unpack("<d", struct.pack("<Q", bits))[0]


def h(bits):
    return "%016x" % bits


def parse(data):
    if len(data) < 4:
        raise Bad("too short")
    if zlib.crc32(data[:-4]) & 0xFFFFFFFF != struct.unpack("<I", data[-4:])[0]:
        raise Bad("bad crc")
    r = Reader(data)
    if r.take(4) != MAGIC:
        raise Bad("bad magic")
    if r.u16() != 1:
        raise Bad("bad version")
    f = {}
    f["level_id"] = r.i32()
    f["build"] = [r.f64() for _ in range(4)]
    f["goal"] = [r.f64() for _ in range(4)]
    nj = r.count(16)
    joints = []
    for _ in range(nj):
        joints.append((r.f64(), r.f64()))
    f["joints"] = joints
    nl = r.count(25)
    lbs = []
    for _ in range(nl):
        k = r.u8()
        if k > 3:
            raise Bad("bad level block kind")
        x = r.f64()
        y = r.f64()
        if k <= 1:
            lbs.append((k, x, y, r.f64(), r.f64(), r.f64()))
        else:
            lbs.append((k, x, y, r.f64()))
    f["level_blocks"] = lbs
    nd = r.count(40)
    dbs = []
    owned = set()
    used = set()
    for _ in range(nd):
        k = r.u8()
        if k > 3:
            raise Bad("bad design block kind")
        if k == 0:
            v = [r.f64() for _ in range(5)]
            refs = [r.ref(nj) for _ in range(5)]
            dbs.append(("goal_box", v, refs))
            own = refs
            att = []
        elif k in (1, 2):
            v = [r.f64() for _ in range(8)]
            fr = r.ref(nj)
            to = r.ref(nj)
            dbs.append(("rod", 8 if k == 1 else 4, v, fr, to))
            own = []
            att = [fr, to]
        else:
            radius = r.f64()
            angle = r.f64()
            spin = r.u8()
            isg = r.u8()
            if spin > 2 or isg > 1:
                raise Bad("bad spin/is_goal")
            center = r.ref(nj)
            spokes = [r.ref(nj) for _ in range(4)]
            pres = r.u8()
            if pres > 1:
                raise Bad("bad present")
            inner = None
            if pres == 1:
                inner = [r.ref(nj) for _ in range(4)]
            if (pres == 1) != (f64_val(radius) > 20.0):
                raise Bad("inner/radius mismatch")
            dbs.append(("wheel", radius, angle, spin, isg, center, spokes, inner))
            own = spokes + (inner or [])
            att = [center]
        for j in set(own):
            if j in owned:
                raise Bad("joint owned twice")
        owned.update(own)
        used.update(own)
        used.update(att)
    f["design_blocks"] = dbs
    r.u32()  # crc, already checked
    if r.left() != 0:
        raise Bad("trailing bytes")
    if len(used) != nj:
        raise Bad("unused joint")
    return f


def dump_text(f):
    o = ["fcd 1", "level_id %d" % f["level_id"]]
    o.append("build_area " + " ".join(h(v) for v in f["build"]))
    o.append("goal_area " + " ".join(h(v) for v in f["goal"]))
    o.append("joints %d" % len(f["joints"]))
    for i, (x, y) in enumerate(f["joints"]):
        o.append("joint %d %s %s" % (i, h(x), h(y)))
    o.append("level_blocks %d" % len(f["level_blocks"]))
    for i, b in enumerate(f["level_blocks"]):
        o.append("level_block %d %d " % (i, b[0]) + " ".join(h(v) for v in b[1:]))
    o.append("design_blocks %d" % len(f["design_blocks"]))
    for i, b in enumerate(f["design_blocks"]):
        if b[0] == "goal_box":
            o.append(
                "goal_box %d %s %s"
                % (i, " ".join(h(v) for v in b[1]), " ".join(str(v) for v in b[2]))
            )
        elif b[0] == "rod":
            o.append(
                "rod %d %d %s %d %d"
                % (i, b[1], " ".join(h(v) for v in b[2]), b[3], b[4])
            )
        else:
            _, rad, ang, spin, isg, c, sp, inner = b
            ins = "-" if inner is None else " ".join(str(v) for v in inner)
            o.append(
                "wheel %d %s %s %d %d %d %s %s"
                % (i, h(rad), h(ang), spin, isg, c, " ".join(str(v) for v in sp), ins)
            )
    return "\n".join(o) + "\n"


# ---------------- encode ----------------


class Lines:
    def __init__(self, text):
        parts = text.split("\n")
        if parts and parts[-1] == "":
            parts.pop()
        self.l = parts
        self.i = 0

    def next(self, name, n=None):
        if self.i >= len(self.l):
            raise Bad("missing line " + name)
        t = self.l[self.i].split(" ")
        self.i += 1
        if t[0] != name or (n is not None and len(t) != n + 1):
            raise Bad("bad line " + name)
        return t[1:]


def pf(s):
    if len(s) != 16 or any(c not in "0123456789abcdef" for c in s):
        raise Bad("bad f64 hex")
    return struct.pack("<Q", int(s, 16))


def pint(s):
    if (
        not s
        or not (s.isdigit() or (s[0] == "-" and s[1:].isdigit()))
        or not s.isascii()
    ):
        raise Bad("bad int")
    return int(s)


def encode_text(text):
    L = Lines(text)
    if L.next("fcd") != ["1"]:
        raise Bad("bad header")
    out = bytearray(MAGIC)
    out += struct.pack("<H", 1)
    out += struct.pack("<i", pint(L.next("level_id", 1)[0]))
    for nm in ("build_area", "goal_area"):
        for t in L.next(nm, 4):
            out += pf(t)
    nj = pint(L.next("joints", 1)[0])
    out += struct.pack("<I", nj)
    for i in range(nj):
        t = L.next("joint", 3)
        if pint(t[0]) != i:
            raise Bad("joint index")
        out += pf(t[1]) + pf(t[2])
    nl = pint(L.next("level_blocks", 1)[0])
    out += struct.pack("<I", nl)
    for i in range(nl):
        if L.i >= len(L.l):
            raise Bad("missing level_block")
        t = L.l[L.i].split(" ")
        L.i += 1
        if t[0] != "level_block" or len(t) < 3 or pint(t[1]) != i:
            raise Bad("bad level_block")
        k = pint(t[2])
        if (k in (0, 1) and len(t) == 8) or (k in (2, 3) and len(t) == 6):
            out += struct.pack("<B", k) + b"".join(pf(s) for s in t[3:])
        else:
            raise Bad("bad level_block")
    nd = pint(L.next("design_blocks", 1)[0])
    out += struct.pack("<I", nd)
    for i in range(nd):
        if L.i >= len(L.l):
            raise Bad("missing design block")
        t = L.l[L.i].split(" ")
        L.i += 1
        if len(t) < 2 or pint(t[1]) != i:
            raise Bad("bad design block index")

        def u32s(ss):
            return b"".join(struct.pack("<I", pint(s)) for s in ss)

        if t[0] == "goal_box" and len(t) == 12:
            out += b"\x00" + b"".join(pf(s) for s in t[2:7]) + u32s(t[7:12])
        elif t[0] == "rod" and len(t) == 13:
            th = pint(t[2])
            if th not in (8, 4):
                raise Bad("bad thickness")
            out += struct.pack("<B", 1 if th == 8 else 2)
            out += b"".join(pf(s) for s in t[3:11]) + u32s(t[11:13])
        elif t[0] == "wheel" and len(t) >= 12:
            out += b"\x03" + pf(t[2]) + pf(t[3])
            out += struct.pack("<BB", pint(t[4]), pint(t[5]))
            out += u32s(t[6:11])
            if len(t) == 12 and t[11] == "-":
                out += b"\x00"
            elif len(t) == 15:
                out += b"\x01" + u32s(t[11:15])
            else:
                raise Bad("bad wheel")
        else:
            raise Bad("bad design block")
    if L.i != len(L.l):
        raise Bad("trailing lines")
    out += struct.pack("<I", zlib.crc32(bytes(out)) & 0xFFFFFFFF)
    return bytes(out)


def main(argv):
    try:
        if len(argv) == 3 and argv[1] == "dump":
            with open(argv[2], "rb") as fh:
                data = fh.read()
            text = dump_text(parse(data))
            sys.stdout.write(text)
            sys.stdout.flush()
            return 0
        if len(argv) == 4 and argv[1] == "encode":
            with open(argv[2], "rb") as fh:
                text = fh.read().decode("ascii")
            data = encode_text(text)
            with open(argv[3], "wb") as fh:
                fh.write(data)
            return 0
        sys.stderr.write("usage: fcd_ref.py dump FILE | encode DUMP OUT\n")
        return 1
    except Bad as e:
        sys.stderr.write("invalid: %s\n" % e)
        return 1
    except Exception as e:  # never a traceback
        sys.stderr.write("invalid: %s\n" % type(e).__name__)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
