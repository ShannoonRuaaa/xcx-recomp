"""Where the installer finds what it runs: the one place that maps the release folder and a repository checkout.

Release (docs/installer.md "Release layout"), root = the unpacked folder:

    python/python.exe       runs every tool (numpy, lz4, compression.zstd); its ._pth puts .., ../tools
                            and ../recomp on sys.path, so `python -m installer` imports from the release folder
    recomp/, tools/         the lifter and the scripts; tools/data/expected-xcx-<version>.json for each
                            supported update (SUPPORTED)
    llvm/                   llvm-mingw (bin/clang.exe)
    runtime/                libxcxrt.a (libxcxrt-v2.a for CPUs without AVX2), the headers, install-side sources (romfs.c, patches.c, mod_menu_adapter.c) and the icon; runtime/deps/ holds
                            include/ + lib/ of Vulkan, SDL3, Opus, libvpx and VMA (build_game.py --deps)
    bin/                    xcx_xlate.exe (+ xcx_xlate.id), ninja.exe, SDL3.dll, libopus-0.dll; wasm2c.exe, which
                            only the game runs (runtime/wasm_setup.c)
    mods/                   our mods' folders, laid out as installed (installer/mod_folders.py)
    xcx.ini.example
    VERSION                 the release version, one line
    release-notes.json      the "What's new" data (installer/whats_new.py), only in a package built from the tag of a release or candidate
    temp/                   the default temp folder (created)

Linux release (the AppImage's folder, docs/installer.md "Linux release"): python/bin/python3 (python-build-standalone,
with tkinter), llvm/ with clang, lld and llvm-ar plus llvm/sysroot (the glibc headers and libraries the game links
against), runtime/deps/ with include/ and the static Opus, libvpx and zstd, bin/ without .exe and with libSDL3.so.0 and
libffx_fsr3_vk.so (FSR3_SO).

Dev mode, root = a repository checkout (no python/python.exe): build/py314-embed/py/python.exe (the embeddable
Python the release ships, with the same packages), else this Python; toolchain/llvm-mingw-*/ and toolchain/deps-mingw;
runtime/ as the sources with build/install-rtlib/libxcxrt.a (tools/build_game.py --make-runtime-lib --out
build/install-rtlib); MSYS2 UCRT64 ninja.exe; build/xlate/xcx_xlate.exe; build/install-temp.
Without toolchain/, the tools come from an unpacked XCX Recomp release folder, the one tools/build_xcx.ps1 builds
with (TOOLS_FALLBACK). The version is VERSION with -dev and the commit: 0.1.0-dev+973c626. On Linux,
dev mode takes clang, lld and ninja from PATH and the system's libraries (no deps folder, no SDL3 copy).
"""
import os
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

WIN = os.name == 'nt'
EXE = '.exe' if WIN else ''
UCRT = Path(r'C:\msys64\ucrt64\bin')
SUPPORTED = ('2.0.0',)   # updates the installer builds; the check identifies the player's by hash
GAME_EXE = 'xcx' + EXE   # the game's name in the install folder
FSR3_SO = 'libffx_fsr3_vk.so'   # FSR 3.1 for Linux, built with the release (tools/make_release_linux.py build_fsr3lib)
FFX_LICENSE_FILE = 'AMD-FidelityFX-SDK-license.md'   # its licence text, in the release's and the install's licenses/
APP_ID = 0x0100453019AA8000   # XCX DE; its add-on content has title ids APP_ID + 0x1000 + index
TOOLS_FALLBACK = Path(__file__).resolve().parent.parent.parent.parent / 'totk-pc-recomp'


def ffx_windows():
    """Which FidelityFX libraries an install gets: AMD's DLLs (Windows) or the Linux ones (steps.py Ffx, Fsr3; the
    window's tick box). A function, so the tests take both paths on either system. Here and not in steps.py, so the
    window need not import the steps."""
    return os.name == 'nt'


def version_tag(version):
    """'2.0.0' -> 'upd': the version name of build_game.py (its generated/ and build/ folders)."""
    return 'upd'


