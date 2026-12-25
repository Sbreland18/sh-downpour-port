"""Phase 0 config.toml facts for an unpacked XEX2 (default_unpacked.xex):

  * .pdata: entry count, all-zero entries, exception-flagged entries, and the 8-byte
    [handler][handler data] words found just before each flagged function, with how often each
    handler value occurs in .text overall (to check it is only ever handler data).
  * zero runs in .text (>= --min-zero bytes, default 64): candidates for invalid_instructions.
  * setjmp / longjmp candidates: stfd f14,0(r3); stfd f15,8(r3) (setjmp) and
    lfd f14,0(r3); lfd f15,8(r3) (longjmp), each with the .pdata function that contains it.

Usage: python -I tools/pdata_scan.py <default_unpacked.xex> [--min-zero N]
Read-only. Prints facts; it decides nothing.
"""
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from find_helpers import load, pe_sections  # noqa: E402


def main():
    path = sys.argv[1]
    min_zero = int(sys.argv[sys.argv.index("--min-zero") + 1], 0) if "--min-zero" in sys.argv else 64
    _, _, img, base = load(path)
    secs = {nm: (va, vs, ch) for nm, va, vs, ch in pe_sections(img)}
    pva, pvs, _ = secs[".pdata"]
    tva, tvs, _ = secs[".text"]
    w = lambda va: struct.unpack_from(">I", img, va - base)[0]

    funcs, zero, flagged = [], 0, []
    for i in range(pvs // 8):
        begin, data = struct.unpack_from(">II", img, pva + i * 8)
        if begin == 0 and data == 0:
            zero += 1
            continue
        length = ((data >> 8) & 0x3FFFFF) * 4
        exc = (data >> 31) & 1
        funcs.append((begin, length, exc))
        if exc:
            flagged.append(begin)
    funcs.sort()
    print(".pdata: %d entries, %d all-zero, %d functions, %d exception-flagged"
          % (pvs // 8, zero, len(funcs), len(flagged)))

    hist = collections.Counter((w(b - 8), w(b - 4)) for b in flagged)
    by_handler = collections.Counter(h for (h, _d) in hist.elements())
    text = img[tva:tva + tvs]
    print("\nhandler words before flagged functions (handler -> uses; occurrences of that word in .text):")
    for h, n in by_handler.most_common():
        occ = sum(1 for o in range(0, len(text) - 3, 4) if struct.unpack_from(">I", text, o)[0] == h)
        print("  0x%08X  uses %4d  in .text %4d" % (h, n, occ))
    print("  distinct (handler, data) pairs: %d" % len(hist))

    print("\nzero runs in .text >= %d bytes:" % min_zero)
    o, total = 0, 0
    while o < len(text):
        if text[o:o + 4] == b"\0\0\0\0":
            s = o
            while o < len(text) and text[o:o + 4] == b"\0\0\0\0":
                o += 4
            if o - s >= min_zero:
                total += 1
                print("  0x%08X-0x%08X  %d bytes" % (base + tva + s, base + tva + o, o - s))
        else:
            o += 4
    print("  %d runs" % total)

    def owner(va):
        lo, hi = 0, len(funcs) - 1
        best = None
        while lo <= hi:
            m = (lo + hi) // 2
            if funcs[m][0] <= va:
                best, lo = funcs[m], m + 1
            else:
                hi = m - 1
        return best if best and va < best[0] + best[1] else None

    STFD = lambda frt, d: (54 << 26) | (frt << 21) | (3 << 16) | d
    LFD = lambda frt, d: (50 << 26) | (frt << 21) | (3 << 16) | d
    for name, op in (("setjmp", STFD), ("longjmp", LFD)):
        a, b = op(14, 0), op(15, 8)
        print("\n%s candidates (%s f14,0(r3); %s f15,8(r3)):" % (name, "stfd" if op is STFD else "lfd",
                                                               "stfd" if op is STFD else "lfd"))
        for off in range(0, len(text) - 7, 4):
            if struct.unpack_from(">II", text, off) == (a, b):
                va = base + tva + off
                f = owner(va)
                print("  0x%08X in function %s" % (va, "0x%08X (len 0x%X)" % f[:2] if f else "?"))


if __name__ == "__main__":
    main()
