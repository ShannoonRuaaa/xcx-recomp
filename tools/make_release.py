"""Assemble the release folder of docs/installer.md ("Release layout") from pinned downloads.

    .venv-py314\\Scripts\\python tools\\make_release.py --out build/release/XCX-Setup [--zip build/release/XCX-Setup-<version>-windows.zip]
    .venv-py314\\Scripts\\python tools\\make_release.py --out build/release/XCX-Setup --from ..\\..\\totk-pc-recomp
    .venv-py314\\Scripts\\python tools\\make_release.py --out build/release/XCX-Setup --prove

Needs Python 3.14 (tarfile reads the MSYS2 .zst packages), uv on PATH and network access on the first run. Downloads are
cached in toolchain/release-dl/ and checked against the sha256 in PINS; a mismatch stops the build. The folder holds:

    python/    python.org embeddable 3.14.9 + the packages of tools/requirements-installer.txt + tkinter (the Tcl/Tk 9.0
               files come out of the python.org installer's own component MSI, unpacked with msiexec /a and expand.exe;
               the installer is never run)
    llvm/      llvm-mingw, x86_64 only, the files clang and lld need to compile and link xcx.exe
    runtime/   libxcxrt.a and libxcxrt-v2.a (build_game.py --make-runtime-lib with llvm/, --cpu x86-64-v3 and -v2), the
               runtime headers, romfs.c, patches.c and mod_menu_adapter.c (compiled per install),
               deps/ (headers and import libraries of SDL3, Opus, libvpx, Vulkan and VMA)
    bin/       xcx_xlate.exe (+ .id), xcx-unpack.exe (tools/build_unpack.py), SDL3.dll (upstream),
               libopus-0.dll, ninja.exe, wasm2c.exe (tools/build_wasm2c.py; the game runs it on mods, docs/wasm-mods.md)
    mods/      our mods' folders as the setup installs them (installer/mod_folders.py), from tools/data/builtin-mods
    recomp/, tools/, data/, installer/, licenses/, THIRD_PARTY_NOTICES.md, xcx.ini.example, docs/mods/, public API references and examples/mods/
    VERSION    the repository's VERSION plus the commit, 0.1.0+973c626 (VERSION alone outside a git checkout); the
               installer's release string
    XCX-Setup.exe  installer/launcher/launcher.c built with llvm/ (-mwindows): starts python/pythonw.exe -m installer.gui

--from DIR takes python/, llvm/, runtime/deps/, bin/ and licenses/ from an unpacked earlier release (an XCX Recomp
release, or the TotK Recomp release whose bin/totk_xlate.exe is the same translator) instead of downloading and
unpacking them; runtime/, the sources and the launcher are still built from this checkout.

Assembling the folder reads no game files, so it runs on a CI runner (.github/workflows/release.yml), after
tools/build_xlate.py: libxcxrt.a takes the module layout from tools/runtime-layout.

--prove compiles generated/upd and links build/release-check/xcx.exe with nothing but the folder's python/, llvm/,
runtime/ and bin/ (PATH holds the Windows system directory and those), then runs the four probes there. It needs a
generated/upd and build/extracted/upd from the usual game build (they are read, nothing is written to them), so it is a
local step, never CI's. It takes an existing folder: one unpacked from a CI build works.

The folder contains nothing derived from the game: check_content runs over it before the script finishes. Then the
folder's own python runs a check-only installer pass (no game files: it must get through the release, toolchain and host
checks and stop at the missing game files) and the window's --selftest.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_content  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
MAIN_ROOT = (ROOT / 'build').resolve().parent   # build/, generated/, toolchain/ and refs/ are junctions in a worktree
DL = MAIN_ROOT / 'toolchain' / 'release-dl'
WORK = MAIN_ROOT / 'toolchain' / 'release-work'   # unpacked downloads

MSYS2 = 'https://repo.msys2.org/mingw/ucrt64/'
SDL_VERSION = '3.4.18'
LLVM_VERSION = '20261020'
# name: (url, sha256)
PINS = {
    'python-embed': ('https://www.python.org/ftp/python/3.14.9/python-3.14.9-embed-amd64.zip',
                     '3c01d7cfc666f746a6f064f60fb2156ab0ec464d3d738ab796371a46a9bb24a2'),
    'python-installer': ('https://www.python.org/ftp/python/3.14.9/python-3.14.9-amd64.exe',
                         'a247a0b612244a803f507b39fb7121e3602e4160d59c3b99d98e735289c53394'),
    'llvm-mingw': (f'https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_VERSION}/'
                   f'llvm-mingw-{LLVM_VERSION}-ucrt-x86_64.zip',
                   'fd5462b7f5d93b2ff981fcd3f9c7e427e47f3203c64ea91c27bcc444eebd74cd'),
    'sdl3-dll': (f'https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL3-{SDL_VERSION}-win32-x64.zip',
                 '75c2c0fc74e7d1206aaedc22893a35887332f4f85f5c8b74fddc10d177985f2c'),
    'sdl3-devel': (f'https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL3-devel-{SDL_VERSION}-mingw.tar.gz',
                   '049b9dd711e3fb3f8d84feb998dfec54a75e17cf539c4a80ff4d058d839771cf'),
    'ninja': ('https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip',
              '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65'),
    'opus': (MSYS2 + 'mingw-w64-ucrt-x86_64-opus-1.6.1-2-any.pkg.tar.zst',
             'bb114bcf26225f50f874497ebfd6b8224fff2a20bda3f8ee45cd07ce5f02657b'),
    'libvpx': (MSYS2 + 'mingw-w64-ucrt-x86_64-libvpx-1.17.0-1-any.pkg.tar.zst',
               '8ff6919dbb88ea26ce28d22fd81d6f0d6e200cf56a4dd81ffc2d33124fe98024'),
    'libvpx-src': ('https://github.com/webmproject/libvpx/archive/refs/tags/v1.17.0.tar.gz',   # LICENSE and PATENTS only
                   '1020f184046187baa2985dbde38e0691f49c44088bca7a1842b0236c6081dc0a'),
    'vulkan-headers': (MSYS2 + 'mingw-w64-ucrt-x86_64-vulkan-headers-1~1.4.363.0-1-any.pkg.tar.zst',
                       'be602b2657cace531316e78b1eda4087e8f7f84ebb877f08fba198a2db06406a'),
    'vulkan-loader': (MSYS2 + 'mingw-w64-ucrt-x86_64-vulkan-loader-1~1.4.363.0-1-any.pkg.tar.zst',   # import library only
                      '065076fe13d39ab97eea4740596426d5ae741b5044e48e1c9495d04835c92dbe'),
    'vma': (MSYS2 + 'mingw-w64-ucrt-x86_64-vulkan-memory-allocator-3.4.0-1-any.pkg.tar.zst',
            '44c81162337915afecda3185f66fd98268a54454580b2717080c9dfef57fe781'),
    'zstd': (MSYS2 + 'mingw-w64-ucrt-x86_64-zstd-1.5.7-2-any.pkg.tar.zst',   # static libzstd.a (rom_archive.c, bdat_merge_serve.c, map_overlay.c, glyph_art.c)
             'dbdb8427280046a2b41697780aa4c52983b708082b0da4755951dc3bea96ca89'),
}
# The component MSI inside the python.org installer that carries Tcl/Tk and tkinter (Burn names its payloads a0..a27).
TCLTK_PAYLOAD = ('a12', 'ac87609db3f715404dd41a989c2f1706ea1512f3d86217f938d11c63af8eb505')
SDL3_DLL_SHA256 = '2b4b128d8d510cc2d442693cf848c050d700d43dc667afe9e5fd82b0570d667e'   # SDL3.dll inside the SDL zip

# llvm-mingw: what clang and lld need to compile and link xcx.exe for x86_64-w64-mingw32 (dynamic LLVM, libc++, compiler-rt).
LLVM_BIN = {'clang.exe', 'clang++.exe', 'clang-23.exe', 'ld.lld.exe', 'llvm-ar.exe', 'llvm-ranlib.exe', 'llvm-nm.exe',
            'llvm-objdump.exe', 'llvm-objcopy.exe', 'llvm-strip.exe', 'llvm-readobj.exe', 'llvm-dlltool.exe',
            'llvm-rc.exe', 'llvm-cvtres.exe', 'llvm-windres.exe', 'llvm-wrapper.exe', 'mingw32-common.cfg',
            'x86_64-w64-windows-gnu.cfg', 'x86_64-pc-windows-gnu.cfg', 'x86_64-w64-mingw32-clang.exe',
            'x86_64-w64-mingw32-clang++.exe', 'libLLVM-23.dll', 'libclang-cpp.dll', 'libc++.dll', 'libunwind.dll',
            'libwinpthread-1.dll', 'libffi-8.dll'}
LLVM_SKIP_DIRS = {'aarch64-w64-mingw32', 'armv7-w64-mingw32', 'i686-w64-mingw32', 'busybox', 'python', 'share'}
LLVM_SKIP_SUFFIXES = {'.idl', '.tlb'}

# tools/ files the installer steps run (and what they import), copied from the repo.
TOOLS_FILES = ['build_game.py', 'cfg_rows.py', 'build_shaders.py', 'check_content.py', 'game_check.py', 'romfs_index.py', 'mod_support.py', 'cheats.py',
               'prepare_shaders.py', 'shader_census.py', 'shader_list.py']   # the setup's shader seed (installer/steps.py Prepare)
TOOLS_DIRS = ['data']   # data/: expected hashes
RUNTIME_LAYOUT = ROOT / 'tools' / 'runtime-layout'   # build_game.py --gen of libxcxrt.a
# The runtime libraries a release ships, by build_game.py --cpu: the installer picks by the host's x86-64 level
RUNTIME_LIBS = (('x86-64-v3', 'libxcxrt.a'), ('x86-64-v2', 'libxcxrt-v2.a'))
RUNTIME_SUFFIXES = {'.h', '.inc', '.ico', '.ttf'}   # .ico, .ttf: the installer window's icon and font
FONT_LICENSE = 'ui/fonts/LICENSE-Roboto.txt'   # in runtime/, ships next to the font

VERSION_TAG = 'upd'   # installer/layout.py version_tag: the generated/ and build/extracted/ name of 2.0.0
EXPECTED = 'expected-xcx-2.0.0.json'
PROBES = ['--probe-kernel', '--probe-vkexec', '--probe-nvn-tex', '--probe-shader', '--probe-cheats']


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def dl_path(name):
    """Where fetch() keeps a pinned download in toolchain/release-dl."""
    if name == 'libvpx-src':
        return DL / 'libvpx-1.17.0.tar.gz'
    return DL / Path(PINS[name][0].split('?')[0]).name.replace('%7E', '~')


def fetch(name):
    """The pinned download, from the cache or the network, checked against its sha256."""
    url, want = PINS[name]
    DL.mkdir(parents=True, exist_ok=True)
    path = dl_path(name)
    # A cached file that does not match the pin is downloaded again: a local release-dl from before a pin changed
    # holds the old file. The new download must match the pin.
    got = sha256_file(path) if path.is_file() else None
    if got is not None and got != want:
        print(f'{path.name}: the cached file does not match its pin; downloading it again')
        got = None
    if got is None:
        print(f'download {url}')
        with urllib.request.urlopen(url) as r, open(path, 'wb') as f:
            shutil.copyfileobj(r, f)
        got = sha256_file(path)
    if got != want:
        sys.exit(f'{path}: sha256 {got}, pinned {want}')
    return path


def stamp_holds(stamp, pin):
    """Whether an unpacked tree's stamp names this pin. A tree whose stamp names another pin, or none, is unpacked
    again, so a pin change reaches toolchain/release-work as well as release-dl."""
    try:
        return stamp.read_text().strip() == pin
    except OSError:
        return False


def unpack(name, member_filter=None):
    """Extract a pinned archive into toolchain/release-work/<name> (once per pin) and return that directory.
    member_filter: takes a member's path inside the archive, returns whether to extract it. The stamp names the pin
    only, so a changed filter reaches a tree unpacked before only with a new pin."""
    dest = WORK / name
    stamp, want = dest / '.unpacked', PINS[name][1]
    if stamp_holds(stamp, want):
        return dest
    shutil.rmtree(dest, ignore_errors=True)
    dest.mkdir(parents=True)
    path = fetch(name)
    if path.suffix == '.zip':
        with zipfile.ZipFile(path) as z:
            z.extractall(dest, [n for n in z.namelist() if member_filter is None or member_filter(n)])
    else:
        with tarfile.open(path) as t:
            members = [m for m in t.getmembers() if member_filter is None or member_filter(m.name)]
            t.extractall(dest, members=members, filter='data')
    stamp.write_text(want)
    return dest


def copy_tree(src, dst, skip=lambda rel: False):
    """Copy src into dst file by file (sorted), leaving out what skip(relative posix path) names."""
    for p in sorted(src.rglob('*')):
        rel = p.relative_to(src)
        if p.is_dir() or skip(rel.as_posix()):
            continue
        (dst / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(p, dst / rel)


def clean_env(*path_dirs):
    """A process environment without MSYS2 and the user's tools: the Windows system directory and path_dirs only."""
    system = os.environ.get('SystemRoot', r'C:\Windows')
    keep = ('SYSTEMROOT', 'SYSTEMDRIVE', 'TEMP', 'TMP', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'COMSPEC', 'PATHEXT',
            'NUMBER_OF_PROCESSORS')   # os.environ keys are upper case on Windows
    env = {k: v for k, v in os.environ.items() if k.upper() in keep}
    env['PATH'] = os.pathsep.join([*(str(Path(d)) for d in path_dirs), rf'{system}\System32', system])
    return env