@dataclass(frozen=True)
class Layout:
    root: Path
    dev: bool
    release: str
    python: Path          # runs the tools
    tools: Path
    recomp: Path
    llvm: Path            # llvm-mingw tree; on Linux the tree with bin/clang (a release's, or the system's /usr)
    deps: Path | None     # include/ and lib/ for the link; None: the system's (Linux dev mode)
    runtime: Path         # runtime headers and install-side sources
    runtime_lib: Path     # libxcxrt.a
    ninja: Path
    xlate: Path           # xcx_xlate.exe; a xcx_xlate.id beside it is copied too
    dlls: tuple = field(default_factory=tuple)
    ini_example: Path | None = None
    temp: Path | None = None
    sysroot: Path | None = None       # Linux release: what the game links against, instead of the host's
    fsr3_lib: Path | None = None      # Linux release: FSR3_SO, copied beside the game (installer/steps.py Fsr3)
    ffx_license: Path | None = None   # Linux release: AMD's licence, copied with it

    @property
    def clang(self):
        return self.llvm / 'bin' / ('clang' + EXE)

    @property
    def runtime_lib_v2(self):
        """libxcxrt-v2.a beside libxcxrt.a: the runtime for x86-64-v2 CPUs (build_game.py --cpu x86-64-v2)."""
        return self.runtime_lib.with_name('libxcxrt-v2.a')

    @property
    def mod_folders(self):
        return mod_folders_of(self.root, self.dev)

    def pgo(self, version):
        """The shipped execution profile the update's code compiles with (tools/data/pgo, tools/pgo.py ship), None
        without one. Windows only: the profile's format belongs to the LLVM of the Windows toolchain."""
        p = self.tools / 'data' / 'pgo' / f'pgo-{version_tag(version)}.profdata.xz'
        return p if WIN and p.is_file() else None

    def expected(self, version):
        """The expected hashes of an update."""
        return self.tools / 'data' / f'expected-xcx-{version}.json'

    def missing(self):
        """Paths the steps need that do not exist."""
        need = [self.python, self.tools / 'game_check.py', self.tools / 'build_game.py',
                self.recomp / 'gen.py', self.clang,
                *((self.deps / 'include', self.deps / 'lib') if self.deps else ()), self.runtime, self.runtime_lib, self.ninja,
                self.xlate, *self.dlls, *(self.expected(v) for v in SUPPORTED)]
        need += [p for p in (self.sysroot, self.fsr3_lib, self.ffx_license) if p]
        if not self.dev:
            need.append(self.mod_folders)
        return [str(p) for p in need if not p.exists()]


def release_python(root):
    return root / 'python' / ('python.exe' if WIN else 'bin/python3')


def is_release(root):
    return release_python(root).is_file()


def mod_folders_of(root, dev):
    """Our mods' folders (installer/mod_folders.py): a release's mods/, or their sources in a checkout."""
    return Path(root) / 'tools' / 'data' / 'builtin-mods' if dev else Path(root) / 'mods'


def release_dlls(root):
    """The DLLs xcx.exe loads: SDL3 and Opus, and the C++ runtime of the llvm-mingw it is linked with."""
    return (root / 'bin' / 'SDL3.dll', root / 'bin' / 'libopus-0.dll',
            *(root / 'llvm' / 'bin' / n for n in ('libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll')))


def release_layout(root):
    version = root / 'VERSION'
    return Layout(
        root=root, dev=False,
        release=version.read_text(encoding='utf-8').strip() if version.is_file() else 'unknown',
        python=release_python(root),
        tools=root / 'tools', recomp=root / 'recomp',
        llvm=root / 'llvm', deps=root / 'runtime' / 'deps', runtime=root / 'runtime',
        runtime_lib=root / 'runtime' / 'libxcxrt.a',
        ninja=root / 'bin' / ('ninja' + EXE),
        xlate=root / 'bin' / ('xcx_xlate' + EXE), dlls=release_dlls(root) if WIN else (root / 'bin' / 'libSDL3.so.0',),
        ini_example=root / 'xcx.ini.example',
        # Linux: None, the install folder's .setup-temp (installer/cli.py): the AppImage is mounted read-only, and on
        # a Steam Deck /home is often too full for the generated C while the install folder is on the SD card
        temp=root / 'temp' if WIN else None,
        sysroot=None if WIN else root / 'llvm' / 'sysroot',
        fsr3_lib=None if WIN else root / 'bin' / FSR3_SO,
        ffx_license=None if WIN else root / 'licenses' / FFX_LICENSE_FILE)


