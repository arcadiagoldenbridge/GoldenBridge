#!/usr/bin/env python3
"""Find BL/B/BLAA instructions that target an address in the arm64e cache.

usage: cache-find-calls.py <cache dir> <hexaddr> [--all]
Scans every mapped executable region of the main file and its subcaches.
"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from importlib.machinery import SourceFileLoader
cd = SourceFileLoader('cd', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cache-disasm.py'))

# reuse the mapping parser without running main()
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cache-disasm.py')).read()
ns = {'__name__': 'cache_disasm'}
exec(src.replace('\nmain()\n', '\n'), ns)
all_maps = ns['all_maps']


def main():
    cdir = sys.argv[1]
    want = int(sys.argv[2], 16)
    ms = all_maps(cdir)
    hits = 0
    for a, l, fo, p in ms:
        if l > 0x40000000:
            continue
        with open(p, 'rb') as f:
            f.seek(fo)
            data = f.read(l)
        for off in range(0, len(data) - 3, 4):
            w = struct.unpack_from('<I', data, off)[0]
            pc = a + off
            if (w & 0xFC000000) == 0x94000000:
                imm = w & 0x3FFFFFF
                if imm & 0x2000000:
                    imm -= 0x4000000
                if pc + imm * 4 == want:
                    print('%#018x  BL %#x  (%s)' % (pc, want, p))
                    hits += 1
    print('%d hit(s)' % hits)


main()
