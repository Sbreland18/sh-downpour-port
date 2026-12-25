"""Summarise a --trace-draws log: one line per run of draws that share a surface, with resolves.

    py -I tools/trace_passes.py LOG [FRAME]

Columns: first draw, number of draws, RB_MODECONTROL mode, pitch and MSAA of RB_SURFACE_INFO,
colour base:format, depth base:format, colour mask, blend, and the last scissor.
"""
import re
import sys

DRAW = re.compile(r'Draw (\d+)\.(\d+): op \d+ prim (\d+) .*? count (\d+).*?VS (\w+) PS (\w+).*? mode (\d) surf (\w+) '
                  r'color (\w+) depth (\w+) mask (\w+) blend (\w+) zctl (\w+)')
RESOLVE = re.compile(r'resolve (\(.*?\)-\(.*?\)) to 0x(\w+) (\S+), copy (\w+)')
SCISSOR = re.compile(r'draw \d+ rendered: .*?scissor (\S+)-(\S+),')


def main():
    frame = sys.argv[2] if len(sys.argv) > 2 else None
    run = None

    def flush():
        if run:
            print(f"{run['first']:5} x{run['n']:<4} {run['key']}  prims {','.join(sorted(run['prims']))} "
                  f"indices {run['indices']} scissor {run['scissor']}")

    for line in open(sys.argv[1], encoding='utf-8', errors='replace'):
        m = DRAW.search(line)
        if m:
            f, n, prim, count, vs, ps, mode, surf, col, dep, mask, blend, zctl = m.groups()
            if frame is not None and f != frame:
                continue
            if mode == '6':
                flush()
                run = None
                continue
            surf, col, dep = int(surf, 16), int(col, 16), int(dep, 16)
            key = (f"mode{mode} pitch{surf & 0x3FFF}x{1 << ((surf >> 16) & 3)} col{col & 0xFFF:03X}:{(col >> 16) & 15} "
                   f"dep{dep & 0xFFF:03X}:{(dep >> 16) & 1} mask{int(mask, 16) & 0xFFFF:X} blend{blend} z{zctl[-2:]}")
            if run is None or run['key'] != key:
                flush()
                run = {'first': int(n), 'n': 0, 'key': key, 'prims': set(), 'indices': 0, 'scissor': ''}
            run['n'] += 1
            run['prims'].add(prim)
            run['indices'] += int(count)
            continue
        m = SCISSOR.search(line)
        if m and run:
            run['scissor'] = m[1] + m[2]
            continue
        m = RESOLVE.search(line)
        if m:
            print(f'      resolve {m[1]} -> {m[2]} {m[3]} copy {m[4]}')
    flush()


if __name__ == '__main__':
    main()
