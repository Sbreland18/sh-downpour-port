"""Extract an Xbox 360 GDF (XDVDFS) partition image, like extract-xiso -x.

Usage: python -I gdf_extract.py <image.iso> <out dir>
The image must be a bare game partition (volume descriptor at 0x10000),
as written by god2iso.py.
"""
import os
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"


def main(iso_path, out_dir):
    f = open(iso_path, "rb")
    f.seek(0x10000)
    vd = f.read(0x20)
    if vd[:20] != MAGIC:
        sys.exit("no GDF volume descriptor at 0x10000")
    root_sec, root_size = struct.unpack_from("<II", vd, 20)
    out_root = os.path.abspath(out_dir)
    os.makedirs(out_root, exist_ok=True)
    count = [0, 0]

    def safe_join(parent, name):
        if name in ("", ".", "..") or "/" in name or "\\" in name or ":" in name:
            raise ValueError("unsafe name %r" % name)
        p = os.path.abspath(os.path.join(parent, name))
        if not p.startswith(out_root):
            raise ValueError("path escapes output dir: %r" % name)
        return p

    def walk_dir(sec, size, dest):
        if size == 0:
            return
        f.seek(sec * SECTOR)
        table = f.read(size)
        stack = [0]
        seen = set()
        while stack:
            off = stack.pop()
            if off in seen or off + 14 > len(table):
                continue
            seen.add(off)
            left, right, esec, esize, attr, nlen = struct.unpack_from("<HHIIBB", table, off)
            if left == 0xFFFF and right == 0xFFFF and esec == 0xFFFFFFFF:
                continue
            name = table[off + 14: off + 14 + nlen].decode("latin-1")
            if left:
                stack.append(left * 4)
            if right:
                stack.append(right * 4)
            path = safe_join(dest, name)
            if attr & 0x10:
                os.makedirs(path, exist_ok=True)
                count[1] += 1
                walk_dir(esec, esize, path)
            else:
                with open(path, "wb") as o:
                    f.seek(esec * SECTOR)
                    remaining = esize
                    while remaining:
                        chunk = f.read(min(remaining, 8 << 20))
                        if not chunk:
                            raise IOError("short read in " + path)
                        o.write(chunk)
                        remaining -= len(chunk)
                count[0] += 1

    walk_dir(root_sec, root_size, out_root)
    print("extracted %d files, %d directories" % tuple(count))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
