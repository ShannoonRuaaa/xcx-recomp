"""The files of a mod from its own page, found in Downloads or the mods folder (runtime/mod_found.c, mod_catalog_found.c): by their
content under any name, per part, a file with the right name and other content, one that still grows, and the texts.

    python tests/mod_found_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'tests')]
from coop_addon_test import clang  # noqa: E402
from menu_text_test import tables  # noqa: E402

WIN = os.name == 'nt'
NOT, FOUND, HERE, NEWER, OLD, HELD = range(6)


class ModFoundTextTest(unittest.TestCase):
    def test_every_language_has_every_text_with_the_same_arguments(self):
        texts = {name: {k: v for k, v in entries.items() if k.startswith('UI_CAT_FILE_')} for name, entries in tables().items()
                 if name in ('text_en', 'text_ru', 'text_zh_hans')}
        header = (ROOT / 'runtime/ui_text.h').read_text(encoding='utf-8')
        self.assertEqual(set(texts['text_en']), set(re.findall(r'^    (UI_CAT_FILE_\w+),', header, re.M)))
        for name, entries in texts.items():
            if name != 'text_ru':   # no new texts there: English stands in
                self.assertEqual(set(entries), set(texts['text_en']), name)
            for key, value in entries.items():
                self.assertEqual(re.findall(rb'%.', value), re.findall(rb'%.', texts['text_en'][key]), f'{name} {key}')


@unittest.skipUnless(clang(), 'clang is not installed')
class ModFoundTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc, work, rt = clang(), ROOT / 'build' / 'test' / 'mod_found', ROOT / 'runtime'
        work.mkdir(parents=True, exist_ok=True)
        cls.exe = work / ('mod_found_check' + ('.exe' if WIN else ''))
        libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32'] if WIN else ['-lpthread', '-ldl', '-lm']
        flags = [] if WIN else ['-D__builtin_cpu_supports(feature)=0']
        env = dict(os.environ)
        env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for name in ('mod_found.c', 'mod_catalog_found.c'):
            subprocess.run([cc, '-fsyntax-only', '-Wall', '-Wextra', '-Werror', '-std=gnu11', f'-I{rt}', *flags, str(rt / name)], check=True, env=env)
        r = subprocess.run([cc, '-O1', '-w', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', *flags, str(ROOT / 'tests' / 'mod_found_check.c'),
                            str(rt / 'platform/common.c'), str(rt / ('platform/win32.c' if WIN else 'platform/linux.c')), *libs, '-o', str(cls.exe)],
                           capture_output=True, text=True, env=env)
        if r.returncode:
            raise AssertionError((r.stdout + r.stderr)[-6000:])

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx-found-')
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.down, self.mods = self.dir / 'Загрузки', self.dir / 'mods'
        self.down.mkdir(), self.mods.mkdir()
        self.data = {k: (k * 8)[:8].encode() + b'.' * (100 + i) for i, k in enumerate('abcz')}
        rows = [f'kit.{k} {len(self.data[k])} {(k * 8).ljust(64, "0")} {k}.rar 2 {"b" if k == "a" else "-"}' for k in 'abc']
        rows.append(f'solo {len(self.data["z"])} {("z" * 8).ljust(64, "0")} solo.zip 1 -')
        (self.dir / 'list.txt').write_text('\n'.join(rows) + '\n')
        self.p = subprocess.Popen([str(self.exe), str(self.mods), str(self.dir / 'list.txt')], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, encoding='utf-8')
        self.addCleanup(self.p.wait)
        self.addCleanup(self.p.stdout.close)
        self.addCleanup(self.p.stdin.close)
        self.do(f'downloads {self.down}', answer=False)

    def do(self, *lines, answer=True):
        self.p.stdin.write('\n'.join(lines) + '\n')
        self.p.stdin.flush()
        return self.p.stdout.readline().strip() if answer else None

    def test_one_file_under_any_name(self):
        self.assertEqual(self.do('row solo available', 'show 400'), '1 0/1 found 0 newer 0 missing 1 [] Mod=0')
        self.assertEqual(self.do('plan'), '0 no files')
        (self.down / 'что угодно (2)').write_bytes(self.data['z'])
        self.assertEqual(self.do('show 4500'), f'1 0/1 found 1 newer 0 missing 0 [] Mod={FOUND}')   # without a word from anyone
        self.assertEqual(self.do('plan'), '1 solo:install:что угодно (2)')
        (self.down / 'что угодно (2)').unlink()
        (self.mods / 'solo.zip').write_bytes(self.data['z'])
        self.assertIn(f'Mod={FOUND}m', self.do('show 4500'))   # the mods folder
        self.assertEqual(self.do('row solo here', 'show 300'), 'none')   # installed and current: nothing to look for

    def test_parts(self):
        for k in 'ac':
            (self.down / f'{k}.rar').write_bytes(self.data[k])
        (self.down / 'letter.txt').write_bytes(b'x' * 100)   # the size of a, and nobody's business
        self.assertEqual(self.do('row kit available', 'show 500'), f'1 0/3 found 2 newer 0 missing 1 [] a={FOUND} b={NOT} c={FOUND}')
        self.assertEqual(self.do('tell'), ' '.join(f'about kit.{k}|{k}.rar|https://example.org/kit.{k}|{len(self.data[k])}' for k in 'abc'))
        self.assertEqual(self.do('plan'), '1 kit.a:install:a.rar kit.c:install:c.rar')
        self.assertEqual(self.do('row kit parts', 'part a 2', 'show 300'), f'1 1/3 found 1 newer 0 missing 0 [] a={HERE} b={HELD}a c={FOUND}')
        self.assertEqual(self.do('row kit parts', 'part a 1', 'part c 1', 'newer', 'show 300'), f'1 2/3 found 2 newer 2 missing 0 [] a={NEWER} b={HELD}a c={NEWER}')
        self.assertEqual(self.do('plan'), '1 kit.a:update:a.rar kit.c:update:c.rar')
        # a's comes at the next start: its file is no news any more
        self.assertEqual(self.do('comes a 2', 'show 300'), f'1 2/3 found 1 newer 1 missing 0 [] a={HERE}w b={HELD}a c={NEWER}')
        self.assertEqual(self.do('plan'), '1 kit.c:update:c.rar')
        self.do('row kit parts', 'part a 1', 'part c 1', 'newer', answer=False)
        (self.down / 'c.rar').unlink()
        self.assertEqual(self.do('show 4500'), f'1 2/3 found 1 newer 1 missing 1 [] a={NEWER} b={HELD}a c={OLD}')

    def test_the_right_name_with_other_content(self):
        (self.down / 'Solo (1).ZIP').write_bytes(b'cut')
        (self.down / 'solo (old).zip').write_bytes(b'cut')
        self.assertIn('[]', self.do('row solo available', 'show 400'))   # it may still be on its way
        self.assertIn('[Solo (1).ZIP]', self.do('show 2500'))
        with open(self.down / 'Solo (1).ZIP', 'ab') as f:   # it grows
            f.write(b'more')
        self.assertIn('[]', self.grows())

    def grows(self):
        """Grows between any two looks: never told."""
        self.p.stdin.write('show 9000\n')
        self.p.stdin.flush()
        stop = time.monotonic() + 9

        def write():
            while time.monotonic() < stop:
                with open(self.down / 'Solo (1).ZIP', 'ab') as f:
                    f.write(b'more')
                time.sleep(0.2)
        t = threading.Thread(target=write)
        t.start()
        out = self.p.stdout.readline()
        t.join()
        return out

    def test_what_a_refusal_says(self):
        self.assertEqual(self.do('whys'), '0111234')   # damaged, a file twice (three ways), packed in a way it can't read, for too much memory, a zip's file too large

    def test_folders_that_are_not_there(self):
        self.down.rmdir()
        self.assertIn('found 0', self.do('row solo available', 'show 400'))


if __name__ == '__main__':
    unittest.main()
