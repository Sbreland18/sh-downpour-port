"""List a Scaleform movie's tags, placed objects and ActionScript 2 code (tools/upk.py --save '^GFxMovieInfo').

Usage: python -I gfx_dump.py <file with a GFX movie in it> [--no-code]
"""
import struct
import sys

ACTIONS = {0x04: "NextFrame", 0x06: "Play", 0x07: "Stop", 0x0A: "Add", 0x0B: "Subtract", 0x0C: "Multiply", 0x0D: "Divide", 0x0E: "Equals",
           0x0F: "Less", 0x10: "And", 0x11: "Or", 0x12: "Not", 0x17: "Pop", 0x18: "ToInteger", 0x1C: "GetVariable", 0x1D: "SetVariable",
           0x21: "StringAdd", 0x22: "GetProperty", 0x23: "SetProperty", 0x26: "Trace", 0x34: "GetTime", 0x3A: "Delete", 0x3B: "Delete2",
           0x3C: "DefineLocal", 0x3D: "CallFunction", 0x3E: "Return", 0x3F: "Modulo", 0x40: "NewObject", 0x41: "DefineLocal2",
           0x42: "InitArray", 0x43: "InitObject", 0x44: "TypeOf", 0x46: "Enumerate", 0x47: "Add2", 0x48: "Less2", 0x49: "Equals2",
           0x4A: "ToNumber", 0x4B: "ToString", 0x4C: "PushDuplicate", 0x4D: "StackSwap", 0x4E: "GetMember", 0x4F: "SetMember",
           0x50: "Increment", 0x51: "Decrement", 0x52: "CallMethod", 0x53: "NewMethod", 0x54: "InstanceOf", 0x55: "Enumerate2",
           0x60: "BitAnd", 0x61: "BitOr", 0x66: "StrictEquals", 0x67: "Greater", 0x69: "Extends"}


class Bits:
    def __init__(self, d, at):
        self.d, self.at = d, at * 8

    def u(self, n):
        v = 0
        for _ in range(n):
            v = v << 1 | (self.d[self.at >> 3] >> (7 - (self.at & 7))) & 1
            self.at += 1
        return v

    def s(self, n):
        v = self.u(n)
        return v - (1 << n) if n and v >> (n - 1) else v

    def byte(self):
        return (self.at + 7) >> 3


def cstr(d, p):
    e = d.index(b"\0", p)
    return d[p:e].decode("latin1"), e + 1


def matrix(d, p):
    b, m = Bits(d, p), {}
    if b.u(1):
        n = b.u(5)
        m["scale"] = (b.s(n) / 65536, b.s(n) / 65536)
    if b.u(1):
        n = b.u(5)
        m["skew"] = (b.s(n) / 65536, b.s(n) / 65536)
    n = b.u(5)
    m["at"] = (b.s(n) / 20, b.s(n) / 20)
    return m, b.byte()


def cxform(d, p):
    b = Bits(d, p)
    add, mult, n = b.u(1), b.u(1), b.u(4)
    v = [b.s(n) for _ in range(4 * (add + mult))]
    return v, b.byte()


def code(d, p, end, pad, pool):
    while p < end:
        at, op = p, d[p]
        p += 1
        if op == 0:
            print("%s%04X End" % (pad, at))
            continue
        if op < 0x80:
            print("%s%04X %s" % (pad, at, ACTIONS.get(op, "op%02X" % op)))
            continue
        n = struct.unpack_from("<H", d, p)[0]
        a, p = p + 2, p + 2 + n
        if op == 0x88:
            pool[:] = []
            q = a + 2
            for _ in range(struct.unpack_from("<H", d, a)[0]):
                s, q = cstr(d, q)
                pool.append(s)
            print("%s%04X ConstantPool %d" % (pad, at, len(pool)))
        elif op == 0x96:
            out, q = [], a
            while q < p:
                t = d[q]
                q += 1
                if t == 0:
                    s, q = cstr(d, q)
                    out.append(repr(s))
                elif t == 1:
                    out.append("%gf" % struct.unpack_from("<f", d, q)[0]); q += 4
                elif t in (2, 3):
                    out.append(("null", "undefined")[t - 2])
                elif t == 4:
                    out.append("r%d" % d[q]); q += 1
                elif t == 5:
                    out.append(("false", "true")[d[q]]); q += 1
                elif t == 6:
                    out.append("%g" % struct.unpack("<d", d[q + 4:q + 8] + d[q:q + 4])[0]); q += 8
                elif t == 7:
                    out.append(str(struct.unpack_from("<i", d, q)[0])); q += 4
                else:
                    k = d[q] if t == 8 else struct.unpack_from("<H", d, q)[0]
                    q += 1 if t == 8 else 2
                    out.append(repr(pool[k]) if k < len(pool) else "pool%d" % k)
            print("%s%04X Push %s" % (pad, at, ", ".join(out)))
        elif op in (0x99, 0x9D):
            print("%s%04X %s -> %04X" % (pad, at, "Jump" if op == 0x99 else "If", p + struct.unpack_from("<h", d, a)[0]))
        elif op == 0x87:
            print("%s%04X StoreRegister r%d" % (pad, at, d[a]))
        elif op in (0x9B, 0x8E):
            name, q = cstr(d, a)
            count = struct.unpack_from("<H", d, q)[0]
            q += 2 + (3 if op == 0x8E else 0)
            args = []
            for _ in range(count):
                r = ""
                if op == 0x8E:
                    r = "r%d:" % d[q]; q += 1
                s, q = cstr(d, q)
                args.append(r + s)
            size = struct.unpack_from("<H", d, q)[0]
            print("%s%04X function %s(%s) flags %s {" % (pad, at, name, ", ".join(args), d[a:q].hex()[-8:]))
            code(d, p, p + size, pad + "    ", pool)
            print("%s}" % pad)
            p += size
        else:
            print("%s%04X op%02X %s" % (pad, at, op, d[a:p].hex()))


