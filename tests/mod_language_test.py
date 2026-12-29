"""The line for a mod whose text is of one language only (runtime/mod_language.c): from the paths in its archive and from its folder, which
have to say the same.

    python tests/mod_language_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'tests')]
from coop_addon_test import clang  # noqa: E402
from menu_text_test import tables  # noqa: E402

WIN = os.name == 'nt'
FOLDERS = {'us': 'English', 'jp': 'Japanese', 'fr': 'French', 'sp': 'Spanish', 'ge': 'German', 'it': 'Italian', 'cn': 'Simplified Chinese',
           'tw': 'Traditional Chinese', 'kr': 'Korean'}
# (files below romfs/, what is said to a game in French)
CASES = [(['bdat/jp/a_ms.bdat', 'bdat/jp/b_ms.bdat', 'bdat/common.bdat', 'chr/np/a.wimdo'], 'Japanese'),   # whatever else it changes
         (['BDAT/JP/a_ms.bdat'], 'Japanese'),
         (['bdat/jp/common_ms/T.json'], 'Japanese'),
         (['bdat/us/a_ms.bdat'], 'English'),
         (['bdat/us/a_ms.bdat', 'bdat/us/common_ms/T.json'], None),   # a table in the English folder is shown in every language
         (['bdat/us/common_ms/T.json'], None),
         (['bdat/us/common_ms/T.json', 'bdat/jp/a_ms.bdat'], None),
         (['bdat/fr/a_ms.bdat'], None),   # the game's
         (['bdat/fr/a_ms.bdat', 'bdat/jp/a_ms.bdat'], None),
         (['bdat/us/a_ms.bdat', 'bdat/jp/a_ms.bdat'], None),   # two, neither the game's: no line fits
         (['bdat/common.bdat'], None),
         (['bdat/xx/a.bdat', 'bdat/jpx/a.bdat', 'jp/bdat/a.bdat', 'movie/a_jp.webm', 'sound/jp.pck', 'ev/lip/sev/jp/a.bin'], None),
         ([], None)]


@unittest.skipUnless(clang(), 'clang is not installed')
class ModLanguageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc, work, rt = clang(), ROOT / 'build' / 'test' / 'mod_language', ROOT / 'runtime'
        work.mkdir(parents=True, exist_ok=True)
        cls.exe = work / ('mod_language_check' + ('.exe' if WIN else ''))
        libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32'] if WIN else ['-lpthread', '-ldl', '-lm']
        flags = [] if WIN else ['-D__builtin_cpu_supports(feature)=0']
        cls.env = {**os.environ, 'PATH': str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', '')}
        subprocess.run([cc, '-fsyntax-only', '-Wall', '-Wextra', '-Werror', '-Wno-format-nonliteral', '-std=gnu11', f'-I{rt}', *flags, str(rt / 'mod_language.c')],
                       check=True, env=cls.env)
        subprocess.run([cc, '-O1', '-w', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', *flags, str(ROOT / 'tests/mod_language_check.c'),
                        str(rt / 'platform/common.c'), str(rt / ('platform/win32.c' if WIN else 'platform/linux.c')), *libs, '-o', str(cls.exe)], check=True, env=cls.env)

    def says(self, mods, folder, lines):
        r = subprocess.run([str(self.exe), str(mods), folder], input='\n'.join(lines) + '\n', capture_output=True, text=True, encoding='utf-8', env=self.env, timeout=60)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout.split('\n')[:-1]

    def test_the_archive_and_the_folder_say_the_same(self):
        with tempfile.TemporaryDirectory(prefix='xcx-lang-') as tmp:
            for i, (files, _) in enumerate(CASES):
                (Path(tmp) / f'm{i}/romfs').mkdir(parents=True)
                for name in files:
                    path = Path(tmp) / f'm{i}/romfs' / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(b'x')
            want = [f'only {name}' if name else '-' for _, name in CASES]
            self.assertEqual(self.says(tmp, 'fr', ['file ' + '|'.join(f'romfs/{f}' for f in files) for files, _ in CASES]), want)
            self.assertEqual(self.says(tmp, 'fr', [f'm{i}' for i in range(len(CASES))]), want)
            self.assertEqual(self.says(tmp, 'jp', ['m0', 'm3', 'no-such-mod']), ['-', 'only English', '-'])

    def test_each_language(self):
        for folder, name in FOLDERS.items():
            other = 'jp' if folder != 'jp' else 'us'
            self.assertEqual(self.says('x', other, [f'file romfs/bdat/{folder}/a_ms.bdat']), [f'only {name}'])
            self.assertEqual(self.says('x', folder, [f'file romfs/bdat/{folder}/a_ms.bdat']), ['-'])

    def test_the_folders_are_the_ones_the_game_reads(self):
        text = (ROOT / 'runtime/mod_language.c').read_text(encoding='utf-8')
        body = text[text.index('static const char *game_folder'):]
        read = {m for m in re.findall(r'\{"[\w-]+",\s*"(\w\w)"\}', body[:body.index('\n}\n')])} | {'us'}
        self.assertEqual(read, set(FOLDERS))


class ModLanguageTextTest(unittest.TestCase):
    def test_every_language_has_every_text(self):
        got = {name: {k: v for k, v in rows.items() if k.startswith('UI_CAT_LANG_')} for name, rows in tables().items() if name in ('text_en', 'text_zh_hans')}
        for name, rows in got.items():
            self.assertEqual(len(rows), len(FOLDERS) + 1, name)
            self.assertEqual(rows['UI_CAT_LANG_LINE'].count(b'%'), 1, name)


if __name__ == '__main__':
    unittest.main()
