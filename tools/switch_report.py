"""Classify XenonRecomp "switch case jumps outside function" errors.

Usage: python -I switch_report.py <default_unpacked.xex> <xenonrecomp_run.log> <ppc_func_mapping.cpp> <switch_tables.toml> [--json out.json]

For each failing switch (keyed by its bctr address) it reports:
  - the recompiled function that contains the bctr (from ppc_func_mapping.cpp)
  - whether that start is a .pdata function, and the .pdata length
  - the lowest/highest switch label, and the next mapped function start(s) the labels cross
  - the first .pdata function start after the bctr (a hard upper bound for the real function)
"""
import bisect
import json
import re
import struct
import sys

sys.path.insert(0, __import__("os").path.dirname(__file__))
import find_helpers as fh


def load_pdata(img, base):
    p = [s for s in fh.pe_sections(img) if s[0] == ".pdata"][0]
    out = {}
    for off in range(p[1], p[1] + p[2] - 7, 8):
        b, info = struct.unpack_from(">II", img, off)
        if b:
            out[b] = ((info >> 8) & 0x3FFFFF) * 4
    return out


def load_switches(path):
    sw, cur, in_labels = {}, None, False
    for line in open(path):
        line = line.strip()
        if line == "[[switch]]":
            cur = {"labels": []}
        elif line.startswith("base ="):
            cur["base"] = int(line.split("=")[1], 0)
            sw[cur["base"]] = cur
        elif line.startswith("r ="):
            cur["r"] = int(line.split("=")[1])
        elif line.startswith("default ="):
            cur["default"] = int(line.split("=")[1], 0)
        elif line.startswith("labels"):
            in_labels = True
        elif in_labels:
            if line.startswith("]"):
                in_labels = False
            elif line:
                cur["labels"].append(int(line.rstrip(","), 0))
    return sw


def main():
    xex, log, mapping, tables = sys.argv[1:5]
    d, hdrs, img, base = fh.load(xex)
    pdata = load_pdata(img, base)
    pstarts = sorted(pdata)
    starts = sorted({int(m.group(1), 16) for m in re.finditer(r"\{ 0x([0-9A-F]+), sub_", open(mapping).read()) if m.group(1) != "0"})
    sw = load_switches(tables)
    sw_bases = sorted(sw)
    errs = {}
    for m in re.finditer(r"Switch case at ([0-9A-F]+) is trying to jump outside function: ([0-9A-F]+)", open(log).read()):
        errs.setdefault(int(m.group(1), 16), set()).add(int(m.group(2), 16))

    rows = []
    for bctr in sorted(errs):
        fi = bisect.bisect_right(starts, bctr) - 1
        fstart = starts[fi]
        fnext = starts[fi + 1] if fi + 1 < len(starts) else None
        pi = bisect.bisect_right(pstarts, bctr) - 1
        pd_start = pstarts[pi] if pi >= 0 else None
        pd_in = pd_start is not None and bctr < pd_start + pdata[pd_start]
        pd_next = pstarts[pi + 1] if pi + 1 < len(pstarts) else None
        # XenonRecomp keys a table by the address where the switch sequence starts
        # (a few instructions before the bctr), then applies it at the next bctr.
        tb = [b for b in sw_bases if b <= bctr]
        t = sw[tb[-1]] if tb else {}
        labels = t.get("labels", [])
        bad = sorted(errs[bctr])
        crossed = [s for s in starts if fstart < s <= max(labels + [bctr])]
        rows.append({
            "bctr": bctr, "func": fstart, "func_next": fnext,
            "in_pdata_func": pd_in, "pdata_start": pd_start if pd_in else None,
            "pdata_len": pdata[pd_start] if pd_in else None, "pdata_next": pd_next,
            "n_labels": len(labels), "n_bad": len(bad),
            "lo": min(labels) if labels else None, "hi": max(labels) if labels else None,
            "default": t.get("default"),
            "below_func": sum(1 for l in bad if l < fstart),
            "crossed_starts": len(crossed),
            "labels_before_pdata_next": all(l < pd_next for l in labels) if pd_next and labels else None,
        })

    if "--json" in sys.argv:
        json.dump(rows, open(sys.argv[sys.argv.index("--json") + 1], "w"), indent=1)

    print("failing switches: %d, bad labels: %d" % (len(rows), sum(r["n_bad"] for r in rows)))
    print("  inside a .pdata function:     %d" % sum(1 for r in rows if r["in_pdata_func"]))
    print("  not covered by .pdata:        %d" % sum(1 for r in rows if not r["in_pdata_func"]))
    print("  with labels below func start: %d" % sum(1 for r in rows if r["below_func"]))
    print("  all labels before next .pdata start: %d" % sum(1 for r in rows if r["labels_before_pdata_next"]))
    print()
    print("bctr       func       pdata?  pdata_len  labels  bad  lo..hi                 crossed  next_pdata")
    for r in rows:
        print("%08X  %08X  %-6s  %-9s  %6d  %4d  %08X..%08X  %7d  %s" % (
            r["bctr"], r["func"], "yes" if r["in_pdata_func"] else "no",
            hex(r["pdata_len"]) if r["pdata_len"] else "-", r["n_labels"], r["n_bad"],
            r["lo"] or 0, r["hi"] or 0, r["crossed_starts"],
            "%08X" % r["pdata_next"] if r["pdata_next"] else "-"))


if __name__ == "__main__":
    main()
