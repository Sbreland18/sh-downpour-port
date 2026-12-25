#!/usr/bin/env python3
"""Compares the default objects that the native code loads with those of the running original.

  python tools/check_defaults.py PACKAGE_LIST_EXE GAME_FOLDER MEMORY

MEMORY as for tools/check_layouts.py, which runs this too. Variables that the title sets from its settings files are
counted apart.
"""
import collections, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import live_objects

CONFIG = 0x4000 | 0x40000 | 0x8000   # config, global config, localized
ENGINE = 0x1000                       # native: the engine's own, never stored


def main():
    exe, game, memory = sys.argv[1:4]
    o = live_objects.Objects(live_objects.Memory(memory))
    files = {}
    for folder, _, names in os.walk(game):
        for n in names:
            files[n.lower()] = os.path.join(folder, n)
    packages = sorted({o.path(p).split('.')[0] for p in o.all() if o.kind(p) == 'Class'})
    return compare(exe, [files[p.lower() + '.xxx'] for p in packages if p.lower() + '.xxx' in files], memory)


def settings_file(paths):
    return os.path.join(os.path.dirname(paths[0]), 'Coalesced_INT.bin')


def compare(exe, paths, memory):
    o = live_objects.Objects(live_objects.Memory(memory))
    _paths.clear()
    out = subprocess.run([os.path.abspath(exe), '--defaults', '--settings', settings_file(paths)] + paths, capture_output=True)
    sys.stderr.write(out.stderr.decode()[-3000:])
    native, now, extra = {}, None, collections.Counter()
    for line in out.stdout.decode('latin-1').splitlines():
        if line.startswith('object '):
            now = native.setdefault(line[7:].lower(), {})
        else:
            if line.startswith(' (engine data)'):
                extra[line.split()[-1]] += 1
                continue
            name, value = line[1:].split(' ', 1)
            now[name.lower()] = value.lower()
    counts, wrong, missing = collections.Counter(), collections.Counter(), collections.Counter()
    shown = collections.Counter()
    limit = int(os.environ.get('SHOW', 40))
    for path, kind, values in o.defaults():
        mine = native.get(path.lower())
        if mine is None:
            missing[kind] += 1
            continue
        counts['objects'] += 1
        flags_of = {}
        live = {}
        for name, value, flags in values:
            live[name.lower()] = value.lower()
            flags_of[name.lower()] = flags
        base = {v[0].lower(): v[5] for v in o.variables(o.m.word(find(o, path) + 52))}
        for name in live.keys() | mine.keys():
            top = name.split('.')[0].split('[')[0].split('#')[0]
            flags = flags_of.get(name, 0) | base.get(top, 0)
            if top in OBJECT:
                continue
            a, b = live.get(name), mine.get(name)
            group = 'set by engine code' if a != b and SET_BY_ENGINE.fullmatch(name) else 'settings' if flags & CONFIG else 'engine' if flags & ENGINE else 'values'
            counts[group + (' same' if a == b else ' different')] += 1
            if a != b and group in ('values', 'settings'):
                wrong[kind.lower() + '.' + top] += 1
                shown[top] += 1
                if shown[top] == 1 and len(shown) <= limit:
                    print(path, name, '\n   original', a, '\n   native  ', b)
    print(dict(counts))
    print('not made natively:', sum(missing.values()), dict(missing.most_common(12)))
    print('bytes left for the engine:', dict(extra.most_common(12)))
    print(wrong.most_common(30))
    return 1 if counts['values different'] or counts['settings different'] or out.returncode or not counts['values same'] else 0


# Set when the original has loaded an object, by code of its class that is not native yet.
SET_BY_ENGINE = re.compile(r'collisiontype|blockrigidbody|elementprovidertypes\[\d+\]\.providerclass')
OBJECT = {'vftableobject', 'objectinternalinteger', 'objectflags', 'hashnext', 'hashouternext', 'stateframe', 'linker', 'linkerindex', 'netindex',
          'outer', 'name', 'class', 'objectarchetype'}
_paths = {}


def find(o, path):
    if not _paths:
        for p in o.all():
            _paths[o.path(p)] = p
    return _paths[path]


if __name__ == '__main__':
    sys.exit(main())
