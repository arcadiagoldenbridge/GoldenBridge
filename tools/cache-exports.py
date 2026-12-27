#!/usr/bin/env python3
"""List (or reverse-look-up) the exports of a shared-cache image.

usage: cache-exports.py <cache dir> <hex image base> [hex addr] [substring]
"""
import os, struct, sys

src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cache-disasm.py')).read()
ns = {'__name__': 'cd'}
exec(src.replace('\nmain()\n', '\n'), ns)
all_maps = ns['all_maps']


def rd(ms, a, n):
    for A, L, FO, P in ms:
        if A <= a and a + n <= A + L:
            with open(P, 'rb') as f:
                f.seek(FO + (a - A))
                return f.read(n)
    return None


def cmds(ms, base):
    mh = rd(ms, base, 0x40)
    magic, cpu, sub, ft, ncmds, sz = struct.unpack_from('<IiiIII', mh, 0)
    c = rd(ms, base + 32, sz)
    return c


def uleb(d, o):
    r = 0
    sh = 0
    while sh < 64:
        b = d[o]
        o += 1
        r |= (b & 0x7f) << sh
        if not b & 0x80:
            break
        sh += 7
    return r, o


def main():
    cdir = sys.argv[1]
    base = int(sys.argv[2], 16)
    ms = all_maps(cdir)
    c = cmds(ms, base)
    trie = None
    o = 0
    while o + 8 <= len(c):
        cmd, cs = struct.unpack_from('<II', c, o)
        if cmd in (0x80000033, 0x2, 0x80000022):
            if cmd == 0x80000033:
                do, ds = struct.unpack_from('<II', c, o + 8)
                trie = rd(ms, base + do, ds)
        o += cs
    if not trie:
        sys.exit('no exports trie (or unsupported)')
    out = []

    def walk(o, name, depth):
        if depth > 128 or o >= len(trie):
            return
        term, o = uleb(trie, o)
        if term:
            flags, q = uleb(trie, o)
            if not flags & 0x08:   # not reexport
                off, q2 = uleb(trie, q)
                addr = off if (flags & 3) == 2 else base + off
                out.append((addr, name))
        children = o + term
        if children >= len(trie):
            return
        n = trie[children]
        e = children + 1
        for _ in range(n):
            z = trie.index(0, e)
            sub = trie[e:z].decode('utf-8', 'replace')
            e = z + 1
            child, e = uleb(trie, e)
            walk(child, name + sub, depth + 1)

    walk(0, '', 0)
    if len(sys.argv) > 3 and sys.argv[3].startswith('0x'):
        want = int(sys.argv[3], 16)
        for a, n in out:
            if a == want:
                print('%#x %s' % (a, n))
        return
    pat = sys.argv[3] if len(sys.argv) > 3 else ''
    for a, n in sorted(out):
        if pat in n:
            print('%#x %s' % (a, n))


main()
