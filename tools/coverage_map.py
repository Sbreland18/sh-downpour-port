"""Phase 8's map of the title's code (CLAUDE.md, 11A.1): what each recompiled function belongs to,
from evidence inside the executable itself, and how much of it has a native replacement.

    python -I tools/coverage_map.py [--csv FILE] [--find NAME]

Reads source/downpour/default_unpacked.xex (through xex_unpack.py's image) and
recomp/downpour/generated/ppc_func_mapping.cpp; both are local only. Writes the full map to
build/coverage.csv (never committed) and the table in docs/phase8-coverage.md between its markers.

Evidence, strongest first:
  script    the engine's own tables pair a name ("AActorexecMove") with a function
  method    a class registers itself with its name, its package and a constructor; the constructor
            stores the class's method table. A method belongs to the class that first has it in its slot
  register  the function that registers a class
  file      the function refers to a source file's name ("..\\\\Physics\\\\src\\\\Actor.cpp")
  import    a stub that calls the console's kernel
Inferred, weaker (marked so):
  callers   every direct caller belongs to the one subsystem
  between   the nearest placed functions on both sides belong to the one subsystem
Everything else is "unplaced".
"""
import argparse
import bisect
import collections
import csv
import pathlib
import re
import struct
import subprocess
import sys
import tomllib

ROOT = pathlib.Path(__file__).resolve().parents[1]
BASE = 0x82000000
TEXT, TEXT_END = 0x82300000, 0x8333023C  # docs/phase0.md
CONFIG_NAMES = {'Engine', 'Game', 'Input', 'Editor', 'UI', 'Compat', 'Lightmass'}  # the ini a class uses, beside its package


def load_image():
    image = ROOT / 'build' / 'default_image.bin'
    if not image.is_file():
        image.parent.mkdir(exist_ok=True)
        subprocess.run([sys.executable, '-I', str(ROOT / 'tools' / 'xex_unpack.py'), str(ROOT / 'source/downpour/game/default.xex'),
                        str(ROOT / 'build' / 'coverage_unpacked.xex'), '--image', str(image)], check=True)
        (ROOT / 'build' / 'coverage_unpacked.xex').unlink()
    return image.read_bytes()


