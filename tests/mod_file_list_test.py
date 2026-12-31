"""The archives the catalog offers under Install from a file (runtime/mod_file_list.c): which files of the Downloads and the mods
folder, in what order, looked at once while they stay the same, and the reading of the picked one.

    python tests/mod_file_list_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'tests')]
from coop_addon_test import clang  # noqa: E402

WIN = os.name == 'nt'
ZIP, RAR, SEVEN = b'PK\3\4', b'Rar!\x1a\x07\x01\0', b'7z\xbc\xaf\x27\x1c'


@unittest.skipUnless(clang(), 'clang is not installed')
class ModFileListTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc, work, rt = clang(), ROOT / 'build' / 'test' / 'mod_file_list', ROOT / 'runtime'
        work.mkdir(parents=True, exist_ok=True)
        cls.exe = work / ('mod_file_list_check' + ('.exe' if WIN else ''))
        libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32'] if WIN else ['-lpthread', '-ldl', '-lm']
        flags = [] if WIN else ['-D__builtin_cpu_supports(feature)=0']
        env = dict(os.environ)
        env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        subprocess.run([cc, '-fsyntax-only', '-Wall', '-Wextra', '-Werror', '-std=gnu11', f'-I{rt}', *flags, str(rt / 'mod_file_list.c')], check=True, env=env)
        r = subprocess.run([cc, '-O1', '-w', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', *flags, str(ROOT / 'tests' / 'mod_file_list_check.c'),
                            str(rt / 'platform/common.c'), str(rt / ('platform/win32.c' if WIN else 'platform/linux.c')), *libs, '-o', str(cls.exe)],
                           capture_output=True, text=True, env=env)
        if r.returncode:
            raise AssertionError((r.stdout + r.stderr)[-6000:])

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx-list-')
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.down, self.mods = self.dir / 'Загрузки', self.dir / 'mods'
        self.down.mkdir(), self.mods.mkdir()
        self.p = subprocess.Popen([str(self.exe), str(self.mods)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding='utf-8')
        self.addCleanup(self.p.wait)
        self.addCleanup(self.p.stdout.close)
        self.addCleanup(self.p.stdin.close)
        self.do(f'downloads {self.down}', answer=False)

    def do(self, *lines, answer=True):
        self.p.stdin.write('\n'.join(lines) + '\n')
        self.p.stdin.flush()
        return self.p.stdout.readline().strip() if answer else None

    def file(self, name, data, day, folder=None):
        path = (folder or self.down) / name
        path.write_bytes(data)
        os.utime(path, (1_800_000_000 + day * 86400,) * 2)
        return path

    def test_what_is_listed(self):
        self.file('old.zip', ZIP, 1)
        self.file('мод (1).RAR', RAR, 4)
        self.file('seven.7z', SEVEN, 3)
        self.file('page.zip', b'<html>', 2)
        self.file('here.zip', ZIP + b'listed', 5, self.mods)
        for name in ('letter.docx', 'half.zip.crdownload', 'half.zip.part', '.hidden.zip', 'notes'):
            self.file(name, ZIP, 9)
        self.file('empty.zip', b'', 9)
        (self.down / 'folder.zip').mkdir()
        self.file('inner.zip', ZIP, 9, self.down / 'folder.zip')
        want = '5 [mods:here.zip 1 the-mod] [мод (1).RAR 2] [seven.7z 3] [page.zip 0] [old.zip 1]'
        self.assertEqual(self.do('show 500'), want)
        self.assertEqual(self.do('known'), '4')   # the page is no archive
        self.assertEqual(self.do('show 3500'), want)
        self.assertEqual(self.do('known'), '4', 'looked at again though nothing changed')
        self.assertEqual(self.do('again', 'show 400'), want)
        self.assertEqual(self.do('known'), '8')
        self.file('old.zip', ZIP + b'listed', 6)   # another file under the name, found without a word
        self.assertTrue(self.do('show 3500').startswith('5 [old.zip 1 the-mod] [mods:here.zip'))
        self.assertEqual(self.do('known'), '9')

    if WIN:   # where a program can keep a file to itself; no skip elsewhere, which ci_tests.py counts as not passed
        def test_a_held_file(self):
            import ctypes
            path = self.file('new.zip', ZIP + b'listed', 1)
            open_file = ctypes.windll.kernel32.CreateFileW
            open_file.restype = ctypes.c_void_p
            h = open_file(str(path), 0x80000000, 0, None, 3, 0, None)   # shared with nobody
            self.assertEqual(self.do('show 400'), '1 [new.zip 1]')
            self.assertEqual(self.do(f'read {path}'), 'failed 1')
            ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(h))
            self.assertEqual(self.do('show 3500'), '1 [new.zip 1 the-mod]')

    def test_many(self):
        for i in range(1100):
            self.file(f'{i}.zip', ZIP, i)
        out = self.do('show 3000').split(' [')
        self.assertEqual((out[0], out[1], out[64], len(out)), ('64', '1099.zip 1]', '1036.zip 1]', 65))

    def test_no_folders(self):
        self.down.rmdir()
        self.assertEqual(self.do('show 300'), '0')

    def test_a_file_that_could_not_be_read(self):
        """The list says so until the file is another one, also under the same size, or the player has it looked at again."""
        self.file('half.zip', ZIP, 1)
        self.assertEqual(self.do('show 400'), '1 [half.zip 1]')
        self.assertEqual(self.do('bad'), '0')
        self.assertEqual(self.do('failed'), '1')
        self.do('show 3500')
        self.assertEqual(self.do('bad'), '1')
        for data, day in ((ZIP + b'more', 1), (ZIP + b'more', 2)):   # the download goes on
            self.file('half.zip', data, day)
            self.do('show 3500')
            self.assertEqual(self.do('bad'), '0')
            self.assertEqual(self.do('failed'), '1')
        self.assertEqual(self.do('again', 'bad'), '0')

    def test_reading(self):
        good, bad, slow, several = (self.file(f'{k}.zip', ZIP + k.encode(), 1) for k in ('good', 'bad', 'slow', 'several'))
        self.assertEqual(self.do(f'read {good}'), 'read top')
        self.assertEqual(self.do('take'), 'a file 0 , then none')
        self.assertEqual(self.do(f'read {bad}'), 'failed 2')
        self.assertEqual(self.do('take'), 'none 0 , then none')
        self.assertEqual(self.do(f'read {self.down / "gone.zip"}'), 'failed 1')
        self.assertEqual(self.do(f'read {several}'), 'several pack/red pack/blue')
        self.assertEqual(self.do('pick 1'), 'read top pack/blue')
        self.assertEqual(self.do('take'), 'a file 1 pack/blue, then none')
        self.assertEqual(self.do(f'begin {slow}'), 'reading')
        self.assertEqual(self.do('drop'), 'none')
        self.assertEqual(self.do(f'begin {slow}'), 'reading')
        self.assertEqual(self.do(f'read {good}'), 'read top')   # the slow one ends without a word

    def test_the_look_at_its_tables(self):
        """A file is shown after a second at most, its tables' answer comes when it does, and the file can be let go of before."""
        good, tables = (self.file(f'{k}.zip', ZIP + k.encode(), 1) for k in ('good', 'tables'))
        self.assertEqual(self.do(f'read {good}'), 'read top')
        self.assertEqual(self.do('tables now'), 'known 7')
        self.assertEqual(self.do('take'), 'a file 0 , then none')
        self.assertEqual(self.do(f'read {tables}'), 'read top')
        self.assertEqual(self.do('tables'), 'looking 0')
        self.assertEqual(self.do('tables wait'), 'known 7')
        self.assertEqual(self.do('drop'), 'none')
        self.assertEqual(self.do('ends'), '1 freed, 0 stopped')
        self.assertEqual(self.do(f'read {tables}'), 'read top')
        self.assertEqual(self.do('take'), 'a file 0 , then none')
        self.assertEqual(self.do('ends'), '2 freed, 1 stopped')
        self.assertEqual(self.do(f'read {tables}'), 'read top')
        self.assertEqual(self.do('drop'), 'none')
        self.assertEqual(self.do('ends'), '3 freed, 2 stopped')


if __name__ == '__main__':
    unittest.main()
