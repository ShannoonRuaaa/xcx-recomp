"""Mod files the player downloaded (runtime/mod_files.c), from the archive to the mods folder, with the library's own install
(runtime/mod_library.c) and the archive reader's process: what a file is, parts by size and SHA-256 in any order and under any
name, the questions, Cancel, files that change, and the end of the process at any moment. The player's files stay as they are.

    python tests/mod_files_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
    XCX_TEST_CFLAGS='-fsanitize=address -g -DMOD_ARCHIVE_MEMORY=(1ull<<46)' python tests/mod_files_test.py      with the address checker, on Linux
"""
import hashlib
import io
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests'), str(ROOT / 'tools')]
import libarchive_units  # noqa: E402
from archive_maker import rar5, seven  # noqa: E402
from coop_addon_test import clang  # noqa: E402
from mod_library_keep_test import put, tree  # noqa: E402

WIN = os.name == 'nt'
PAGE = 'https://example.com/mods/1'
GAME = ('a bdat/common.bdat', 'a bdat/us/common_ms.bdat', 'a chr/np/a.wimdo', 'l movie/op.usm')


def make_zip(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(zipfile.ZipInfo(name), data)   # no time of today: the same bytes each time
    return buf.getvalue()


PARTS = {'all': rar5([('bdat', None), ('bdat/common.bdat', b'all of it' * 900)]),
         'probe': make_zip({'Probe/bdat/common/T1.json': b'{"probe": 1}'}),
         'sensor': make_zip({'romfs/bdat/common/T2.json': b'{"sensor": 1}', 'readme.txt': b'hi'})}


@unittest.skipUnless(clang(), 'clang is not installed')
class ModFilesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc, work, rt = clang(), ROOT / 'build' / 'test' / 'mod_files', ROOT / 'runtime'
        work.mkdir(parents=True, exist_ok=True)
        cls.env = {k: v for k, v in os.environ.items() if not k.startswith('XCX_')}
        if WIN:
            cls.env['PATH'] = str(Path(cc).parent) + os.pathsep + cls.env.get('PATH', '')
        (work / 'ids.c').write_text('#include <stddef.h>\n#include "mod_ids.h"\n'
                                    'BdatId *mod_ids_of(const char *mod, int *n) { (void)mod; *n = 0; return NULL; }\n')
        cls.exe = work / ('mod_files_check' + ('.exe' if WIN else ''))
        libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32'] if WIN else ['-lpthread', '-ldl', '-lm']
        flags = [] if WIN else ['-D__builtin_cpu_supports(feature)=0']   # as in mods_manager_test.py, scan_exe
        flags += os.environ.get('XCX_TEST_CFLAGS', '').split()   # -fsanitize=address -g (Linux)
        for name in ('mod_files.c', 'mod_name.c', 'mod_layout.c', 'mod_archive.c', 'mod_archive_read.c'):
            subprocess.run([cc, '-fsyntax-only', '-Wall', '-Wextra', '-Werror', '-std=gnu11', f'-I{rt}', *flags,
                            *(f'-I{d}' for d in libarchive_units.INCLUDES if name == 'mod_archive_read.c'), str(rt / name)], check=True, env=cls.env)
        r = subprocess.run([cc, '-O1', '-w', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', *flags, '-DFILE_PATCH_NO_SERVE',
                            str(work / 'ids.c'), str(ROOT / 'tests' / 'mod_files_check.c'),
                            *(str(rt / f) for f in ('romfs_mods.c', 'file_patch.c', 'mod_files.c', 'mod_name.c', 'mod_layout.c', 'mod_archive.c', 'mod_archive_read.c', 'mod_zip.c',
                                                    'platform/common.c', 'platform/win32.c' if WIN else 'platform/linux.c', 'sha256.c', 'mod_read.c')),
                            *libarchive_units.build(cc, work, [], cls.env), *libs, '-o', str(cls.exe)],
                           capture_output=True, text=True, env=cls.env)
        if r.returncode:
            raise AssertionError((r.stdout + r.stderr)[-6000:])

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx-files-')
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.root, self.down, self.lib = self.dir / 'mods', self.dir / 'Загрузки', self.dir / 'library'
        for d in (self.root, self.down, self.lib):
            d.mkdir()
        self.version, self.needs, self.entries = '1.0', [], None
        (self.dir / 'game.txt').write_text('\n' + '\n'.join(GAME) + '\n', encoding='utf-8', newline='\n')

    def index(self):
        """The library: one mod in three parts, which its own page has."""
        parts = [{'id': i, 'name': f'The {i}', 'description': '', 'page': PAGE, 'file': f'{i}.zip', 'sha256': hashlib.sha256(d).hexdigest(),
                  'size': len(d), 'includes': ['probe'] if i == 'all' else []} for i, d in PARTS.items()]
        entry = {'id': 'tweaks', 'kind': 'romfs', 'name': 'Tweaks', 'version': self.version, 'requires': [], 'description': 'd', 'author': 'A',
                 'license': '', 'homepage': PAGE, 'download': 'manual', 'parts': parts, **({'needs': self.needs} if self.needs else {})}
        (self.lib / 'index-4.json').write_text(json.dumps({'format': 4, 'mods': self.entries or [entry]}), encoding='utf-8')

    def file(self, name, data):
        path = self.down / name
        path.write_bytes(data)
        return path

    def run_steps(self, *steps, code=0, **env):
        self.index()
        (self.dir / 'steps.txt').write_text(''.join(''.join(f'{a}\n' for a in s) + '\n' for s in steps), encoding='utf-8', newline='\n')
        before = {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in self.down.iterdir()}
        r = subprocess.run([str(self.exe)], capture_output=True, timeout=120, env=dict(
            self.env, XCX_MOD_DIR=str(self.root), XCX_TEST_SERVE=str(self.lib), XCX_TEST_STEPS=str(self.dir / 'steps.txt'),
            XCX_TEST_GAME=str(self.dir / 'game.txt'), XCX_ARCHIVE_FAULTS='0', **env))
        out = r.stdout.decode('utf-8').replace('\r\n', '\n').splitlines()
        self.assertIn(r.returncode, (code, 0), (out, r.stderr))
        if 'XCX_TEST_SPOIL' not in env:
            self.assertEqual({p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in self.down.iterdir()}, before, 'the player\'s files changed')
        self.assertNotIn('progress went back', out)
        return out

    def install(self, *paths, more=(), **env):
        return self.run_steps(('install', *paths), *more, **env)

    def ini(self, mod):
        return dict(line.split(' = ', 1) for line in (self.root / mod / 'library.ini').read_text('utf-8').splitlines() if ' = ' in line)

    def here(self):
        return sorted(p.name for p in self.root.iterdir() if p.name not in ('.index-4.json', '.queue', '.versions'))   # the list, read again at each start

    def test_parts_in_any_order_under_any_name(self):
        files = [self.file('b (1).zip', PARTS['probe']), self.file('Всё.rar', PARTS['all'])]
        for unread in ({}, {'XCX_TEST_UNREAD': '1'}):
            with self.subTest(unread=unread):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.assertIn('set done 0 tweaks.all', self.install(*files, **unread))
                self.assertEqual(self.here(), ['tweaks.all', 'tweaks.probe'])
                self.assertEqual(tree(self.root / 'tweaks.all'), {'romfs/bdat/common.bdat': b'all of it' * 900})
                self.assertEqual(tree(self.root / 'tweaks.probe'), {'romfs/bdat/common/T1.json': b'{"probe": 1}'})
        ini = self.ini('tweaks.all')
        self.assertEqual(len(ini.pop('content')), 64)
        self.assertEqual(ini, {'name': 'Tweaks: The all', 'author': ini['author'], 'version': '1.0', 'kind': 'romfs', 'source': PAGE,
                               'group': 'tweaks', 'group_name': 'Tweaks', 'part': 'all', 'includes': 'probe'})

    def test_a_7z(self):
        path = self.file('Мой мод.7z', seven([('Мод', None), ('Мод/romfs/chr/np/a.wimdo', b'model' * 900), ('Мод/readme.txt', b'hi')]))
        self.assertIn('set done 0', '\n'.join(self.install(path)))
        (mod,) = self.here()
        self.assertEqual(tree(self.root / mod)['romfs/chr/np/a.wimdo'], b'model' * 900)

    def test_a_part_twice_and_a_stranger_among_them(self):
        files = [self.file('a.zip', PARTS['probe']), self.file('b.zip', PARTS['probe']),
                 self.file('Мой мод-31-1-2-1745514276.zip', make_zip({'romfs/chr/np/a.wimdo': b'x'}))]
        self.assertIn('set done 0 mod', self.install(*files))
        self.assertEqual(self.here(), ['mod', 'tweaks.probe'])
        self.assertEqual((self.ini('mod')['name'], self.ini('mod')['source']), ('Мой мод', 'zip'))

    def test_the_archive_of_a_mod_the_game_downloads(self):
        """From a browser, under any name: it is that mod, with its id, name and version, and its next version updates it."""
        def entry(version, data):
            return {'id': 'bell', 'kind': 'romfs', 'name': 'Zinc Bell', 'version': version, 'requires': [], 'description': '', 'author': 'A', 'license': '',
                    'homepage': '', 'url': 'https://example.com/bell.zip', 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}
        old, new = (make_zip({'romfs/bdat/common/T1.json': b'{"bell": %d}' % n}) for n in (1, 2222))
        hosted = {'id': 'loose', 'kind': 'romfs', 'name': 'Loose', 'version': '1', 'requires': [], 'description': '', 'author': 'A', 'license': '', 'homepage': '',
                  'path': 'mods/loose', 'files': [{'name': 'mod.json', 'sha256': hashlib.sha256(old).hexdigest(), 'size': len(old)}]}
        for version, data in (('1.0', old), ('1.1', new)):
            self.entries = [hosted, entry(version, data)]
            path = self.file(f'download ({version}).zip', data)
            out = self.run_steps(('listed', '*', str(len(data))), ('listed', 'bell', '0'), ('look', path), ('install', path))
            lists = [line for line in out if line.startswith('lists ')]
            self.assertEqual(len(lists), 1, out)   # not by its id alone: it has no page to be downloaded from; nor the mod in single files
            self.assertTrue(lists[0].startswith('lists bell|Zinc Bell|'), out)
            self.assertIn('is bell|Zinc Bell|||1', out)
            self.assertIn('set done 0 bell', out)
            self.assertEqual(self.here(), ['bell'])
            self.assertEqual((self.ini('bell')['name'], self.ini('bell')['version'], self.ini('bell')['source']), ('Zinc Bell', version, 'library'))
            self.assertEqual(tree(self.root / 'bell'), {'romfs/bdat/common/T1.json': b'{"bell": %d}' % (1 if data is old else 2222)})

    def test_the_game_files_of_a_mod_in_the_library(self):
        """The zip of a mod whose script is in the library is no mod by itself: the player is sent to the list."""
        data = make_zip({'romfs/bdat/common/T1.json': b'{}'})
        pin = {'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}
        self.entries = [{'id': 'mix', 'kind': 'lua', 'name': 'Mixed', 'version': '1', 'homepage': PAGE, 'path': 'mods/mix', 'install': 3, 'zip': dict(pin, url='https://example.com/a.zip'),
                         'files': [dict(pin, name=n) for n in ('mod.json', 'main.lua')]}]
        path = self.file('mixed.zip', data)
        out = self.run_steps(('look', path), ('install', path))
        self.assertIn('is mix|Mixed|||1', out)
        self.assertEqual([line.split('|')[0] for line in out if line.startswith('why ')], ['why 0 0 5'] * 2, out)
        self.assertTrue(any(line.startswith('set failed 11 ') for line in out), out)
        self.assertEqual(self.here(), [])
        for kind in ('lua', 'romfs'):   # and so it is when whoever installs it didn't keep that it is only the game files
            self.entries[0].update(kind=kind, files=[dict(pin, name=n) for n in ('mod.json', 'main.lua')[:1 + (kind == 'lua')]])
            with mock.patch.dict(os.environ, XCX_TEST_FORGET='1', XCX_TEST_UNREAD='1'):
                out = self.run_steps(('install', path))
            self.assertTrue(any(re.match(r'why 0 0 5\|.*Mixed', line) for line in out), out)
            self.assertEqual(self.here(), [])

    def test_an_update_asks_nobody_and_one_changed_by_hand_does(self):
        path = self.file('p.zip', PARTS['probe'])
        self.install(path)
        self.version = '1.1'
        self.assertIn('set done 0 tweaks.probe', self.install(path))
        self.assertEqual((self.ini('tweaks.probe')['version'], self.here()), ('1.1', ['tweaks.probe']))
        (self.root / 'tweaks.probe' / 'romfs' / 'mine.bin').write_bytes(b'my work')
        out = self.install(path, more=[('no',)])
        self.assertIn('set asked 0 tweaks.probe', out)
        self.assertEqual((self.root / 'tweaks.probe' / 'romfs' / 'mine.bin').read_bytes(), b'my work')
        self.assertIn('set done 0 tweaks.probe', self.install(path, more=[('yes',)]))
        self.assertEqual(self.here(), ['.previous', 'tweaks.probe'])
        kept = next((self.root / '.previous').iterdir())
        self.assertEqual((kept / 'romfs' / 'mine.bin').read_bytes(), b'my work')

    def test_names(self):
        same = {'romfs/chr/np/a.wimdo': b'x'}
        for name, title, mid in (('Map\u202egpj.zip', 'Mapgpj', 'mapgpj'), ('My Mod v1.2.zip', 'My Mod v1.2', 'my-mod-v1.2'), ('all tweaks-10-1-0-1745514276.zip', 'all tweaks', 'all-tweaks'),
                                 ('all tweaks-10-1-0-1745514276 (2).zip', 'all tweaks', 'all-tweaks'), ('60fps.zip', '60fps', 'mod-60fps'),
                                 ('Мод.zip', 'Мод', 'mod'), ('a-1-2-3.zip', 'a-1-2-3', 'a-1-2-3'), ('Mod (2016).zip', 'Mod (2016)', 'mod-2016')):
            out = self.run_steps(('look', self.file(name, make_zip(same))))
            self.assertIn(f'is {mid}|{title}|zip||0', out)
        # as Setup names them, but for the browser's " (2)"
        from installer import mods
        for name in ('My Mod v1.2.zip', 'all tweaks-10-1-0-1745514276.zip', '60fps.zip', 'Мод.zip', 'a-1-2-3.zip', 'Mod (2016).zip', '-.zip', 'Ü - x..zip',
                     'x' * 90 + '.zip', '10-1-0-1745514276.zip'):
            title = mods.archive_name(name)
            self.assertIn(f'is {mods.slug(title)}|{title}|zip||0', self.run_steps(('look', self.file(name, make_zip(same)))), name)

    def test_two_mods_whose_names_give_one_id(self):
        one = self.file('Мод.zip', make_zip({'romfs/chr/np/a.wimdo': b'1'}))
        two = self.file('Другой.zip', make_zip({'romfs/chr/np/a.wimdo': b'2'}))
        self.install(one)
        self.assertIn('set done 0 mod-2', self.install(two))
        self.assertIn('set done 0 mod', self.install(one))   # the first again: an update of it
        self.assertEqual(self.here(), ['mod', 'mod-2'])
        self.assertEqual(tree(self.root / 'mod')['romfs/chr/np/a.wimdo'], b'1')

    def test_versions_in_names(self):
        """What is left of a name without its version, and which of two is the newer one."""
        cases = {('X-0-5-0', 'X-0-6.0'): ('x', '0.5.0', 'x', '0.6.0', -1),
                 ('My Mod v1.3', 'my_mod-V1.2'): ('mymod', '1.3', 'mymod', '1.2', 1),
                 ('Mod v2', 'Mod ver. 3'): ('mod', '2', 'mod', '3', -1),
                 ('Modv1.2', 'Mod 1.2.0'): ('mod', '1.2', 'mod', '1.2.0', 0),
                 ('A 1.2 beta 2', 'A 1.2'): ('a', '1.2-beta2', 'a', '1.2', -1),
                 ('A 1.2rc1', 'A 1.2 Beta'): ('a', '1.2-rc1', 'a', '1.2-beta', 1),
                 ('A 1.2b', 'A 1.2a'): ('a', '1.2b', 'a', '1.2a', 1),
                 ('A 1.10', 'A 1.9 final'): ('a', '1.10', 'a', '1.9', 1),
                 ('A (1.2)', 'A'): ('a', '1.2', 'a', '', 0),
                 ('Мой МОД ЁЖ 1.2', 'мой мод ёж 1.3'): ('моймодёж', '1.2', 'моймодёж', '1.3', -1),
                 ('ÉTÉ 1.0', 'été 2.0'): ('été', '1.0', 'été', '2.0', -1),
                 # two versions in one name: it can't be told which one is the mod's
                 ('A 2.0.0 v1.2', 'A 2.0.0 v1.3'): ('a', '', 'a', '', 0),
                 # no versions
                 ('M-SW1-0-6.0', 'M-SW2-0-6.0'): ('msw1', '0.6.0', 'msw2', '0.6.0', 0),
                 ('Pack 2', 'Pack 3'): ('pack2', '', 'pack3', '', 0),
                 ('FOV 90', '60fps'): ('fov90', '', '60fps', '', 0),
                 ('HUD 16-9', 'HUD 21-9'): ('hud169', '', 'hud219', '', 0),
                 ('HUD 1920-1080', 'HUD 1920x1080'): ('hud19201080', '', 'hud1920x1080', '', 0),
                 ('Dev', 'Verse 7'): ('dev', '', 'verse7', '', 0),
                 ('1.2', '...'): ('', '1.2', '', '', 0), ('v', 'v1.2x3'): ('v', '', 'v12x3', '', 0)}
        out = [line for line in self.run_steps(*(('name', *names) for names in cases)) if '|' in line]
        for names, want, got in zip(cases, cases.values(), out, strict=True):
            self.assertEqual(tuple(got.split('|')), tuple(map(str, want)), names)
        self.run_steps(*(('name', cut, 'x' * 300) for cut in ('Я' * 200, '1.' * 90, '9' * 200, 'v' * 200, 'é.1.' * 60)))

    WHOLE = {'romfs/bdat/common.bdat': b'c', 'romfs/bdat/us/common_ms.bdat': b't', 'romfs/chr/np/a.wimdo': b'x'}

    def twins(self, name, files=None):
        out = self.run_steps(('twins', self.file(name, make_zip(files or self.WHOLE))))
        return next(line for line in out if line.startswith('comes as '))[9:].split('|'), [line[5:] for line in out if line.startswith('twin ')]

    def test_another_version_of_a_mod_that_is_here(self):
        for old, new, name, version, order in (('X-0-5-0.zip', 'X-0-6.0.zip', 'X-0-6.0', '0.6.0', 1), ('X v1.2.zip', 'x_v1.3 (1).zip', 'x_v1.3', '1.3', 1),
                                               ('X v1.3.zip', 'X v1.2.7z', 'X v1.2', '1.2', -1), ('Мой мод 1.0.zip', 'МОЙ МОД 1.1.zip', 'МОЙ МОД 1.1', '1.1', 1),
                                               ('X 1.0-31-1-0-1745514276.zip', 'X 1.1-32-1-1-1745514999.zip', 'X 1.1', '1.1', 1)):
            with self.subTest(old):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.run_steps(('update', self.file(old, make_zip(self.WHOLE)), '-'))
                (mod,) = self.here()
                (self.root / 'romfs-enabled.txt').write_text(f'first\n{mod}\nlast\n')
                before, more = self.ini(mod), {**self.WHOLE, 'romfs/chr/np/a.wimdo': b'new'}
                row, twins = self.twins(new, more)
                self.assertEqual((row[1:], twins), ([name, version], [f'{mod}|{before["name"]}|{order}']))
                self.assertNotEqual(row[0], mod)   # nothing takes its place without the answer
                out = self.run_steps(('update', self.down / new, '0'))
                self.assertIn(f'set done 0 {mod}', out)   # and the library doesn't ask a second time
                self.assertEqual([p for p in self.here() if p != 'romfs-enabled.txt'], [mod])
                self.assertEqual((self.ini(mod)['name'], self.ini(mod)['version']), (name, version))
                self.assertEqual((self.root / 'romfs-enabled.txt').read_text(), f'first\n{mod}\nlast\n')   # on, in its place
                self.assertEqual((self.root / '.versions' / mod / 'romfs/chr/np/a.wimdo').read_bytes(), b'x')
                self.assertEqual((self.root / mod / 'romfs/chr/np/a.wimdo').read_bytes(), b'new')
                # its name is now the new file's, its id the old one's: the same file again is that mod, with nothing to ask
                self.assertEqual(self.twins(new, more), ([mod, name, version], []))
                row, twins = self.twins(old)
                self.assertEqual(twins, [f'{mod}|{name}|{-order}'])

    def test_the_same_name_is_an_update_as_before(self):
        path = self.file('X-0-5-0-31-0-5-1745514276.zip', make_zip(self.WHOLE))
        self.run_steps(('update', path, '-'))
        row, twins = self.twins('X-0-6-0-32-0-6-1745519999 (2).zip')
        self.assertEqual((row[0], twins), ('x', []))

    def test_a_file_of_a_library_mods_name(self):
        """It is another mod until the library knows its hash: beside the library's, whether that is installed or only listed, and never over it."""
        lib, mine = {'romfs/bdat/common/T1.json': b'{"bell": 1}'}, {'romfs/bdat/common/T1.json': b'{"mine": 1}'}
        data = make_zip(lib)
        self.entries = [{'id': 'zinc-bell', 'kind': 'romfs', 'name': 'Zinc Bell', 'version': '1.0', 'requires': [], 'description': '', 'author': 'A', 'license': '',
                         'homepage': '', 'url': 'https://example.com/bell.zip', 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}]
        self.assertEqual(self.twins('Zinc Bell.zip', mine), (['zinc-bell-2', 'Zinc Bell', ''], []))
        self.assertIn('set done 0 zinc-bell', self.install(self.file('bell.zip', data)))
        out = self.run_steps(('twins', self.file('Zinc Bell.zip', make_zip(mine))))
        self.assertIn('beside Zinc Bell', out)
        self.assertIn('set done 0 zinc-bell-2', self.install(self.down / 'Zinc Bell.zip'))
        self.assertIn('set done 0 zinc-bell-2', self.install(self.down / 'Zinc Bell.zip'))   # that one again
        self.assertEqual(self.here(), ['zinc-bell', 'zinc-bell-2'])
        self.assertEqual((tree(self.root / 'zinc-bell'), self.ini('zinc-bell')['source']), (lib, 'library'))
        self.assertEqual(tree(self.root / 'zinc-bell-2'), mine)
        # a part's id is the library's too
        self.entries = None
        self.assertEqual(self.twins('Tweaks.all.zip', mine)[0][0], 'tweaks-all')

    def test_the_library_asks_about_a_mod_from_a_file(self):
        """Should a file and a library mod get to one folder all the same, neither goes over the other without a question."""
        folder = self.root / 'tweaks.probe'
        (folder / 'romfs').mkdir(parents=True)
        (folder / 'romfs/a').write_bytes(b'mine')
        digest = hashlib.sha256(b'romfs/a\0' + hashlib.sha256(b'mine').hexdigest().encode() + b'\n').hexdigest()
        ini = 'name = Tweaks: The probe\nauthor = A\nversion = 1.0\nkind = romfs\nsource = %s\ncontent = ' + digest + '\n'
        path = self.file('p.zip', PARTS['probe'])
        for source, state in (('zip', 'asked 0'), ('archive', 'asked 0'), (PAGE, 'done 0')):
            (folder / 'library.ini').write_text(ini % source)
            with self.subTest(source):
                self.assertIn(f'set {state} tweaks.probe', self.install(path))

    def test_one_name_two_mods(self):
        """romfs.zip from two pages: the name alone makes nothing an update."""
        one, other = {'romfs/chr/np/a.wimdo': b'1'}, {'romfs/movie/op.usm': b'2'}
        self.install(self.file('romfs.zip', make_zip(one)))
        out = self.run_steps(('twins', self.file('romfs (1).zip', make_zip(other))))
        self.assertEqual([line for line in out if line.startswith(('comes', 'beside', 'twin'))], ['comes as mod-romfs-2|romfs|', 'beside romfs'])
        self.assertIn('set done 0 mod-romfs-2', self.install(self.down / 'romfs (1).zip'))
        self.assertEqual((tree(self.root / 'mod-romfs'), tree(self.root / 'mod-romfs-2')), (one, other))
        # each finds its own again
        for data, mod in ((one, 'mod-romfs'), (other, 'mod-romfs-2')):
            self.assertEqual(self.twins('romfs.zip', data), ([mod, 'romfs', ''], []))
        # some of the files, less than half: the player says; both alike: the same
        some = {'romfs/chr/np/a.wimdo': b'1', 'romfs/bdat/common.bdat': b'', 'romfs/bdat/us/common_ms.bdat': b''}
        self.install(self.file('w.zip', make_zip({**some, 'romfs/bdat/common/T1.json': b'{}'})))
        row, twins = self.twins('w.zip', {'romfs/chr/np/a.wimdo': b'1', **{f'romfs/bdat/common/T{i}.json': b'{}' for i in range(2, 9)}})
        self.assertEqual((row[0], twins), ('w-2', ['w|w|0']))
        (self.root / 'mod-romfs-2/romfs/chr/np').mkdir(parents=True)
        (self.root / 'mod-romfs-2/romfs/chr/np/a.wimdo').write_bytes(b'')
        self.assertEqual(sorted(self.twins('romfs.zip', one)[1]), ['mod-romfs-2|romfs|0', 'mod-romfs|romfs|0'])

    def test_the_next_reading_of_the_folder_leaves_it(self):
        """A mod's folder is no layout that the game or Setup moves somewhere else: it stays where it was installed, and on."""
        from installer import mods
        names = ('romfs', 'ROMFS (1)', 'atmosphere', 'Contents', '0100453019AA8000', 'a100453019aa8000', 'romfs-mod', 'exefs', 'cheats', 'mod')
        want = ['mod-romfs', 'mod-romfs-2', 'mod-atmosphere', 'mod-contents', 'mod-0100453019aa8000', 'mod-a100453019aa8000', 'romfs-mod', 'exefs', 'cheats', 'mod']
        for i, (name, mod) in enumerate(zip(names, want)):
            with self.subTest(name):
                files = {f'romfs/movie/{i}.usm': name.encode()}
                self.assertIn(f'set done 0 {mod}', self.install(self.file(f'{name}.zip', make_zip(files)), more=[('again', mod)]))
                self.assertEqual(self.run_steps(('again',)).count(f'after {mod} 1'), 1)
                self.assertEqual(mods.normalise(self.root), [])
                self.assertEqual(tree(self.root / mod), files)
        out = self.run_steps(('again',))
        self.assertEqual(sorted(line for line in out if line.startswith(('note', 'after'))), sorted(f'after {mod} 1' for mod in want))

    def test_one_name_and_what_its_mod_json_says(self):
        """The same name and author there is the same mod, whatever its files are now; a mod with no game files has nothing else."""
        def mod(who, **files):
            return {'mod.json': json.dumps(who).encode(), **{f'romfs/movie/{k}.usm': v for k, v in files.items()}}
        temp = {k: str(self.dir / 'temp') for k in ('TMP', 'TEMP', 'TMPDIR')}
        (self.dir / 'temp').mkdir()
        me = {'name': 'Mine', 'author': 'Me'}
        for old, new, same in ((mod(me, a=b''), mod(me, b=b''), 1), (mod(me), mod(me), 1), (mod(me, a=b''), mod({'name': 'Mine', 'card': {'author': 'Me'}}, b=b''), 1),
                               (mod(me, a=b''), mod({'name': 'Mine', 'author': 'You'}, b=b''), 0), (mod(me), mod({'name': 'Yours', 'author': 'Me'}), 0),
                               (mod({}), mod({}), 0)):
            with self.subTest(old=old, new=new):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.install(self.file('m.zip', make_zip(old)))
                out = self.run_steps(('twins', self.file('m.zip', make_zip(new))), **temp)
                self.assertTrue(any(line.startswith('comes as m|' if same else 'comes as m-2|') for line in out), out)
                self.assertEqual(list((self.dir / 'temp').iterdir()), [])

    def test_ids_nothing_can_have(self):
        """Names Windows keeps for devices and names of our own files in the mods folder."""
        (self.root / 'enabled.txt').write_text('')
        (self.root / 'taken').write_text('a file')
        for name, mod in (('aux', 'mod-aux'), ('con.5', 'mod-con.5'), ('COM1', 'mod-com1'), ('enabled.txt', 'enabled-txt'), ('romfs-enabled.txt', 'romfs-enabled-txt'),
                          ('providers-enabled.txt', 'providers-enabled-txt'), ('.queue', 'queue'), ('catalog.json', 'catalog-json'), ('v1.txt.zip', 'v1.txt-zip'),
                          ('taken', 'taken-2')):
            with self.subTest(name):
                path = self.file(f'{name}.zip', make_zip({'romfs/chr/np/a.wimdo': b'x'}))
                self.assertIn(f'set done 0 {mod}', self.install(path))
                self.assertTrue((self.root / mod / 'romfs/chr/np/a.wimdo').is_file())
                path.unlink()
        self.assertEqual((self.root / 'enabled.txt').read_text(), '')

    def test_an_id_the_queue_has(self):
        path = self.file('Мод.zip', make_zip({'romfs/chr/np/a.wimdo': b'1'}))
        self.assertIn('then mod-2', self.run_steps(('twins', path, 'mod')))
        self.install(path)
        self.assertIn('then mod', self.run_steps(('twins', path, 'mod')))   # an update stays with its mod

    def test_what_is_no_other_version(self):
        self.run_steps(*(('install', self.file(name, make_zip(self.WHOLE))) for name in ('Big Guns 1.0.zip', 'M-SW1-0-6.0.zip', 'Pack 2.zip', 'Мод 1.0.zip')))
        for name in ('Big Guns Two 1.1.zip', 'Bigger Guns 1.1.zip', 'M-SW2-0-6.0.zip', 'M-SW2-0-7.0.zip', 'M-0-7.0.zip', 'Pack 3.zip', 'Моды 1.1.zip', '1.1.zip'):
            with self.subTest(name):
                self.assertEqual(self.twins(name)[1], [])
        # the name alone is not enough: other files, or less than half of them
        self.assertEqual(self.twins('Big Guns 1.1.zip', {'romfs/movie/op.usm': b'x'})[1], [])
        self.assertEqual(self.twins('Big Guns 1.1.zip', {'romfs/movie/op.usm': b'x', 'romfs/bdat/common/T1.json': b'{}', 'romfs/bdat/common.bdat': b'c'})[1], [])
        self.assertEqual(self.twins('Big Guns 1.1.zip', {'romfs/movie/op.usm': b'x', 'romfs/BDAT/common.bdat': b'c'})[1], ['big-guns-1.0|Big Guns 1.0|1'])

    def test_a_mod_of_the_library_is_no_candidate(self):
        """Nor a part of one: the library brings their versions."""
        data = {'romfs/bdat/common/T1.json': b'{"probe": 1}'}
        self.install(self.file('p.zip', PARTS['probe']))
        for source in (PAGE, 'library'):
            folder = self.root / f'old-{source[:4]}'
            (folder / 'romfs/bdat/common').mkdir(parents=True)
            (folder / 'romfs/bdat/common/T1.json').write_bytes(b'{}')
            (folder / 'library.ini').write_text(f'name = Tweaks 1.0\nkind = romfs\nsource = {source}\n')
        self.assertEqual(self.twins('Tweaks 1.1.zip', data)[1], [])
        self.assertEqual(self.twins('Tweaks: The probe 1.1.zip'.replace(':', ''), data)[1], [])

    def test_two_it_may_be(self):
        """Both are named; the answer says which. One put there by hand is one too, and is kept whole when it goes."""
        self.run_steps(('install', self.file('X 1.0.zip', make_zip(self.WHOLE))))
        (self.root / 'x-1-2/romfs/chr/np').mkdir(parents=True)
        (self.root / 'x-1-2/romfs/chr/np/a.wimdo').write_bytes(b'mine')
        by_hand = 'x-1-2'
        _, twins = self.twins('X 1.3.zip')
        ids = [t.split('|')[0] for t in twins]
        self.assertEqual(sorted(ids), sorted(['x-1.0', by_hand]))
        out = self.run_steps(('update', self.down / 'X 1.3.zip', str(ids.index('x-1.0'))))
        self.assertIn('set done 0 x-1.0', out)
        self.assertEqual((self.root / by_hand / 'romfs/chr/np/a.wimdo').read_bytes(), b'mine')
        # files that are nobody else's copy are asked about as ever
        _, twins = self.twins('X 1.4.zip')
        ids = [t.split('|')[0] for t in twins]
        out = self.run_steps(('update', self.down / 'X 1.4.zip', str(ids.index(by_hand))), ('yes',))
        self.assertIn(f'set asked 0 {by_hand}', out)
        self.assertIn(f'set done 0 {by_hand}', out)
        self.assertTrue(any(p.read_bytes() == b'mine' for p in (self.root / '.previous').rglob('a.wimdo')))

    def test_files_that_are_no_mod(self):
        # (archive, layout, other), and the library's reason: 11 a bad file, 2 not the listed one, 14 other
        cases = {'text.zip': (b'no archive at all', (2, 0, 0), 11), 'seven.7z': (b"7z\xbc\xaf'\x1c" + bytes(40), (3, 0, 0), 11),
                 'cut.zip': (PARTS['probe'][:-30], (3, 0, 0), 11), 'none.zip': (make_zip({'a/b.dat': b'x'}), (0, 2, 0), 11),
                 'inner.zip': (make_zip({'mod.zip': b'x'}), (0, 3, 0), 11), 'two.zip': (make_zip({'a/chr/np/a.wimdo': b'x', 'b/chr/np/a.wimdo': b'y'}), (0, 4, 0), 11),
                 'other.zip': (make_zip({'0100000000010000/romfs/x': b'x'}), (0, 5, 0), 11)}
        for name, (data, want, why) in cases.items():
            with self.subTest(name):
                path = self.file(name, data)
                out = self.run_steps(('look', path), ('install', path))
                self.assertEqual(sum(line.startswith('why %d %d %d|' % want) for line in out), 2, out)
                self.assertTrue(any(line.startswith(f'set failed {why} ') for line in out), out)
                self.assertEqual(self.here(), [])
        out = self.run_steps(('look', self.down / 'two.zip'), ('look', self.down / 'two.zip', 'b'))
        self.assertEqual([line for line in out if line.startswith(('choice', 'holds'))], ['choice a', 'choice b', 'holds 1 files, 1 bytes, look 1, top b'])
        self.assertIn('unknown', self.run_steps(('look', self.down / 'gone.zip')))

    def test_a_script_in_a_mod_without_game_files(self):
        for script, state in ((False, 'done 0'), (True, 'failed 18')):
            data = {'mod.json': json.dumps({'name': 'x', **({'script': 'main.lua'} if script else {})}).encode(), 'readme.txt': b'hi'}
            self.assertIn(f'set {state} own', self.install(self.file('own.zip', make_zip(data))))
            self.assertEqual(self.here(), [] if script else ['own'])
            shutil.rmtree(self.root)
            self.root.mkdir()

    def test_a_script_beside_game_files(self):
        """Refused before the player is asked, and never installed without its script. One in a folder beside the mod is no part of it."""
        game, card, lua = {'romfs/chr/np/a.wimdo': b'x'}, json.dumps({'script': 'main.lua'}).encode(), b'print(1)'
        for name, files in (('json', {**game, 'mod.json': card, 'main.lua': lua}), ('ini', {**game, 'mod.ini': b'name = x', 'main.lua': lua}),
                            ('case', {**game, 'Mod.JSON': card, 'Main.LUA': lua}), ('wasm', {**game, 'mod.json': card, 'x.wasm': b'\0asm'}),
                            ('above', {'mod.json': card, 'main.lua': lua, 'a/romfs/chr/np/a.wimdo': b'x'}),
                            ('alone', {'mod.ini': b'name = x', 'main.lua': lua})):
            with self.subTest(name):
                file = self.file(f'{name}.zip', make_zip(files))
                self.assertTrue(any(line.startswith('why 0 0 4|') for line in self.run_steps(('look', file))))
                self.install(file)
                self.assertEqual(self.here(), [])
                # the library's own file, picked by the player: no other rule
                data = file.read_bytes()
                self.entries = [{'id': 'kit', 'kind': 'romfs', 'name': 'Kit', 'version': '1', 'requires': [], 'description': '', 'author': 'A', 'license': '', 'homepage': '',
                                 'url': 'https://example.com/kit.zip', 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}]
                out = self.run_steps(('listed', '*', str(len(data))), ('look', file), ('install', file))
                self.assertIn('is kit|Kit|||1', out)
                self.assertEqual((sum(line.startswith('why 0 0 4|') for line in out), self.here()), (2, []), out)
                self.entries = None
        many = {'romfs/chr/np/a.wimdo': b'x', **{f'd{i}/mod.json': b'{}' for i in range(20000)}, **{f'e{i}/a.lua': b'' for i in range(20000)}}
        at = time.monotonic()
        self.assertIn('is many|many|zip||0', self.run_steps(('look', self.file('many.zip', make_zip(many)))))
        self.assertLess(time.monotonic() - at, 30)   # folder by folder it would be 400 million looks
        beside = self.file('beside.zip', make_zip({'a/romfs/chr/np/a.wimdo': b'x', 'b/mod.ini': b'name = x', 'b/main.lua': lua}))
        self.assertIn('set done 0 beside', self.install(beside))
        self.assertEqual(tree(self.root / 'beside'), {'romfs/chr/np/a.wimdo': b'x'})

    def test_a_mod_json_that_names_code(self):
        """Its files needn't be there, nor be called what the look goes by: nothing of it is installed."""
        for what in ({'script': 'gone.lua'}, {'draw': 'gone.wasm'}, {'menu': 'page.json'}):
            with self.subTest(what):
                self.install(self.file('own.zip', make_zip({'romfs/chr/np/a.wimdo': b'x', 'mod.json': json.dumps(what).encode()})))
                self.assertEqual(self.here(), [])

    def test_all_or_none(self):
        good, bad = self.file('p.zip', PARTS['probe']), self.file('bad.zip', make_zip({'romfs/chr/np/a.wimdo': b'x'})[:-9])
        self.assertIn('set failed 11 bad', self.install(good, bad))
        self.assertEqual(self.here(), [])

    def test_one_that_needs_a_newer_game(self):
        self.needs = ['from-the-future']
        out = self.install(self.file('p.zip', PARTS['probe']))
        self.assertTrue(any(line.startswith('why 0 0 3|') for line in out), out)
        self.assertEqual(self.here(), [])

    def test_a_file_that_changes_after_it_was_looked_at(self):
        for what, data, why in (('same size', PARTS['probe'], '2 tweaks.probe'), ('other size', PARTS['probe'], '2 tweaks.probe'),
                                ('same size', make_zip({'romfs/chr/np/a.wimdo': b'x' * 99}), '11 p')):
            with self.subTest(what, why=why):
                out = self.install(self.file('p.zip', data), XCX_TEST_SPOIL=what[0])
                self.assertIn(f'set failed {why}', out)
                self.assertEqual(self.here(), [])

    def test_a_picked_version_is_read_again(self):
        data = make_zip({f'{v}/chr/np/a.wimdo': v.encode() for v in ('red', 'blue')})
        out = self.run_steps(('from', self.file('two.zip', data), 'blue'))
        self.assertIn('kept blue, 0 files', out)
        self.assertEqual(out.count('set done 0 two'), 2, out)
        self.assertEqual((self.root / 'two/romfs/chr/np/a.wimdo').read_bytes(), b'blue')
        shutil.rmtree(self.root / 'two')
        out = self.run_steps(('from', self.file('two.zip', data), 'blue', 'spoil'), XCX_TEST_SPOIL='date')
        self.assertEqual(out.count('set failed 11 two'), 2, out)
        self.assertEqual(self.here(), [])

    def test_cancel(self):
        big = self.file('big.zip', make_zip({f'romfs/movie/{i}.usm': bytes(100 << 20) for i in range(8)}))   # over a second to write
        for at in ('0', str(150 << 20)):
            self.assertIn('set stopped 15 big', self.install(big, XCX_TEST_STOP=at))
            self.assertEqual(self.here(), [])

    def test_the_library_files_as_setup_reads_them(self):
        from installer import mods
        rng = random.Random(3)
        bad = {'id': ['', 'A', 'a b', 'x' * 33, 7, None], 'name': ['', ' ', 5, None], 'page': ['', 'http://example.com', None, 3], 'sha256': ['', 'f' * 63, 'g' * 64, 1, None],
               'size': [0, -4, 1.5, '9', None, True], 'includes': [None, 'all', [1], ['a', None], {}], 'file': [None, 4]}
        good = lambda i: {'id': f'p{i}', 'name': rng.choice(['The part', 'Часть', 'x' * 120]), 'page': PAGE, 'file': f'{i}.zip', 'size': rng.randrange(1, 9),
                          'sha256': rng.choice(['a', 'B']) * 64, 'includes': rng.choice([[], ['p1'], ['p1', 'p2']])}
        self.entries = []
        for n in range(500):
            e = {'id': f'mod{n}', 'kind': 'romfs', 'name': rng.choice(['Mod', 'Мод', 'y' * 60]), 'homepage': PAGE, 'download': 'manual'}
            parts = [good(i) for i in range(rng.randrange(1, 5))]
            if rng.random() < .4:
                p = rng.choice(parts)
                key = rng.choice([*bad, 'twice', 'missing'])
                if key == 'missing':
                    p.pop(rng.choice(list(p)))
                elif key == 'twice':
                    parts.append(dict(p))
                else:
                    p[key] = rng.choice(bad[key])
            if rng.random() < .3:
                one = dict(parts[0])
                e.update({k: one[k] for k in ('page', 'file', 'size', 'sha256') if k in one})
                if rng.random() < .3:
                    e['parts'] = rng.choice([None, [], {}, 'x', [3], [None]])
            else:
                e['parts'] = parts
                if rng.random() < .1:
                    e['size'] = rng.choice([5, 0, 'x'])
            if rng.random() < .05:
                e['download'] = rng.choice(['auto', None])
            self.entries.append(e)
        cut = lambda t: t.encode()[:95].decode(errors='ignore')
        want, refused = [], 0
        for e in self.entries:
            if not mods.usable_parts(e) or not mods.is_manual(e):
                refused += 1
                continue
            for p in mods.parts_of(e):
                part = p['id']
                want.append((p['mid'], cut(mods.part_name(e, p)), e['id'] if part else '', e['name'] if part else '', part, ','.join(p['includes']), '',
                             str(p['size']), p['sha256'], p.get('file') if isinstance(p.get('file'), str) else '', p['page']))
        out = self.run_steps(('listed', '*', '0'), ('listed', 'mod3', '0'), ('listed', '*', '4'))
        got = [tuple(line[6:].split('|')) for line in out if line.startswith('lists ')]
        self.assertGreater(refused, 100)
        name = lambda rows: [(r[0], r[1][:80], *r[2:]) for r in rows]   # where exactly a long name is cut is the game's own
        size = min(len(want), 600)
        self.assertEqual(name(got[:size]), name(want[:size]))
        self.assertEqual(name(got[size:]), name([*(w for w in want if w[0].split('.')[0] == 'mod3'), *(w for w in want if w[7] == '4')]))
        for r in got:
            self.assertLess(len(r[1].encode()), 96)

    def test_what_a_part_says_of_itself(self):
        said = {'one': 'What the part does.\nIn two lines.', 'two': 5, 'three': 'ж' * 300, 'four': None}
        parts = [{'id': i, 'name': i, 'page': PAGE, 'file': f'{i}.zip', 'sha256': 'a' * 64, 'size': 5, 'includes': [],
                  **({} if text is None else {'description': text})} for i, text in said.items()]
        self.entries = [{'id': 'kit', 'kind': 'romfs', 'name': 'Kit', 'homepage': PAGE, 'download': 'manual', 'description': 'The whole kit.', 'parts': parts}]
        out = '\n'.join(self.run_steps(('listed', 'kit', '0', 'says')))
        got = dict(re.findall(r'^says kit\.(\w+)\|((?:.|\n(?!says|lists))*)', out, re.M))
        self.assertEqual((got['one'].split(), got['two'], got['four']), (said['one'].split(), '', ''))   # none: not the whole mod's
        self.assertTrue(got['three'] in said['three'] and 380 < len(got['three'].encode()) < 400, got['three'])

    def test_killed_anywhere(self):
        files = [self.file('p.zip', PARTS['probe']), self.file('s.zip', PARTS['sensor'])]
        for n in range(1, 200):
            shutil.rmtree(self.root)
            self.root.mkdir()
            out = self.install(*files, code=77, XCX_TEST_BREAK=f'kill:{n}')
            self.run_steps(XCX_TEST_CLEANUP='1')
            self.assertIn(self.here(), ([], ['tweaks.probe'], ['tweaks.probe', 'tweaks.sensor']), n)
            for mod in self.here():
                self.assertEqual(len(tree(self.root / mod)), 1)
                self.assertIn('content', self.ini(mod))
            if any(line.startswith('set done') for line in out):
                self.assertGreater(n, 5)
                return
        self.fail('never got to its end')


if __name__ == '__main__':
    unittest.main()
