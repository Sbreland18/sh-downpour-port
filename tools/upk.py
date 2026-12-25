"""Read a cooked Xbox 360 Unreal Engine 3 package (.xxx) of Silent Hill: Downpour: unpack it and list or save
what it holds. For looking at the title's own scripts and menus; nothing it writes may be committed.

Usage: python -I upk.py <package.xxx> [--out unpacked.bin] [--list REGEX] [--names REGEX] [--save REGEX DIR]

Formats (big-endian; read from the title's files):
  chunk     u32 0x9E2A83C1, u32 block size (0x20000), u32 packed, u32 unpacked, then per block
            u32 packed, u32 unpacked, then the blocks. A block is XMemCompress LZX: frames of a
            u16 packed size, or 0xFF, u16 unpacked, u16 packed for a frame that is not 0x8000 long.
  package   either one chunk over the whole file (the .uncpsd_sz files say so), or a plain summary
            whose chunk table (unpacked offset, unpacked size, packed offset, packed size) covers
            what follows it.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lzx

TAG = 0x9E2A83C1


def u32(d, o):
    return struct.unpack_from(">I", d, o)[0]


def block(data, size):
    out, i, done = bytearray(), 0, 0
    while done < size:
        if data[i] == 0xFF:
            n, packed = struct.unpack_from(">HH", data, i + 1)
            i += 5
        else:
            n, packed = 0x8000, struct.unpack_from(">H", data, i)[0]
            i += 2
        out += data[i:i + packed]
        i += packed
        done += n
    return lzx.decompress(bytes(out), size, 0x20000, pad=False)


def chunk(d, at):
    assert u32(d, at) == TAG, "no chunk at 0x%X" % at
    size, _, total = struct.unpack_from(">III", d, at + 4)
    blocks = [struct.unpack_from(">II", d, at + 16 + 8 * i) for i in range((total + size - 1) // size)]
    at += 16 + 8 * len(blocks)
    out = bytearray()
    for packed, n in blocks:
        out += block(d[at:at + packed], n)
        at += packed
    return bytes(out)


class Package:
    def __init__(self, path):
        d = open(path, "rb").read()
        if u32(d, 4) == 0x20000:
            d = chunk(d, 0)
        self.d, self.at = d, 8
        self.version = u32(d, 4) & 0xFFFF
        self.n32(), self.string()
        self.flags = self.n32()
        names, name_at, exports, export_at, imports, import_at = (self.n32() for _ in range(6))
        self.n32()
        for _ in range(4):
            self.n32()
        self.at += 16
        generations = self.n32()
        self.at += 12 * generations
        self.n32(), self.n32()
        self.compression = self.n32()
        chunks = [struct.unpack_from(">IIII", d, self.at + 4 + 16 * i) for i in range(u32(d, self.at))]
        if chunks:
            whole = bytearray(d[:chunks[0][0]])
            for offset, size, packed_at, _ in chunks:
                whole += bytes(offset - len(whole))
                whole += chunk(d, packed_at)
            self.d = bytes(whole)
        self.at = name_at
        self.names = []
        for _ in range(names):
            self.names.append(self.string())
            self.at += 8
        self.at = import_at
        self.imports = [(self.name(), self.name(), self.n32s(), self.name()) for _ in range(imports)]
        self.at = export_at
        self.exports = []
        for _ in range(exports):
            cls, sup, outer = self.n32s(), self.n32s(), self.n32s()
            name, arch = self.name(), self.n32s()
            self.at += 8
            size, offset = self.n32(), self.n32()
            self.n32()
            objects = self.n32()
            self.at += 4 * objects
            self.at += 20
            self.exports.append((cls, sup, outer, name, arch, size, offset))

    def n32(self):
        self.at += 4
        return u32(self.d, self.at - 4)

    def n32s(self):
        self.at += 4
        return struct.unpack_from(">i", self.d, self.at - 4)[0]

    def string(self):
        n = self.n32s()
        wide = n < 0
        n = -n * 2 if wide else n
        s = self.d[self.at:self.at + n]
        self.at += n
        return s.decode("utf-16-be" if wide else "latin1").rstrip("\0")

    def name(self):
        i, number = self.n32(), self.n32()
        return self.names[i] + ("_%d" % (number - 1) if number else "")

    def path(self, i):
        if i == 0:
            return ""
        outer, name = (self.exports[i - 1][2], self.exports[i - 1][3]) if i > 0 else self.imports[-i - 1][2:4]
        return (self.path(outer) + "." if outer else "") + name

    def cls(self, e):
        return self.path(e[0]).split(".")[-1] if e[0] else "Class"

    def data(self, e):
        return self.d[e[6]:e[6] + e[5]]


def main():
    p = Package(sys.argv[1])
    a = sys.argv[2:]
    print("version %d, %d names, %d imports, %d exports, %d bytes" % (p.version, len(p.names), len(p.imports), len(p.exports), len(p.d)))
    while a:
        what = a.pop(0)
        if what == "--out":
            open(a.pop(0), "wb").write(p.d)
        elif what == "--names":
            r = re.compile(a.pop(0), re.I)
            print("\n".join(n for n in p.names if r.search(n)))
        elif what in ("--list", "--save"):
            r = re.compile(a.pop(0), re.I)
            out = a.pop(0) if what == "--save" else None
            for i, e in enumerate(p.exports):
                line = "%s %s" % (p.cls(e), p.path(i + 1))
                if r.search(line):
                    print("%5d %7d @%08X %s" % (i + 1, e[5], e[6], line))
                    if out:
                        os.makedirs(out, exist_ok=True)
                        open(os.path.join(out, "%s.%s" % (p.path(i + 1), p.cls(e))), "wb").write(p.data(e))


if __name__ == "__main__":
    main()
