"""Print XEX2 header info (the unencrypted header only; no decryption).

Usage: python -I xex_info.py <default.xex>
"""
import struct
import sys

NAMES = {
    0x000002FF: "ResourceInfo", 0x000003FF: "FileFormatInfo", 0x00000405: "BaseReference",
    0x000005FF: "DeltaPatchDescriptor", 0x000080FF: "BoundingPath", 0x00008105: "DeviceId",
    0x00010001: "OriginalBaseAddress", 0x00010100: "EntryPoint", 0x00010201: "ImageBaseAddress",
    0x000103FF: "ImportLibraries", 0x00018002: "ChecksumTimestamp", 0x00018102: "EnabledForCallcap",
    0x00018200: "EnabledForFastcap", 0x000183FF: "OriginalPEName", 0x000200FF: "StaticLibraries",
    0x00020104: "TLSInfo", 0x00020200: "DefaultStackSize", 0x00020301: "DefaultFilesystemCacheSize",
    0x00020401: "DefaultHeapSize", 0x00028002: "PageHeapSizeAndFlags", 0x00030000: "SystemFlags",
    0x00040006: "ExecutionInfo", 0x000400FF: "ServiceIdList", 0x00040201: "TitleWorkspaceSize",
    0x00040310: "GameRatings", 0x00040404: "LANKey", 0x000405FF: "Xbox360Logo",
    0x000406FF: "MultidiscMediaIds", 0x000407FF: "AlternateTitleIds", 0x00040801: "AdditionalTitleMemory",
    0x00E10402: "ExportsByName",
}


def ver(v):
    return "%d.%d.%d.%d" % (v >> 28, (v >> 24) & 0xF, (v >> 8) & 0xFFFF, v & 0xFF)


def main(path):
    d = open(path, "rb").read()
    be32 = lambda o: struct.unpack_from(">I", d, o)[0]
    if d[:4] != b"XEX2":
        sys.exit("not XEX2: %r" % d[:4])
    flags, pe_off, _, sec_off, n = struct.unpack_from(">5I", d, 4)
    print("magic XEX2  module_flags=0x%08X  pe_data_offset=0x%X  security_info=0x%X  opt_headers=%d"
          % (flags, pe_off, sec_off, n))
    hdrs = {}
    for i in range(n):
        k, v = struct.unpack_from(">II", d, 24 + i * 8)
        hdrs[k] = v
        print("  0x%08X %-26s 0x%08X" % (k, NAMES.get(k, "?"), v))

    print()
    if 0x00040006 in hdrs:
        o = hdrs[0x00040006]
        media, version, basever, tid = struct.unpack_from(">4I", d, o)
        plat, exe_t, disc, discs = d[o + 16:o + 20]
        print("TitleID        %08X" % tid)
        print("MediaID        %08X" % media)
        print("Version        %s  (base %s)" % (ver(version), ver(basever)))
        print("Disc           %d of %d" % (disc, discs))
    if 0x00010201 in hdrs:
        print("ImageBase      0x%08X" % hdrs[0x00010201])
    if 0x00010100 in hdrs:
        print("EntryPoint     0x%08X" % hdrs[0x00010100])
    if 0x00020200 in hdrs:
        print("DefaultStack   0x%X" % hdrs[0x00020200])
    if 0x000183FF in hdrs:
        o = hdrs[0x000183FF]
        print("OriginalPEName", d[o + 4:o + be32(o)].split(b"\0")[0].decode("latin-1"))
    if 0x000003FF in hdrs:
        o = hdrs[0x000003FF]
        enc, comp = struct.unpack_from(">HH", d, o + 4)
        print("Encryption     %d (%s)" % (enc, {0: "none", 1: "normal/AES"}.get(enc, "?")))
        print("Compression    %d (%s)" % (comp, {0: "none", 1: "basic", 2: "normal/LZX", 3: "delta"}.get(comp, "?")))

    s = sec_off
    img_size = be32(s + 4)
    img_flags = be32(s + 0x10C)
    load = be32(s + 0x110)
    region = be32(s + 0x178)
    media_types = be32(s + 0x17C)
    print("ImageSize      0x%X" % img_size)
    print("LoadAddress    0x%08X  (security info)" % load)
    print("ImageFlags     0x%08X" % img_flags)
    print("GameRegions    0x%08X  AllowedMedia 0x%08X" % (region, media_types))

    if 0x000103FF in hdrs:
        o = hdrs[0x000103FF]
        size, strsize, strcount = struct.unpack_from(">3I", d, o)
        raw = d[o + 12:o + 12 + strsize]
        names = [x.decode("latin-1") for x in raw.split(b"\0") if x]
        print("\nImport libraries:")
        p = o + 12 + strsize
        end = o + size
        while p < end:
            lsize = be32(p)
            imp_id, v, vmin = struct.unpack_from(">3I", d, p + 24)
            name_idx, recs = struct.unpack_from(">HH", d, p + 36)
            name_idx &= 0xFF  # only the low byte indexes the string table (Big Bumpin's xam record has 0xEF00)
            print("  %-12s version %-14s min %-14s records %d"
                  % (names[name_idx] if name_idx < len(names) else "?", ver(v), ver(vmin), recs))
            p += lsize

    if 0x000200FF in hdrs:
        o = hdrs[0x000200FF]
        size = be32(o)
        print("\nStatic libraries:")
        p = o + 4
        while p + 16 <= o + size:
            nm = d[p:p + 8].split(b"\0")[0].decode("latin-1")
            maj, mnr, bld, q = struct.unpack_from(">4H", d, p + 8)
            print("  %-10s %d.%d.%d.%d" % (nm, maj, mnr, bld, q & 0xFF))
            p += 16


if __name__ == "__main__":
    main(sys.argv[1])
