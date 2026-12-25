"""Find the PPC register save/restore helpers (and import thunks) in an
unencrypted, uncompressed XEX2 (e.g. default_unpacked.xex).

Usage: python -I find_helpers.py <default_unpacked.xex> [--imports] [--callers ORDINAL LIB]

Each helper is located by its leading byte pattern (from the XenonRecomp README)
and then *verified* by decoding the whole expected instruction sequence, so a hit
is only reported as VERIFIED when every save/restore instruction is present.
"""
import struct
import sys

PPC = lambda w: w & 0xFFFFFFFF


def d_form(op, rt, ra, d):
    return PPC((op << 26) | (rt << 21) | (ra << 16) | (d & 0xFFFF))


def ds_form(op, rt, ra, ds, xo):
    return PPC((op << 26) | (rt << 21) | (ra << 16) | (ds & 0xFFFC) | xo)


def li(rt, v):  # addi rt, 0, v
    return d_form(14, rt, 0, v)


BLR = 0x4E800020
MTLR_R12 = 0x7D8803A6


def x_form(op, rt, ra, rb, xo):
    return PPC((op << 26) | (rt << 21) | (ra << 16) | (rb << 11) | (xo << 1))


def seq_gpr(store):
    # std/ld rN, -(0x98 - 8*(N-14))(r1) for N = 14..31
    out = [ds_form(62 if store else 58, n, 1, -0x98 + 8 * (n - 14), 0) for n in range(14, 32)]
    if store:
        out += [d_form(36, 12, 1, -8), BLR]            # stw r12,-8(r1); blr
    else:
        out += [d_form(32, 12, 1, -8), MTLR_R12, BLR]  # lwz r12,-8(r1); mtlr r12; blr
    return out


def seq_fpr(store):
    # stfd/lfd fN, -(0x90 - 8*(N-14))(r12) for N = 14..31
    return [d_form(54 if store else 50, n, 12, -0x90 + 8 * (n - 14)) for n in range(14, 32)] + [BLR]


def seq_vmx14(store):
    # li r11,-0x120+16k ; stvx/lvx v(14+k), r11, r12  for k = 0..17 (v14..v31)
    xo = 231 if store else 103  # stvx / lvx
    out = []
    for k in range(18):
        out += [li(11, -0x120 + 16 * k), x_form(31, 14 + k, 11, 12, xo)]
    return out + [BLR]


def vmx128(store, vd):
    # stvx128 / lvx128 vD, r11, r12 (VX128_1 form): op 4, VD128l in bits 6-10, VD128h in bits 28-29
    lo, hi = vd & 31, vd >> 5
    xo = 0x1C3 if store else 0x0C3  # low 11 bits incl. VD128h placeholder
    w = (4 << 26) | (lo << 21) | (11 << 16) | (12 << 11) | xo
    return PPC(w | (hi << 2))


def seq_vmx64(store):
    out = []
    for k in range(64):
        out += [li(11, -0x400 + 16 * k), vmx128(store, 64 + k)]
    return out + [BLR]


HELPERS = [
    ("savegprlr_14_address", seq_gpr(True)),
    ("restgprlr_14_address", seq_gpr(False)),
    ("savefpr_14_address", seq_fpr(True)),
    ("restfpr_14_address", seq_fpr(False)),
    ("savevmx_14_address", seq_vmx14(True)),
    ("restvmx_14_address", seq_vmx14(False)),
    ("savevmx_64_address", seq_vmx64(True)),
    ("restvmx_64_address", seq_vmx64(False)),
]


def load(path):
    d = open(path, "rb").read()
    assert d[:4] == b"XEX2", "not XEX2"
    flags, pe_off, _, sec_off, n = struct.unpack_from(">5I", d, 4)
    hdrs = dict(struct.unpack_from(">II", d, 24 + i * 8) for i in range(n))
    ffi = hdrs[0x000003FF]
    enc, comp = struct.unpack_from(">HH", d, ffi + 4)
    assert enc == 0, "XEX is encrypted; unpack it first"
    assert comp in (0, 1), "unsupported compression %d" % comp
    if comp == 1:  # basic: (data_size, zero_size) blocks
        size = struct.unpack_from(">I", d, ffi)[0]
        cnt = (size - 8) // 8
        img, p = bytearray(), pe_off
        for i in range(cnt):
            ds, zs = struct.unpack_from(">II", d, ffi + 8 + i * 8)
            img += d[p:p + ds] + bytes(zs)
            p += ds
        img = bytes(img)
    else:
        img = d[pe_off:]
    base = struct.unpack_from(">I", d, sec_off + 0x110)[0]
    return d, hdrs, img, base