def dev_layout(root):
    if not WIN:
        return dev_layout_posix(root)
    commit = subprocess.run(['git', '-C', str(root), 'rev-parse', '--short', 'HEAD'], capture_output=True,
                            text=True).stdout.strip()
    embed = root / 'build' / 'py314-embed' / 'py' / ('python' + EXE)
    trees = sorted(p.parent.parent for p in (root / 'toolchain').glob('llvm-mingw-*/llvm-mingw-*/bin/clang' + EXE))
    deps = root / 'toolchain' / 'deps-mingw'
    semver = (root / 'VERSION').read_text(encoding='utf-8').strip()
    tools = TOOLS_FALLBACK
    if not trees and is_release(tools):   # no toolchain/: the tools of an unpacked XCX Recomp release
        return Layout(
            root=root, dev=True, release=f'{semver}-dev+{commit or "unknown"}',
            python=tools / 'python' / ('python' + EXE),
            tools=root / 'tools', recomp=root / 'recomp',
            llvm=tools / 'llvm', deps=tools / 'runtime' / 'deps', runtime=root / 'runtime',
            runtime_lib=root / 'build' / 'install-rtlib' / 'libxcxrt.a',
            ninja=tools / 'bin' / ('ninja' + EXE),
            xlate=tools / 'bin' / ('totk_xlate' + EXE), dlls=release_dlls(tools),
            ini_example=root / 'xcx.ini.example', temp=root / 'build' / 'install-temp')
    return Layout(
        root=root, dev=True, release=f'{semver}-dev+{commit or "unknown"}',
        python=embed if embed.is_file() else Path(sys.executable),
        tools=root / 'tools', recomp=root / 'recomp',
        llvm=trees[-1] if trees else root / 'toolchain' / 'llvm-mingw-missing', deps=deps,
        runtime=root / 'runtime', runtime_lib=root / 'build' / 'install-rtlib' / 'libxcxrt.a',
        ninja=UCRT / ('ninja' + EXE),
        xlate=root / 'build' / 'xlate' / ('xcx_xlate' + EXE),
        dlls=tuple(sorted((deps / 'bin').glob('*.dll'))),
        ini_example=root / 'xcx.ini.example', temp=root / 'build' / 'install-temp')


def dev_commit(root):
    return subprocess.run(['git', '-C', str(root), 'rev-parse', '--short', 'HEAD'], capture_output=True,
                          text=True).stdout.strip()


def dev_layout_posix(root):
    clang, ninja = shutil.which('clang'), shutil.which('ninja')
    semver = (root / 'VERSION').read_text(encoding='utf-8').strip()
    return Layout(
        root=root, dev=True, release=f'{semver}-dev+{dev_commit(root) or "unknown"}',
        python=Path(sys.executable), tools=root / 'tools', recomp=root / 'recomp',
        llvm=Path(clang).parent.parent if clang else root / 'toolchain' / 'clang-missing', deps=None,
        runtime=root / 'runtime', runtime_lib=root / 'build' / 'install-rtlib' / 'libxcxrt.a',
        ninja=Path(ninja) if ninja else root / 'toolchain' / 'ninja-missing',
        xlate=root / 'build' / 'xlate' / 'xcx_xlate',
        ini_example=root / 'xcx.ini.example', temp=root / 'build' / 'install-temp')


def find(root=None):
    """The layout of root (default: the folder above this package)."""
    root = Path(root or Path(__file__).resolve().parent.parent).resolve()
    return release_layout(root) if is_release(root) else dev_layout(root)
