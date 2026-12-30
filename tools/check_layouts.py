#!/usr/bin/env python3
"""Compares where the native code puts each variable with where the running original has it, then the values of the default
objects, then what the game's script functions do (NativeScriptTest).

  python tools/check_layouts.py PACKAGE_LIST_EXE GAME_FOLDER MEMORY [HEADLESS_EXE XEX [SCRIPT_TEST_EXE]]

MEMORY is a file that the reference build wrote with --save-memory once the front end is up. With the next two it is made
here, by a run of ten seconds without a window, and deleted afterwards. Exit 77 without game data.
"""
import os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_defaults
import live_objects

SHARES = 8


def parse(lines):
    types, now = {}, None
    for line in lines:
        line = line.lower()  # the engine's names do not tell capitals from small letters
        if line.startswith('type '):
            now = types.setdefault(tuple(line.split()[1:3]), [line.split()[3:]])
        elif line.strip():
            now.append(line.strip())
    return types


def main():
    exe, game, memory = sys.argv[1:4]
    run, script_test = sys.argv[4:6], sys.argv[6:7]
    if not os.path.isdir(game) or not os.path.exists(run[1] if run else memory):
        print('no game data')
        return 77
    if run:
        folder = memory + '.run'
        os.makedirs(folder, exist_ok=True)
        # The memory is written at a moment that has nothing to do with the game's own steps. In the middle of a tick there is a
        # second list of new actors (GWorld + 324), and no run could start from there: such a file is made again.
        for _ in range(5):
            subprocess.run([os.path.abspath(run[0]), run[1], '--game-dir', game, '--timeout', '10', '--log', folder + '/log.txt', '--save-dir', folder + '/saves',
                            '--mods-dir', folder + '/mods', '--save-memory', memory], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            words = live_objects.Memory(memory)
            world = words.word(0x837AA1FC)
            if not world or not words.word(world + 324):
                break
            print('a memory file from the middle of a tick; another one')
            del words
        try:
            return compare(exe, game, memory, [os.path.abspath(p) for p in script_test] + [run[1]])
        finally:
            shutil.rmtree(folder, ignore_errors=True)
            if os.path.exists(memory):
                os.remove(memory)
    return compare(exe, game, memory)


def compare(exe, game, memory, script_test=()):
    live = parse(live_objects.Objects(live_objects.Memory(memory)).layouts())
    packages = sorted({p.split('.')[0] for k, p in live if k == 'class' and '.' in p})
    files = {}
    for folder, _, names in os.walk(game):
        for n in names:
            files[n.lower()] = os.path.join(folder, n)
    paths = [files[p.lower() + '.xxx'] for p in packages if p.lower() + '.xxx' in files]
    out = subprocess.run([os.path.abspath(exe), '--layouts'] + paths, capture_output=True, text=True)
    sys.stderr.write(out.stderr[-2000:])
    native = parse(out.stdout.splitlines())
    same = variables = 0
    different, missing = [], []
    for key, lines in live.items():
        if key not in native:
            missing.append(key)
        elif native[key] == lines:
            same += 1
            variables += len(lines) - 1
        else:
            different.append(key)
    for key in different[:int(os.environ.get('SHOW', 12))]:
        print(*key)
        a, b = live[key], native[key]
        for x, y in zip(a + ['-'] * (len(b) - len(a)), b + ['-'] * (len(a) - len(b))):
            if x != y:
                print('   original', x, '\n   native  ', y)
                break
    print('from', len(paths), 'packages:', same, 'types and', variables, 'variables the same,', len(different), 'types different,', len(missing), 'not in the packages')
    print('not in the packages:', *[' '.join(k) for k in missing[:20]])
    sys.stdout.flush()
    # Both only read the memory file.
    # SHGameContent's classes have no package of their own; those of the main menu's player character are in these two.
    content = [files[p] for p in ('startup_int.xxx', 'parchetype_charlesempty_sf.xxx') if p in files]
    # Several processes share what there is to compare; together they do all of it.
    shares = SHARES if len(script_test) == 2 else 0
    scripts = [subprocess.Popen([*script_test, memory] + paths + content + ['--share', str(k), str(shares)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors='replace') for k in range(shares)]
    # All are listened to at once: one whose pipe is full waits, and would take that for a call that never returns.
    with ThreadPoolExecutor(len(scripts) or 1) as listeners:
        all_said = [listeners.submit(script.communicate) for script in scripts]
        values = check_defaults.compare(exe, paths, memory)
    for k, script in enumerate(scripts):
        said = all_said[k].result()[0]
        print(f'share {k + 1} of {shares}:', *(line for line in said.splitlines() if '[KERNEL]' not in line), sep='\n  ')
        if script.returncode:
            print(f'  failed: {script.returncode}')
            values = True
    return 1 if different or out.returncode or not same or values else 0


if __name__ == '__main__':
    sys.exit(main())
