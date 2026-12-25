"""Print the recompiled code around a guest address (comments = original PPC instructions).

Usage: python -I show_code.py <recomp/generated> <hex guest address> [lines before] [lines after]

Finds the function containing the address (ppc_func_mapping.cpp), then prints the PPC
instruction comments of that function from just before the instruction that set
ctx.lr = address (or the loc_ label for the address) onward.
"""
import bisect
import glob
import os
import re
import sys


def main():
    gen, addr_s = sys.argv[1:3]
    before = int(sys.argv[3]) if len(sys.argv) > 3 else 30
    after = int(sys.argv[4]) if len(sys.argv) > 4 else 30
    addr = int(addr_s, 16)
    funcs = sorted(int(m, 16) for m in re.findall(r"\{ (0x[0-9A-F]+), sub_", open(os.path.join(gen, "ppc_func_mapping.cpp")).read()))
    fn = funcs[bisect.bisect_right(funcs, addr) - 1]
    name = "__imp__sub_%08X" % fn
    for path in sorted(glob.glob(os.path.join(gen, "ppc_recomp.*.cpp"))):
        text = open(path).read()
        start = text.find("PPC_FUNC_IMPL(%s)" % name)
        if start < 0:
            continue
        end = text.find("PPC_FUNC_IMPL(", start + 10)
        body = text[start:end if end > 0 else len(text)].splitlines()
        hit = None
        for i, line in enumerate(body):
            if ("ctx.lr = 0x%08X;" % addr) in line or line.startswith("loc_%08X:" % addr):
                hit = i
                break
        lines = [l for l in body if l.strip().startswith("//") or l.startswith("loc_") or l.startswith("PPC_FUNC_IMPL")]
        print("%s (%s)" % (name, os.path.basename(path)))
        if hit is None:
            print("\n".join(lines[:before + after]))
            return
        # map hit to the comment list index
        comments_before = sum(1 for l in body[:hit] if l.strip().startswith("//") or l.startswith("loc_"))
        lo = max(0, comments_before - before)
        for j, l in enumerate(lines[lo:comments_before + after]):
            mark = ">>" if lo + j == comments_before else "  "
            print(mark, l.strip())
        return
    print("function %s not found" % name)


if __name__ == "__main__":
    main()