def run(cmd, **kw):
    print('+', ' '.join(str(c) for c in cmd), flush=True)
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def mib(n):
    return f'{n / (1 << 20):.1f} MiB'


def dir_size(p):
    return sum(f.stat().st_size for f in Path(p).rglob('*') if f.is_file())


def mng_license():
    """MacNativeGames' licence: from refs/ when it is checked out, else the copy in tools/vendor."""
    ref = MAIN_ROOT / 'refs' / 'MacNativeGames' / 'LICENSE'
    return ref if ref.is_file() else ROOT / 'tools' / 'vendor' / 'MacNativeGames-LICENSE'


def check_runtime_layout(gen):
    """The two values libxcxrt.a was built with (tools/runtime-layout/layout.h) match the game's generated layout.h."""
    def defines(path):
        return dict(line.split()[1:3] for line in path.read_text(encoding='utf-8').splitlines()
                    if line.startswith('#define '))

    built, game = defines(RUNTIME_LAYOUT / 'layout.h'), defines(gen / 'layout.h')
    bad = [name for name in built if game.get(name) != built[name]]
    if bad:
        sys.exit(f'{RUNTIME_LAYOUT / "layout.h"} and {gen / "layout.h"} disagree on {bad}')


# ---- python/ -------------------------------------------------------------------------------------------------------

