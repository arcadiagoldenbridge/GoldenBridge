#!/usr/bin/env python3
"""Read a dyld shared cache's image table and mapping table.

usage: cache-lookup.py <cache main file> image <substring>...
       cache-lookup.py <cache main file> maps
"""
import struct, sys

def main():
    path = sys.argv[1]
    mode = sys.argv[2]
    with open(path, 'rb') as f:
        h = f.read(0x2000)
        u32 = lambda o: struct.unpack_from('<I', h, o)[0]
        u64 = lambda o: struct.unpack_from('<Q', h, o)[0]
        moff, mcount = u32(0x10), u32(0x14)
        soff, scount = u32(0x138), u32(0x13c)
        with_slide = soff and scount
        esz = 56 if with_slide else 32
        off = soff if with_slide else moff
        cnt = scount if with_slide else mcount
        start, size = u64(0xe0), u64(0xe8)
        maps = []
        for k in range(cnt):
            e = off + k * esz
            a, l, fo = u64(e), u64(e + 8), u64(e + 16)
            maps.append((a, l, fo))
        io, ic = u32(0x1c0), u32(0x1c4)
        if not ic:
            io, ic = u32(0x18), u32(0x1c)
        imgs = []
        for k in range(ic):
            e = io + k * 32
            a = u64(e)
            po = u32(e + 24)
            f.seek(po)
            name = b''
            while True:
                c = f.read(1)
                if not c or c == b'\0':
                    break
                name += c
            imgs.append((a, name.decode('utf-8', 'replace')))
    if mode == 'maps':
        print('start=%#x size=%#x' % (start, size))
        for a, l, fo in maps:
            print('%#018x %#010x fileoff %#x' % (a, l, fo))
        return
    pats = sys.argv[3:]
    print('start=%#x size=%#x images=%d' % (start, size, len(imgs)))
    for a, n in imgs:
        if not pats or any(p in n for p in pats):
            print('%#018x %s' % (a, n))

main()