class Code:
    def __init__(self):
        self.m = load_image()
        self.w = struct.unpack('>%dI' % (len(self.m) // 4), self.m[:len(self.m) & ~3])
        text = (ROOT / 'recomp/downpour/generated/ppc_func_mapping.cpp').read_text()
        self.starts = sorted({int(x, 16) for x in re.findall(r'\{ 0x([0-9A-F]+),', text)} - {0})
        self.set = set(self.starts)
        self.refs, self.calls = {}, {}
        for i, s in enumerate(self.starts):
            e = self.starts[i + 1] if i + 1 < len(self.starts) else TEXT_END
            self.scan(s, min(e, TEXT_END))
        self.callers = collections.defaultdict(set)
        for f, targets in self.calls.items():
            for t in targets:
                self.callers[t].add(f)

    def scan(self, start, end):
        """The addresses a function forms (lis with addi, ori or a load's offset) and its direct calls."""
        reg, refs, calls = {}, set(), set()
        for a in range(start, end, 4):
            x = self.w[(a - BASE) // 4]
            op, rd, ra, im = x >> 26, x >> 21 & 31, x >> 16 & 31, x & 0xFFFF
            si = im - 65536 if im & 0x8000 else im
            if op == 15:
                if ra == 0:
                    reg[rd] = im << 16
                elif ra in reg:
                    reg[rd] = (reg[ra] + (si << 16)) & 0xFFFFFFFF
                else:
                    reg.pop(rd, None)
            elif op == 14 and ra in reg:
                reg[rd] = (reg[ra] + si) & 0xFFFFFFFF
                refs.add(reg[rd])
            elif op == 24 and rd in reg:
                reg[ra] = reg[rd] | im
                refs.add(reg[ra])
            elif 32 <= op <= 55:
                if ra in reg:
                    refs.add((reg[ra] + si) & 0xFFFFFFFF)
                if op in (32, 33, 34, 35, 40, 41, 42, 43):
                    reg.pop(rd, None)
            elif op == 18:
                t = x & 0x3FFFFFC
                t = t - 0x4000000 if t & 0x2000000 else t
                t = (t + (0 if x & 2 else a)) & 0xFFFFFFFF
                if t in self.set:
                    calls.add(t)
                if x & 1:
                    for k in (0, *range(3, 13)):
                        reg.pop(k, None)
            elif op in (7, 8, 12, 13, 14):
                reg.pop(rd, None)
            elif op == 31:
                reg.pop(rd, None)
                reg.pop(ra, None)
            elif op in (20, 21, 23, 24, 25, 26, 27, 28, 29):
                reg.pop(ra, None)
        self.refs[start] = {r for r in refs if BASE <= r < BASE + len(self.m)}
        self.calls[start] = calls

    def cstr(self, a):
        o = a - BASE
        e = self.m.find(b'\0', o, o + 300)
        s = self.m[o:e] if e > o else b''
        return s.decode('ascii') if s and all(32 <= c < 127 for c in s) else ''

    def wstr(self, a):
        o, s = a - BASE, ''
        while o + 1 < len(self.m) and self.m[o] == 0 and 32 <= self.m[o + 1] < 127 and len(s) < 80:
            s += chr(self.m[o + 1])
            o += 2
        return s if self.m[o:o + 2] == b'\0\0' else ''


def subsystem_of(package, cls):
    """A class's subsystem: by its name within the engine's packages, else by its package."""
    n = cls[1:]
    rules = [
        (r'Online|^Party|^Net|Connection$|Channel$|Tcp|Beacon|WebRe|Lobby', 'Online and network'),
        (r'^GFx|^UI|^Gui|Hud|HUD|Menu|Canvas|^Font', 'Interface (Scaleform)'),
        (r'^Anim|Skel(eton|etal)?|Morph|FaceFX|SkelControl', 'Animation'),
        (r'Particle|^Distribution|Emitter|LensFlare', 'Particles'),
        (r'^RB_|Phys|KMesh|Cloth|Constraint', 'Physics'),
        (r'Audio|Sound|Reverb|Music|Speech', 'Sound'),
        (r'Material|Texture|Shader|Light|Shadow|PostProcess|Effect$|Decal|Fog|SceneCapture|RenderTarget|Reflection|Fx', 'Rendering'),
        (r'^Seq|^Sequence|^Interp|Kismet|Matinee|^MITV', 'Level scripting (Kismet, Matinee)'),
        (r'^AI|NavMesh|Navigation|^Path|Reach|Cover|Scout|Goal|Combat', 'AI and navigation'),
        (r'Save|Profile|Archive', 'Saves'),
        (r'Input|Interaction|ForceFeedback|Controller$', 'Input and control'),
        (r'Camera', 'Camera'),
        (r'Property$|^(Object|Class|Struct|Field|Function|State|Enum|Const|Package|ScriptStruct|Linker\w*)$', 'Objects and scripts'),
        (r'Editor|Factory|Exporter|Commandlet|Thumbnail|Cook|Browser|^Ed|Generic', 'Editor remains'),
        (r'Terrain|Landscape|Speedtree|SpeedTree|Foliage|Brush|Model|Level|Volume|StaticMesh|Fractured|Water|Rain|Weather', 'World and levels'),
    ]
    for pattern, name in rules:
        if re.search(pattern, n):
            return name
    return {'Core': 'Objects and scripts', 'Engine': 'Actors and gameplay framework', 'GameFramework': 'Actors and gameplay framework',
            'IpDrv': 'Online and network', 'GFxUI': 'Interface (Scaleform)', 'SHGameAI': 'AI and navigation',
            'SHSpecialEffects': 'Rendering'}.get(package, 'Downpour gameplay')


def file_subsystem(path):
    p = path.lower()
    if any(k in p for k in ('cooking', 'core\\common', 'core\\software', 'opcode', 'physics\\src', 'framework\\src', 'lowlevel', 'foundation')):
        return 'PhysX (library)'
    if 'gfx' in p or 'scaleform' in p:
        return 'Scaleform (library)'
    return 'Engine source files'


def native_done():
    """native/coverage.toml: the guest functions that have a verified native replacement."""
    path = ROOT / 'native' / 'coverage.toml'
    if not path.is_file():
        return {}
    data = tomllib.loads(path.read_text(encoding='utf-8'))
    return {int(f, 16): (s['name'], s['state']) for s in data.get('subsystem', []) for f in s.get('functions', [])}


def build_map():
    c = Code()
    tables = {}
    referenced = set().union(*c.refs.values())
    for a in sorted(referenced):
        if a % 4 == 0 and a < TEXT and c.w[(a - BASE) // 4] in c.set:
            n = 1
            while c.w[(a - BASE) // 4 + n] in c.set and (a + n * 4) not in referenced:
                n += 1
            if n >= 20:  # an engine object's table has the 71 slots of UObject; a stray reference may cut it
                tables[a] = n

    place = {}  # function -> (evidence, subsystem, name)
    # Classes.
    classes = {}
    for f, r in c.refs.items():
        names = {s for s in map(c.wstr, r) if re.fullmatch(r'\w{2,}', s)}
        full = [s for s in names if s[0] in 'UA' and s[1:] in names]
        if len(full) == 1 and len(names) < 9:
            rest = names - {full[0], full[0][1:]}
            package = 'Core' if 'Core' in rest else next(iter(sorted(rest - CONFIG_NAMES)), 'Engine')
            classes.setdefault(full[0], (f, package, [x for x in r if x in c.set]))
    owner_of_register = {v[0]: k for k, v in classes.items()}
    parent, table = {}, {}
    for name, (f, package, functions) in classes.items():
        place[f] = ('register', subsystem_of(package, name), f'{name}::StaticClass')
        ups = [owner_of_register[t] for t in c.calls[f] if t in owner_of_register and owner_of_register[t] != name]
        parent[name] = ups[0] if len(ups) == 1 else None
        found = set()
        for g in functions:
            if len(c.refs[g]) < 30:
                for h in (g, *c.calls[g]):
                    found |= {x for x in c.refs[h] if x in tables}
        table[name] = found
    single = {next(iter(t)) for t in table.values() if len(t) == 1}
    for name, t in table.items():
        rest = t - single if len(t) > 1 else t
        table[name] = next(iter(rest)) if len(rest) == 1 else None

    def slots(name):
        t = table.get(name)
        return [] if t is None else [c.w[(t - BASE) // 4 + k] for k in range(tables[t])]

    depth = {}

    def depth_of(n):
        if n not in depth:
            depth[n] = 0
            depth[n] = 1 + depth_of(parent[n]) if parent.get(n) else 0
        return depth[n]

    for name in sorted(classes, key=lambda n: (depth_of(n), n)):
        package = classes[name][1]
        for k, f in enumerate(slots(name)):
            if f not in place:
                place[f] = ('method', subsystem_of(package, name), f'{name}::v{k}')
    # Script functions.
    exec_name = re.compile(rb'(?<=\x00)((?:int|void)?([AU][A-Z]\w*?)exec([A-Z]\w+))(?=\x00)')
    names = {BASE + x.start(1): (x[2].decode(), x[3].decode()) for x in exec_name.finditer(c.m[:TEXT - BASE])}
    scripts = set()
    for i in range(len(c.w) - 1):  # the tables are in writable data, after the code
        if c.w[i] in names and c.w[i + 1] in c.set:
            cls, method = names[c.w[i]]
            package = classes[cls][1] if cls in classes else 'Engine'
            if c.w[i + 1] not in scripts:
                scripts.add(c.w[i + 1])
                place[c.w[i + 1]] = ('script', subsystem_of(package, cls), f'{cls}::exec{method}')
    # Source file names.
    for f, r in c.refs.items():
        if f in place:
            continue
        for s in map(c.cstr, r):
            if re.fullmatch(r'[\w:\\./ ]+\.(cpp|h|inl)', s):
                place[f] = ('file', file_subsystem(s), s.split('\\')[-1])
                break
    # Kernel call stubs (docs/phase6-linux.md: 282 stubs of four words, up to the end of .text).
    for f in c.starts:
        if f >= 0x8332F09C and f not in place:
            place[f] = ('import', 'Console kernel calls', '')
    # Inference.
    for _ in range(6):
        new = {}
        for f in c.starts:
            if f not in place and c.callers[f]:
                owners = {place[g][1] if g in place else None for g in c.callers[f]}
                if len(owners) == 1 and None not in owners:
                    new[f] = ('callers', owners.pop(), '')
        if not new:
            break
        place.update(new)
    placed = sorted(place)
    for f in c.starts:
        if f not in place:
            i = bisect.bisect(placed, f)
            if 0 < i < len(placed):
                a, b = placed[i - 1], placed[i]
                if place[a][1] == place[b][1] and b - a < 0x2000:
                    place[f] = ('between', place[a][1], '')
    return c, classes, place


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--csv', default=str(ROOT / 'build' / 'coverage.csv'))
    ap.add_argument('--find', help='print the functions whose name contains this')
    args = ap.parse_args()
    c, classes, place = build_map()
    done = native_done()
    size = {s: (c.starts[i + 1] if i + 1 < len(c.starts) else TEXT_END) - s for i, s in enumerate(c.starts)}
    if args.find:
        for f in c.starts:
            if f in place and args.find.lower() in place[f][2].lower():
                print(f'{f:08X} {size[f]:6d} {place[f][0]:8s} {place[f][1]:28s} {place[f][2]}')
        return
    with open(args.csv, 'w', newline='', encoding='utf-8') as out:
        writer = csv.writer(out)
        writer.writerow(['address', 'bytes', 'evidence', 'subsystem', 'name', 'native', 'state'])
        for f in c.starts:
            e, s, n = place.get(f, ('none', 'Unplaced', ''))
            writer.writerow([f'{f:08X}', size[f], e, s, n, *done.get(f, ('', ''))])
    strong = {'script', 'method', 'register', 'file', 'import'}
    rows = collections.defaultdict(lambda: [0, 0, 0, 0])
    for f in c.starts:
        e, s, _ = place.get(f, ('none', 'Unplaced', ''))
        r = rows[s]
        r[0] += e in strong
        r[1] += e not in strong
        r[2] += size[f]
        r[3] += done.get(f, ('', ''))[1] == 'verified'
    lines = ['| Subsystem | Functions by evidence | Inferred | Code, KB | Native, verified |', '| :--- | ---: | ---: | ---: | ---: |']
    for s, r in sorted(rows.items(), key=lambda kv: (kv[0] == 'Unplaced', -kv[1][2])):
        lines.append(f'| {s} | {r[0]:,} | {r[1]:,} | {r[2] // 1024:,} | {r[3]:,} |')
    total = [sum(r[k] for r in rows.values()) for k in range(4)]
    lines.append(f'| **All** | **{total[0]:,}** | **{total[1]:,}** | **{total[2] // 1024:,}** | **{total[3]:,}** |')
    print('\n'.join(lines))
    print(len(classes), 'classes;', collections.Counter(p[0] for p in place.values()))
    doc = ROOT / 'docs' / 'phase8-coverage.md'
    if doc.is_file():
        text = doc.read_text(encoding='utf-8')
        a, b = text.index('<!-- map -->') + 12, text.index('<!-- /map -->')
        doc.write_text(text[:a] + '\n' + '\n'.join(lines) + '\n' + text[b:], encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