def tcltk_files():
    """Directory holding the python.org installer's tcltk payload, unpacked (not installed) into toolchain/release-work."""
    dest = WORK / 'tcltk'
    if (dest / 'DLLs' / '_tkinter.pyd').is_file():
        return dest
    exe = fetch('python-installer')
    data = exe.read_bytes()
    cabs = []
    pos = data.find(b'MSCF\0\0\0\0')
    while pos >= 0:
        cabs.append((struct.unpack_from('<I', data, pos + 8)[0], pos))
        pos = data.find(b'MSCF\0\0\0\0', pos + 1)
    size, pos = max(cabs)   # the attached container holds all component MSIs
    shutil.rmtree(WORK / 'tcltk-src', ignore_errors=True)
    src = WORK / 'tcltk-src'
    src.mkdir(parents=True)
    (src / 'container.cab').write_bytes(data[pos:pos + size])
    name, want = TCLTK_PAYLOAD
    expand = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32' / 'expand.exe'
    run([expand, '-F:' + name, src / 'container.cab', src], stdout=subprocess.DEVNULL)
    got = sha256_file(src / name)
    if got != want:
        sys.exit(f'{src / name}: sha256 {got}, pinned {want} (not the tcltk component of python 3.14.9)')
    msi = src / (name + '.msi')
    (src / name).rename(msi)
    shutil.rmtree(dest, ignore_errors=True)
    # Administrative image: copies the MSI's files to TARGETDIR, installs nothing and shows no window. msiexec parses
    # its own command line and takes a quoted property only as NAME="value", which subprocess's quoting of the whole
    # argument ("NAME=value") is not, so a path with spaces gets the command line as one string.
    cmd = f'msiexec /a "{msi}" /qn TARGETDIR="{dest}"'
    print('+', cmd, flush=True)
    subprocess.run(cmd, check=True)
    if not (dest / 'DLLs' / '_tkinter.pyd').is_file():
        sys.exit(f'{dest}: no _tkinter.pyd after msiexec /a')
    return dest


