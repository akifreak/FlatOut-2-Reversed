#!/usr/bin/env python3
"""Update the reverse-engineering progress bars in README.md.

    progress.py [functions.tsv]      (default: build/ghidra/functions.tsv)

Counts the game functions that run as readable C (tools/recomp/readable_targets.sh) against all functions of
the exe, by number and by code size, and rewrites the block between the progress markers in README.md.
functions.tsv comes from tools/recomp/ghidra/DumpNames.java (address, name, source, size, first bytes).
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BEGIN, END = '<!-- progress:begin -->', '<!-- progress:end -->'
WIDTH = 30


def bar(part, whole):
    filled = round(WIDTH * part / whole)
    if part and not filled:
        filled = 1
    return '█' * filled + '░' * (WIDTH - filled)


def main():
    tsv = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build/ghidra/functions.tsv')
    targets = open(os.path.join(ROOT, 'tools/recomp/readable_targets.sh'), encoding='utf-8').read()
    readable = {int(a, 16) for a in re.findall(r'\bsub_([0-9A-Fa-f]{8})\b', targets)}

    count = size = done_size = 0
    named = 0
    found = set()
    for line in open(tsv, encoding='utf-8'):
        addr, name, _src, nbytes, _head = line.rstrip('\n').split('\t')
        va, nbytes = int(addr, 16), int(nbytes)
        count += 1
        size += nbytes
        named += not name.startswith('FUN_')
        if va in readable:
            done_size += nbytes
            found.add(va)
    missing = readable - found
    if missing:
        # Entry points the lifter splits off inside a Ghidra function: counted, but their bytes are not.
        print('no Ghidra function starts at: ' + ' '.join('sub_%08X' % a for a in sorted(missing)), file=sys.stderr)

    done = len(readable)
    block = '\n'.join([
        BEGIN,
        '| | Progress | Done |',
        '|---|---|---|',
        '| Readable C, by code size | `%s` | %.1f %% (%s of %s KB) |' % (
            bar(done_size, size), 100 * done_size / size, f'{done_size // 1000:,}', f'{size // 1000:,}'),
        '| Readable C, by function | `%s` | %.1f %% (%s of %s) |' % (
            bar(done, count), 100 * done / count, f'{done:,}', f'{count:,}'),
        '| Named (Ghidra database) | `%s` | %.1f %% (%s of %s) |' % (
            bar(named, count), 100 * named / count, f'{named:,}', f'{count:,}'),
        END,
    ])

    path = os.path.join(ROOT, 'README.md')
    text = open(path, encoding='utf-8').read()
    new = re.sub(re.escape(BEGIN) + '.*?' + re.escape(END), lambda _: block, text, flags=re.S)
    if new == text and BEGIN not in text:
        sys.exit('README.md has no %s ... %s block' % (BEGIN, END))
    if new != text:
        open(path, 'w', encoding='utf-8').write(new)
    print(block)


if __name__ == '__main__':
    main()