def tags(d, p, end, pad, show):
    while p < end:
        at, h = p, struct.unpack_from("<H", d, p)[0]
        t, n = h >> 6, h & 63
        p += 2
        if n == 63:
            n = struct.unpack_from("<I", d, p)[0]
            p += 4
        q, p = p, p + n
        if t == 26:
            f, depth = d[q], struct.unpack_from("<H", d, q + 1)[0]
            r, out = q + 3, "PlaceObject2 depth %d flags %02X" % (depth, f)
            if f & 2:
                out += " character %d" % struct.unpack_from("<H", d, r)[0]; r += 2
            if f & 4:
                m, r = matrix(d, r); out += " %s" % m
            if f & 8:
                v, r = cxform(d, r); out += " colour %s" % v
            if f & 16:
                r += 2
            if f & 32:
                s, r = cstr(d, r); out += " name %s" % s
            if f & 64:
                r += 2
            print("%s%05X %s" % (pad, at, out))
            if f & 128 and show:
                r += 6
                while True:
                    ev = struct.unpack_from("<I", d, r)[0]; r += 4
                    if ev == 0:
                        break
                    size = struct.unpack_from("<I", d, r)[0]; r += 4
                    print("%s      on event %08X (%d bytes at %05X)" % (pad, ev, size, r))
                    code(d, r, r + size, pad + "        ", [])
                    r += size
        elif t == 39:
            print("%s%05X DefineSprite %d frames %d (%d bytes)" % ((pad, at) + struct.unpack_from("<HH", d, q) + (n,)))
            tags(d, q + 4, p, pad + "    ", show)
        elif t in (12, 59):
            print("%s%05X %s (%d bytes)" % (pad, at, "DoAction" if t == 12 else "DoInitAction %d" % struct.unpack_from("<H", d, q)[0], n))
            if show:
                code(d, q + (2 if t == 59 else 0), p, pad + "    ", [])
        elif t == 56:
            r, out = q + 2, []
            for _ in range(struct.unpack_from("<H", d, q)[0]):
                i = struct.unpack_from("<H", d, r)[0]
                s, r = cstr(d, r + 2)
                out.append("%d=%s" % (i, s))
            print("%s%05X Export %s" % (pad, at, " ".join(out)))
        elif t == 71:
            url, r = cstr(d, q)
            count = struct.unpack_from("<H", d, r + 2)[0]
            r += 4
            out = []
            for _ in range(count):
                i = struct.unpack_from("<H", d, r)[0]
                s, r = cstr(d, r + 2)
                out.append("%d=%s" % (i, s))
            print("%s%05X Import %s: %s" % (pad, at, url, " ".join(out)))
        else:
            print("%s%05X %s (%d bytes)" % (pad, at, {0: "End", 1: "ShowFrame", 28: "RemoveObject2"}.get(t, "tag %d" % t), n))


def main():
    d = open(sys.argv[1], "rb").read()
    d = d[d.index(b"GFX"):]
    size, bits = struct.unpack_from("<I", d, 4)[0], d[8] >> 3
    p = 8 + (5 + 4 * bits + 7) // 8
    print("version %d, %d bytes, %d frames" % (d[3], size, struct.unpack_from("<H", d, p + 2)[0]))
    tags(d, p + 4, size, "", "--no-code" not in sys.argv)


if __name__ == "__main__":
    main()
