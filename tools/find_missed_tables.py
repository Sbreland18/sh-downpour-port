"""Find absolute jump tables that XenonAnalyse missed (they recompile as an indirect call).

Usage: python -I find_missed_tables.py <default_unpacked.xex> <switch_tables.toml> <ppc_func_mapping.cpp>

Looks for the compiler's table-jump sequence
    lis r12,hi ; addi r12,r12,lo ; rlwinm r0,rN,2,0,29 ; lwzx r0,r12,r0 ; mtctr r0 ; bctr
whose bctr is not already covered by a switch_tables.toml entry (a base at or before the
bctr with no other bctr in between: that is how XenonRecomp applies a table). For each one it reads the table
words while they point inside the containing function (bounds from ppc_func_mapping.cpp)
and looks for a `cmplwi crX,rN,K` in that function. A table is printed as a TOML entry
only when the word count equals K+1 (verified); otherwise it is reported for review.
"""
import bisect
import re
import struct
import sys

sys.path.insert(0, __import__("os").path.dirname(__file__))
import find_helpers as fh


def main():
    xex, toml_path, mapping_path = sys.argv[1:4]
    d, hdrs, img, base = fh.load(xex)

    def word(a):
        o = a - base
        return struct.unpack(">I", img[o:o + 4])[0] if 0 <= o <= len(img) - 4 else None

    known = {int(m, 16) for m in re.findall(r"^base\s*=\s*(0x[0-9A-Fa-f]+)", open(toml_path).read(), re.M)}
    funcs = sorted({int(m, 16) for m in re.findall(r"\{ (0x[0-9A-F]+), sub_", open(mapping_path).read())})

    def func_bounds(a):
        i = bisect.bisect_right(funcs, a) - 1
        start = funcs[i] if i >= 0 else None
        end = funcs[i + 1] if i + 1 < len(funcs) else None
        return start, end

    verified, review = [], []
    for o in range(0, len(img) - 24, 4):
        a = base + o
        w = [word(a + 4 * k) for k in range(6)]
        if None in w:
            continue
        lis, addi, rlw, lwzx, mtctr, bctr = w
        if mtctr != 0x7C0903A6 or bctr != 0x4E800420 or lwzx != 0x7C0C002E:
            continue
        if lis >> 16 != 0x3D80 or addi >> 16 != 0x398C:  # lis r12 / addi r12,r12
            continue
        # rlwinm r0,rN,2,0,29 : opcode 21, rS=N, rA=0, SH=2, MB=0, ME=29
        if (rlw >> 26) != 21 or ((rlw >> 16) & 31) != 0 or (rlw & 0xFFFF) != ((2 << 11) | (0 << 6) | (29 << 1)):
            continue
        reg = (rlw >> 21) & 31
        bctr_addr = a + 20
        # XenonRecomp arms a table at its base address and applies it to the next bctr,
        # so a base anywhere before this bctr with no other bctr in between covers it.
        covered = False
        for b in range(bctr_addr, bctr_addr - 0x400, -4):
            if b in known:
                covered = True
                break
            if b != bctr_addr and word(b) == 0x4E800420:
                break
        if covered:
            continue
        hi = lis & 0xFFFF
        lo = addi & 0xFFFF
        lo = lo - 0x10000 if lo & 0x8000 else lo
        table = ((hi << 16) + lo) & 0xFFFFFFFF
        fstart, fend = func_bounds(bctr_addr)
        labels = []
        t = table
        while True:
            v = word(t)
            if v is None or fstart is None or not (fstart <= v < (fend or 0xFFFFFFFF)) or v & 3:
                break
            labels.append(v)
            t += 4
        # cmplwi crX,rN,K : opcode 10, L=0, rA=N
        bounds = set()
        for fa in range(fstart, fend or bctr_addr, 4):
            v = word(fa)
            if v is not None and (v >> 26) == 10 and ((v >> 21) & 1) == 0 and ((v >> 16) & 31) == reg:
                bounds.add(v & 0xFFFF)
        entry = (bctr_addr, reg, table, labels, sorted(bounds), fstart)
        (verified if len(labels) - 1 in bounds else review).append(entry)

    for bctr_addr, reg, table, labels, bounds, fstart in verified:
        print("# missed by XenonAnalyse: table 0x%08X in sub_%08X, bound cmplwi r%d,%d (verified)"
              % (table, fstart, reg, len(labels) - 1))
        print("[[switch]]\nbase = 0x%08X\nr = %d\nlabels = [" % (bctr_addr, reg))
        for v in labels:
            print("    0x%08X," % v)
        print("]\n")
    for bctr_addr, reg, table, labels, bounds, fstart in review:
        print("# REVIEW bctr 0x%08X r%d table 0x%08X: %d words in function, cmplwi bounds %s"
              % (bctr_addr, reg, table, len(labels), bounds), file=sys.stderr)
    print("verified %d, review %d" % (len(verified), len(review)), file=sys.stderr)


if __name__ == "__main__":
    main()
