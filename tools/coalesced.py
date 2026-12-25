"""List the settings in the title's Coalesced_*.bin (its packed .ini files; docs/phase3-playable.md).

Usage: python -I tools/coalesced.py FILE            print every file, [section] and key=value

Big-endian counts. A string is an int32 length, then that many bytes, or for a negative length that many
little-endian UTF-16 characters; both counts include the terminator. The file is a count of ini files, each a name
and a count of sections, each a name and a count of key and value pairs.
"""
import struct
import sys


def parse(b):
    at = 0

    def number():
        nonlocal at
        at += 4
        return struct.unpack_from('>i', b, at - 4)[0]

    def string():
        nonlocal at
        n = number()
        size = n if n >= 0 else -2 * n
        raw = b[at:at + size]
        at += size
        return raw.decode('latin-1' if n >= 0 else 'utf-16-le').rstrip('\0')

    files = []
    for _ in range(number()):
        name = string()
        files.append((name, [(string(), [(string(), string()) for _ in range(number())]) for _ in range(number())]))
    if at != len(b):
        raise SystemExit(f'{len(b) - at} bytes left over: not this format')
    return files


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    for file, sections in parse(open(sys.argv[1], 'rb').read()):
        print(f'=== {file}')
        for section, pairs in sections:
            print(f'[{section}]')
            for key, value in pairs:
                print(f'{key}={value}')
