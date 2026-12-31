"""The one reader for files somebody else can write (runtime/mod_read.c): what it takes, where it gives up, and that no
file makes it read past its end or join a bad id into a path.

    python tests/mod_read_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RT = ROOT / 'runtime'


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


def nested(levels):
    """That many lists in the outermost one."""
    return '[' * (levels + 1) + ']' * (levels + 1)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ReadTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='mod_read_'))
        cls.addClassCleanup(shutil.rmtree, cls.tmp, ignore_errors=True)
        cls.exe = cls.tmp / ('check.exe' if os.name == 'nt' else 'check')
        plat, libs = ('win32', ['-lwinmm', '-lbcrypt']) if os.name == 'nt' else ('linux', ['-lpthread', '-lm', '-ldl'])
        san = [] if os.name == 'nt' else ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        cls.env = dict(os.environ)
        if os.name == 'nt':
            cls.env['PATH'] = str(Path(clang()).parent) + os.pathsep + cls.env.get('PATH', '')
        subprocess.run([clang(), '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Wno-sign-compare', '-Wno-missing-field-initializers', *san, f'-I{RT}', f'-I{RT / "platform"}',
                        str(ROOT / 'tests/mod_read_check.c'), str(RT / 'mod_read.c'), str(RT / f'platform/{plat}.c'),
                        str(RT / 'platform/common.c'), *libs, '-o', str(cls.exe)], check=True, env=cls.env)

    def run_check(self, *args):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, encoding='utf-8', env=self.env, timeout=300)
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])
        return r.stdout

    def file(self, data):
        path = self.tmp / 'file.json'
        path.write_bytes(data if isinstance(data, bytes) else data.encode())
        return path

    def read(self, data, *caps):
        """(result, line, [(depth, line, key, type, value)])"""
        first, *rest = self.run_check('read', self.file(data), *caps).splitlines()
        why, line = first.split('\t')
        return why, int(line), [tuple(x.split('\t')) for x in rest]

    def why(self, data, *caps):
        return self.read(data, *caps)[:2]

    def test_values(self):
        why, _, got = self.read('{"a": 1,\r\n "b": [true, null, -2.5e1],\n\n "caf\\u00e9": "x\\n\\"\\ud83d\\ude00", "": {}}'.replace('\\n', '\\t'))
        self.assertEqual(why, 'read')
        self.assertEqual(got, [('0', '1', '', 'object', '4'), ('1', '1', 'a', 'number', '1'), ('1', '2', 'b', 'list', '3'),
                               ('2', '2', '', 'bool', '1'), ('2', '2', '', 'null', '0'), ('2', '2', '', 'number', '-25'),
                               ('1', '4', 'caf\u00e9', 'text', 'x', '"\U0001f600'), ('1', '4', '', 'object', '0')])

    def test_agrees_with_pythons_reader(self):
        """Every mod.json of the shared examples: the same values, or refused by both."""
        for path in sorted((ROOT / 'tools/data/mod-check/cases').glob('*/mod/mod.json')):
            data = path.read_bytes()
            try:
                want = json.loads(data.decode('utf-8-sig'))
            except ValueError:
                want = None
            with self.subTest(path.parent.parent.name):
                why, _, got = self.read(data, 1 << 20, 64, 65536)
                self.assertEqual(why == 'read', want is not None)
                if want is not None:
                    top = [v for v in got if v[0] == '1']
                    self.assertEqual({v[2] for v in top}, set(want))

    def test_not_json(self):
        for text, line in (('', 0), (' \n ', 2), ('{"a": 1,}', 1), ('{"a": 1\n "b": 2}', 2), ('{a: 1}', 1), ("{'a': 1}", 1), ('[1 2]', 1), ('[01]', 1),
                           ('[1.]', 1), ('[.5]', 1), ('[+1]', 1), ('[-]', 1), ('[1e]', 1), ('[NaN]', 1), ('[tru]', 1), ('{"a"}', 1), ('{"a": }', 1),
                           ('{}\n{}', 2), ('[1] // x', 1), ('["a\nb"]', 1), ('["\\x"]', 1), ('["\\u12"]', 1), ('["\\u12g4"]', 1), ('["a', 1), ('["a\\', 1),
                           ('[', 1), ('{"a":', 1), (']', 1), ('[}', 1)):
            with self.subTest(text):
                self.assertEqual(self.why(text), ('not JSON', line))

    def test_not_text(self):
        for data, line in ((b'{"a": "\0"}', 1), (b'{\n"a": "\xff"}', 2), ('{"a": 1}'.encode('utf-16'), 1), (b'["\xc0\xaf"]', 1), (b'["\xed\xa0\x80"]', 1),
                           (b'["\xf4\x90\x80\x80"]', 1), (b'["\xe2\x80', 1)):
            with self.subTest(data):
                self.assertEqual(self.why(data), ('not UTF-8 text', line))

    def test_byte_order_mark(self):
        self.assertEqual(self.why(b'\xef\xbb\xbf{"a": 1}'), ('read', 0))
        self.assertEqual(self.why(b'\xef\xbb\xbf'), ('not JSON', 1))

    def test_caps(self):
        self.assertEqual(self.why('[1, 2]', 6, 1, 3), ('read', 0))
        self.assertEqual(self.why('[1, 2]', 5, 1, 3), ('too big', 0))
        self.assertEqual(self.why('[1, 2]', 6, 1, 2), ('too many values', 1))
        self.assertEqual(self.why(nested(16)), ('read', 0))
        self.assertEqual(self.why(nested(17)), ('nested too deep', 1))
        self.assertEqual(self.why(nested(64), 1000, 9999, 1000), ('read', 0))   # its own stack holds 64
        self.assertEqual(self.why(nested(65), 1000, 9999, 1000), ('nested too deep', 1))
        shared = 256 * 1024
        self.assertEqual(self.why('[]' + ' ' * (shared - 2)), ('read', 0))
        self.assertEqual(self.why('[]' + ' ' * (shared - 1)), ('too big', 0))
        self.assertEqual(self.why('[' * shared), ('nested too deep', 1))
        self.assertEqual(self.why('[' + '1,' * 70000 + '1]'), ('too many values', 1))

    def test_no_file(self):
        for path in (self.tmp / 'none.json', self.tmp):
            self.assertEqual(self.run_check('read', path).split('\t')[0], 'no such file')

    def test_a_key_twice_and_a_whole_number(self):
        for text, want in (('{"format": 2, "format": 9}', ('read', 2)), ('{"format": 3}', ('read', 3)), ('{"format": 4}', ('from a newer version of XCX Recomp', 0)),
                           ('{"format": 4.5}', ('from a newer version of XCX Recomp', 0)), ('{"format": 1e30}', ('from a newer version of XCX Recomp', 0)),
                           ('{"format": 99999999999999999999}', ('from a newer version of XCX Recomp', 0)),
                           *((t, ('no "format"', 0)) for t in ('{"format": 0}', '{"format": -1}', '{"format": 1.0}', '{"format": "1"}', '{}', '[1]', '{"a": {"format": 1}}', ''))):
            with self.subTest(text):
                why, format_ = self.run_check('format', self.file(text), 3).strip().split('\t')
                self.assertEqual((why, int(format_)), want)

    def test_text_for_the_screen(self):
        for text, cap, want in (('My setup', 99, 'My setup'), ('a\nb\tc\rd', 99, 'a b c d'), ('a\x1b[31m\x07b\x7f', 99, 'a[31mb'), ('a\u202eb\u2066c\u200fd\ufeffe\u0085f', 99, 'abcdef'),
                                ('na\u00efve \U0001f600', 99, 'na\u00efve \U0001f600'), ('ab\u00e9', 4, 'ab'), ('ab\u00e9', 5, 'ab\u00e9'), ('abc', 1, '')):
            with self.subTest(text):
                self.assertEqual(self.run_check('text', cap, self.file(text)), f'[{want}]\n')

    def test_paths(self):
        good = ['reef', 'a', 'a' * 64, 'reef.two', 'com', 'console', 'com10', 'a..b']
        bad = ['', '..', '.', '../reef', 'a/b', 'a\\b', 'c:', 'Reef', '1reef', '-a', 'reef.', 'a' * 65, 'a b', 'a%2e', 'r\u00e9ef', 'con', 'nul.txt', 'com1', 'lpt9.a', 'a:b', 'a\nb']
        got = self.run_check('path', 256, *good, *bad).splitlines()
        self.assertEqual(got[:len(good)], [f'1 mods/{i}.ini' for i in good])
        self.assertEqual([g.strip() for g in got[len(good):]], ['0'] * len(bad))
        self.assertEqual(self.run_check('path', len('mods/reef.ini') + 1, 'reef'), '1 mods/reef.ini\n')
        self.assertEqual(self.run_check('path', len('mods/reef.ini'), 'reef'), '0 \n')

    def test_hostile_files(self):
        """Cut at every byte and with every byte changed to 19 others: read or refused, never past the end."""
        text = '{"format": 1, "name": "caf\u00e9 \\u00e9\\ud83d\\ude00", "mods": [{"id": "reef", "on": true, "v": [-1.5e2, null]}, []]}'
        out = self.run_check('hostile', self.file(text))
        read, refused = map(int, re.fullmatch(r'read (\d+) refused (\d+)\n', out).groups())
        self.assertGreater(read, 100)
        self.assertGreater(refused, 500)


if __name__ == '__main__':
    unittest.main()
