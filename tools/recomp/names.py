#!/usr/bin/env python3
"""Put the function names of the FlatOut-2-decomp Ghidra database into the lifted C.

    names.py <functions.tsv> <exe> <gen dir> [--check-only]

functions.tsv comes from tools/recomp/ghidra/DumpNames.java (address, name, source, size, first 16 bytes).
Every name that is not Ghidra's own FUN_xxxxxxxx is written as a comment line in front of the matching
`void sub_xxxxxxxx(void) {` in recomp_*.c:

    /* fo2name: PlayerProfile_Load */
    void sub_004A1230(void) {

The symbols stay sub_xxxxxxxx, since the runtime and the lifter's tables refer to them. Safe to run again:
old fo2name lines are replaced, and a file is only rewritten when its text changes (so the build does not
recompile what did not change). The database is for the GOG exe; the first bytes of every function are
compared with the exe being lifted first, and nothing is written if they do not match.
"""
import glob
import os
import re
import sys

import pefile


def load(tsv):
    funcs = {}
    for line in open(tsv, encoding='utf-8'):
        addr, name, _src, _size, head = line.rstrip('\n').split('\t')
        funcs[int(addr, 16)] = (name, head)
    return funcs


def check(funcs, exe):
    pe = pefile.PE(exe)
    base = pe.OPTIONAL_HEADER.ImageBase
    same = 0
    for va, (_name, head) in funcs.items():
        try:
            same += pe.get_data(va - base, 4).hex() == head[:8]
        except Exception:
            pass
    return same


def clean(name):
    # a name goes into a C comment: no comment terminator, no line break
    return name.replace('*/', '*_/').replace('\n', ' ').strip()


DEF = re.compile(r'^void sub_([0-9A-F]{8})\(void\) \{$')
TAG = re.compile(r'^/\* fo2name: .* \*/$')


def annotate(path, names):
    orig = open(path, encoding='utf-8', errors='surrogateescape').read()
    lines = orig.split('\n')
    lines = [l for l in lines if not TAG.match(l)]   # old names, wherever other passes moved them
    out, count = [], 0
    for line in lines:
        m = DEF.match(line)
        if m:
            name = names.get(int(m.group(1), 16))
            if name:
                out.append(f'/* fo2name: {name} */')
                count += 1
        out.append(line)
    text = '\n'.join(out)
    old = orig
    if text != old:
        with open(path, 'w', encoding='utf-8', errors='surrogateescape') as f:
            f.write(text)
    return count


def main():
    tsv, exe, gen = sys.argv[1:4]
    funcs = load(tsv)
    same = check(funcs, exe)
    print(f'{same} of {len(funcs)} functions have the same first bytes in {os.path.basename(exe)}')
    if same < 0.99 * len(funcs):
        sys.exit('the database does not belong to this exe: no names written')
    names = {va: clean(n) for va, (n, _h) in funcs.items() if not n.startswith('FUN_')}
    print(f'{len(names)} names')
    if '--check-only' in sys.argv:
        return
    total = sum(annotate(p, names) for p in sorted(glob.glob(os.path.join(gen, 'recomp_[0-9]*.c'))))
    print(f'{total} functions annotated')


if __name__ == '__main__':
    main()
