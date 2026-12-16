#!/usr/bin/env python3
"""Rewrite ship definitions and catalogs (ydship/ydcomp JSON) in the compact layout agents read cheaply.

  python3 -B tools/craft_format.py FILE.json [...] [--check] [--width N]

Each value stays on one line when it fits the width (default 150); larger objects put one key per line and larger
lists one item per line. Key order and number spelling (1.2e6 stays 1.2e6) are kept, so the content digest that
yd-craft reports does not change. --check reports files that would change and exits 1.
"""
import json
import sys


class Num(str):
    """A number kept as it was written."""


def parse(text):
    return json.loads(text, parse_float=Num, parse_int=Num)


def flat(v):
    if isinstance(v, Num):
        return str(v)
    if isinstance(v, dict):
        return '{' + ', '.join(json.dumps(k) + ': ' + flat(x) for k, x in v.items()) + '}'
    if isinstance(v, list):
        return '[' + ', '.join(flat(x) for x in v) + ']'
    return json.dumps(v, ensure_ascii=False)


def render(v, indent, width, prefix=''):
    one = flat(v)
    if len(' ' * indent) + len(prefix) + len(one) <= width or not isinstance(v, (dict, list)) or not v:
        return one
    pad = ' ' * (indent + 1)
    if isinstance(v, dict):
        rows = [pad + json.dumps(k) + ': ' + render(x, indent + 1, width, json.dumps(k) + ': ') for k, x in v.items()]
        return '{\n' + ',\n'.join(rows) + '\n' + ' ' * indent + '}'
    rows = [pad + render(x, indent + 1, width) for x in v]
    return '[\n' + ',\n'.join(rows) + '\n' + ' ' * indent + ']'


def main(argv):
    width, check, files = 150, False, []
    it = iter(argv)
    for a in it:
        if a == '--check':
            check = True
        elif a == '--width':
            width = int(next(it))
        else:
            files.append(a)
    if not files:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    changed = 0
    for f in files:
        with open(f, encoding='utf-8') as h:
            old = h.read()
        new = render(parse(old), 0, width) + '\n'
        if new == old:
            continue
        changed += 1
        if check:
            print(f'{f}: not in compact layout')
        else:
            with open(f, 'w', encoding='utf-8') as h:
                h.write(new)
            print(f'{f}: {old.count(chr(10))} -> {new.count(chr(10))} lines')
    return 1 if check and changed else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
