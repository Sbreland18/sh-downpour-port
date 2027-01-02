"""Decrypt and decompress an Xbox 360 XEX2 executable, cross-platform (CLAUDE.md §10).

Usage: python -I xex_unpack.py IN.xex OUT.xex [--image IMAGE.bin] [--xextool]
                                     [--resource NAME FILE]
       python -I xex_unpack.py --check IN.xex SHA256 [--xextool]
                                                       (exit 0 if the output has that SHA-256,
                                                        1 if not, 77 if IN.xex is missing)
       python -I xex_unpack.py --self-test              (AES against FIPS-197's vectors)

Writes OUT.xex the way `XexTool -e u -c u` does: the same file, with the PE data decrypted and
decompressed ("retail unencrypted uncompressed"), so the port's tools and the launcher can work
on Linux and the Steam Deck without the Windows-only XexTool. With --image it also writes the
loaded image (the PE as the console maps it: image_size bytes from the load address),
and with --resource one of the executable's resources: that named after the title ID (4B4E0823) has
the names and icons of the achievements, which the native program reads (--achievement-data).

Supported: encryption none or normal (AES-128-CBC with the retail or devkit key), compression
none, basic (data blocks and zero runs) or normal (LZX: the SHA-1-chained compressed blocks'
chunks decoded as one LZX stream with the header's window size, tools/lzx.py, as XenonRecomp's
XenonUtils/xex.cpp and Xenia read it). An LZX image is written uncompressed (compression 0, the
PE data is the image_size bytes of the loaded image), which XenonRecomp and the runtime's loader
both read; Big Bumpin' and Sneak King are LZX, Pocketbike Racer basic (docs/phase0.md).

The layout XexTool writes, matched byte for byte (checked against default_unpacked.xex):
  - the optional header table is followed by 0x80 zero bytes, so the security info and the
    optional headers' data right after it move 0x80 bytes later; the 0x80 bytes come out of the
    zero gap after that data (data past the gap, such as the import libraries, stays), so the
    header keeps its size;
  - the RSA signature is zeroed; the file format info says encryption 0 and its compression;
  - the security info's header digest is computed again over the changed header.
With --xextool the output is XexTool's own file, byte for byte (checked on all five executables
of the three discs, docs/phase6-groundwork.md):
  - an LZX image is written with basic compression, not as the whole image: its 32 KiB pages
    that are all zero become zero runs, and a run at the image's end is left out; the file
    format info grows or shrinks to its block list, and the header data after it moves with it
    (into the zero gap after that data, or leaving zeros there);
  - each import library's byte at +0x24 (the high byte of its name index) is zeroed, and the
    import digests are computed again: each library's SHA-1 (from its +4) is in the library
    before it, the first's in the security info (+0x12C).
Without it, an LZX image is written uncompressed, which docs/phase0.md's default_unpacked.xex
hashes record and the build reads.
Needs only the Python standard library (AES is implemented here). Keys: Xenia's xex_module.cc.
"""
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lzx  # noqa: E402  (tools/lzx.py)

RETAIL_KEY = bytes.fromhex("20B185A59D28FDC340583FBB0896BF91")
DEVKIT_KEY = bytes(16)

# --- AES-128 decryption (FIPS-197), table driven -------------------------------------------

_SBOX = [0] * 256
_INV_SBOX = [0] * 256


def _init_sbox():
    p = q = 1
    _SBOX[0] = 0x63
    while True:
        # p *= 3, q /= 3 in GF(2^8)
        p = p ^ ((p << 1) & 0xFF) ^ (0x1B if p & 0x80 else 0)
        q ^= q << 1
        q ^= q << 2
        q ^= q << 4
        q &= 0xFF
        if q & 0x80:
            q ^= 0x09
        x = q ^ ((q << 1 | q >> 7) & 0xFF) ^ ((q << 2 | q >> 6) & 0xFF) ^ ((q << 3 | q >> 5) & 0xFF) ^ ((q << 4 | q >> 4) & 0xFF)
        _SBOX[p] = x ^ 0x63
        if p == 1:
            break
    for i, v in enumerate(_SBOX):
        _INV_SBOX[v] = i


def _mul(a, b):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a = ((a << 1) ^ 0x1B) & 0xFF if a & 0x80 else a << 1
        b >>= 1
    return r


_init_sbox()
# Inverse-round tables: Td0[x] = InvMixColumns column of InvSbox[x], rotated for Td1..3.
_TD = [[0] * 256 for _ in range(4)]
for _x in range(256):
    _s = _INV_SBOX[_x]
    _w = (_mul(_s, 14) << 24) | (_mul(_s, 9) << 16) | (_mul(_s, 13) << 8) | _mul(_s, 11)
    for _i in range(4):
        _TD[_i][_x] = ((_w >> (8 * _i)) | (_w << (32 - 8 * _i))) & 0xFFFFFFFF


