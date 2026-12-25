"""List code that builds a guest address with lis/addi (or lis/ori, lis + load/store offset).

Usage: python -I xref_addr.py <recomp/generated> <hex address> [more addresses...]

Scans the recompiled sources' instruction comments: for each function, a `lis rX,HI` followed
(within 12 instructions) by an `addi/ori/lwz/lfs/stw.. rY,rX,LO` whose HI:LO is the address.
Prints function and line. A pure text scan of the comments, so it misses addresses built any
other way (e.g. loaded from a table).
"""
import glob
import os
import re
import sys


def main():
    gen = sys.argv[1]
    targets = {int(a, 16) for a in sys.argv[2:]}
    lis_re = re.compile(r"^\t// lis (r\d+),(-?\d+)$")
    use_re = re.compile(r"^\t// (\w+\.?) (r\d+|f\d+),(r\d+),(-?\d+)$")
    mem_re = re.compile(r"^\t// (\w+) (r\d+|f\d+),(-?\d+)\((r\d+)\)$")
    for path in sorted(glob.glob(os.path.join(gen, "ppc_recomp.*.cpp"))):
        fn, recent = None, []
        for ln, line in enumerate(open(path), 1):
            if line.startswith("PPC_FUNC_IMPL("):
                fn, recent = line[len("PPC_FUNC_IMPL(__imp__"):].split(")")[0], []
                continue
            if not line.startswith("\t// "):
                continue
            m = lis_re.match(line)
            if m:
                recent.append((m.group(1), (int(m.group(2)) & 0xFFFF) << 16, 12))
                continue
            reg, lo = None, None
            m = use_re.match(line)
            if m and m.group(1) in ("addi", "ori"):
                reg, lo = m.group(3), int(m.group(4))
                if m.group(1) == "ori":
                    lo &= 0xFFFF
            m = mem_re.match(line)
            if m:
                reg, lo = m.group(4), int(m.group(3))
            if reg is not None:
                for r, hi, _ in recent:
                    if r == reg and ((hi + lo) & 0xFFFFFFFF) in targets:
                        print("%08X %s %s:%d %s" % ((hi + lo) & 0xFFFFFFFF, fn, os.path.basename(path), ln,
                                                    line.strip()[3:]))
            recent = [(r, hi, n - 1) for r, hi, n in recent if n > 1]


if __name__ == "__main__":
    main()
