#!/usr/bin/env python3
"""The engine's live objects, from a memory file that the reference build wrote (--save-memory FILE).

  python tools/live_objects.py MEMORY                  how many objects of each class
  python tools/live_objects.py MEMORY --layouts OUT    where each variable of each class and structure sits
  python tools/live_objects.py MEMORY --values OUT     all objects with their values, as NativeHeadless --values writes them

The layouts are what NativeLayoutTest compares its own with. The offsets used here are the title's own:
  UObject        +4 index, +40 outer, +44 name, +52 class     sub_8233ED00 (execIsA), sub_8231AE78
  UField         +60 next                                     sub_8231AE78: lwz r31,60(r31)
  UStruct        +64 parent, +68 first child, +72 size, +88 alignment   the same: stw r10,72(r20) / stw r11,88(r20)
  UProperty      +64 count, +68 element size, +72 flags, +84 offset     sub_8237B2E8 (UByteProperty::Link)
  UBoolProperty  +116 bit                                     sub_8237C7C8: stw r9,116(r31)
  names          pointers at the word 0x837BEB08; an entry is index * 2 + wide, next, text     sub_82362B38
"""
import argparse, collections, struct

NAMES = 0x837BEB08      # lis r11,-31876 / lwz r11,-5368(r11)


class Memory:
    def __init__(self, path):
        data = open(path, 'rb').read()
        self.blocks, at = [], 0
        while at < len(data):
            start, size = struct.unpack_from('>II', data, at)
            self.blocks.append((start, size, at + 8))
            at += 8 + size
        self.data = data
        self.image = self.blocks[0][:2]
        self.blocks.sort()
        self.starts = [b[0] for b in self.blocks]

    def at(self, address, size=4):
        from bisect import bisect_right
        i = bisect_right(self.starts, address) - 1
        if i >= 0:
            start, length, offset = self.blocks[i]
            if address + size <= start + length:
                return offset + address - start
        return None

    def word(self, address):
        at = self.at(address)
        return None if at is None else struct.unpack_from('>I', self.data, at)[0]

    def name(self, index, number=0):
        table = self.word(NAMES)
        entry = self.word(table + 4 * index)
        at = self.at(entry, 12) if entry else None
        if at is None:
            return None
        if struct.unpack_from('>I', self.data, at)[0] >> 1 != index:
            return None
        if self.data[at + 3] & 1:
            end = at + 8
            while self.data[end:end + 2] != b'\0\0':
                end += 2
            text = self.data[at + 8:end].decode('utf-16-be')
        else:
            text = self.data[at + 8:self.data.index(b'\0', at + 8)].decode('latin-1')
        return text + ('_%d' % (number - 1) if number else '')


