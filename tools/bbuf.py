"""Read a back-buffer capture written by DownpourRecomp.exe --capture-output (format in
runtime/gpu/rhi.h, Rhi::Device::CaptureNextPresent) and report what the display receives.

    py -I tools/bbuf.py CAPTURE.bbuf [OUT_PREFIX]

Prints the luminance statistics in nits (HDR10 captures are decoded from ST.2084 / Rec.2020;
SDR captures are reported in code values). With OUT_PREFIX also writes:
  OUT_PREFIX-view.png   the picture (SDR: as presented; HDR10: scaled so the display's peak is PNG white, sRGB)
  OUT_PREFIX-zones.png  false colour: grey below paper white, green paper white..80% of peak,
                        yellow 80..98% of peak, red at the peak (clipped on this display),
                        magenta above the peak (signal the display cannot show)
Pure standard library (no PIL).
"""
import struct
import sys
import zlib

M1, M2, C1, C2, C3 = 0.1593017578125, 78.84375, 0.8359375, 18.8515625, 18.6875
# Rec.2020 -> Rec.709 (inverse of the present shader's to2020 matrix).
TO709 = ((1.6604910, -0.5876411, -0.0728499),
         (-0.1245505, 1.1328999, -0.0083494),
         (-0.0181508, -0.1005789, 1.1187297))


def pq_to_nits(e):
    p = e ** (1.0 / M2)
    return 10000.0 * (max(p - C1, 0.0) / (C2 - C3 * p)) ** (1.0 / M1)


def write_png(path, width, height, rows):
    raw = b''.join(b'\x00' + bytes(r) for r in rows)
    def chunk(kind, data):
        c = kind + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 6)))
        f.write(chunk(b'IEND', b''))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    data = open(sys.argv[1], 'rb').read()
    magic, width, height, fmt, hdr = struct.unpack_from('<5I', data, 0)
    paper, peak = struct.unpack_from('<2f', data, 20)
    if magic != 0x46554242:
        print('not a back-buffer capture')
        return 1
    px = memoryview(data)[28:].cast('I')
    print(f'{width}x{height}, DXGI format {fmt}, {"HDR10" if hdr else "SDR"}, paper white {paper:.0f}, peak {peak:.0f}')
    out = sys.argv[2] if len(sys.argv) > 2 else None
    if not hdr:
        print('SDR capture: no luminance analysis')
        if out:
            raw = bytes(data[28:28 + 4 * width * height])
            r, b = (2, 0) if fmt == 87 else (0, 2)  # DXGI 87 = B8G8R8A8, 28 = R8G8B8A8
            rgb = bytearray(3 * width * height)
            rgb[0::3], rgb[1::3], rgb[2::3] = raw[r::4], raw[1::4], raw[b::4]
            write_png(out + '-view.png', width, height, [rgb[3 * width * y:3 * width * (y + 1)] for y in range(height)])
            print(f'wrote {out}-view.png')
        return 0
    lut = [pq_to_nits(i / 1023.0) for i in range(1024)]
    lum = []
    view_rows, zone_rows = [], []
    max_channel = 0.0
    negative = 0
    for y in range(height):
        vr, zr = bytearray(), bytearray()
        for x in range(width):
            v = px[y * width + x]
            r2, g2, b2 = lut[v & 1023], lut[(v >> 10) & 1023], lut[(v >> 20) & 1023]
            max_channel = max(max_channel, r2, g2, b2)
            Y = 0.2627 * r2 + 0.6780 * g2 + 0.0593 * b2  # Rec.2020 luminance
            lum.append(Y)
            if out:
                rgb = [m[0] * r2 + m[1] * g2 + m[2] * b2 for m in TO709]
                if min(rgb) < -0.5:
                    negative += 1
                vr += bytes(int(255.0 * min(max(c / peak, 0.0), 1.0) ** (1 / 2.2) + 0.5) for c in rgb)
                if Y < paper:
                    g = int(200.0 * (Y / paper) ** (1 / 2.2))
                    zr += bytes((g, g, g))
                elif Y < 0.8 * peak:
                    zr += b'\x00\xc0\x00'
                elif Y < 0.98 * peak:
                    zr += b'\xff\xff\x00'
                elif Y <= 1.02 * peak:
                    zr += b'\xff\x00\x00'
                else:
                    zr += b'\xff\x00\xff'
        view_rows.append(vr)
        zone_rows.append(zr)
    n = len(lum)
    s = sorted(lum)
    def pct(f):
        return s[min(n - 1, int(f * n))]
    above = lambda t: 100.0 * sum(1 for v in lum if v > t) / n
    print(f'luminance nits: mean {sum(lum) / n:.1f}, median {pct(0.5):.1f}, 99th {pct(0.99):.1f}, '
          f'99.9th {pct(0.999):.1f}, max {s[-1]:.1f}; brightest channel {max_channel:.1f}')
    print(f'pixels above paper white {above(paper):.2f}%, above 80% of peak {above(0.8 * peak):.3f}%, '
          f'at/above peak {above(0.98 * peak):.3f}%, above peak+2% {above(1.02 * peak):.3f}%')
    if out:
        write_png(out + '-view.png', width, height, view_rows)
        write_png(out + '-zones.png', width, height, zone_rows)
        print(f'wrote {out}-view.png and {out}-zones.png ({negative} pixels outside Rec.709)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
