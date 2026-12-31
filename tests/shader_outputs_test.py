"""Exercise the automatic shader snapshot with invented pairs only."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ShaderOutputs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(build.cleanup)
        cls.exe = Path(build.name) / ('reader.exe' if os.name == 'nt' else 'reader')
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        cc = os.environ.get('XCX_CLANG') or shutil.which('clang') or 'C:/msys64/ucrt64/bin/clang.exe'
        subprocess.run([cc, '-O2', '-Wall', '-Werror=implicit-function-declaration', f'-I{rt}', f'-I{rt / "platform"}',
                        str(ROOT / 'tests/shader_outputs_check.c'), str(rt / 'sha256.c'),
                        str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(cls.exe)],
                       check=True)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.path = self.root / 'shader-outputs.pack'
        for n in (7, 2, 19):
            base = self.root / (bytes([n]) + bytes(31)).hex()
            base.with_suffix('.spv').write_bytes(bytes([n]) * 20)
            base.with_suffix('.res.json').write_text(f'[{n}]')

    def pack(self):
        return int(subprocess.check_output([self.exe, self.root, 'pack']))

    def read(self, n):
        return subprocess.check_output([self.exe, self.path, str(n)], text=True)

    def test_pairs_and_miss(self):
        self.assertEqual(self.read(2), 'miss')
        self.assertEqual(self.pack(), 3)
        for n in (2, 7, 19):
            self.assertEqual(self.read(n), f'20 {len(str(n)) + 2} {n} [{n}]')
        self.assertEqual(self.read(4), 'miss')

    def test_rebuild_keeps_loose_files_and_skips_partial_pairs(self):
        self.pack()
        text = self.root / ('07' + '00' * 31 + '.res.json')
        text.unlink()
        self.assertEqual(self.pack(), 2)
        self.assertEqual(self.read(7), 'miss')
        self.assertEqual(len(list(self.root.glob('*.spv'))), 3)

    def test_add_pair_and_repair(self):
        self.assertEqual(self.pack(), 3)
        base = self.root / ('0a' + '00' * 31)
        base.with_suffix('.spv').write_bytes(bytes([10]) * 20)
        self.assertEqual(self.pack(), 3)
        base.with_suffix('.res.json').write_text('[10]')
        self.assertEqual(self.pack(), 4)
        self.assertEqual(self.read(10), '20 4 10 [10]')
        data = self.path.read_bytes()
        self.path.write_bytes(data[:-1])
        self.assertEqual(self.read(19), 'miss')
        self.assertEqual(self.pack(), 4)
        self.assertEqual(self.path.read_bytes(), data)

    def test_parallel_refresh_recovers_a_damaged_pair(self):
        for n in range(20, 180):
            base = self.root / (bytes([n]) + bytes(31)).hex()
            base.with_suffix('.spv').write_bytes(bytes([n]) * (4 * n))
            base.with_suffix('.res.json').write_text(f'[{n}]')
        self.assertEqual(self.pack(), 163)
        original = self.path.read_bytes()
        damaged = bytearray(original)
        damaged[-1] ^= 1
        self.path.write_bytes(damaged)
        self.assertEqual(self.read(179), 'miss')
        self.assertEqual(self.pack(), 163)
        self.assertEqual(self.path.read_bytes(), original)
        self.assertEqual(self.read(179), '716 5 179 [179]')

    def test_background_batches_new_keys_across_launches(self):
        def run():
            return int(subprocess.check_output([self.exe, self.root, 'background']))

        self.assertEqual(run(), 3)
        old = self.path.read_bytes()
        for i in range(256):
            base = self.root / f'{i + 1:064x}'
            base.with_suffix('.spv').write_bytes(bytes([i]) * 20)
            if i != 255:
                base.with_suffix('.res.json').write_text(f'[{i}]')
        self.assertEqual(run(), 0)
        self.assertEqual(self.path.read_bytes(), old)
        base.with_suffix('.res.json').write_text('[255]')
        self.assertEqual(run(), 259)
        self.assertEqual(run(), 0)
        self.assertEqual(self.read(7), '20 3 7 [7]')

    def test_cleanup_only_abandoned_pack_writes(self):
        # A completed child supplies a real, recently exited process id.
        child = subprocess.Popen([self.exe, self.path, '7'], stdout=subprocess.PIPE)
        child.communicate(timeout=10)
        self.assertEqual(child.returncode, 0)
        abandoned = self.root / f'shader-outputs.pack.{child.pid}.1.tmp'
        active = self.root / f'shader-outputs.pack.{os.getpid()}.2.tmp'
        unrelated = self.root / f'shader-outputs.pack.{child.pid}.1.tmp.keep'
        for path in (abandoned, active, unrelated):
            path.write_bytes(b'in progress')
        self.assertEqual(self.pack(), 3)
        self.assertFalse(abandoned.exists())
        self.assertTrue(active.exists())
        self.assertTrue(unrelated.exists())

    def test_interrupted_refresh(self):
        self.assertEqual(self.pack(), 3)
        old = self.path.read_bytes()
        self.assertEqual(int(subprocess.check_output([self.exe, self.root, 'fail'])), -1)
        self.assertEqual(self.path.read_bytes(), old)
        self.assertEqual(self.read(7), '20 3 7 [7]')
        self.assertFalse(list(self.root.glob('*.tmp')))

    def test_reject_damage(self):
        self.pack()
        data = self.path.read_bytes()
        for pos in (0, 8, 12, 16, 16 + 32, 16 + 40, 16 + 44, 16 + 48, 16 + 3 * 80):
            with self.subTest(pos=pos):
                bad = bytearray(data)
                bad[pos] ^= 1
                self.path.write_bytes(bad)
                self.assertEqual(self.read(2), 'miss')
        for size in (0, 15, 16, len(data) - 1):
            self.path.write_bytes(data[:size])
            self.assertEqual(self.read(19), 'miss')

    def test_foreign_destination(self):
        self.path.write_bytes(b'unrelated')
        self.assertEqual(self.pack(), -1)
        self.assertEqual(self.path.read_bytes(), b'unrelated')


if __name__ == '__main__':
    unittest.main()
