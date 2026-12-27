#!/usr/bin/env python3
"""Disassemble arm64e shared-cache bytes at an unslid address.

usage: cache-disasm.py <cache dir> <hexaddr> [count] [--sym]
       cache-disasm.py <cache dir> --sym <hexaddr>   (export name at address)
Scans the main cache file and its subcaches for the mapping that holds the
address, then prints arm64e instructions from there.
"""
import os, struct, sys

CACHE = 'dyld_shared_cache_arm64e'


def subcache_files(main):
    with open(main, 'rb') as f:
        h = f.read(0x2000)
        u32 = lambda o: struct.unpack_from('<I', h, o)[0]
        sco, scn = u32(0x188), u32(0x18c)
        moff = u32(0x10)
        v2 = moff > 0x1c8
        names = []
        for k in range(scn):
            eo = sco + k * (56 if v2 else 24)
            f.seek(eo + 24)
            s = f.read(32) if v2 else b'.%d' % (k + 1)
            names.append(main + s.split(b'\0')[0].decode())
    return names


def mappings(path):
    out = []
    with open(path, 'rb') as f:
        h = f.read(0x2000)
        if len(h) < 0x200 or not h.startswith(b'dyld_v1  arm64e'):
            return out
        u32 = lambda o: struct.unpack_from('<I', h, o)[0]
        u64 = lambda o: struct.unpack_from('<Q', h, o)[0]
        moff, mcount = u32(0x10), u32(0x14)
        soff, scount = u32(0x138), u32(0x13c)
        if soff and scount:
            cnt, esz, off = scount, 56, soff
        else:
            cnt, esz, off = mcount, 32, moff
        f.seek(off)
        tab = f.read(cnt * esz)
        for k in range(cnt):
            a, l, fo = struct.unpack_from('<QQQ', tab, k * esz)
            out.append((a, l, fo, path))
    return out


def all_maps(cdir):
    main = os.path.join(cdir, CACHE)
    ms = mappings(main)
    for p in subcache_files(main):
        ms += mappings(p)
    return ms


def read_at(ms, addr, n):
    for a, l, fo, p in ms:
        if a <= addr and addr + n <= a + l:
            with open(p, 'rb') as f:
                f.seek(fo + (addr - a))
                return f.read(n)
    return None


def exports(cdir):
    """name -> addr from the main cache's images (only exported names)."""
    main = os.path.join(cdir, CACHE)
    res = {}
    with open(main, 'rb') as f:
        h = f.read(0x2000)
        u32 = lambda o: struct.unpack_from('<I', h, o)[0]
        io, ic = u32(0x1c0), u32(0x1c4)
        f.seek(io)
        tab = f.read(ic * 32)
    for k in range(ic):
        a = struct.unpack_from('<Q', tab, k * 32)[0]
        res.setdefault(a, '')
    return res


def main():
    cdir = sys.argv[1]
    ms = all_maps(cdir)
    if '--sym' in sys.argv:
        addr = int(sys.argv[sys.argv.index('--sym') + 1], 16)
        # reverse export lookup is not parsed here; just name the image
        for a, l, fo, p in ms:
            if a <= addr < a + l:
                print('mapping %#x-%#x file %s+%#x' % (a, a + l, p, fo + addr - a))
        return
    addr = int(sys.argv[2], 16)
    count = int(sys.argv[3]) if len(sys.argv) > 3 and not sys.argv[3].startswith('-') else 40
    from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    data = read_at(ms, addr, count * 4)
    if data is None:
        sys.exit('address %#x is not in a mapping' % addr)
    for i in md.disasm(data, addr):
        print('%#018x  %-8s %s' % (i.address, i.mnemonic, i.op_str))


main()
