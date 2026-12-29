"""Makes the main.wasm of our own script mods (tools/data/builtin-mods/<id>/main.c), and proves that each one in the repository
is made of the main.c beside it.

    python tools/wasm_mod/make_ours.py [ID ...] --zig ZIG [--check]

A player's PC gets the .wasm, a reviewer reads the .c, so the two have to be the same thing. One exact compiler makes them, Zig
VERSION (its own Clang and linker, one download for each system: https://ziglang.org/download/), with the flags below. The same source gives the
same bytes with it, whatever the folder or the PC is called. --check writes nothing: it compiles again and compares, exit 1 with a line for each
one that differs. tests/kill_chain_test.py does the same where that compiler is (XCX_WASM_CC=<zig>), and checks MADE everywhere.

MADE keeps the SHA-256 of both files as they were made, so a main.c changed without a new main.wasm is found with no compiler at all.
A change to FLAGS or mod_api.h is found by --check.
"""
import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
MODS = HERE.parent / 'data' / 'builtin-mods'
MADE = HERE / 'ours.json'
VERSION = '0.17.1'
FLAGS = ['-target', 'wasm32-freestanding', '-O2', '-Wall', '-Werror', '-nostdlib', '-fno-sanitize=all', '-Wl,--no-entry', '-Wl,-z,stack-size=8192',
         '-Wl,--initial-memory=65536', '-Wl,--max-memory=131072', '-Wl,--strip-all', '-I', str(HERE)]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def source(mod):
    """main.c with the line ends the repository keeps, whatever this checkout made of them."""
    return (MODS / mod / 'main.c').read_bytes().replace(b'\r\n', b'\n')


def ours():
    return sorted(p.parent.name for p in MODS.glob('*/main.c'))


def is_ours(zig):
    """Whether zig is the one compiler these files are made with."""
    try:
        return subprocess.run([zig, 'version'], capture_output=True, text=True).stdout.strip() == VERSION
    except OSError:   # not there, or not a program
        return False


def compiled(mod, zig):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
        c, out = Path(d) / 'main.c', Path(d) / 'main.wasm'
        c.write_bytes(source(mod))
        subprocess.run([zig, 'cc', *FLAGS, str(c), '-o', str(out)], check=True)
        return out.read_bytes()


def stale(mod, made=None):
    """Why main.wasm is not the one recorded for this main.c, else None."""
    row = (made if made is not None else json.loads(MADE.read_text(encoding='utf-8'))).get(mod)
    if not row:
        return f'{mod}: not in {MADE.name}: run tools/wasm_mod/make_ours.py'
    if row['main.c'] != sha(source(mod)):
        return f'{mod}: main.c was changed after main.wasm was made: run tools/wasm_mod/make_ours.py'
    if row['main.wasm'] != sha((MODS / mod / 'main.wasm').read_bytes()):
        return f'{mod}: main.wasm is not the file that was made of main.c'
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('mods', nargs='*', metavar='ID', help='without any, every mod of ours with a main.c')
    ap.add_argument('--zig', required=True, help=f'the compiler: zig {VERSION}')
    ap.add_argument('--check', action='store_true', help='write nothing, compare')
    a = ap.parse_args()
    if not is_ours(a.zig):
        sys.exit(f'{a.zig} was not found or is not Zig {VERSION}: another version gives other bytes')
    made = json.loads(MADE.read_text(encoding='utf-8')) if MADE.is_file() else {}
    wrong = []
    for mod, new in [(m, compiled(m, a.zig)) for m in a.mods or ours()]:   # all compile before one is written
        if a.check:
            old = (MODS / mod / 'main.wasm').read_bytes()
            why = stale(mod, made) or (None if new == old else f'{mod}: main.wasm is {sha(old)}, main.c makes {sha(new)}')
            wrong += [why] if why else []
        else:
            (MODS / mod / 'main.wasm').write_bytes(new)
            made[mod] = {'main.c': sha(source(mod)), 'main.wasm': sha(new)}
        print(f'{mod}: {len(new)} bytes, {sha(new)}')
    if not a.check:
        MADE.write_text(json.dumps(dict(sorted(made.items())), indent=2) + '\n', encoding='utf-8', newline='\n')
    for w in wrong:
        print(w, file=sys.stderr)
    return bool(wrong)


if __name__ == '__main__':
    sys.exit(main())
