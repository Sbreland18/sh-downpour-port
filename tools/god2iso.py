"""GOD -> raw GDF ISO converter.

Python port of the conversion algorithm in God2Iso v1.0.5
(https://github.com/raburton/god2iso, Form1.cs, CC BY-SA 4.0, Richard Burton).

Differences from God2Iso: no fake XSF/video-partition header is prepended, so the
output is the bare game partition (GDF volume descriptor at 0x10000), which
extract-xiso reads directly.

Usage: python -I god2iso.py <god header file> <output.iso>
"""
import os
import struct
import sys
from collections import deque

BLOCK = 0x1000
GROUP = 0xCC000  # 204 data blocks between hash blocks
SECTOR = 2048


def convert(header_path, out_path):
    data_dir = header_path + ".data"
    parts = []
    n = 0
    while True:
        p = os.path.join(data_dir, "Data%04d" % n)
        if not os.path.isfile(p):
            break
        parts.append(p)
        n += 1
    if not parts:
        sys.exit("no data files found in " + data_dir)

    with open(out_path, "wb") as iso:
        for i, p in enumerate(parts):
            with open(p, "rb") as d:
                d.seek(0x2000)  # master hash block + first sub-hash block
                while True:
                    buf = d.read(GROUP)
                    iso.write(buf)
                    if len(buf) < GROUP:
                        break
                    if len(d.read(BLOCK)) < BLOCK:  # skip next hash block
                        break
            print("  %s done (%d/%d)" % (os.path.basename(p), i + 1, len(parts)), flush=True)

    fix_sector_offsets(out_path, header_path)


def fix_sector_offsets(iso_path, header_path):
    hdr = open(header_path, "rb").read()
    if (hdr[0x391] & 0x40) != 0x40:
        print("sector offset fix: not needed (flag clear)")
        return
    offset = struct.unpack_from("<i", hdr, 0x395)[0]
    if offset == 0:
        print("sector offset fix: not needed (offset 0)")
        return
    offset = offset * 2 - 34
    print("sector offset fix: applying offset %d sectors" % offset)

    with open(iso_path, "r+b") as iso:
        def r32():
            return struct.unpack("<i", iso.read(4))[0]

        def fix_at(pos, sector):
            iso.seek(pos)
            iso.write(struct.pack("<i", sector - offset))

        dirs = deque()
        iso.seek(0x10014)
        sector = r32()
        if sector > 0:
            fix_at(0x10014, sector)
            iso.seek(0x10018)
            dirs.append((sector - offset, r32()))

        while dirs:
            sec, length = dirs.popleft()
            start, end = sec * SECTOR, sec * SECTOR + length
            pos = start
            while pos + 4 < end:
                if (pos + 4) // SECTOR > pos // SECTOR:
                    pos += SECTOR - (pos % SECTOR)
                iso.seek(pos)
                subtrees = iso.read(4)
                if subtrees == b"\xff\xff\xff\xff":
                    if end - (pos + 4) > SECTOR:
                        pos = pos + 4 + SECTOR - ((pos + 4) % SECTOR)
                        continue
                    break
                spos = pos + 4
                s = r32()
                if s > 0:
                    fix_at(spos, s)
                    s -= offset
                iso.seek(spos + 4)
                size = r32()
                attr = iso.read(1)[0]
                if attr & 0x10:
                    dirs.append((s, size))
                nlen = iso.read(1)[0]
                pos = spos + 10 + nlen
                if (14 + nlen) % 4:
                    pos += 4 - ((14 + nlen) % 4)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    convert(sys.argv[1], sys.argv[2])
    with open(sys.argv[2], "rb") as f:
        f.seek(0x10000)
        magic = f.read(20)
    print("GDF magic at 0x10000:", magic)
