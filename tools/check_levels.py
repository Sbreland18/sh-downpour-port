#!/usr/bin/env python3
"""Compares the objects that the native code loads from the level packages with those of the original while it plays a level.

  python tools/check_levels.py PACKAGE_LIST_EXE GAME_FOLDER MEMORY [--all]

MEMORY: a file that the reference build wrote with --save-memory in a level. The original has started the level by then, so
what its code sets or moves is different; the output says which variables of which classes these are, the most frequent
first (--all: every one).
"""
import collections, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import live_objects
from check_defaults import CONFIG, ENGINE, OBJECT


NUMBER = re.compile(r'_\d+$')


def main():
    exe, game, memory = sys.argv[1:4]
    o = live_objects.Objects(live_objects.Memory(memory))
    files = {}
    for folder, _, names in os.walk(game):
        for n in names:
            files[n.lower()] = os.path.join(folder, n)
    packages = [o.path(p).lower() + '.xxx' for p in o.all() if o.kind(p) == 'Package' and not o.m.word(p + 40)]
    paths = [files[p] for p in packages if p in files]
    out = subprocess.run([os.path.abspath(exe), '--levels', '--begin', '--values'] + paths, capture_output=True)
    sys.stderr.write(out.stderr.decode()[-2000:])
    native, now = {}, None
    for line in out.stdout.decode('latin-1').splitlines():
        if line.startswith('object '):
            now = native.setdefault(line[7:].lower(), {})
        elif line.startswith(' '):
            name, value = line[1:].split(' ', 1)
            now[name.lower()] = value.lower()
    native_stored = {o.path(p).lower() for p in o.all()}
    counts, different, example, missing = collections.Counter(), collections.Counter(), {}, collections.Counter()
    seen = set()
    for p in o.all():
        path = o.path(p).lower()
        mine = native.get(path)
        if mine is None or path in seen:
            continue
        seen.add(path)
        counts['objects'] += 1
        kind = o.kind(p)
        if '.default__' in path:
            continue  # tools/check_defaults.py
        base = {v[0].lower(): v[5] for v in o.variables(o.m.word(p + 52))}
        live, flags_of = {}, {}
        for name, value, flags in o.values(o.m.word(p + 52), p):
            live[name.lower()] = value.lower()
            flags_of[name.lower()] = flags
        wrong = False
        for name in live.keys() | mine.keys():
            top = name.split('.')[0].split('[')[0].split('#')[0]
            if top in OBJECT:
                continue
            a, b = live.get(name), mine.get(name)
            if a and b and a != b and NUMBER.sub('', a) == NUMBER.sub('', b) and '.' in a and b not in native_stored:
                a = b  # both made this one while loading; the numbers depend on what else was made
            flags = flags_of.get(name, 0) | base.get(top, 0)
            group = 'engine' if flags & ENGINE else 'transient' if flags & 0x2000 else 'settings' if flags & CONFIG else 'values'
            counts[group + (' same' if a == b else ' different')] += 1
            if a != b and group in ('values', 'settings'):
                wrong = True
                different[kind + '.' + top] += 1
                example.setdefault(kind + '.' + top, '%s %s: original %s, native %s' % (path, name, a, b))
        counts['objects with a difference'] += wrong
    print(dict(counts), len(native) - len(seen), 'objects of the packages are not in memory')
    for what, n in different.most_common(None if '--all' in sys.argv else 40):
        print('%7d %s\n        %s' % (n, what, example[what][:300]))
    return 0 if counts['values same'] and not out.returncode else 1


if __name__ == '__main__':
    sys.exit(main())