def build_python(out):
    py = out / 'python'
    with zipfile.ZipFile(fetch('python-embed')) as z:
        z.extractall(py)
    (py / 'python314._pth').write_text('python314.zip\n.\nLib/site-packages\n..\n../tools\n../recomp\n', encoding='utf-8')
    # The embeddable Python ignores the script directory and PYTHONPATH once a ._pth file exists, so the folder's own code
    # (installer/, and tools/*.py and recomp/*.py importing their siblings) has to be on the list.
    env = dict(os.environ, UV_CACHE_DIR=str(MAIN_ROOT / 'toolchain' / 'uv-cache'))
    run(['uv', 'pip', 'install', '--target', py / 'Lib' / 'site-packages', '--python', sys.executable,
         '--python-platform', 'windows', '--python-version', '3.14', '--only-binary', ':all:',
         '-r', ROOT / 'tools' / 'requirements-installer.txt'], env=env)
    shutil.rmtree(py / 'Lib' / 'site-packages' / 'bin', ignore_errors=True)   # numpy's console scripts
    tk = tcltk_files()
    for dll in ('_tkinter.pyd', 'tcl90.dll', 'tcl9tk90.dll', 'zlib1.dll'):
        shutil.copy2(tk / 'DLLs' / dll, py / dll)
    copy_tree(tk / 'Lib' / 'tkinter', py / 'tkinter', lambda r: r.startswith('__pycache__'))
    copy_tree(tk / 'tcl', py / 'tcl', lambda r: r.endswith(('.lib', '.sh')) or r.startswith('nmake'))
    check = subprocess.run([str(py / 'python.exe'), '-I', '-c',
                            'import tkinter, numpy, lz4.block; '
                            'print("python ok: Tcl", tkinter.Tcl().eval("info patchlevel"), "numpy", numpy.__version__)'],
                           env=clean_env(py), capture_output=True, text=True)
    if check.returncode:
        sys.exit('bundled python check failed:\n' + check.stderr)
    print(check.stdout.strip())


# ---- llvm/ ---------------------------------------------------------------------------------------------------------

def build_llvm(out):
    src = unpack('llvm-mingw') / f'llvm-mingw-{LLVM_VERSION}-ucrt-x86_64'
    dst = out / 'llvm'

    def skip(rel):
        top = rel.split('/')[0]
        if top in LLVM_SKIP_DIRS:
            return True
        if top == 'bin':
            return rel not in {f'bin/{n}' for n in LLVM_BIN}
        if top == 'lib':   # lib/clang/<major>/include and the x86_64 Windows builtins; no sanitizers, no other targets
            if rel.startswith('lib/clang/') and '/include/' in rel:
                return False
            return not rel.endswith('/lib/windows/libclang_rt.builtins-x86_64.a')
        return Path(rel).suffix.lower() in LLVM_SKIP_SUFFIXES or rel.startswith('include/ddk/')

    copy_tree(src, dst, skip)
    return dst


# ---- bin/ and deps ---------------------------------------------------------------------------------------------------

def build_bin(out):
    b = out / 'bin'
    b.mkdir(parents=True, exist_ok=True)
    for f in ('xcx_xlate.exe', 'xcx_xlate.id'):
        shutil.copy2(MAIN_ROOT / 'build' / 'xlate' / f, b / f)
    dll = unpack('sdl3-dll') / 'SDL3.dll'
    if sha256_file(dll) != SDL3_DLL_SHA256:
        sys.exit(f'{dll}: not the pinned SDL3.dll')
    shutil.copy2(dll, b / 'SDL3.dll')
    shutil.copy2(unpack('opus') / 'ucrt64' / 'bin' / 'libopus-0.dll', b / 'libopus-0.dll')
    shutil.copy2(unpack('ninja') / 'ninja.exe', b / 'ninja.exe')


def build_deps(out):
    """runtime/deps: the headers and import libraries build_game.py --deps expects (include/, lib/)."""
    d = out / 'runtime' / 'deps'
    (d / 'include').mkdir(parents=True, exist_ok=True)
    (d / 'lib').mkdir(parents=True, exist_ok=True)
    sdl = unpack('sdl3-devel') / f'SDL3-{SDL_VERSION}' / 'x86_64-w64-mingw32'
    copy_tree(sdl / 'include', d / 'include')
    shutil.copy2(sdl / 'lib' / 'libSDL3.dll.a', d / 'lib')
    for pkg, dirs, libs in (('opus', ['opus'], ['libopus.dll.a']), ('libvpx', ['vpx'], ['libvpx.a']),
                            ('vulkan-headers', ['vulkan', 'vk_video'], []), ('vulkan-loader', [], ['libvulkan-1.dll.a']),
                            ('vma', ['vma'], [])):
        root = unpack(pkg) / 'ucrt64'
        for inc in dirs:
            copy_tree(root / 'include' / inc, d / 'include' / inc)
        for lib in libs:
            shutil.copy2(root / 'lib' / lib, d / 'lib')
    zstd = unpack('zstd') / 'ucrt64'
    for name in ('zstd.h', 'zstd_errors.h'):
        shutil.copy2(zstd / 'include' / name, d / 'include')
    shutil.copy2(zstd / 'lib' / 'libzstd.a', d / 'lib')


