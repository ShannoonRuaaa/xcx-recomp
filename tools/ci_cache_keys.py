"""Print the cache keys of the PR checks (.github/workflows/pr-checks.yml, which saves the caches) and the release
(release.yml, which restores the download caches) as name=value lines; under GitHub Actions they
also go to the step's outputs.

Each key is a digest of the inputs of what its cache holds, so a changed pin, member list, patch or build script gives
a new key and a cache from before it is never restored (pr-checks.yml uses no restore-keys):

    dl-windows    toolchain/release-dl on Windows: the pins of tools/make_release.py
    dl-linux      toolchain/release-dl on Linux: the pins both release scripts fetch from, except the LLVM and sniper
                  archives, which that cache leaves out (their unpacked members are cached instead)
    llvm-linux    toolchain/release-work/llvm-linux and sniper (make_release_linux.py llvm_sysroot_stamp)
    llvm-tests    toolchain/release-work/llvm-tests: the LLVM the Linux tests compile with
    hactool-linux, xlate-linux, tcltk-linux   the tools make_release_linux.py builds (tool_stamp)
    hactool-windows, xlate-windows   toolchain/hactool and build/xlate (build_hactool.py and build_xlate.py identity())
    dl-linux-paths   not a key: the Linux download cache's path list, release-dl except those archives (a cache
                     restores only with the path list it was saved with, so both workflows take it from here)

The compilers that are not pinned (MSYS2's gcc for the Windows hactool; the .NET 10 SDK, and on Windows the runner's
Visual Studio linker, for xcx_xlate) are not in
those inputs: the keys of what they build also name the month, so a cached build is made again with today's compilers
at least once a month. On Linux the trees also carry the stamps their keys come from, and make_release_linux.py builds
or unpacks again a restored tree whose stamp does not match; on Windows the key is the only check.

    python tools/ci_cache_keys.py
"""
import datetime
import hashlib
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_hactool  # noqa: E402
import build_xlate  # noqa: E402
import make_release as mr  # noqa: E402
import make_release_linux as mrl  # noqa: E402

UNPACKED_ONLY = ('llvm-linux', 'sniper-sdk')   # the archives the Linux download cache leaves out


def digest(*parts):
    return hashlib.sha256('\n'.join(parts).encode()).hexdigest()[:32]


def pins(names):
    return digest(*(f'{n} {mr.PINS[n][0]} {mr.PINS[n][1]}' for n in sorted(names)))


def keys():
    month = datetime.datetime.now(datetime.UTC).strftime('%Y-%m')
    windows_pins = [n for n in mr.PINS if n not in mrl.PINS]   # mr.PINS holds both tables once mrl is imported
    return {
        'dl-windows': pins(windows_pins),
        'dl-linux': pins([n for n in mr.PINS if n not in UNPACKED_ONLY]),
        'llvm-linux': digest(mrl.llvm_sysroot_stamp()),
        'llvm-tests': digest(mrl.extract_stamp('llvm-linux', mrl.LLVM_TEST_MEMBERS, strip=1)),
        'hactool-linux': digest(mrl.tool_stamp('hactool')),
        'xlate-linux': digest(mrl.tool_stamp('xlate'), month),
        'tcltk-linux': digest(mrl.tool_stamp('tcltk')),
        'hactool-windows': digest(build_hactool.identity(), month),
        'xlate-windows': digest(build_xlate.identity(), month),
    }


def dl_linux_paths():
    return ['toolchain/release-dl/*', *(f'!toolchain/release-dl/{mr.dl_path(n).name}' for n in UNPACKED_ONLY)]


def main():
    lines = [f'{k}={v}' for k, v in keys().items()]
    paths = dl_linux_paths()
    print('\n'.join(lines + ['dl-linux-paths:', *paths]))
    out = os.environ.get('GITHUB_OUTPUT')
    if out:
        with open(out, 'a', encoding='utf-8') as f:
            f.write('\n'.join(lines + ['dl-linux-paths<<END_OF_PATHS', *paths, 'END_OF_PATHS']) + '\n')


if __name__ == '__main__':
    main()
