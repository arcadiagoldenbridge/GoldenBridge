#!/usr/bin/env python3
"""Name a shared-cache address from an image's LC_SYMTAB.

usage: cache-sym.py <cache dir> <hexaddr>...
Prints the owning symbol (nearest symbol at or below the address) and offset.
"""
import os, struct, sys

src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cache-disasm.py')).read()
ns = {'__name__': 'cd'}
exec(src.replace('\nmain()\n', '\n'), ns)
all_maps = ns['all_maps']


def hdr_for(ms, addr):
    for a, l, fo, p in ms:
        if a <= addr < a + l:
            with open(p, 'rb') as f:
                f.seek(fo + (addr - a))
                return f.read(0x1000), p, fo + (addr - a)
    return None


def main():
    cdir = sys.argv[1]
    ms = all_maps(cdir)
    for arg in sys.argv[2:]:
        addr = int(arg, 16)
        got = hdr_for(ms, addr)
        if not got:
            print('%#x: not in a mapping' % addr)
            continue
        h, p, off_in_file = got
        # find the image header: walk back to a mach header in the same mapping
        mg = next(m for m in ms if m[0] <= addr < m[0] + m[1])
        with open(p, 'rb') as f:
            f.seek(mg[1] * 0 - 0)
        # locate image containing addr from the image table
        with open(os.path.join(cdir, 'dyld_shared_cache_arm64e'), 'rb') as f:
            hh = f.read(0x2000)
            u32 = lambda o: struct.unpack_from('<I', hh, o)[0]
            io, ic = u32(0x1c0), u32(0x1c4)
            f.seek(io)
            tab = f.read(ic * 32)
        best = None
        for k in range(ic):
            a = struct.unpack_from('<Q', tab, k * 32)[0]
            if a <= addr and (best is None or a > best):
                best = a
        hdr = hdr_for(ms, best)
        if not hdr:
            print('%#x: image %#x not mapped' % (addr, best))
            continue
        with open(hdr[1], 'rb') as f:
            f.seek(hdr[2])
            mh = f.read(32)
            magic, cpu, sub, filetype, ncmds, sizeofcmds = struct.unpack('<IiiIII', mh[:24])
            cmds = f.read(sizeofcmds)
        syms = None
        o = 0
        while o + 8 <= len(cmds):
            cmd, cmdsize = struct.unpack_from('<II', cmds, o)
            if cmd == 0x2:
                symoff, nsyms, stroff, strsize = struct.unpack_from('<IIII', cmds, o + 8)
                syms = (symoff, nsyms, stroff, strsize, hdr[1])
            o += cmdsize
        if not syms:
            print('%#x: image %#x has no LC_SYMTAB' % (addr, best))
            continue
        symoff, nsyms, stroff, strsize, sp = syms
        with open(sp, 'rb') as f:
            f.seek(symoff)
            st = f.read(nsyms * 16)
            f.seek(stroff)
            strs = f.read(strsize)
        cands = []
        for k in range(nsyms):
            n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from('<IBBHQ', st, k * 16)
            if not n_value or n_value > addr:
                continue
            nm = strs[n_strx:strs.find(b'\0', n_strx)].decode('utf-8', 'replace')
            cands.append((n_value, nm))
        if not cands:
            print('%#x: no symbol below it in image %#x' % (addr, best))
            continue
        v, nm = max(cands)
        print('%#x = %s+%#x (image %#x)' % (addr, nm, addr - v, best))


main()