def pe_sections(img):
    e = struct.unpack_from("<I", img, 0x3C)[0]
    nsec = struct.unpack_from("<H", img, e + 6)[0]
    opt = struct.unpack_from("<H", img, e + 20)[0]
    so = e + 24 + opt
    secs = []
    for i in range(nsec):
        name = img[so + i * 40: so + i * 40 + 8].rstrip(b"\0").decode("latin-1")
        vsize, va, rsize, raw = struct.unpack_from("<IIII", img, so + i * 40 + 8)
        ch = struct.unpack_from("<I", img, so + i * 40 + 36)[0]
        secs.append((name, va, vsize, ch))
    return secs


def words(img, off, n):
    return list(struct.unpack_from(">%dI" % n, img, off))


def find_helpers(img, base, secs):
    code = [(va, va + vs) for (nm, va, vs, ch) in secs if ch & 0x20000000]  # executable
    results = {}
    for name, seq in HELPERS:
        first = struct.pack(">I", seq[0])
        hits, start = [], 0
        while True:
            i = img.find(first, start)
            if i < 0:
                break
            start = i + 1
            if i % 4 or not any(a <= i < b for a, b in code):
                continue
            ok = i + 4 * len(seq) <= len(img) and words(img, i, len(seq)) == seq
            hits.append((base + i, ok))
        results[name] = hits
    return results


def imports(d, hdrs, img, base):
    o = hdrs[0x000103FF]
    size, strsize, strcount = struct.unpack_from(">3I", d, o)
    names = [x.decode() for x in d[o + 12:o + 12 + strsize].split(b"\0") if x]
    p, end, out = o + 12 + strsize, o + size, []
    libidx = 0
    while p < end:
        lsize = struct.unpack_from(">I", d, p)[0]
        name_idx, cnt = struct.unpack_from(">HH", d, p + 36)
        name_idx &= 0xFF  # only the low byte indexes the string table (Big Bumpin's xam record has 0xEF00)
        recs = struct.unpack_from(">%dI" % cnt, d, p + 40)
        for va in recs:
            v = struct.unpack_from(">I", img, va - base)[0]
            out.append((names[name_idx], va, v >> 24, v & 0xFFFF))
        p += lsize
        libidx += 1
    return out


def callers(img, base, secs, target):
    code = [(va, va + vs) for (nm, va, vs, ch) in secs if ch & 0x20000000]
    out = []
    for a, b in code:
        for off in range(a, min(b, len(img)) - 3, 4):
            w = struct.unpack_from(">I", img, off)[0]
            if (w >> 26) == 18 and (w & 3) == 1:  # bl (relative, link)
                li_ = w & 0x03FFFFFC
                if li_ & 0x02000000:
                    li_ -= 0x04000000
                if base + off + li_ == target:
                    out.append(base + off)
    return out


def main():
    path = sys.argv[1]
    d, hdrs, img, base = load(path)
    secs = pe_sections(img)
    print("image base 0x%08X, image size 0x%X" % (base, len(img)))
    for nm, va, vs, ch in secs:
        print("  section %-8s 0x%08X-0x%08X flags 0x%08X" % (nm, base + va, base + va + vs, ch))
    if "--imports" in sys.argv:
        for lib, va, typ, ordv in imports(d, hdrs, img, base):
            print("%-12s 0x%08X %s ordinal 0x%03X" % (lib, va, "thunk" if typ == 1 else "var  ", ordv))
        return
    if "--callers" in sys.argv:
        i = sys.argv.index("--callers")
        want, lib = int(sys.argv[i + 1], 0), sys.argv[i + 2]
        for l, va, typ, ordv in imports(d, hdrs, img, base):
            if l == lib and ordv == want and typ == 1:
                print("thunk 0x%08X; bl callers:" % va)
                for c in callers(img, base, secs, va):
                    print("  0x%08X" % c)
        return
    print()
    for name, hits in find_helpers(img, base, secs).items():
        if not hits:
            print("%-22s NOT FOUND" % name)
        for va, ok in hits:
            print("%-22s 0x%08X  %s" % (name, va, "VERIFIED (full sequence)" if ok else "prefix only"))


if __name__ == "__main__":
    main()
