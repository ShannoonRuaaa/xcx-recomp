"""Turns a mod's .wasm into a library the game can load, or says why not, with the game's own code: this compiles runtime/wasm_build.c and
calls it. For the author of a mod, who gets the reason a module is refused without starting the game, and for tests.

    python tools/wasm_mod/build_mod.py MOD.wasm --clang CLANG [--check | --out DIR --wasm2c WASM2C [--sysroot DIR]]

--check is the first check alone (runtime/wasm_check.c); what is inside the functions is only looked at when the library is made.

Prints one line of JSON: {"ok": true, "library": path} or {"ok": false, "why": text}; exit 0 or 1.
"""
import argparse
import ctypes
import functools
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
R = ROOT / 'runtime'
WIN = os.name == 'nt'
SOURCES = [HERE / 'build_mod.c', *(R / f'{n}.c' for n in ('wasm_build', 'wasm_check', 'wasm_key', 'wasm_kit', 'sha256', 'platform/tool_run',
                                                         'platform/common', 'platform/win32' if WIN else 'platform/linux'))]


class Refused(Exception):
    pass


class Checked(ctypes.Structure):
    _fields_ = [('bytes', ctypes.POINTER(ctypes.c_uint8)), ('n', ctypes.c_size_t), ('imports', ctypes.c_int), ('exports', ctypes.c_uint64)]


def files():
    """All the builder is made of, with what runtime/wasm_kit.c puts into it."""
    kit = [(R / f).resolve() for f in re.findall('#embed "(.+)"', (R / 'wasm_kit.c').read_text(encoding='utf-8'))]
    return {*SOURCES, HERE / 'shim.c', *HERE.glob('*.inc'), *R.glob('wasm_*'), R / 'sha256.h', *(R / 'platform').glob('*.h'), *kit}


@functools.cache
def builder(clang):
    """The builder, compiled with this clang into build/wasm-builder/ and kept there until a file of it changes."""
    seen = files()
    key = hashlib.sha256(b''.join(p.read_bytes() for p in sorted(seen)) + str(clang).encode()).hexdigest()[:16]
    out = ROOT / 'build' / 'wasm-builder' / f'{key}{".dll" if WIN else ".so"}'
    if not out.is_file():
        out.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out.parent) as t:
            made = Path(t) / out.name
            env = dict(os.environ, PATH=str(Path(clang).parent) + os.pathsep + os.environ.get('PATH', ''))
            subprocess.run([clang, '-O2', '-std=gnu17', '-w', '-shared', '-DXCX_NO_TEST_HOOKS', '-I', R, *SOURCES, '-o', made,
                            *(['-static', '-Wl,--export-all-symbols', '-lbcrypt', '-lwinmm'] if WIN else ['-fPIC', '-lm', '-lpthread', '-ldl'])], check=True, env=env)
            try:
                os.replace(made, out)
            except PermissionError:   # Windows: another run made it first and has it loaded
                if not out.is_file():
                    raise
    return ctypes.CDLL(str(out))


def text(why):
    return why.value.decode('utf-8', 'replace')


def check(data, clang):
    """The module without its custom parts, or Refused."""
    lib, m, why = builder(clang), Checked(), ctypes.create_string_buffer(300)
    if not lib.wasm_check(data, ctypes.c_size_t(len(data)), ctypes.byref(m), why, ctypes.c_size_t(300)):
        raise Refused(text(why))
    return ctypes.string_at(m.bytes, m.n)   # its memory stays: a tool's run is short


def program(name):
    """Its full path, for a name on PATH or a path that may leave out .exe."""
    return Path(shutil.which(name) or name).resolve()


@functools.cache
def compiler(clang):
    """Names the compiler in a library's note and file name: letters and digits."""
    return 'clang-' + hashlib.sha256(subprocess.run([clang, '--version'], capture_output=True, check=True).stdout).hexdigest()[:16]


def build(wasm, out, clang, wasm2c, sysroot=None):
    """The library made of this file, in out. Refused with a sentence, whoever is to blame."""
    clang, wasm2c, out = program(clang), program(wasm2c), Path(out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    why = ctypes.create_string_buffer(400)
    a = [os.fspath(p).encode() for p in (Path(wasm).resolve(), out, clang, wasm2c, sysroot or '/', compiler(clang))]
    if not builder(clang).build_one(*a, why, ctypes.c_size_t(400)):
        raise Refused(text(why))
    name = ctypes.create_string_buffer(100)   # runtime/wasm_key.h
    if not builder(clang).wasm_key_note(hashlib.sha256(Path(wasm).read_bytes()).hexdigest().encode(), name):
        raise Refused('this PC has no key any more')
    return out / json.loads((out / name.value.decode()).read_text())['library']


# The smallest mod the game takes: a script with an "init" that does nothing.
SMALLEST = bytes.fromhex('0061736d01000000011b0560000060027f7f0060027f7f017f60037f7f7f017f60017f017f030201000504010101100606017f0141000b'
                         '07110204696e69740000066d656d6f727902000a040102000b')


def try_release(release, sysroot=None):
    """Makes that mod's library with a release folder's own Clang and wasm2c, as the game does: a release that leaves out a file they need
    fails here, not on a player's PC (tools/make_release.py, tools/make_release_linux.py). RuntimeError with the reason."""
    release, exe = Path(release).resolve(), '.exe' if WIN else ''
    with tempfile.TemporaryDirectory() as tmp:
        wasm = Path(tmp) / 'main.wasm'
        wasm.write_bytes(SMALLEST)
        name = 'LOCALAPPDATA' if WIN else 'XDG_DATA_HOME'   # its key goes with the folder (runtime/wasm_key.c)
        was = os.environ.get(name)
        os.environ[name] = str(Path(tmp).resolve())
        try:
            build(wasm, Path(tmp) / 'built', release / 'llvm' / 'bin' / f'clang{exe}', release / 'bin' / f'wasm2c{exe}', sysroot)
        except Refused as e:
            raise RuntimeError(f'the release makes no library of a mod: {e}') from None
        finally:
            if was is None:
                del os.environ[name]
            else:
                os.environ[name] = was


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('wasm')
    ap.add_argument('--clang', required=True)
    ap.add_argument('--check', action='store_true', help='only the first check, without wasm2c and the compiler')
    for a in ('--out', '--wasm2c', '--sysroot'):
        ap.add_argument(a)
    a = ap.parse_args()
    if not a.check and not (a.out and a.wasm2c):
        ap.error('--check, or --out and --wasm2c')
    try:
        if a.check:
            check(Path(a.wasm).read_bytes(), a.clang)
        print(json.dumps({'ok': True} if a.check else {'ok': True, 'library': str(build(a.wasm, a.out, a.clang, a.wasm2c, a.sysroot))}))
    except (Refused, OSError, subprocess.CalledProcessError) as e:
        print(json.dumps({'ok': False, 'why': str(e)}))
        sys.exit(1)


if __name__ == '__main__':
    main()