def collect_licenses(out):
    lic = out / 'licenses'
    lic.mkdir(parents=True, exist_ok=True)
    pairs = [
        (unpack('opus') / 'ucrt64' / 'share' / 'licenses' / 'opus' / 'COPYING', 'opus-COPYING.txt'),
        (unpack('vulkan-headers') / 'ucrt64' / 'share' / 'licenses' / 'vulkan-headers' / 'LICENSE', 'vulkan-headers-LICENSE.txt'),
        (unpack('vulkan-loader') / 'ucrt64' / 'share' / 'licenses' / 'vulkan-loader' / 'LICENSE', 'vulkan-loader-LICENSE.txt'),
        (unpack('vma') / 'ucrt64' / 'share' / 'licenses' / 'VulkanMemoryAllocator' / 'LICENSE', 'vulkan-memory-allocator-LICENSE.txt'),
        (unpack('sdl3-dll') / 'LICENSE.txt', 'SDL3-LICENSE.txt'),
        (unpack('zstd') / 'ucrt64' / 'share' / 'licenses' / 'zstd' / 'LICENSE', 'zstd-LICENSE.txt'),
        (ROOT / 'runtime' / 'shaders' / 'ffx' / 'LICENSE.txt', 'FidelityFX-FSR-LICENSE.txt'),
        (mng_license(), 'MacNativeGames-LICENSE.txt'),
    ]
    for src, name in pairs:
        shutil.copy2(src, lic / name)
    with tarfile.open(fetch('libvpx-src')) as t:   # the MSYS2 package carries no licence text; the notice needs both
        for member, name in (('libvpx-1.17.0/LICENSE', 'libvpx-LICENSE.txt'), ('libvpx-1.17.0/PATENTS', 'libvpx-PATENTS.txt')):
            (lic / name).write_bytes(t.extractfile(member).read())
    for name in ('LICENSE.TXT',):
        shutil.copy2(out / 'llvm' / name, lic / 'llvm-mingw-LICENSE.txt')


# What earlier releases carried for reading packed game files, by path under python/ and licenses/
OLD_PIECES = re.compile(r'(^|/)(_?cffi|pycparser|cryptography)[^/]*(/|$)|^(hactool|xcx-builder)-LICENSE')


def take_prebuilt(out, src):
    """python/, llvm/, runtime/deps/, bin/ and licenses/ copied from the unpacked release src. The translator is renamed
    to xcx_xlate when src is the TotK Recomp release."""
    for d in ('python', 'llvm', 'licenses'):
        copy_tree(src / d, out / d, lambda r: '__pycache__' in r or OLD_PIECES.search(r))
    copy_tree(src / 'runtime' / 'deps', out / 'runtime' / 'deps')
    (out / 'bin').mkdir(parents=True, exist_ok=True)
    for name in ('ninja.exe', 'SDL3.dll', 'libopus-0.dll'):
        shutil.copy2(src / 'bin' / name, out / 'bin' / name)
    stem = 'xcx_xlate' if (src / 'bin' / 'xcx_xlate.exe').is_file() else 'totk_xlate'
    for ext in ('.exe', '.id'):
        shutil.copy2(src / 'bin' / (stem + ext), out / 'bin' / ('xcx_xlate' + ext))
    return out / 'llvm'


# ---- runtime/, recomp/, tools/, data/ ---------------------------------------------------------------------------------

PGO_SHIPPED = ROOT / 'tools' / 'data' / 'pgo'   # pgo-<version>.profdata.xz + .json (tools/pgo.py ship)


def profile(version=VERSION_TAG):
    """The shipped execution profile of an update (tools/pgo.py ship), None without one. A profile trained on another
    recomp/ than this one still works but misses the functions whose generated C changed since: warn, so the next
    release retrains (docs/building.md, "Profile-guided build")."""
    p = PGO_SHIPPED / f'pgo-{version}.profdata.xz'
    if not p.is_file():
        print(f'make_release: no execution profile {p.name}: installs compile the game without one', file=sys.stderr)
        return None
    rec = PGO_SHIPPED / f'pgo-{version}.json'
    record = json.loads(rec.read_text(encoding='utf-8')) if rec.is_file() else {}
    tree = subprocess.run(['git', '-C', str(ROOT), 'rev-parse', 'HEAD:recomp'], capture_output=True,
                          text=True).stdout.strip()
    if tree and record.get('recomp_tree') != tree:
        print(f'make_release: warning: {p.name} was trained on recomp tree {record.get("recomp_tree", "unknown")[:12]}, '
              f'this is {tree[:12]}: functions whose generated C changed build without a profile; retrain',
              file=sys.stderr)
    return p


