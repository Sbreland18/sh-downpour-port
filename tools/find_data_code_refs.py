"""Audit: code addresses stored as data that are NOT function starts.

A vtable slot, callback table or thunk pointer must land on a recompiled function start, or
an indirect call through it traps at run time (exit code 3). This lists every aligned 32-bit
word in the non-code sections (.rdata, .data, ...; .pdata and .reloc excluded) whose value points into an
executable section, is 4-aligned, and is neither a function start in ppc_func_mapping.cpp nor a
switch label in switch_tables.toml.

Usage: python -I tools/find_data_code_refs.py <default_unpacked.xex> <recomp/generated> <switch_tables.toml>

Each hit shows the containing function (start, size) so real entry points absorbed into another
function (e.g. this-adjust thunks reached only through vtables) stand out. Read-only.
"""
import bisect
import collections
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from find_helpers import load, pe_sections  # noqa: E402


def main():
    xex, gen, tables = sys.argv[1:4]
    _, _, img, base = load(xex)
    secs = pe_sections(img)
    code = [(base + va, base + va + vs) for nm, va, vs, ch in secs if ch & 0x20000000]
    data = [(nm, va, vs) for nm, va, vs, ch in secs if not ch & 0x20000000 and nm not in (".pdata", ".reloc")]  # .reloc words are not pointers

    mapping = open(os.path.join(gen, "ppc_func_mapping.cpp")).read()
    starts = sorted(int(a, 16) for a in re.findall(r"\{ (0x[0-9A-Fa-f]+), sub_", mapping))
    start_set = set(starts)
    labels = set(int(a, 16) for a in re.findall(r"0x[0-9A-Fa-f]{8}", open(tables).read()))

    def owner(a):
        i = bisect.bisect_right(starts, a) - 1
        return starts[i] if i >= 0 else None

    hits = collections.defaultdict(list)
    for nm, va, vs in data:
        for off in range(0, min(vs, len(img) - va) - 3, 4):  # virtual size can pass the image
            v = struct.unpack_from(">I", img, va + off)[0]
            if v & 3 or v in start_set or v in labels:
                continue
            if any(lo <= v < hi for lo, hi in code):
                hits[v].append((nm, base + va + off))

    print("code addresses in data that are not function starts or switch labels: %d distinct" % len(hits))
    for v in sorted(hits):
        refs = hits[v]
        o = owner(v)
        word = struct.unpack_from(">I", img, v - base)[0]
        print("  0x%08X  (inside sub_%08X +0x%X, insn %08X)  %d ref(s): %s" % (
            v, o or 0, v - (o or v), word, len(refs),
            ", ".join("%s:0x%08X" % r for r in refs[:4]) + (" ..." if len(refs) > 4 else "")))


if __name__ == "__main__":
    main()
