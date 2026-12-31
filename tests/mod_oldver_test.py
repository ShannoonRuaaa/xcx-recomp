"""What a mod's own data tables lack of the game's (runtime/mod_oldver.c): from a file before it is installed and from the mod's folder, which
have to say the same; when that is said to be an older version's; and where a newer version of the mod is.

    python tests/mod_oldver_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import io
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests'), str(ROOT / 'tools')]
import libarchive_units  # noqa: E402
from bdat_merge_test import Table, to_json, write_file  # noqa: E402
from coop_addon_test import clang  # noqa: E402
from menu_text_test import tables as texts  # noqa: E402

WIN = os.name == 'nt'
COLS = [(0x11111111, 9), (0x22222222, 3)]
NAMES = (0xA0000001, 0xA0000002, 0xA0000003)


def table(name, rows, skip=(), cols=COLS):   # row 10 is empty: only a table with such a row between others lets rows be removed
    return Table(name, cols, [(name + 0x1000 * (r + 1), r % 10 and r, *(0,) * (len(cols) - 2)) for r in range(rows) if r not in skip])


def common(skip=((), (), ()), tables=3, cols=COLS):
    return write_file([table(n, 60, s, cols) for n, s in list(zip(NAMES, skip))[:tables]])


GAME = common()
OLD = common((range(45, 60), range(50, 60), ()))           # 25 rows in 2 tables, at their ends
END = common((range(30, 60), (), ()))                      # 30 rows, all of one table
FEW = common(((3,), (59,), (59,)))
ONE = common(((59,), (), ()))


def patch(rows):
    return json.dumps({'patch': True, 'rows': rows}).encode()


def make_zip(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return buf.getvalue()


# files below romfs/, what is said
CASES = {
    'the same': ({'bdat/common.bdat': GAME}, '0/0/0/0'),
    'old': ({'bdat/common.bdat': OLD, 'chr/np/a.wimdo': b'x'}, '25/2/0/0|old, 25 kept'),
    'old, in capitals': ({'BDAT/Common.bdat': OLD}, '25/2/0/0|old, 25 kept'),
    'one table cut short': ({'bdat/common.bdat': END}, '30/1/0/0|30 kept'),
    'a few': ({'bdat/common.bdat': FEW}, '3/3/0/0|3 kept'),
    'one': ({'bdat/common.bdat': ONE}, '1/1/0/0|one kept'),
    'a table': ({'bdat/common.bdat': common(tables=2)}, '0/0/1/0|parts kept'),
    'text': ({'bdat/jp/common_ms.bdat': OLD}, '25/2/0/0|old, 25 kept'),
    'text in every language': ({f'bdat/{lang}/common_ms.bdat': OLD for lang in ('us', 'jp', 'fr')}, '25/2/0/0|old, 25 kept'),
    'both': ({'bdat/common.bdat': OLD, 'bdat/jp/common_ms.bdat': ONE}, '26/3/0/0|old, 26 kept'),
    'some rows': ({'bdat/common/A0000001.json': patch([{'$id': 3, '<22222222>': 7}])}, '0/0/0/0'),
    'no tables': ({'chr/np/a.wimdo': b'x'}, '0/0/0/0'),
    'damaged': ({'bdat/common.bdat': b'BDAT' + b'\0' * 50}, '0/0/0/0'),
    'not the game\'s': ({'bdat/other.bdat': OLD, 'chr/np/a.wimdo': b'x'}, '0/0/0/0'),
}


@unittest.skipUnless(clang(), 'clang is not installed')
class ModOldverTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc, work, rt = clang(), ROOT / 'build' / 'test' / 'mod_oldver', ROOT / 'runtime'
        work.mkdir(parents=True, exist_ok=True)
        cls.env = {k: v for k, v in os.environ.items() if not k.startswith('XCX_')}
        if WIN:
            cls.env['PATH'] = str(Path(cc).parent) + os.pathsep + cls.env.get('PATH', '')
        (work / 'ids.c').write_text('#include <stddef.h>\n#include "mod_ids.h"\n'
                                    'BdatId *mod_ids_of(const char *mod, int *n) { (void)mod; *n = 0; return NULL; }\n')
        cls.exe = work / ('mod_oldver_check' + ('.exe' if WIN else ''))
        libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32'] if WIN else ['-lpthread', '-ldl', '-lm']
        flags = [] if WIN else ['-D__builtin_cpu_supports(feature)=0']
        flags += os.environ.get('XCX_TEST_CFLAGS', '').split()
        subprocess.run([cc, '-fsyntax-only', '-Wall', '-Wextra', '-Werror', '-Wno-format-nonliteral', '-std=gnu11', f'-I{rt}', *flags,
                        str(rt / 'mod_oldver.c')], check=True, env=cls.env)
        units = ('romfs_mods.c', 'file_patch.c', 'mod_files.c', 'mod_oldver.c', 'mod_name.c', 'mod_layout.c', 'mod_archive.c', 'mod_archive_read.c',
                 'mod_zip.c', 'platform/common.c', 'platform/win32.c' if WIN else 'platform/linux.c', 'sha256.c', 'mod_read.c', 'bdat_merge.c', 'gimk_merge.c')
        cflags = ['-O1', '-w', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', *flags, '-DFILE_PATCH_NO_SERVE']

        def run(command):
            r = subprocess.run([cc, *command], capture_output=True, text=True, env=cls.env)
            if r.returncode:
                raise AssertionError((r.stdout + r.stderr)[-6000:])

        def compile_one(source):
            out = work / (source.stem + '.o')
            run([*cflags, '-c', str(source), '-o', str(out)])
            return str(out)

        with ThreadPoolExecutor(4) as pool:
            objects = list(pool.map(compile_one, [ROOT / 'tests/mod_oldver_check.c', work / 'ids.c', *(rt / f for f in units)]))
        run([*flags, *objects, *libarchive_units.build(cc, work, [], cls.env), *libs, '-o', str(cls.exe)])

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx-oldver-')
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.mods, self.down, self.lib, self.game = (self.dir / d for d in ('mods', 'down', 'lib', 'game'))
        for d in (self.mods, self.down, self.lib, self.dir / 'temp', *(self.game / 'bdat' / lang for lang in ('us', 'jp', 'fr'))):
            d.mkdir(parents=True)
        (self.game / 'bdat/common.bdat').write_bytes(GAME)
        for lang in ('us', 'jp', 'fr'):
            (self.game / f'bdat/{lang}/common_ms.bdat').write_bytes(GAME)
        (self.dir / 'game.txt').write_text('\na bdat/common.bdat\na bdat/us/common_ms.bdat\na bdat/jp/common_ms.bdat\na bdat/fr/common_ms.bdat\n'
                                           'a chr/np/a.wimdo\n', encoding='utf-8', newline='\n')
        self.entries = []

    def says(self, *steps, temp=()):
        (self.lib / 'index-4.json').write_text(json.dumps({'format': 4, 'mods': self.entries}), encoding='utf-8')
        (self.dir / 'steps.txt').write_text(''.join(''.join(f'{a}\n' for a in s) + '\n' for s in steps), encoding='utf-8', newline='\n')
        r = subprocess.run([str(self.exe)], capture_output=True, timeout=120, env=dict(
            self.env, XCX_MOD_DIR=str(self.mods), XCX_TEST_SERVE=str(self.lib), XCX_TEST_STEPS=str(self.dir / 'steps.txt'), XCX_ARCHIVE_FAULTS='0',
            XCX_TEST_GAME=str(self.dir / 'game.txt'), XCX_TEST_TABLES=str(self.game), XCX_TEST_DOWN=str(self.down),
            TMP=str(self.dir / 'temp'), TEMP=str(self.dir / 'temp'), TMPDIR=str(self.dir / 'temp')))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(sorted((self.dir / 'temp').iterdir()), list(temp), 'the unpacked tables stay')
        return [line[2:] for line in r.stdout.decode('utf-8').splitlines() if line.startswith('> ')]   # the others are mod_library_scan.c's

    def file(self, name, files):
        path = self.down / name
        path.write_bytes(make_zip({f'romfs/{k}': v for k, v in files.items()}))
        return path

    def put(self, mod, files, ini=None):
        for name, data in files.items():
            path = self.mods / mod / 'romfs' / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        if ini:
            (self.mods / mod / 'library.ini').write_text(''.join(f'{k} = {v}\n' for k, v in ini.items()), encoding='utf-8')

    def test_the_file_and_the_folder_say_the_same(self):
        for i, (files, _) in enumerate(CASES.values()):
            self.file(f'case{chr(97 + i)}.zip', files)
            self.put(f'm{i}', files)
        got = self.says(*(('file', self.down / f'case{chr(97 + i)}.zip') for i in range(len(CASES))), *(('mod', f'm{i}') for i in range(len(CASES))))
        want = [w for _, w in CASES.values()]
        self.assertEqual([g.split(' copies ')[1] for g in got], want * 2)

    def test_a_table_as_json(self):
        self.put('m', {'bdat/common/A0000001.json': to_json(table(NAMES[0], 35)).encode()})
        self.assertEqual(self.says(('mod', 'm')), ['1 copies 25/1/0/0|25 kept'])

    def test_rows_removed_on_purpose(self):
        gone = [{'$id': r + 1, '$remove': True} for r in range(45, 60)]
        more = [{'$id': r + 1, '$remove': True} for r in range(50, 60)]
        self.put('all', {'bdat/common/A0000001.json': patch(gone), 'bdat/common/A0000002.json': patch(more)})
        self.put('copy', {'bdat/common.bdat': OLD, 'bdat/common/A0000001.json': patch(gone), 'bdat/common/A0000002.json': patch(more)})
        self.assertEqual([s.split(' copies ')[1] for s in self.says(('mod', 'all'), ('mod', 'copy'))], ['0/0/0/0'] * 2)

    def test_json_that_would_take_the_memory(self):
        """Some KB of a zip, many MB of tables: not looked at, in the file or once it is installed."""
        rows = b'[' + b'0,' * (5 << 20) + b'0]'
        name = 'bdat/common/A0000001.json'
        self.put('huge', {name: rows})
        self.assertEqual(self.says(('file', self.file('Huge.zip', {name: rows})), ('mod', 'huge')), ['0 copies 0/0/0/0'] * 2)
        halves = {f'bdat/common/A000000{i}.json': b'[' + b'0,' * (5 << 19) + b'0]' for i in (1, 2)}   # together past it
        self.assertEqual(self.says(('file', self.file('Halves.zip', halves))), ['0 copies 0/0/0/0'])

    def test_parts(self):
        """The same file in two parts lacks its rows once; another file's come on top."""
        self.put('pack.a', {'bdat/common.bdat': OLD})
        self.put('pack.b', {'bdat/common.bdat': ONE})
        self.put('pack.c', {'bdat/us/common_ms.bdat': FEW})
        self.assertEqual(self.says(('mod', 'pack', 'pack.a', 'pack.b', 'pack.c')), ['3 copies 28/5/0/0|old, 28 kept'])

    def test_what_a_killed_game_left(self):
        """Its folder of unpacked tables goes the next time one is made; a newer one is another game's that runs."""
        old, new, other = (self.dir / 'temp' / name for name in ('xcx-tables-77-88', 'xcx-tables-77-89', 'xcx-tables-mine'))
        for folder, age in ((old, 7), (new, 1), (other, 7)):
            (folder / 'romfs/bdat').mkdir(parents=True)
            (folder / 'romfs/bdat/common.bdat').write_bytes(OLD)
            os.utime(folder, (time.time() - age * 3600,) * 2)
        self.says(('file', self.file('X.zip', {'bdat/common.bdat': OLD})), temp=[new, other])
        for folder in (new, other):
            self.assertEqual((folder / 'romfs/bdat/common.bdat').read_bytes(), OLD)

    def test_nothing_is_read_twice(self):
        self.put('m', {'bdat/common.bdat': OLD})
        self.put('n', {'chr/np/a.wimdo': b'x'})
        path = self.file('X.zip', {'bdat/common.bdat': OLD})
        line = '25/2/0/0|old, 25 kept'
        self.assertEqual(self.says(('mod', 'm'), ('mod', 'n'), ('mod', 'm'), ('file', path), ('file', path)),
                         [f'1 copies {line}', '0 copies 0/0/0/0', f'0 copies {line}', f'1 copies {line}', f'0 copies {line}'])

    def test_asked_again_during_the_look(self):
        name, (files, _) = next(iter(CASES.items()))
        for i in range(3):
            self.put(f'm.{i}', files)
        got = self.says(('again', 'm.0', 'm.1', 'm.2'))
        self.assertNotEqual(got, ['never told'])
        self.assertEqual(got[0].split(' copies ')[1], self.says(('mod', 'm.0', 'm.1', 'm.2'))[0].split(' copies ')[1])

    def test_canceled(self):
        path = self.file('X.zip', {'bdat/common.bdat': OLD})
        self.assertEqual(self.says(('file', path, 'stop'), ('file', path)), ['0 copies 0/0/0/0', '1 copies 25/2/0/0|old, 25 kept'])

    def test_a_newer_version_in_downloads(self):
        path = self.file('Better Map v1.2.zip', {'bdat/common.bdat': OLD})
        for name in ('Better Map v1.1.zip', 'Better Map v1.10.zip', 'Better Map v1.3.7z', 'Better Maps v9.1.zip', 'Better Map v2.0.txt'):
            (self.down / name).write_bytes(b'PK')
        self.put('better-map', {'bdat/common.bdat': OLD}, {'name': 'Better Map', 'version': '1.10', 'kind': 'romfs', 'source': 'zip'})
        self.put('better-map-old', {'bdat/common.bdat': OLD}, {'name': 'Better Map', 'version': '1.0', 'kind': 'romfs', 'source': 'zip'})
        got = [s.split('kept', 1)[1] for s in self.says(('file', path), ('mod', 'better-map'), ('mod', 'better-map-old'))]
        self.assertEqual(got, ['|downloads: Better Map v1.10', '', '|downloads: Better Map v1.10'])

    def test_a_newer_version_in_the_library(self):
        self.entries = [{'id': 'the-map', 'kind': 'romfs', 'name': 'Better Map', 'version': '1.5', 'requires': [], 'description': 'd', 'author': 'A',
                         'license': '', 'homepage': 'https://example.com/1', 'url': 'https://example.com/1.zip', 'sha256': '0' * 64, 'size': 9}]
        for version, want in (('1.2', '|library: Better Map 1.5'), ('1.6', '')):
            path = self.file(f'Better Map v{version}.zip', {'bdat/common.bdat': OLD})
            self.assertEqual(self.says(('file', path))[0].split('kept', 1)[1], want)
        self.assertEqual(self.says(('file', self.file('Better Map v1.0.zip', {'bdat/common.bdat': GAME}))), ['1 copies 0/0/0/0'])   # nothing to complain of

    def test_the_lines(self):
        for said, want in (((20, 2, 0, 0, 0, ''), 'old, 20 kept'), ((19, 2, 0, 0, 0, ''), '19 kept'), ((20, 1, 0, 0, 0, ''), '20 kept'),
                           ((104, 4, 0, 104, 0, ''), 'old|some lost'), ((3, 1, 0, 1, 0, ''), 'some lost'), ((0, 0, 0, 2, 0, ''), 'some lost'),
                           ((104, 4, 1, 0, 0, ''), 'old, 104 kept'), ((5, 1, 1, 0, 0, ''), 'parts kept'),
                           ((104, 4, 0, 1, 1, 'X 2'), 'old|some lost|downloads: X 2'), ((1, 1, 0, 0, 2, 'X 2'), 'one kept|library: X 2')):
            self.assertEqual(self.says(('say', *(str(a) or '-' for a in said)))[0].split('|', 1)[1], want)


class ModOldverTextTest(unittest.TestCase):
    def test_the_texts(self):
        for name in ('text_en', 'text_zh_hans'):
            got = {k: v for k, v in texts()[name].items() if k.startswith('UI_CAT_OLDVER_')}
            self.assertEqual({k[14:]: v.count(b'%') for k, v in got.items()},
                             {'KEPT': 1, 'OLD': 0, 'FEW': 1, 'ONE': 0, 'PARTS': 0, 'LOST': 0, 'LOOKING': 0, 'LIBRARY': 1, 'DOWNLOADS': 1}, name)


if __name__ == '__main__':
    unittest.main()
