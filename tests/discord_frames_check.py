"""The production Discord frame reader (runtime/discord_rpc.c) with in-memory IPC; no Discord client is contacted.

    python tests/discord_frames_check.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips
                                                 without one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    # MSYS2 UCRT64 first on Windows: its clang links the UCRT and understands --gc-sections, which the other
    # clangs on a developer machine (MSVC, Swift) do not
    msys = 'C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None
    found = os.environ.get('XCX_CLANG') or (msys if msys and Path(msys).is_file() else None) or shutil.which('clang')
    return found if found and Path(found).is_file() else None


class DiscordFrames(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        source = (ROOT / 'runtime' / 'discord_rpc.c').read_text(encoding='utf-8')
        marker = "// The first of Discord's pipes"
        if source.count(marker) != 1:
            raise RuntimeError('Discord frame source boundary changed')
        prefix = source[:source.index(marker)]
        for signature in ('static int read_one_frame(', 'static int read_frame(', 'static int read_setting(',
                          'static int valid_app_id(', 'static int valid_image_key('):
            if prefix.count(signature) != 1:
                raise RuntimeError('Complete production frame reader missing')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        with tempfile.TemporaryDirectory(prefix='xcx-discord-frames-') as temp:
            folder = Path(temp)
            (folder / 'discord_frames.c').write_text(prefix, encoding='utf-8')
            exe = folder / ('check.exe' if os.name == 'nt' else 'check')
            subprocess.run([cc, '-O2', '-std=gnu11', '-Wall', '-Wno-unused-function', '-ffunction-sections',
                            '-fdata-sections', '-Wl,--gc-sections', '-I', str(ROOT / 'runtime'),
                            '-I', str(folder), str(ROOT / 'tests' / 'discord_frames_check.c'),
                            str(ROOT / 'runtime' / 'folder_json.c'), '-o', str(exe)],
                           check=True, env=env, cwd=ROOT)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30, env=env)
            print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
