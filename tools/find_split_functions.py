"""Find functions that XenonRecomp cut short: code that belongs to a function but was given to
a "function" of its own after it (as happened to the CRT memset at 0x825CD5A0).

Usage: python -I find_split_functions.py <default_unpacked.xex> <recomp/<game>/generated> [switch_tables.toml] [config.toml]

config.toml defaults to the one next to switch_tables.toml (tools/<game>/config.toml).

For each pair of neighbouring functions F, G in ppc_func_mapping.cpp (F ends where G starts),
G is reported as a split-off tail of F when G is not a real entry point (not a .pdata start,
not the target of any `bl` and not a config/helper start you list) and F reaches it:
  - fallthrough: F's last instruction can continue to the next one (any non-branch, a call,
    a conditional branch, or a conditional return such as bdzlr / beqlr), or
  - branch: a b/bc inside F (or a switch-table label of F) targets an address in G.
Either way the code in G then runs as part of F on the console, but the recompiled F stops
(returns) where G starts. The kind of F's last instruction is printed, so the cause can be
grouped (e.g. counter-conditional returns: bdzlr / bdnzlr).

Not reported: pairs already fixed by a `functions` entry in tools/<game>/config.toml (F given a size
that reaches past G's start), and functions that are data (their recompiled body is `.long` words). Reported apart,
for review: F ending in a call (`bl`), which is usually a call that never returns (an assert)
followed by an unrelated leaf function reached only through a pointer.
"""
import glob
import os
import bisect
import re
import struct
import sys

sys.path.insert(0, __import__("os").path.dirname(__file__))
import find_helpers as fh
from switch_report import load_pdata


def classify(w, a):
    """Return (kind, can_fall_through, branch_target_or_None)."""
    op = w >> 26
    if w == 0:
        return "zero", False, None
    if op == 18:  # b / bl
        li = w & 0x03FFFFFC
        if li & 0x02000000:
            li -= 0x04000000
        t = (li if w & 2 else a + li) & 0xFFFFFFFF
        if w & 1:
            return "bl", True, None
        return "b", False, t
    if op == 16:  # bc / bcl
        bd = w & 0xFFFC
        if bd & 0x8000:
            bd -= 0x10000
        t = (bd if w & 2 else a + bd) & 0xFFFFFFFF
        bo = (w >> 21) & 31
        always = (bo & 0x14) == 0x14
        if w & 1:
            return "bcl", True, None
        return ("bc-always" if always else "bc"), not always, t
    if op == 19 and ((w >> 1) & 0x3FF) in (16, 528):  # bclr / bcctr
        bo = (w >> 21) & 31
        name = "lr" if ((w >> 1) & 0x3FF) == 16 else "ctr"
        always = (bo & 0x14) == 0x14
        if w & 1:
            return "b%sl" % name, True, None
        if always:
            return "b" + name, False, None
        kind = "cond-b%s" % name
        if not (bo & 0x04):
            kind = "ctr-cond-b%s" % name  # bdzlr / bdnzlr ... (decrements CTR)
        return kind, True, None
    return "other", True, None


def main():
    xex, gen = sys.argv[1:3]
    mapping = os.path.join(gen, "ppc_func_mapping.cpp")
    toml_path = sys.argv[3] if len(sys.argv) > 3 else None
    d, hdrs, img, base = fh.load(xex)
    text = [s for s in fh.pe_sections(img) if s[3] & 0x20000000]  # executable sections

    def word(a):
        o = a - base
        return struct.unpack_from(">I", img, o)[0] if 0 <= o <= len(img) - 4 else None

    funcs = sorted({int(m, 16) for m in re.findall(r"\{ (0x[0-9A-F]+), sub_", open(mapping).read())})
    pdata = load_pdata(img, base)
    entries = set(pdata)
    # every bl target in the executable sections
    for name, va, vsize, ch in text:
        for a in range(base + va, base + va + vsize - 3, 4):
            w = word(a)
            if w is not None and (w >> 26) == 18 and (w & 1):
                li = w & 0x03FFFFFC
                if li & 0x02000000:
                    li -= 0x04000000
                entries.add(((li if w & 2 else a + li)) & 0xFFFFFFFF)

    labels = {}  # bctr address -> labels
    if toml_path:
        cur = None
        for line in open(toml_path):
            m = re.match(r"\s*base\s*=\s*(0x[0-9A-Fa-f]+)", line)
            if m:
                cur = int(m.group(1), 16)
                labels[cur] = []
            elif cur is not None:
                labels[cur] += [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", line)]
    sw_bases = sorted(labels)

    sized = {}  # config.toml functions entries: start -> end
    if len(sys.argv) > 4:
        cfg = sys.argv[4]
    elif toml_path:
        cfg = os.path.join(os.path.dirname(os.path.abspath(toml_path)), "config.toml")
    else:
        sys.exit("find_split_functions: pass switch_tables.toml (or config.toml as the 4th argument) so "
                 "the title's own config.toml is used")
    for m in re.finditer(r"address\s*=\s*(0x[0-9A-Fa-f]+)\s*,\s*size\s*=\s*(0x[0-9A-Fa-f]+)", open(cfg).read()):
        sized[int(m.group(1), 16)] = int(m.group(1), 16) + int(m.group(2), 16)

    data_funcs = set()
    for path in glob.glob(os.path.join(gen, "ppc_recomp.*.cpp")):
        for m in re.finditer(r"PPC_FUNC_IMPL\(__imp__sub_([0-9A-F]+)\) \{\n\tPPC_FUNC_PROLOGUE\(\);\n\t// \.long",
                             open(path).read()):
            data_funcs.add(int(m.group(1), 16))

    text_end = max(base + va + vsize for _, va, vsize, _ in text)
    found = []
    for i in range(len(funcs) - 1):
        f, g = funcs[i], funcs[i + 1]
        if g in entries or f in data_funcs or g in data_funcs or sized.get(f, 0) > g:
            continue
        h = funcs[i + 2] if i + 2 < len(funcs) else text_end
        last = word(g - 4)
        if last is None:
            continue
        kind, falls, _ = classify(last, g - 4)
        # A this-adjust thunk: one instruction, then `b` to the function right after it. XenonAnalyse
        # gives it 8 bytes on purpose, and the recompiled branch is a tail call to that function.
        if g - f == 8 and last == 0x48000004:
            continue
        why = []
        if falls:
            why.append("fallthrough")
        targets = []
        for a in range(f, g, 4):
            k, _, t = classify(word(a), a)
            if t is not None and g <= t < h:
                targets.append(a)
        sw = [b for b in sw_bases[max(0, bisect.bisect_left(sw_bases, f)):bisect.bisect_left(sw_bases, g)]
              if any(g <= l < h for l in labels[b])]
        if targets:
            why.append("branch from %s" % ",".join("%08X" % a for a in targets[:4]))
        if sw:
            why.append("switch label")
        if why:
            found.append((f, g, kind, "; ".join(why)))

    review = [x for x in found if x[2] == "bl" and x[3] == "fallthrough"]
    split = [x for x in found if x not in review]
    by_kind = {}
    for f, g, kind, why in split:
        by_kind[kind] = by_kind.get(kind, 0) + 1
        print("sub_%08X cut at %08X (last: %-14s) %s" % (f, g, kind, why))
    for f, g, kind, why in review:
        print("review: sub_%08X ends in a call at %08X; sub_%08X follows" % (f, g - 4, g))
    print("%d split functions (by kind of F's last instruction: %s), %d to review"
          % (len(split), by_kind, len(review)))


if __name__ == "__main__":
    main()
