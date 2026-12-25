"""Compare the native package reader (native/package) with tools/upk.py on the title's own packages.

    python -I tools/check_packages.py <NativePackageList> <folder with .xxx files> [--limit MB]

Both unpack each package and make digests of its bytes and of all names, classes, paths, sizes and offsets.
upk.py's decoder is slow, so --limit skips packages above that many MB on disk (default 1; 0 for none).
"""
import argparse
import concurrent.futures
import os
import pathlib
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import upk


def digest(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = (h ^ b) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return "%016x" % h


def describe(path):
    p = upk.Package(path)
    text = bytearray()

    def add(s):
        text.extend(s.encode("utf-16-be") + b"\0")

    for n in p.names:
        add(n)
    for i in range(len(p.imports)):
        add(p.path(-i - 1))
    for i, e in enumerate(p.exports):
        add(p.cls(e))
        add(p.path(i + 1))
        text += struct.pack(">II", e[5], e[6])
    return "%s %d %d %d %d %d %s %s" % (os.path.basename(path), p.version, len(p.names), len(p.imports), len(p.exports), len(p.d),
                                        digest(p.d), digest(text))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("tool")
    ap.add_argument("folder")
    ap.add_argument("--limit", type=float, default=1)
    a = ap.parse_args()
    files = [p for p in sorted(pathlib.Path(a.folder).rglob("*.xxx")) if not a.limit or p.stat().st_size <= a.limit * 1048576]
    tool, native = str(pathlib.Path(a.tool).resolve()), {}
    for i in range(0, len(files), 50):  # Windows limits the length of a command line
        out = subprocess.run([tool, *map(str, files[i:i + 50])], capture_output=True, text=True).stdout
        native.update((line.split()[0], line) for line in out.splitlines())
    different = 0
    with concurrent.futures.ProcessPoolExecutor(max_workers=max(1, (os.cpu_count() or 2) // 2)) as pool:
        for path, line in zip(files, pool.map(describe, map(str, files), chunksize=4)):
            if native.get(path.name) != line:
                different += 1
                print("DIFFERENT\n  native %s\n  upk.py %s" % (native.get(path.name), line))
    print("%d packages compared, %d different" % (len(files), different))
    return 1 if different or not files else 0


if __name__ == "__main__":
    sys.exit(main())
