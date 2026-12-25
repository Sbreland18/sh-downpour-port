"""LZX decompression (the CAB / XEX flavour), pure Python, for tools/xex_unpack.py.

Decodes one continuous LZX stream the way libmspack's lzxd does with reset_interval 0 and
is_delta 0, which is how XEX "normal" compression is read (XenonRecomp's XenonUtils/xex.cpp and
Xenia's xex_module.cc: the compressed blocks' chunks concatenated, then lzxd with the header's
window size, output_length = image size). Ported from the published LZX format as libmspack
implements it (tools/XenonRecomp/thirdparty/libmspack/libmspack/mspack/lzxd.c, LGPL 2.1):
16-bit little-endian words read MSB first; 32 KB frames; the bit stream realigned to 16 bits
after each frame; verbatim, aligned and uncompressed blocks with 24-bit block lengths; Intel E8
translation when the stream header asks for it.

    decompress(data, out_size, window_size) -> bytes

Standard library only. Speed: a few MB a second, enough for an XEX image.
"""

LZX_FRAME = 0x8000
NUM_CHARS = 256
MIN_MATCH = 2
NUM_PRIMARY_LENGTHS = 7
NUM_SECONDARY_LENGTHS = 249
POSITION_SLOTS = [30, 32, 34, 36, 38, 42, 50, 66, 98, 162, 290]