def _expand_key(key):
    w = list(struct.unpack(">4I", key))
    rcon = 1
    for i in range(4, 44):
        t = w[i - 1]
        if i % 4 == 0:
            t = ((t << 8) | (t >> 24)) & 0xFFFFFFFF
            t = (_SBOX[t >> 24] << 24) | (_SBOX[(t >> 16) & 0xFF] << 16) | (_SBOX[(t >> 8) & 0xFF] << 8) | _SBOX[t & 0xFF]
            t ^= rcon << 24
            rcon = _mul(rcon, 2)
        w.append(w[i - 4] ^ t)
    return w


def _decrypt_schedule(key):
    """Round keys for the equivalent inverse cipher (InvMixColumns applied to rounds 1..9)."""
    w = _expand_key(key)
    rk = [w[4 * r:4 * r + 4] for r in range(11)][::-1]
    td0, td1, td2, td3 = _TD
    for r in range(1, 10):
        rk[r] = [td0[_SBOX[k >> 24]] ^ td1[_SBOX[(k >> 16) & 0xFF]] ^ td2[_SBOX[(k >> 8) & 0xFF]] ^ td3[_SBOX[k & 0xFF]]
                 for k in rk[r]]
    return rk


def aes128_cbc_decrypt(key, data, iv=bytes(16)):
    if len(data) % 16:
        raise ValueError("AES-CBC data is not a whole number of blocks")
    rk = _decrypt_schedule(key)
    td0, td1, td2, td3 = _TD
    inv = _INV_SBOX
    k0 = rk[0]
    rounds = rk[1:10]
    kl = rk[10]
    words = struct.unpack(">%dI" % (len(data) // 4), data)
    out = [0] * len(words)
    p0, p1, p2, p3 = struct.unpack(">4I", iv)
    for i in range(0, len(words), 4):
        c0, c1, c2, c3 = words[i], words[i + 1], words[i + 2], words[i + 3]
        s0, s1, s2, s3 = c0 ^ k0[0], c1 ^ k0[1], c2 ^ k0[2], c3 ^ k0[3]
        for k in rounds:
            t0 = td0[s0 >> 24] ^ td1[(s3 >> 16) & 0xFF] ^ td2[(s2 >> 8) & 0xFF] ^ td3[s1 & 0xFF] ^ k[0]
            t1 = td0[s1 >> 24] ^ td1[(s0 >> 16) & 0xFF] ^ td2[(s3 >> 8) & 0xFF] ^ td3[s2 & 0xFF] ^ k[1]
            t2 = td0[s2 >> 24] ^ td1[(s1 >> 16) & 0xFF] ^ td2[(s0 >> 8) & 0xFF] ^ td3[s3 & 0xFF] ^ k[2]
            t3 = td0[s3 >> 24] ^ td1[(s2 >> 16) & 0xFF] ^ td2[(s1 >> 8) & 0xFF] ^ td3[s0 & 0xFF] ^ k[3]
            s0, s1, s2, s3 = t0, t1, t2, t3
        out[i] = ((inv[s0 >> 24] << 24) | (inv[(s3 >> 16) & 0xFF] << 16) | (inv[(s2 >> 8) & 0xFF] << 8) | inv[s1 & 0xFF]) ^ kl[0] ^ p0
        out[i + 1] = ((inv[s1 >> 24] << 24) | (inv[(s0 >> 16) & 0xFF] << 16) | (inv[(s3 >> 8) & 0xFF] << 8) | inv[s2 & 0xFF]) ^ kl[1] ^ p1
        out[i + 2] = ((inv[s2 >> 24] << 24) | (inv[(s1 >> 16) & 0xFF] << 16) | (inv[(s0 >> 8) & 0xFF] << 8) | inv[s3 & 0xFF]) ^ kl[2] ^ p2
        out[i + 3] = ((inv[s3 >> 24] << 24) | (inv[(s2 >> 16) & 0xFF] << 16) | (inv[(s1 >> 8) & 0xFF] << 8) | inv[s0 & 0xFF]) ^ kl[3] ^ p3
        p0, p1, p2, p3 = c0, c1, c2, c3
    return struct.pack(">%dI" % len(out), *out)


def aes128_ecb_decrypt_block(key, block):
    return aes128_cbc_decrypt(key, block)


# --- XEX2 ------------------------------------------------------------------------------------

RESOURCE_INFO = 0x000002FF
FILE_FORMAT_INFO = 0x000003FF
IMAGE_BASE = 0x00010201
SEC_HEADER_DIGEST = 0x164   # security info: SHA-1 of the header (see header_digest)
SEC_AES_KEY = 0x150
SEC_SIGNATURE = 0x8
SEC_PAGE_COUNT = 0x180
SHIFT = 0x80


class XexError(Exception):
    pass


def be32(d, o):
    return struct.unpack_from(">I", d, o)[0]


def parse(d):
    if d[:4] != b"XEX2":
        raise XexError("not an XEX2 file (magic %r)" % d[:4])
    flags, pe_off, _, sec_off, count = struct.unpack_from(">5I", d, 4)
    headers = [struct.unpack_from(">II", d, 24 + 8 * i) for i in range(count)]
    return pe_off, sec_off, headers


def session_key(d, sec_off):
    """The image key: the security info's key decrypted with the retail key (devkit: zero key)."""
    enc = d[sec_off + SEC_AES_KEY:sec_off + SEC_AES_KEY + 16]
    return aes128_ecb_decrypt_block(RETAIL_KEY, enc)


def header_digest(h, sec_off):
    """SHA-1 the security info stores of the header: from the page descriptor count (security
    info + 0x17C) to the header's end, then the XEX header up to the security info's first 8
    bytes (its header and image sizes). Checked: it matches both the console's file and
    XexTool's output."""
    pe_off = be32(h, 8)
    s = hashlib.sha1()
    s.update(h[sec_off + 0x17C:pe_off])
    s.update(h[:sec_off + 8])
    return s.digest()


def unpack(d, xextool=False):
    pe_off, sec_off, headers = parse(d)
    opt = dict(headers)
    if FILE_FORMAT_INFO not in opt:
        raise XexError("no file format info header")
    ffi = opt[FILE_FORMAT_INFO]
    info_size, encryption, compression = struct.unpack_from(">IHH", d, ffi)
    data = d[pe_off:]
    if encryption == 1:
        n = len(data) - len(data) % 16
        data = aes128_cbc_decrypt(session_key(d, sec_off), data[:n]) + data[n:]
    elif encryption != 0:
        raise XexError("unknown encryption type %d" % encryption)
    if compression == 2:
        data = lzx_image(d, ffi, data, be32(d, sec_off + 4))
    elif compression not in (0, 1):
        raise XexError("unknown compression type %d" % compression)

    # The new header (XexTool's layout).
    count = len(headers)
    table_end = 24 + 8 * count
    if sec_off == table_end:
        # The security info and the optional headers' data that follow it with no gap move 0x80
        # bytes later; the zero gap after them gives up 0x80 bytes; data after the gap stays.
        blocks = []
        for key, value in headers:
            low = key & 0xFF
            if low in (0, 1):
                continue  # an inline value
            blocks.append((value, value + (be32(d, value) if low == 0xFF else 4 * low)))
        gap = sec_off + SEC_PAGE_COUNT + 4 + 24 * be32(d, sec_off + SEC_PAGE_COUNT)
        for start, end in sorted(blocks):
            if start <= gap + 16:  # contiguous (allowing alignment)
                gap = max(gap, end)
        if any(d[gap:gap + SHIFT]) or gap + SHIFT > pe_off:
            raise XexError("no 0x%X zero bytes after the header data at 0x%X" % (SHIFT, gap))
        h = bytearray(d[:table_end] + bytes(SHIFT) + d[table_end:gap] + d[gap + SHIFT:pe_off])
        shift = SHIFT
        for i, (key, value) in enumerate(headers):
            if key & 0xFF not in (0, 1) and value < gap:  # a pointer into the moved part
                struct.pack_into(">I", h, 24 + 8 * i + 4, value + SHIFT)
    elif sec_off > table_end and not any(d[table_end:sec_off]):
        # Zero padding between the header table and the security info: 0x80 bytes in Big Bumpin's
        # retail default.xex (XexTool's own layout), 0x30 in Silent Hill Downpour's (security
        # info at 0xC0). The header keeps its offsets. For gaps other than 0x80, XexTool's output
        # has not been compared.
        h = bytearray(d[:pe_off])
        shift = 0
    else:
        raise XexError("security info at 0x%X, not after the header table (0x%X) and "
                       "zero padding" % (sec_off, table_end))
    new_sec = sec_off + shift
    struct.pack_into(">I", h, 16, new_sec)
    new_ffi = opt[FILE_FORMAT_INFO] + shift
    struct.pack_into(">H", h, new_ffi + 4, 0)
    if compression == 2:
        struct.pack_into(">H", h, new_ffi + 6, 0)  # now uncompressed: the data is the image
    if xextool:
        if compression == 2:
            data = basic_layout(h, new_ffi, data)
        import_digests(h, new_sec)
    h[new_sec + SEC_SIGNATURE:new_sec + SEC_SIGNATURE + 0x100] = bytes(0x100)
    h[new_sec + SEC_HEADER_DIGEST:new_sec + SEC_HEADER_DIGEST + 20] = header_digest(h, new_sec)
    return bytes(h) + data, compression


PAGE = 0x8000  # XexTool's basic compression: zero runs of whole 32 KiB pages


def basic_layout(h, ffi, image):
    """XexTool's basic compression of an image (h: the header, changed in place). Returns the
    data: the image without its all-zero pages."""
    blocks = []
    at = 0
    while at < len(image):
        start = at
        while at < len(image) and any(image[at:at + PAGE]):
            at += PAGE
        size = min(at, len(image)) - start
        zeros_at = at
        while at < len(image) and not any(image[at:at + PAGE]):
            at += PAGE
        blocks.append([start, size, min(at, len(image)) - zeros_at])
    if blocks:
        blocks[-1][2] = 0  # the zero run at the end is left out
    old = be32(h, ffi)
    new = struct.pack(">IHH", 8 + 8 * len(blocks), 0, 1) + b"".join(struct.pack(">II", s, z) for _, s, z in blocks)
    # The header data that follows the file format info with no gap (allowing alignment).
    headers = parse(bytes(h))[2]
    end = ffi + old
    for value, stop in sorted((v, v + (be32(h, v) if k & 0xFF == 0xFF else 4 * (k & 0xFF)))
                              for k, v in headers if k & 0xFF not in (0, 1)):
        if end <= value <= end + 16:
            end = max(end, stop)
    delta = len(new) - old
    if delta > 0 and any(h[end:end + delta]):
        raise XexError("no 0x%X zero bytes after the header data at 0x%X" % (delta, end))
    moved = bytes(h[ffi + old:end])
    h[ffi:end + max(delta, 0)] = new + moved + bytes(max(-delta, 0))
    for i, (key, value) in enumerate(headers):
        if key & 0xFF not in (0, 1) and ffi < value < end:
            struct.pack_into(">I", h, 24 + 8 * i + 4, value + delta)
    return b"".join(image[start:start + size] for start, size, _ in blocks)


def import_digests(h, sec_off):
    """XexTool's import libraries: each one's byte at +0x24 zeroed, the digest chain again."""
    opt = dict(parse(bytes(h))[2])
    if 0x103FF not in opt:
        return
    at = opt[0x103FF]
    size, strings, _ = struct.unpack_from(">III", h, at)
    libraries = []
    p = at + 12 + strings
    while p < at + size:
        length = be32(h, p)
        if length < 0x28:
            raise XexError("an import library of 0x%X bytes at 0x%X" % (length, p))
        libraries.append((p, length))
        p += length
    for p, _ in libraries:
        h[p + 0x24] = 0
    for i in reversed(range(len(libraries))):
        p, length = libraries[i]
        digest = hashlib.sha1(h[p + 4:p + length]).digest()
        where = sec_off + 0x12C if i == 0 else libraries[i - 1][0] + 4
        h[where:where + 20] = digest


def lzx_image(d, ffi, data, image_size):
    """Normal compression: walk the SHA-1-chained blocks (each starts with the next block's size
    and SHA-1, then 16-bit-sized chunks up to a 0 size), check every block's SHA-1, and decode the
    chunks as one LZX stream of image_size bytes."""
    window_size, block_size = struct.unpack_from(">II", d, ffi + 8)
    block_hash = d[ffi + 16:ffi + 36]
    comp = bytearray()
    p = 0
    n = 0
    while block_size:
        block = data[p:p + block_size]
        if len(block) != block_size:
            raise XexError("compressed block %d runs past the end of the file" % n)
        if hashlib.sha1(block).digest() != block_hash:
            raise XexError("compressed block %d: SHA-1 mismatch (wrong key or damaged file)" % n)
        next_size = be32(block, 0)
        next_hash = block[4:24]
        q = 24
        while True:
            chunk = (block[q] << 8) | block[q + 1]
            q += 2
            if not chunk:
                break
            comp += block[q:q + chunk]
            q += chunk
        p += block_size
        block_size, block_hash = next_size, next_hash
        n += 1
    try:
        image = lzx.decompress(comp, image_size, window_size)
    except lzx.LzxError as e:
        raise XexError("LZX: %s" % e)
    if image[:2] != b"MZ":
        raise XexError("LZX output does not start with a PE header (MZ)")
    return image


def loaded_image(x):
    """The PE as loaded: basic compression's blocks expanded (data, then zeros)."""
    pe_off, sec_off, headers = parse(x)
    opt = dict(headers)
    ffi = opt[FILE_FORMAT_INFO]
    info_size, encryption, compression = struct.unpack_from(">IHH", x, ffi)
    image_size = be32(x, sec_off + 4)
    data = x[pe_off:]
    if compression == 0:
        return data[:image_size]
    out = bytearray()  # a zero run at the end may be left out (XexTool's files): padded below
    at = 0
    for i in range((info_size - 8) // 8):
        size, zeros = struct.unpack_from(">II", x, ffi + 8 + 8 * i)
        out += data[at:at + size] + bytes(zeros)
        at += size
    out += bytes(max(image_size - len(out), 0))
    return bytes(out[:image_size])


def resource(x, name):
    """The bytes of one of the executable's resources (its table: a size, then 16 bytes for each)."""
    opt = dict(parse(x)[2])
    at, base = opt[RESOURCE_INFO], opt[IMAGE_BASE]
    for i in range((be32(x, at) - 4) // 16):
        entry = at + 4 + 16 * i
        if x[entry:entry + 8].rstrip(b"\0") == name.encode():
            start, size = be32(x, entry + 8) - base, be32(x, entry + 12)
            return loaded_image(x)[start:start + size]
    raise XexError("no resource %s" % name)


def self_test():
    # FIPS-197 appendix C.1 (AES-128), and a two-block CBC chain built from it.
    key = bytes(range(16))
    plain = bytes.fromhex("00112233445566778899aabbccddeeff")
    cipher = bytes.fromhex("69c4e0d86a7b0430d8cdb78070b4c55a")
    ok = aes128_ecb_decrypt_block(key, cipher) == plain
    # CBC: block 2 = E(plain2 xor cipher1); NIST SP 800-38A F.2.1 (CBC-AES128.Encrypt).
    key2 = bytes.fromhex("2b7e151628aed2a6abf7158809cf4f3c")
    iv = bytes.fromhex("000102030405060708090a0b0c0d0e0f")
    p = bytes.fromhex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51")
    c = bytes.fromhex("7649abac8119b246cee98e9b12e9197d5086cb9b507219ee95db113a917678b2")
    ok = ok and aes128_cbc_decrypt(key2, c, iv) == p
    print("AES-128 self-test", "passed" if ok else "FAILED")
    lzx_ok = lzx.self_test()
    return 0 if ok and lzx_ok else 1


def main(argv):
    if argv[:1] == ["--self-test"]:
        return self_test()
    if argv[:1] == ["--check"] and len([a for a in argv if a != "--xextool"]) == 3:
        src, want = argv[1], argv[2].upper()
        try:
            d = open(src, "rb").read()
        except OSError:
            print("xex_unpack: %s not found (local game data); skipped" % src)
            return 77
        out, _ = unpack(d, "--xextool" in argv)
        got = hashlib.sha256(out).hexdigest().upper()
        print("%s: SHA-256 %s (%s)" % (src, got, "as expected" if got == want else "expected " + want))
        return 0 if got == want else 1
    args = [a for a in argv if not a.startswith("--")]
    image = None
    if "--image" in argv:
        image = argv[argv.index("--image") + 1]
        args.remove(image)
    wanted = None
    if "--resource" in argv:
        wanted = argv[argv.index("--resource") + 1:][:2]
        args = [a for a in args if a not in wanted]
    if len(args) != 2 or (wanted is not None and len(wanted) != 2):
        sys.exit(__doc__)
    src, dst = args
    d = open(src, "rb").read()
    try:
        out, compression = unpack(d, "--xextool" in argv)
    except XexError as e:
        sys.exit("xex_unpack: %s: %s" % (src, e))
    with open(dst, "wb") as f:
        f.write(out)
    print("%s -> %s: %d bytes, unencrypted, %s" % (src, dst, len(out),
          ("uncompressed", "basic compression",
           "basic compression (was LZX)" if "--xextool" in argv else "uncompressed (was LZX)")[compression]))
    print("SHA-256 %s" % hashlib.sha256(out).hexdigest().upper())
    if image:
        with open(image, "wb") as f:
            f.write(loaded_image(out))
    if wanted:
        try:
            data = resource(out, wanted[0])
        except XexError as e:
            sys.exit("xex_unpack: %s: %s" % (src, e))
        with open(wanted[1], "wb") as f:
            f.write(data)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