def runtime_lib(out, llvm):
    """Build libxcxrt.a, and libxcxrt-v2.a for CPUs without AVX2, with the folder's llvm/ and copy them, the headers and
    the install-side sources into runtime/. The runtime compiles with the update's execution profile when there is one:
    the training build instrumented it as well."""
    import build_wasm2c
    import mbedtls_units
    import xz_units
    mbedtls_units.copy_license(out / 'licenses')   # the library holds Mbed TLS's code, liblzma's
    xz_units.copy_license(out / 'licenses')
    build_wasm2c.copy_license(out / 'licenses')    # and WABT's runtime files (runtime/wasm_kit.c)
    rt = out / 'runtime'
    pgo = profile()
    for cpu, name in RUNTIME_LIBS:
        build = MAIN_ROOT / 'build' / 'release-check' / f'rtlib-{cpu}'
        run([sys.executable, ROOT / 'tools' / 'build_game.py', '--make-runtime-lib', '--version', VERSION_TAG,
             '--expected', ROOT / 'tools' / 'data' / EXPECTED, '--toolchain', llvm, '--cpu', cpu,
             '--deps', out / 'runtime' / 'deps', '--ninja', out / 'bin' / 'ninja.exe', '--gen', RUNTIME_LAYOUT,
             '--out', build, *(['--pgo', pgo] if pgo else [])], env=clean_env(llvm / 'bin', out / 'bin'))
        shutil.copy2(build / 'libxcxrt.a', rt / name)
    for p in sorted((ROOT / 'runtime').rglob('*')):
        if p.suffix in RUNTIME_SUFFIXES and p.is_file():
            (rt / p.relative_to(ROOT / 'runtime')).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, rt / p.relative_to(ROOT / 'runtime'))
    shutil.copy2(ROOT / 'runtime' / FONT_LICENSE, rt / FONT_LICENSE)
    from build_game import INSTALL_SIDE
    for name in sorted(INSTALL_SIDE):
        shutil.copy2(ROOT / 'runtime' / name, rt / name)


def build_sources(out):
    copy_tree(ROOT / 'recomp', out / 'recomp', lambda r: not r.endswith(('.py', '.txt')) or '__pycache__' in r)
    for f in TOOLS_FILES:
        (out / 'tools').mkdir(exist_ok=True)
        shutil.copy2(ROOT / 'tools' / f, out / 'tools' / f)
    for d in TOOLS_DIRS:
        copy_tree(ROOT / 'tools' / d, out / 'tools' / d,
                  lambda r: '__pycache__' in r or r.endswith('.md') or r.startswith('builtin-mods/'))
    build_mods(out)
    copy_tree(ROOT / 'installer', out / 'installer', lambda r: '__pycache__' in r or r.startswith('launcher/'))
    shutil.copy2(ROOT / 'xcx.ini.example', out / 'xcx.ini.example')
    shutil.copy2(ROOT / 'recomplauncher.json', out / 'recomplauncher.json')   # RecompLauncher reads it from the release
    from mod_support import source_files
    for src, relative in source_files(ROOT, development=True):
        dest = out / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dest)
    (out / 'VERSION').write_text(version() + '\n', encoding='utf-8')
    if ships_notes():
        shutil.copy2(ROOT / 'release-notes.json', out / 'release-notes.json')


def build_mods(out):
    """mods/<id>/ for each of our mods that has a folder of its own (docs/mod-folders.md), laid out as installed."""
    sys.path.insert(0, str(ROOT))
    from installer import mod_folders
    (out / 'mods').mkdir(exist_ok=True)
    mod_folders.install(ROOT / 'tools' / 'data' / 'builtin-mods', out / 'mods')


def ships_notes():
    """True for a build of the version's own tag: v<VERSION>, or test-<VERSION> when VERSION is a release candidate
    (X.Y.Z-rcN). Only that package carries release-notes.json (the What's new data of tools/gather_changelog.py
    --release). A test build made later from a branch that still holds the last release's notes would otherwise show
    them as its own."""
    if not (ROOT / 'release-notes.json').is_file():
        return False
    number = (ROOT / 'VERSION').read_text(encoding='utf-8').strip()
    want = ('test-' if '-rc' in number else 'v') + number
    tag = os.environ.get('GITHUB_REF_NAME', '')
    if os.environ.get('GITHUB_REF_TYPE', 'tag') != 'tag':
        tag = ''
    if not tag:
        try:
            r = subprocess.run(['git', '-C', ROOT, 'tag', '--points-at', 'HEAD'], capture_output=True, text=True)
        except FileNotFoundError:
            return False
        return r.returncode == 0 and want in r.stdout.split()   # HEAD may carry other tags too
    return tag == want


