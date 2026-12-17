"""Write runtime/builtin_mods_files.inc: the files of the mods built into xcx.exe (runtime/builtin_mods.c).

Each folder tools/data/builtin-mods/<id>/ is one mod: mod.json, library.ini and files/, which the runtime installs as
mods/<id>/romfs/ (the sources don't use the name romfs, which is kept for game files). Every file becomes one #embed,
so the build carries the bytes as they are in git. Run it after changing a built-in mod;
tests/builtin_mods_test.py fails while the .inc is not current.

    python tools/gen_builtin_mods.py [--check]
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / 'tools' / 'data' / 'builtin-mods'
OUT = ROOT / 'runtime' / 'builtin_mods_files.inc'
# mod_library.c valid_id: a-z first, then a-z 0-9 . _ -, at most 64, no dot at the end (Windows drops it)
ID = re.compile(r'^[a-z][a-z0-9._-]{0,63}(?<!\.)$')
# A path goes into a C string as it is: nothing that needs escaping, and nothing Windows can't name.
PATH_OK = re.compile(r'^[A-Za-z0-9._/ -]+$')
TOP = ('mod.json', 'library.ini')


def files():
    """(mod id, installed path, source path) for every built-in file, sorted."""
    out = []
    if not SOURCES.is_dir():
        return out
    for d in sorted(p for p in SOURCES.iterdir() if p.is_dir()):
        if not ID.match(d.name):
            raise SystemExit(f'{d.name}: not a valid mod id')
        for f in sorted(p for p in d.rglob('*') if p.is_file()):
            rel = f.relative_to(d).as_posix()
            if rel in TOP:
                inst = rel
            elif rel.startswith('files/'):
                inst = 'romfs/' + rel[len('files/'):]
            else:
                raise SystemExit(f'{d.name}/{rel}: a built-in mod holds mod.json, library.ini and files/ only')
            if not PATH_OK.match(rel):
                raise SystemExit(f'{d.name}/{rel}: use letters, digits and . _ - / and spaces in file names')
            out.append((d.name, inst, f.relative_to(ROOT).as_posix()))
        for need in TOP:
            if not (d / need).is_file():
                raise SystemExit(f'{d.name}: no {need}')
    return out


def render():
    lines = ['// Written by tools/gen_builtin_mods.py from tools/data/builtin-mods/: run it again after a change there.',
             '// Included by runtime/builtin_mods.c.', '']
    fs = files()
    for i, (_, _, src) in enumerate(fs):
        # The trailing 0 keeps an empty file's array valid; the size below leaves it out.
        lines += [f'static const unsigned char builtin_file_{i}[] = {{', f'#embed "../{src}"', '    , 0', '};']
    lines.append('static const BuiltinFile builtin_files[] = {')
    for i, (mod, inst, _) in enumerate(fs):
        lines.append(f'    {{"{mod}", "{inst}", builtin_file_{i}, sizeof builtin_file_{i} - 1}},')
    lines += ['    {0, 0, 0, 0}   // the end, and a valid array when no mod is built in', '};', f'#define BUILTIN_COUNT {len(fs)}', '']
    return '\n'.join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--check', action='store_true', help='exit 1 when the .inc is not current; write nothing')
    a = ap.parse_args()
    text = render()
    have = OUT.read_text(encoding='utf-8') if OUT.exists() else None
    if a.check:
        if have != text:
            print(f'{OUT.relative_to(ROOT)} is not current: run python tools/gen_builtin_mods.py')
            return 1
        return 0
    if have != text:
        OUT.write_text(text, encoding='utf-8', newline='\n')
        print(f'wrote {OUT.relative_to(ROOT)} ({text.count("#embed")} files)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