EXTRA_BITS = [0, 0, 0, 0] + [i // 2 - 1 for i in range(4, 36)] + [17] * (290 - 36)
POSITION_BASE = [0] * 290
for _i in range(1, 290):
    POSITION_BASE[_i] = POSITION_BASE[_i - 1] + (1 << EXTRA_BITS[_i - 1])

BLOCK_VERBATIM, BLOCK_ALIGNED, BLOCK_UNCOMPRESSED = 1, 2, 3


class LzxError(Exception):
    pass


def _table(lengths, allow_empty=False):
    """Canonical Huffman decode table: (bits, sym[], len list). Codes are assigned in order of
    length, then symbol (as libmspack's make_decode_table). Returns None for an empty tree when
    allowed; raises on an over- or under-subscribed tree."""
    maxlen = max(lengths) if lengths else 0
    if maxlen == 0:
        if allow_empty:
            return None
        raise LzxError("empty Huffman tree")
    size = 1 << maxlen
    sym = [-1] * size
    code = 0
    filled = 0
    for length in range(1, maxlen + 1):
        span = 1 << (maxlen - length)
        for s, l in enumerate(lengths):
            if l == length:
                start = code * span
                if start + span > size:
                    raise LzxError("over-subscribed Huffman tree")
                sym[start:start + span] = [s] * span
                code += 1
                filled += span
        code <<= 1
    if filled != size:
        if allow_empty and not any(lengths):
            return None
        raise LzxError("incomplete Huffman tree")
    return maxlen, sym, lengths


def decompress(data, out_size, window_size, pad=True):  # pad: False for the console's XMemCompress, which leaves out the pad byte below
    window_bits = window_size.bit_length() - 1
    if (1 << window_bits) != window_size or not 15 <= window_bits <= 21:
        raise LzxError("window size 0x%X is not a power of two in 2^15..2^21" % window_size)
    num_offsets = POSITION_SLOTS[window_bits - 15] << 3
    main_syms = NUM_CHARS + num_offsets

    src = bytes(data) + bytes(8)  # libmspack fakes 2 zero bytes past the end; allow a little more
    src_len = len(src)
    window = bytearray(window_size)
    out = bytearray()

    # Bit reader state (MSB first over 16-bit little-endian words).
    pos = 0       # next byte to load
    bitbuf = 0    # the low `bits` bits are unread, MSB first
    bits = 0

    def need(n):
        nonlocal pos, bitbuf, bits
        while bits < n:
            if pos + 1 >= src_len:
                raise LzxError("out of input")
            bitbuf = ((bitbuf << 16) | src[pos] | (src[pos + 1] << 8)) & 0xFFFFFFFFFFFF
            pos += 2
            bits += 16

    def read(n):
        nonlocal bits
        if n == 0:
            return 0
        need(n)
        bits -= n
        return (bitbuf >> bits) & ((1 << n) - 1)

    def huff(table):
        nonlocal bits
        maxlen, sym, lens = table
        need(maxlen)
        s = sym[(bitbuf >> (bits - maxlen)) & ((1 << maxlen) - 1)]
        if s < 0:
            raise LzxError("bad Huffman code")
        bits -= lens[s]
        return s

    def read_lengths(lens, first, last):
        pre = [read(4) for _ in range(20)]
        pt = _table(pre)
        x = first
        while x < last:
            z = huff(pt)
            if z == 17:
                y = read(4) + 4
                lens[x:x + y] = [0] * y
                x += y
            elif z == 18:
                y = read(5) + 20
                lens[x:x + y] = [0] * y
                x += y
            elif z == 19:
                y = read(1) + 4
                z = huff(pt)
                z = lens[x] - z
                if z < 0:
                    z += 17
                lens[x:x + y] = [z] * y
                x += y
            else:
                z = lens[x] - z
                if z < 0:
                    z += 17
                lens[x] = z
                x += 1
        # A run may run past `last` (libmspack writes into its safety margin); the table builds
        # below take only the first `last` lengths.

    main_len = [0] * (main_syms + 32)
    length_len = [0] * (NUM_SECONDARY_LENGTHS + 32)
    aligned_t = main_t = length_t = None
    R0 = R1 = R2 = 1
    block_type = 0
    block_remaining = 0
    block_length = 0
    intel_filesize = 0
    intel_started = False
    header_read = False
    window_posn = 0
    frame_posn = 0
    offset = 0
    frame = 0

    while offset < out_size:
        if not header_read:
            i = read(1)
            j = 0
            if i:
                i = read(16)
                j = read(16)
            intel_filesize = (i << 16) | j
            header_read = True

        frame_size = min(LZX_FRAME, out_size - offset)
        bytes_todo = frame_posn + frame_size - window_posn
        while bytes_todo > 0:
            if block_remaining == 0:
                if pad and block_type == BLOCK_UNCOMPRESSED and (block_length & 1):
                    pos += 1  # pad byte after an odd-sized uncompressed block
                block_type = read(3)
                i = read(16)
                j = read(8)
                block_remaining = block_length = (i << 8) | j
                if block_type == BLOCK_ALIGNED:
                    aligned_t = _table([read(3) for _ in range(8)])
                if block_type in (BLOCK_ALIGNED, BLOCK_VERBATIM):
                    read_lengths(main_len, 0, 256)
                    read_lengths(main_len, 256, main_syms)
                    main_t = _table(main_len[:main_syms])
                    if main_len[0xE8]:
                        intel_started = True
                    read_lengths(length_len, 0, NUM_SECONDARY_LENGTHS)
                    length_t = _table(length_len[:NUM_SECONDARY_LENGTHS + 1], allow_empty=True)
                elif block_type == BLOCK_UNCOMPRESSED:
                    intel_started = True
                    # Align to the next 16-bit boundary (1-16 bits, not 0-15): bits is 0..15 here.
                    if bits == 0:
                        need(16)
                    bits = 0
                    bitbuf = 0
                    rb = src[pos:pos + 12]
                    pos += 12
                    R0 = int.from_bytes(rb[0:4], "little")
                    R1 = int.from_bytes(rb[4:8], "little")
                    R2 = int.from_bytes(rb[8:12], "little")
                else:
                    raise LzxError("bad block type %d" % block_type)

            this_run = min(block_remaining, bytes_todo)
            bytes_todo -= this_run
            block_remaining -= this_run

            if block_type in (BLOCK_VERBATIM, BLOCK_ALIGNED):
                aligned = block_type == BLOCK_ALIGNED
                m_maxlen, m_sym, m_lens = main_t
                m_mask = (1 << m_maxlen) - 1
                while this_run > 0:
                    # main symbol (inlined huff)
                    if bits < m_maxlen:
                        need(m_maxlen)
                    s = m_sym[(bitbuf >> (bits - m_maxlen)) & m_mask]
                    if s < 0:
                        raise LzxError("bad Huffman code")
                    bits -= m_lens[s]
                    if s < NUM_CHARS:
                        window[window_posn] = s
                        window_posn += 1
                        this_run -= 1
                        continue
                    s -= NUM_CHARS
                    match_length = s & NUM_PRIMARY_LENGTHS
                    if match_length == NUM_PRIMARY_LENGTHS:
                        if length_t is None:
                            raise LzxError("LENGTH symbol needed but tree is empty")
                        match_length += huff(length_t)
                    match_length += MIN_MATCH
                    slot = s >> 3
                    if slot == 0:
                        match_offset = R0
                    elif slot == 1:
                        match_offset = R1
                        R1 = R0
                        R0 = match_offset
                    elif slot == 2:
                        match_offset = R2
                        R2 = R0
                        R0 = match_offset
                    else:
                        extra = EXTRA_BITS[slot]
                        match_offset = POSITION_BASE[slot] - 2
                        if extra >= 3 and aligned:
                            if extra > 3:
                                match_offset += read(extra - 3) << 3
                            match_offset += huff(aligned_t)
                        elif extra:
                            match_offset += read(extra)
                        R2 = R1
                        R1 = R0
                        R0 = match_offset
                    if window_posn + match_length > window_size:
                        raise LzxError("match ran over window wrap")
                    if match_offset > window_posn:
                        if match_offset > offset:
                            raise LzxError("match offset beyond LZX stream")
                        j = match_offset - window_posn
                        if j > window_size:
                            raise LzxError("match offset beyond window boundaries")
                        srcp = window_size - j
                        if j < match_length:
                            window[window_posn:window_posn + j] = window[srcp:srcp + j]
                            rest = match_length - j
                            for k in range(rest):
                                window[window_posn + j + k] = window[k]
                        else:
                            window[window_posn:window_posn + match_length] = window[srcp:srcp + match_length]
                    elif match_offset >= match_length:
                        a = window_posn - match_offset
                        window[window_posn:window_posn + match_length] = window[a:a + match_length]
                    else:
                        # Overlapping copy: repeat the pattern of `match_offset` bytes.
                        a = window_posn - match_offset
                        pat = window[a:window_posn]
                        reps = match_length // match_offset + 1
                        window[window_posn:window_posn + match_length] = (pat * reps)[:match_length]
                    this_run -= match_length
                    window_posn += match_length
            elif block_type == BLOCK_UNCOMPRESSED:
                window[window_posn:window_posn + this_run] = src[pos:pos + this_run]
                if len(src) - pos < this_run:
                    raise LzxError("out of input in an uncompressed block")
                pos += this_run
                window_posn += this_run
                this_run = 0
            else:
                raise LzxError("bad block type %d" % block_type)

            if this_run < 0:
                if -this_run > block_remaining:
                    raise LzxError("overrun past the end of the block")
                block_remaining -= -this_run

        if window_posn - frame_posn != frame_size:
            raise LzxError("decode beyond output frame limits (%d != %d)" % (window_posn - frame_posn, frame_size))

        # Realign the bit stream to 16 bits.
        if bits & 15:
            bits -= bits & 15

        chunk = bytearray(window[frame_posn:frame_posn + frame_size])
        if intel_started and intel_filesize and frame < 32768 and frame_size > 10:
            curpos = offset
            i = 0
            end = frame_size - 10
            while i < end:
                if chunk[i] != 0xE8:
                    i += 1
                    curpos += 1
                    continue
                abs_off = int.from_bytes(chunk[i + 1:i + 5], "little", signed=True)
                if -curpos <= abs_off < intel_filesize:
                    rel = abs_off - curpos if abs_off >= 0 else abs_off + intel_filesize
                    chunk[i + 1:i + 5] = (rel & 0xFFFFFFFF).to_bytes(4, "little")
                i += 5
                curpos += 5
        out += chunk
        offset += frame_size
        frame_posn += frame_size
        frame += 1
        if window_posn == window_size:
            window_posn = 0
        if frame_posn == window_size:
            frame_posn = 0

    return bytes(out)


# --- Self-test -------------------------------------------------------------------------------
# Against two cabinets from libmspack's own test suite (in the XenonRecomp submodule), whose LZX
# folders were checked against cabextract 1.11: one 2^21-window folder of 14,689,228 bytes
# (aligned and verbatim blocks) and one small 2^18-window folder.
_SELF_TEST = [
    ("XenonRecomp/thirdparty/libmspack/cabextract/test/cabs/large-files-cab.cab",
     "30E0E3F37C7BDD389B5D1C73D08B2E2B422C50B5C32362E9995504E7C80CB1C1"),
    ("XenonRecomp/thirdparty/libmspack/cabextract/test/cabs/mixed.cab",
     "E978598104671296857E0543F4280F4D4E0506DD3CAD5162E9F2A4F604FAFC78"),
]


def _cab_lzx_folders(d):
    """(window size, compressed bytes, uncompressed size) of each LZX folder of a cabinet."""
    import struct
    if d[:4] != b"MSCF":
        raise LzxError("not a cabinet")
    folders_n, _files_n, flags = struct.unpack_from("<HHH", d, 26)
    off = 36
    per_folder = per_data = 0
    if flags & 4:
        per_header, per_folder, per_data = struct.unpack_from("<HBB", d, off)
        off += 4 + per_header
    for bit in (1, 2):
        if flags & bit:
            off = d.index(b"\0", d.index(b"\0", off) + 1) + 1
    out = []
    for _ in range(folders_n):
        start, blocks, kind = struct.unpack_from("<IHH", d, off)
        off += 8 + per_folder
        if kind & 0xF != 3:
            continue
        p, comp, total = start, bytearray(), 0
        for _ in range(blocks):
            _csum, size, usize = struct.unpack_from("<IHH", d, p)
            p += 8 + per_data
            comp += d[p:p + size]
            p += size
            total += usize
        out.append((1 << ((kind >> 8) & 0x1F), bytes(comp), total))
    return out


def self_test():
    import hashlib
    import os
    here = os.path.dirname(os.path.abspath(__file__))
    ok = True
    for rel, want in _SELF_TEST:
        path = os.path.join(here, rel)
        if not os.path.isfile(path):
            print("LZX self-test: %s not found (submodule not checked out); skipped" % rel)
            continue
        window, comp, total = _cab_lzx_folders(open(path, "rb").read())[0]
        got = hashlib.sha256(decompress(comp, total, window)).hexdigest().upper()
        good = got == want
        ok = ok and good
        print("LZX self-test %s: %s" % (os.path.basename(rel), "passed" if good else "FAILED (%s)" % got))
    return ok


if __name__ == "__main__":
    import sys
    sys.exit(0 if self_test() else 1)