def version():
    """The port version from VERSION with the commit as build metadata: 0.1.0+973c626. The commit keeps two releases of
    one version apart, so the installer reruns the steps an earlier release made."""
    semver = (ROOT / 'VERSION').read_text(encoding='utf-8').strip()
    try:
        r = subprocess.run(['git', '-C', ROOT, 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True)
    except FileNotFoundError:
        return semver
    return semver + '+' + r.stdout.strip() if r.returncode == 0 and r.stdout.strip() else semver


# ---- XCX-Setup.exe --------------------------------------------------------------------------------------------------

def c_wide(text):
    """A C wide string literal of text: ASCII as is, everything else as a universal character name."""
    bs = chr(92)
    out = []
    for ch in text:
        if ch in (bs, '"'):
            out.append(bs + ch)
        elif 32 <= ord(ch) < 127:
            out.append(ch)
        elif ord(ch) < 0x10000:
            out.append(f'{bs}u{ord(ch):04x}')
        else:
            sys.exit(f'launcher text: {ch!r} is outside the BMP')
    return 'L"' + ''.join(out) + '"'


def launcher_header(path):
    """launcher_text.h: the launcher's two messages in English, taken from the installer's catalog."""
    lines = ['/* generated by tools/make_release.py from installer/text/en.json */']
    texts = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
    for key in ('title', 'python_missing'):
        lines.append(f'#define LAUNCHER_{key.upper()}_EN {c_wide(texts["launcher." + key])}')
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('\n'.join(lines) + '\n', encoding='ascii')


def build_launcher(out, llvm):
    work = MAIN_ROOT / 'build' / 'release-check' / 'launcher'
    launcher_header(work / 'launcher_text.h')
    env = clean_env(llvm / 'bin')
    res = work / 'launcher_rc.o'
    run([llvm / 'bin' / 'llvm-windres.exe', '-I', ROOT / 'runtime', '-O', 'coff',
         ROOT / 'installer' / 'launcher' / 'launcher.rc', '-o', res], env=env)
    run([llvm / 'bin' / 'clang.exe', '-O2', '-mwindows', '-Wall', '-Wl,-s', '-I', work,
         ROOT / 'installer' / 'launcher' / 'launcher.c', res, '-o', out / 'XCX-Setup.exe'], env=env)


def build_unpack_tool(out, llvm):
    """bin/xcx-unpack.exe, the mod manager's RAR reader (tools/build_unpack.py), and libarchive's licence. Built even
    with --from: an earlier release may have none."""
    import build_unpack
    exe = build_unpack.build(llvm / 'bin' / 'clang.exe', out / 'bin' / 'xcx-unpack.exe',
                             env=clean_env(llvm / 'bin'))
    build_unpack.smoke(exe)
    build_unpack.copy_license(out / 'licenses')
    print(f'xcx-unpack: {exe.stat().st_size} bytes, reads the RAR5 test archives and refuses a symlink')


def build_wasm2c_tool(out, llvm):
    """bin/wasm2c.exe, with which the game makes a mod's .wasm ready (runtime/wasm_setup.c finds it here), and WABT's licenses. Built even
    with --from: an earlier release may have none."""
    import build_wasm2c
    exe = build_wasm2c.build(llvm / 'bin' / 'clang++.exe', out / 'bin' / 'wasm2c.exe', env=clean_env(llvm / 'bin'))
    build_wasm2c.smoke(exe)
    build_wasm2c.copy_license(out / 'licenses')
    print(f'wasm2c: {exe.stat().st_size} bytes')


# ---- checks ----------------------------------------------------------------------------------------------------------

def write_list(out):
    """The package's list of its own files, once they are all in place (installer/whole.py)."""
    sys.path.insert(0, str(ROOT))
    from installer import whole
    print(f'{whole.LIST}: {whole.write(out)} files')


def check_list(out):
    """An unpacked package agrees with its list: Setup refuses one that does not."""
    sys.path.insert(0, str(ROOT))
    from installer import whole
    if not (out / whole.LIST).is_file():
        sys.exit(f'{whole.LIST} is not in the package')
    bad = whole.problems(out)
    if bad:
        sys.exit(f'{whole.LIST} does not fit the package: {whole.named(bad)}')
    print(f'{whole.LIST}: the package agrees with it')


def check_folder(out):
    """check_content over every file of the release folder; a hit stops the build."""
    bad = []
    for p in sorted(out.rglob('*')):
        if p.is_file():
            bad += [f'{p.relative_to(out)}: {problem}' for problem in check_content.problems_for(p, allow_large=True)]
    if bad:
        sys.exit('game-derived content in the release folder:\n' + '\n'.join(bad))
    print(f'check_content: {sum(1 for p in out.rglob("*") if p.is_file())} files, no hit')


def check_bundle(out):
    """The folder's own python runs the installer without game files and the window's selftest."""
    chk = MAIN_ROOT / 'build' / 'release-check' / 'bundle'
    shutil.rmtree(chk, ignore_errors=True)
    env = clean_env(out / 'python')
    py = out / 'python' / 'python.exe'
    r = subprocess.run([py, '-m', 'installer', '--lang', 'en-US', '--dest', chk / 'install', '--temp', chk / 'temp'],
                       cwd=out, env=env, capture_output=True, encoding='utf-8', errors='replace', timeout=600)
    events = [json.loads(line) for line in r.stdout.splitlines() if line.startswith('{')]
    errors = [e['id'] for e in events if e['type'] == 'error']
    started = any(e['type'] == 'start' and e.get('release') == (out / 'VERSION').read_text().strip() for e in events)
    steps = [e['phase'] for e in events if e['type'] == 'progress']
    if errors != ['check.inputs_needed'] or not started or 'inputs' not in steps:
        sys.exit(f'bundle check: exit {r.returncode}, errors {errors}, release read {started}\n{r.stdout[-2000:]}\n{r.stderr[-2000:]}')
    print(f'bundle check: the installer ran the host check from the folder and stopped at the game files (exit {r.returncode})')
    r = subprocess.run([py, '-m', 'installer.gui', '--selftest'], cwd=out, env=env, capture_output=True, text=True, timeout=300)
    if r.returncode:
        sys.exit(f'bundle check: window selftest exit {r.returncode}\n{r.stdout[-2000:]}\n{r.stderr[-2000:]}')
    print('bundle check: the window built every screen and closed')
    sys.path.insert(0, str(ROOT / 'tools' / 'wasm_mod'))
    import build_mod
    build_mod.try_release(out)
    print('bundle check: its Clang and wasm2c make the library of a mod')


def sizes(out):
    rows = [(p.name if p.is_dir() else p.name, dir_size(p) if p.is_dir() else p.stat().st_size) for p in sorted(out.iterdir())]
    for name, n in rows:
        print(f'  {name:26} {mib(n):>12}')
    print(f'  {"total":26} {mib(sum(n for _, n in rows)):>12}')


def write_zip(out, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for p in sorted(out.rglob('*')):
            if p.is_file():
                info = zipfile.ZipInfo((Path(out.name) / p.relative_to(out)).as_posix(), (1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = 0o644 << 16
                z.writestr(info, p.read_bytes(), compresslevel=6)
    print(f'{path}: {mib(path.stat().st_size)}')


def prove(out):
    """Compile generated/upd and link xcx.exe with the folder's tools only, then run the probes next to it."""
    out = out.resolve()
    gen = MAIN_ROOT / 'generated' / VERSION_TAG
    ext = MAIN_ROOT / 'build' / 'extracted' / VERSION_TAG
    chk = MAIN_ROOT / 'build' / 'release-check'
    check_runtime_layout(gen)
    env = clean_env(out / 'python', out / 'llvm' / 'bin', out / 'bin')
    pgo = out / 'tools' / 'data' / 'pgo' / f'pgo-{VERSION_TAG}.profdata.xz'
    t0 = time.time()
    run([out / 'python' / 'python.exe', out / 'tools' / 'build_game.py', '--version', VERSION_TAG,
         '--expected', out / 'tools' / 'data' / EXPECTED, '--toolchain', out / 'llvm',
         '--deps', out / 'runtime' / 'deps', '--runtime', out / 'runtime', '--runtime-lib', out / 'runtime' / 'libxcxrt.a',
         '--ninja', out / 'bin' / 'ninja.exe', '--gen', gen, '--out', chk, '--exefs', ext / 'exefs', '--romfs', ext / 'romfs',
         '--profile', chk / 'profile', *(['--pgo', pgo] if pgo.is_file() else [])], env=env)
    print(f'prove: build {time.time() - t0:.0f} s{" with the execution profile" if pgo.is_file() else ""}')
    for dll in ('SDL3.dll', 'libopus-0.dll'):
        shutil.copy2(out / 'bin' / dll, chk / dll)
    for dll in ('libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll'):   # installer/layout.py release_dlls
        shutil.copy2(out / 'llvm' / 'bin' / dll, chk / dll)
    for name in ('xcx_xlate.exe', 'xcx_xlate.id'):   # beside the game, as in an install: the shader probes translate
        shutil.copy2(out / 'bin' / name, chk / name)
    failed = []
    for probe in PROBES:
        r = subprocess.run([str(chk / 'xcx.exe'), probe], cwd=chk, env=clean_env(chk), capture_output=True, text=True,
                           timeout=900)
        tail = (r.stdout.strip().splitlines() or [''])[-1]
        print(f'{probe}: exit {r.returncode}: {tail}')
        if r.returncode:
            failed.append(probe)
    import mitigated_run   # Windows only (ctypes.wintypes)
    # The kernel probe again with the mitigations Exploit protection can force on a player's xcx.exe (issue #310): its
    # ExitThread test ends guest threads the way the game's threads end. A policy this PC refuses or does not
    # enforce (shadow stacks need a CPU with CET) is reported as not run, never as passed.
    for policy in mitigated_run.POLICIES:
        try:
            code, text = mitigated_run.run([chk / 'xcx.exe', '--probe-kernel'], policy, cwd=chk, env=clean_env(chk))
        except mitigated_run.NotApplied as e:   # reported, not counted as passed
            print(f'--probe-kernel under {policy}: not run here: {e}')
            continue
        except TimeoutError as e:
            print(f'--probe-kernel under {policy}: {e}')
            failed.append(f'--probe-kernel under {policy}')
            continue
        tail = (text.strip().splitlines() or [''])[-1]
        print(f'--probe-kernel under {policy}: exit {code:#x}: {tail}')
        if code:
            failed.append(f'--probe-kernel under {policy}')
    if failed:
        sys.exit(f'probes failed: {failed}')


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--out', type=Path, required=True, help='release folder (replaced)')
    ap.add_argument('--zip', type=Path, help='also write the folder as this zip')
    ap.add_argument('--from', dest='src', type=Path,
                    help='unpacked earlier release to take python/, llvm/, runtime/deps/, bin/ and licenses/ from')
    ap.add_argument('--prove', action='store_true', help='only run the compile-and-probe check on an existing folder')
    args = ap.parse_args()
    out = args.out.resolve()
    if args.prove:
        prove(out)
        return
    if out.exists():
        # Renamed first: a folder whose setup is running cannot be renamed (its python holds files open), and deleting
        # it file by file would break that install halfway.
        old = out.with_name(out.name + '.old')
        shutil.rmtree(old, ignore_errors=True)
        try:
            out.rename(old)
        except OSError as e:
            sys.exit(f'{out} is in use (a setup from it is running?): {e}')
        shutil.rmtree(old)
    out.mkdir(parents=True)
    if args.src:
        llvm = take_prebuilt(out, args.src.resolve())
    else:
        build_python(out)
        llvm = build_llvm(out)
        build_bin(out)
        build_deps(out)
    runtime_lib(out, llvm)
    build_sources(out)
    build_launcher(out, llvm)
    build_unpack_tool(out, llvm)
    build_wasm2c_tool(out, llvm)
    if not args.src:
        collect_licenses(out)
    write_list(out)
    check_folder(out)
    check_bundle(out)
    sizes(out)
    if args.zip:
        write_zip(out, args.zip.resolve())


if __name__ == '__main__':
    main()