class Objects:
    def __init__(self, memory):
        self.m = memory
        self.known = {}
        # Every object knows its own index in the engine's list, so the list is the array where they agree.
        self.table, self.count = self.find()

    def find(self):
        m = self.m
        image = m.image
        for a in range(0x837B0000, image[0] + image[1] - 12, 4):
            table, count, room = (m.word(a + k) for k in (0, 4, 8))
            if not (10000 < count <= room < 1000000) or m.at(table, 4 * count) is None:
                continue
            good = total = 0
            for i in range(0, count, max(1, count // 200)):
                p = m.word(table + 4 * i)
                if p:
                    total += 1
                    good += m.word(p + 32) == i or m.word(p + 4) == i
            if total and good * 10 > total * 9:
                return table, count
        raise SystemExit('no list of objects found')

    def all(self):
        for i in range(self.count):
            p = self.m.word(self.table + 4 * i)
            if p:
                yield p

    def name(self, p):
        return self.m.name(self.m.word(p + 44), self.m.word(p + 48))

    def kind(self, p):
        return self.name(self.m.word(p + 52))

    def path(self, p):
        parts = []
        while p:
            parts.append(self.name(p))
            p = self.m.word(p + 40)
        return '.'.join(reversed(parts))

    def layouts(self):
        m = self.m
        for p in self.all():
            kind = self.kind(p)
            if kind not in ('Class', 'ScriptStruct', 'Function', 'State'):
                continue
            yield 'type %s %s %d %d' % (kind, self.path(p), m.word(p + 72), m.word(p + 88))
            child = m.word(p + 68)
            while child:
                c = self.kind(child)
                if c.endswith('Property'):
                    yield ' %s %s %d %d %d %08X' % (c, self.name(child), m.word(child + 84), m.word(child + 68), m.word(child + 64), m.word(child + 116) if c == 'BoolProperty' else 0)
                child = m.word(child + 60)

    def text(self, p):
        """An engine string: characters, count with the closing zero, room."""
        data, count = self.m.word(p), self.m.word(p + 4)
        if not count:
            return ''
        at = self.m.at(data, 2 * count)
        return self.m.data[at:at + 2 * count - 2].decode('utf-16-be', 'replace')

    def variables(self, type_):
        """(name, kind, offset, element size, count, flags, bit or detail, property) of a type and its parents."""
        if type_ not in self.known:
            m, out, t = self.m, [], type_
            while t:
                child = m.word(t + 68)
                while child:
                    kind = self.kind(child)
                    if kind.endswith('Property'):
                        flags = m.word(child + 72) << 32 | m.word(child + 76)
                        out.append((self.name(child), kind, m.word(child + 84), m.word(child + 68), m.word(child + 64), flags, m.word(child + 116), child))
                    child = m.word(child + 60)
                t = m.word(t + 64)
            self.known[type_] = out
        return self.known[type_]

    def values(self, type_, p, prefix='', flags=0):
        """Every value that is not zero, empty or none, as NativePackageList --defaults prints it, with the flags of all
        variables it is in."""
        for name, kind, offset, size, count, own, detail, _ in self.variables(type_):
            for i in range(count):
                yield from self.value(kind, detail, size, p + offset + i * size, prefix + name + ('[%d]' % i if count > 1 else ''), flags | own)

    def value(self, kind, detail, size, p, at, flags):
        m = self.m
        if kind == 'StructProperty':
            yield from self.values(detail, p, at + '.', flags)
            return
        if kind == 'ArrayProperty':
            data, count = m.word(p), m.word(p + 4)
            if count:
                yield at + '#', str(count), flags
                inner = self.kind(detail)
                size = m.word(detail + 68)
                for i in range(count):
                    yield from self.value(inner, m.word(detail + 116), size, data + i * size, '%s[%d]' % (at, i), flags | m.word(detail + 72) << 32 | m.word(detail + 76))
            return
        if kind == 'MapProperty':
            return
        zero = ('0', '00000000', 'None', '""', 'None:None')
        if kind == 'ByteProperty':
            v = str(m.data[m.at(p, 1)])
        elif kind == 'IntProperty':
            v = str(struct.unpack_from('>i', m.data, m.at(p))[0])
        elif kind == 'BoolProperty':
            v = str(int(bool(m.word(p) & detail)))
        elif kind == 'FloatProperty':
            v = '%08x' % m.word(p)
        elif kind == 'NameProperty':
            v = m.name(m.word(p), m.word(p + 4))
        elif kind == 'StrProperty':
            v = '"' + ''.join(c if 32 <= ord(c) < 127 else '?' for c in self.text(p)) + '"'
        elif kind == 'DelegateProperty':
            v = (self.path(m.word(p)) or 'None') + ':' + m.name(m.word(p + 4), m.word(p + 8))
        else:
            v = self.path(m.word(p)) or 'None'
        if v not in zero:
            yield at, v, flags

    def defaults(self):
        for p in self.all():
            path = self.path(p)
            if '.Default__' in path:
                yield path, self.kind(p), self.values(self.m.word(p + 52), p)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('memory')
    parser.add_argument('--layouts')
    parser.add_argument('--values')
    a = parser.parse_args()
    objects = Objects(Memory(a.memory))
    if a.layouts:
        lines = list(objects.layouts())
        open(a.layouts, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
        print('%d types, %d variables' % (sum(l[0] != ' ' for l in lines), sum(l[0] == ' ' for l in lines)))
        return
    if a.values:
        with open(a.values, 'w', encoding='utf-8', newline='\n') as out:
            for p in objects.all():
                try:
                    lines = ['object %s %s' % (objects.path(p), objects.path(objects.m.word(p + 52)))]
                    lines += [' %s %s' % (at, value) for at, value, _ in objects.values(objects.m.word(p + 52), p)]
                except (TypeError, AttributeError):  # one that was half gone when the memory was written
                    continue
                out.write('\n'.join(lines) + '\n')
        return
    kinds = collections.Counter(objects.kind(p) for p in objects.all())
    print(sum(kinds.values()), 'objects')
    for kind, n in kinds.most_common(40):
        print('%8d %s' % (n, kind))


if __name__ == '__main__':
    main()
