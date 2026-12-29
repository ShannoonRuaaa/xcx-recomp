"""Builds wasm2c, the program that makes C of a mod's .wasm (runtime/wasm_build.c runs it), as one file that needs nothing but the system's
C library.

    python tools/build_wasm2c.py [--cc CLANG++] [--out FILE] [-- EXTRA CLANG FLAGS]
    python tools/build_wasm2c.py --cc CLANG++ --out FILE -- --target=x86_64-linux-gnu --sysroot=DIR -fuse-ld=lld    (for Linux)

WABT's own wasm2c needs OpenSSL's libcrypto and Microsoft's C++ runtime. This one is WABT's code unmodified, with the SHA-256
WABT carries itself (picosha2) and the C++ library linked in: on Windows it imports only KERNEL32 and the UCRT, on Linux glibc's libraries.
The WABT files are in deps/wabt/pristine, each pinned by SHA-256 in deps/wabt/pins.json; deps/wabt/wabt/ is ours. The
build checks every pin first and stops on a mismatch.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEP = ROOT / 'deps' / 'wabt'
VERSION = '1.0.42'
EXE = '.exe' if os.name == 'nt' else ''
SHARED = ['include', 'third_party/picosha2']


def check_pins():
    """Every pinned file has its hash and no unpinned file sits beside them; raises ValueError otherwise."""
    pins = json.loads((DEP / 'pins.json').read_text(encoding='utf-8'))
    for name, digest in pins['files'].items():
        path = DEP / name
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f'WABT pin mismatch: {name}')
    extra = {p.relative_to(DEP).as_posix() for p in (DEP / 'pristine').rglob('*') if p.is_file()} - set(pins['files'])
    if extra:
        raise ValueError(f'WABT files without a pin: {", ".join(sorted(extra))}')


def units():
    src = DEP / 'pristine' / 'src'
    return sorted(p for p in src.rglob('*') if p.suffix in ('.cc', '.c'))


def commands(cxx, out, objs, extra=()):
    """The compiler runs: WABT's files as they are (their warnings are upstream's), then the link."""
    pristine = DEP / 'pristine'
    linux = any('linux' in str(e) for e in extra) or os.name != 'nt'
    base = [str(cxx), '-O2', '-w', '-std=c++20', '-fno-exceptions', '-fno-rtti', '-ffunction-sections', '-fdata-sections', '-I', str(DEP),
            *(x for d in SHARED for x in ('-I', str(pristine / d))), *map(str, extra)]
    if linux:
        base += ['-fstack-protector-strong', '-D_FORTIFY_SOURCE=2']
    base += ['-include', 'wabt/older_libstdcxx.h']
    made = [(u, objs / f'{i}.o') for i, u in enumerate(units())]
    link = [str(cxx), *map(str, extra), *(str(o) for _, o in made), *(['-static-libstdc++', '-static-libgcc'] if linux else ['-static']), '-Wl,--gc-sections', '-Wl,-s', '-o', str(out)]
    return [base + ['-x', 'c++', '-c', str(u), '-o', str(o)] for u, o in made] + [link]


def build(cxx, out, extra=(), env=None):
    """Compiles wasm2c to out with the clang++ cxx; returns out. ValueError on a pin mismatch, RuntimeError with the compiler's
    output when the build fails."""
    check_pins()
    out = Path(out).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(f'{out.name}.{os.getpid()}.{threading.get_ident()}.part')   # two builds at once don't share it
    with tempfile.TemporaryDirectory(dir=out.parent, prefix='.wasm2c-obj-') as objs:
        *compiles, link = commands(cxx, tmp, Path(objs), extra)
        run = lambda cmd: subprocess.run(cmd, capture_output=True, text=True, errors='replace', env=env)
        with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
            results = list(pool.map(run, compiles))
        for r in results + [None]:
            r = r or run(link)   # linked only once every compile worked
            if r.returncode:
                tmp.unlink(missing_ok=True)
                raise RuntimeError((r.stdout + r.stderr).strip()[-4000:])
    os.replace(tmp, out)
    return out


def smoke(exe):
    """Runs a built wasm2c on the smallest module there is; RuntimeError when it is not the version we build or makes no C."""
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / 'm.wasm').write_bytes(b'\0asm\1\0\0\0')
        said = subprocess.run([str(exe), '--version'], capture_output=True, text=True).stdout.strip()
        r = subprocess.run([str(exe), 'm.wasm', '-n', 'mod', '-o', 'm.c'], cwd=tmp, capture_output=True, text=True)
        if said != VERSION or r.returncode or 'wasm2c_mod_instantiate' not in (Path(tmp) / 'm.c').read_text():
            raise RuntimeError(f'wasm2c does not work: version {said!r}, {r.stdout}{r.stderr}')


def copy_license(licenses):
    """WABT's license, and that of the SHA-256 in wasm2c, into a release's licenses/."""
    Path(licenses).mkdir(parents=True, exist_ok=True)
    shutil.copy2(DEP / 'pristine' / 'third_party' / 'picosha2' / 'LICENSE', Path(licenses) / 'picosha2-LICENSE.txt')
    shutil.copy2(DEP / 'LICENSE', Path(licenses) / 'wabt-LICENSE.txt')


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--cc', default='clang++', help='clang++ to build with (default: clang++ on PATH)')
    ap.add_argument('--out', type=Path, default=ROOT / 'build' / 'wasm2c' / ('wasm2c' + EXE))
    ap.add_argument('extra', nargs='*', help='more clang flags, after --')
    args = ap.parse_args()
    try:
        print(build(args.cc, args.out, args.extra))
    except (ValueError, RuntimeError) as e:
        sys.exit(str(e))


if __name__ == '__main__':
    main()
