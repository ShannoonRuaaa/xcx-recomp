"""The production output device pick (runtime/audio_mixer.c) against a fake SDL device list; no audio device is used.

    python tests/audio_device_check.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips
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


class AudioDevice(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        source = (ROOT / 'runtime' / 'audio_mixer.c').read_text(encoding='utf-8')
        start = source.index('// XCX_AUDIO_DEVICE')
        end = source.index('static void output_open', start)
        prefix = source[start:end]
        for signature in ('static int device_is_default(', 'static SDL_AudioDeviceID device_pick(',
                          'static int device_switch_needed(', 'int audio_output_devices('):
            if prefix.count(signature) != 1:
                raise RuntimeError('Complete production device pick missing')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        with tempfile.TemporaryDirectory(prefix='xcx-audio-device-') as temp:
            folder = Path(temp)
            (folder / 'audio_device.c').write_text(prefix, encoding='utf-8')
            exe = folder / ('check.exe' if os.name == 'nt' else 'check')
            subprocess.run([cc, '-O2', '-std=gnu11', '-Wall', '-Wno-unused-function', '-ffunction-sections',
                            '-fdata-sections', '-Wl,--gc-sections', '-I', str(folder),
                            str(ROOT / 'tests' / 'audio_device_check.c'), '-o', str(exe)],
                           check=True, env=env, cwd=ROOT)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30, env=env)
            print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
