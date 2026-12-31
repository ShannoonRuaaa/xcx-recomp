"""The game makes a mod's library itself (runtime/wasm_make.c), with the real tools and tests/wasm_make_check.c in place of the game: what a
player's PC can do to it. Two mods at once, a mod changed or removed meanwhile, a game that is killed, no Setup or a broken one, a folder that
can't be written to, names with spaces and other letters, libraries that are not ours. No game files.

    python tests/wasm_make_test.py    (needs clang with lld, or XCX_CLANG=<path>; it skips without, unless XCX_REQUIRE_CLANG=1. Builds wasm2c
                                       first, or takes XCX_WASM2C. XCX_SYSROOT=<folder>: Linux, for a clang that needs one)
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
R = ROOT / 'runtime'
sys.path[:0] = [str(ROOT / 'tests'), str(ROOT / 'tools'), str(ROOT / 'tools' / 'wasm_mod')]
import build_mod as B
import build_wasm2c
from wasm_mod_build_test import CC, module, own_key, sec, signed, text

SYSROOT = os.environ.get('XCX_SYSROOT', '/')
WIN = os.name == 'nt'
EXE, LIB = ('.exe', '.dll') if WIN else ('', '.so')
OTHER = module(more_handlers=[('on_started', b'')])
ODD = 'a b \u0436\u0438 \u96ea'
READY = (0, '')   # made in this run, or before it
NEXT = (3, 'it is ready and is used from the next start of the game')   # made in this run, for a mod with a part that only a start reads
FAKE = r'''
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define nap(s) Sleep((s) * 1000)
#else
#include <unistd.h>
#define nap(s) sleep(s)
#endif
int main(int n, char **a) {
    if (n > 1 && !strcmp(a[1], "--version") && !BAD_VERSION) return puts("1.0.42"), 0;
    FILE *f = fopen("started", "w");
    if (f) fclose(f);
    nap(SLEEP);
    return 1;
}
'''


@unittest.skipUnless(CC or os.environ.get('XCX_REQUIRE_CLANG'), 'no clang')

class Game(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.top = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        top = Path(cls.top.name)
        cls.key = own_key(cls)
        cls.exe = top / f'xcx{EXE}'
        env = dict(os.environ, PATH=str(Path(CC).parent) + os.pathsep + os.environ['PATH'])
        cls.wasm2c = os.environ.get('XCX_WASM2C') or build_wasm2c.build(Path(CC).with_name('clang++' + EXE), top / f'wasm2c{EXE}')
        libs = ['-static', '-lbcrypt', '-lwinmm'] if WIN else ['-lm', '-lpthread', '-ldl']
        jobs = [[*B.SOURCES[1:], *(R / f'{n}.c' for n in ('wasm_setup', 'wasm_lib', 'mod_in_play', 'mod_make')), ROOT / 'tests' / 'wasm_make_check.c', '-std=gnu17', '-w', '-DXCX_NO_TEST_HOOKS', '-I', R, '-o', cls.exe, *libs]]
        for name, flags in (('slow', ('-DSLEEP=60', '-DBAD_VERSION=0')), ('other', ('-DSLEEP=0', '-DBAD_VERSION=1'))):
            (top / f'{name}.c').write_text(FAKE)
            jobs.append([top / f'{name}.c', *flags, '-w', *(['-static'] if WIN else []), '-o', top / f'{name}{EXE}'])
        with ThreadPoolExecutor(3) as pool:
            for r in pool.map(lambda j: subprocess.run([CC, '-O1', *map(str, j)], capture_output=True, text=True, env=env), jobs):
                assert r.returncode == 0, r.stderr
        cls.setup_dir = top / 'setup'
        cls.make_setup(cls.setup_dir, cls.wasm2c)

    @classmethod
    def tearDownClass(cls):
        cls.unlink_setup(cls.setup_dir)
        cls.top.cleanup()

    @staticmethod
    def make_setup(at, wasm2c, llvm=True):
        """A Setup's folder: its compiler is a link to the real one."""
        (at / 'bin').mkdir(parents=True)
        if wasm2c:
            shutil.copy(wasm2c, at / 'bin' / f'wasm2c{EXE}')
        if llvm and WIN:
            import _winapi
            _winapi.CreateJunction(str(Path(CC).parent.parent), str(at / 'llvm'))
        elif llvm:
            (at / 'llvm' / 'bin').mkdir(parents=True)
            (at / 'llvm' / 'bin' / 'clang').write_text(f'#!/bin/sh\nexec "{Path(CC).resolve()}" "$@"\n')
            (at / 'llvm' / 'bin' / 'clang').chmod(0o755)
            os.symlink(SYSROOT, at / 'llvm' / 'sysroot')

    @staticmethod
    def unlink_setup(at):   # the link goes first, so that nothing behind it can be reached
        if WIN and (at / 'llvm').exists():
            os.rmdir(at / 'llvm')

    def setUp(self):
        self.dir = Path(self.top.name) / re.sub(r'\W', '_', self.id().split('.')[-1])
        self.new_game()

    def new_game(self, name='game', setup=True):
        self.game = self.dir / name
        (self.game / 'mods').mkdir(parents=True)
        shutil.copy(self.exe, self.game)
        self.built = self.game / 'mods-built'
        if setup:
            self.record(self.setup_dir)

    def record(self, setup, ascii=False):
        (self.game / 'xcx-install.json').write_text(json.dumps({'setup': str(setup)}, ensure_ascii=ascii), encoding='utf-8')   # installer/state.py: False

    def mod(self, name, data, manifest=None):
        d = self.game / 'mods' / name
        d.mkdir(parents=True, exist_ok=True)
        (d / 'main.wasm').write_bytes(data)
        (d / 'mod.json').write_text(json.dumps(manifest or {'script': 'main.wasm', 'requires': ['wasm-mods']}))
        return d

    def start(self, *what):
        return subprocess.Popen([str(self.game / f'xcx{EXE}'), *what], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def run_game(self, *what):
        """What it said, as {mod: (state, why)} of the last answers, and the text."""
        p = self.start(*what)
        said = p.communicate(timeout=170)[0].decode('utf-8', 'replace').replace('\r', '')   # past the 90 s of done: and the 60 s for the worker (wasm_make_check.c)
        self.assertEqual(p.returncode, 0, said)
        return {m[1]: (int(m[2]), m[3]) for m in re.finditer(r'^(?!reloads)(\S+) (\d) (.*)$', said, re.M)}, said

    def whole(self, n):
        """n notes, each with its library, and nothing else."""
        notes = [json.loads(p.read_text()) for p in self.built.glob('*.json')] if self.built.is_dir() else []
        self.assertEqual(len(notes), n)
        self.assertEqual({x['library'] for x in notes} | {p.name for p in self.built.glob('*.json')}, set(os.listdir(self.built)) if self.built.is_dir() else set())

    def wait_for(self, what):
        end = time.time() + 40
        while not (found := list(self.built.glob(what))):
            self.assertLess(time.time(), end, f'no {what}')
            time.sleep(.01)
        return found[0]

    def test_two_at_once_then_nothing_to_do(self):
        self.mod('one', module()), self.mod('two', module(custom=sec(0, text('two'))))
        got, said = self.run_game('ask:one', 'ask:two', 'done:one', 'done:two')
        self.assertEqual((got['one'], got['two']), (READY, READY), said)
        self.assertEqual(said.count('made ready in'), 2)
        self.assertIn('reloads 2 checks 2 ended 2', said)
        self.assertRegex(said, r' new 2\b')   # what is made while the game runs is a change of the mods
        self.assertNotIn('ended before', said)
        self.whole(2)
        was = sorted((p.name, p.stat().st_mtime_ns) for p in self.built.iterdir())
        got, said = self.run_game('ask:one', 'ask:two', 'sleep:500')
        self.assertEqual((got['one'][0], got['two'][0]), (0, 0), said)
        self.assertNotIn('log:', said)
        self.assertEqual(sorted((p.name, p.stat().st_mtime_ns) for p in self.built.iterdir()), was)

    def test_when_a_late_library_lets_the_mod_in(self):
        data = module()
        whole = {'id': 'x', 'script': 'main.wasm', 'requires': ['wasm-mods'], 'logic': {'rules': []}, 'flags': {}}
        self.mod('now', data, whole)
        self.mod('key', data, whole | {'tables': {}})      # a key that only a start reads, or one of a later version
        (self.mod('files', data, whole) / 'romfs').mkdir()
        (self.mod('ini', data, whole) / 'mod.ini').write_text('')
        self.mod('old', data, whole | {'api': 1})
        names = ('now', 'key', 'files', 'ini', 'old')
        got, said = self.run_game(*[f'ask:{n}' for n in names], *[f'done:{n}' for n in names])
        self.assertEqual(got, {'now': READY, **dict.fromkeys(names[1:], NEXT)}, said)
        got, said = self.run_game(*[f'ask:{n}' for n in names])
        self.assertEqual(got, dict.fromkeys(names, READY), said)

    def test_a_mod_without_one_is_not_held(self):
        (self.game / 'mods' / 'plain').mkdir()
        (self.game / 'mods' / 'plain' / 'mod.json').write_text('{"name": "Plain", "script": "main.lua"}')
        got, _ = self.run_game('ask:plain', 'ask:nowhere')
        self.assertEqual((got['plain'][0], got['nowhere'][0]), (0, 0))
        self.assertFalse(self.built.exists())

    def test_damaged_and_missing_files(self):
        self.mod('junk', b'not wasm'), self.mod('none', b''), self.mod('large', module() + b'\0' * (1 << 20)), self.mod('half', module()[:-9])
        (self.mod('gone', b'x') / 'main.wasm').unlink()
        names = ('junk', 'none', 'large', 'half', 'gone')
        got, said = self.run_game(*[f'ask:{n}' for n in names], *[f'done:{n}' for n in names])
        for n in names:
            self.assertEqual(got[n][0], 2, said)
            self.assertRegex(got[n][1], r'^(This|The) mod.s .*\.$')
        self.whole(0)

    def test_killed_in_the_middle(self):
        # wasm2c at work, then clang, then with a library made but not named by a note
        self.mod('m', module())
        self.unused = self.dir / 'slow-setup'
        self.make_setup(self.unused, Path(self.top.name) / f'slow{EXE}')
        self.record(self.unused)
        p = self.start('ask:m', 'sleep:50000')
        self.wait_for('work-*/started')
        p.kill(), p.communicate()
        self.unlink_setup(self.unused)
        self.record(self.setup_dir)
        p = self.start('ask:m', 'sleep:50000')
        self.wait_for('work-*/mod.c')
        p.kill(), p.communicate()
        left = 'ab' * 32 + LIB
        (self.built / left).write_bytes(b'half of one')
        got, said = self.run_game('ask:m', 'done:m', f'gone:{left}')
        self.assertEqual(got['m'], READY, said)
        self.whole(1)

    def test_the_game_ends_while_it_builds(self):
        self.mod('m', module())
        slow = self.dir / 'slow-setup'
        self.make_setup(slow, Path(self.top.name) / f'slow{EXE}')
        self.record(slow)
        _, said = self.run_game('ask:m', 'sleep:700', 'stop')
        self.unlink_setup(slow)
        self.assertLess(int(re.search(r'stopped in (\d+) ms', said)[1]), 2500)
        self.whole(0)

    def test_two_copies_of_the_game(self):
        for i in range(3):
            self.mod(f'm{i}', module(custom=sec(0, text(f'm{i}'))))
        words = [w for i in range(3) for w in (f'ask:m{i}', f'done:m{i}')]
        both = [self.start(*words), self.start(*words)]
        for p in both:
            said = p.communicate(timeout=170)[0].decode()
            self.assertEqual(re.findall(r'^m\d ([023])', said, re.M)[-3:], ['0'] * 3, said)
            self.assertNotIn('ready.', said)
        self.whole(3)

    def test_changed_and_removed_during_its_build(self):
        self.mod('m', module()), self.mod('new', OTHER), self.mod('other', b'junk')
        got, said = self.run_game('ask:m', 'move:new:m', 'ask:m', 'done:m')
        self.assertEqual(got['m'], READY, said)
        self.assertTrue(list(self.built.glob(f'{hashlib.sha256(OTHER).hexdigest()}-*{LIB}.json')), said)
        got, said = self.run_game('ask:m', 'move:other:gone', 'ask:other', 'done:gone')
        self.assertEqual((got['m'][0], got['gone'][0]), (0, 2), said)
        self.mod('late', module(custom=sec(0, text('late'))))
        got, said = self.run_game('ask:late', 'move:late:away', 'logged:1', 'ask:late')
        self.assertEqual(got['late'][0], 0, said)      # no mod.json there any more: nothing to say about it
        self.assertFalse([p for p in self.built.iterdir() if p.is_dir()])

    def test_no_setup_then_one(self):
        self.new_game('bare', setup=False)
        self.mod('m', module())
        got, said = self.run_game('ask:m', 'done:m', 'again:m', 'ask:m', 'done:m')
        self.assertEqual(got['m'][0], 2, said)
        self.assertIn('Get the newest XCX Setup', got['m'][1])
        self.assertEqual(said.count('log:'), 2)   # switched off and on: tried again
        self.record(self.setup_dir)
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], READY, said)

    def test_a_release_is_tried_on_a_mod(self):
        """What the release scripts run over the finished folder (tools/wasm_mod/build_mod.py, try_release)."""
        self.key.unlink(missing_ok=True)
        B.try_release(self.setup_dir, SYSROOT)
        self.assertFalse(self.key.exists())   # and leaves nothing in the user's folder
        part = self.dir / 'part'
        self.make_setup(part, self.no_program())
        try:
            with self.assertRaisesRegex(RuntimeError, 'the release makes no library of a mod: '):
                B.try_release(part, SYSROOT)
        finally:
            self.unlink_setup(part)

    def no_program(self):
        """A wasm2c cut short. Not a file of text: Windows takes that for a 16-bit program and waits for a click on its message."""
        at = self.dir / 'no_program'
        at.write_bytes(Path(self.wasm2c).read_bytes()[:1000])
        at.chmod(0o755)
        return at

    def test_setups_that_do_not_fit(self):
        self.mod('m', module())
        for name, wasm2c, llvm, want in (('old', None, True, 'needs a newer XCX Setup'), ('part', self.wasm2c, False, 'Get the newest XCX Setup'),
                                         ('version', Path(self.top.name) / f'other{EXE}', True, 'do not work'), ('broken', self.no_program(), True, 'do not work')):
            at = self.dir / name
            self.make_setup(at, wasm2c, llvm)
            self.record(at)
            got, said = self.run_game('ask:m', 'done:m')
            self.unlink_setup(at)
            self.assertEqual(got['m'][0], 2, said)
            self.assertIn(want, got['m'][1])
            self.whole(0)

    def test_a_folder_that_can_not_be_written_to(self):
        self.mod('m', module())
        self.built.write_text('a file where the folder goes')
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], (2, "This mod can't be made ready: its folder for libraries can't be written to."), said)
        self.built.unlink()
        self.built.mkdir()
        if WIN:
            deny = ['icacls', str(self.built), '/deny', f'{os.environ["USERNAME"]}:(OI)(CI)(WD,AD)']
            subprocess.run(deny, check=True, capture_output=True)
        else:
            self.built.chmod(0o555)
        try:
            if WIN or os.getuid():
                got, said = self.run_game('ask:m', 'done:m')
                self.assertEqual(got['m'][0], 2, said)
                self.assertIn("can't be written to", got['m'][1])
        finally:
            subprocess.run(['icacls', str(self.built), '/reset'], capture_output=True) if WIN else self.built.chmod(0o755)
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], READY, said)

    @unittest.skipUnless(os.environ.get('XCX_SMALL_DISK'), 'XCX_SMALL_DISK: a disk of less than 64 MB to fill')
    def test_a_full_disk(self):
        real = self.game
        self.game = Path(tempfile.mkdtemp(dir=os.environ['XCX_SMALL_DISK']))
        self.built = self.game / 'mods-built'
        shutil.copytree(real, self.game, dirs_exist_ok=True)
        self.mod('m', module())
        full = self.game / 'full'
        try:
            for fill in (False, True):   # little room, then none at all
                if fill:
                    with open(full, 'wb', buffering=0) as f, self.assertRaises(OSError):
                        while f.write(b'x' * 65536):
                            pass
                got, said = self.run_game('ask:m', 'done:m')
                self.assertEqual(got['m'], (2, 'There is not enough space on the disk to make this mod ready.'), said)
                self.whole(0)
        finally:
            shutil.rmtree(self.game)

    def test_the_first_look_is_short(self):
        """What a thread of the game waits for: the file read and hashed once, then only its size and time."""
        self.mod('m', module()), self.mod('large', module(custom=sec(0, text('x') + b'y' * 1000000)))
        self.run_game('ask:m', 'done:m', 'done:large')
        times = []
        for _ in range(5):
            _, said = self.run_game('ask:m', 'ask:large', 'ask:m', 'ask:large')
            times.append(float(re.search(r'slowest ([\d.]+) ms', said)[1]))
        print('slowest look at a mod, ms:', *times)
        self.assertLess(min(times), 10)

    def test_other_letters(self):
        self.new_game(ODD, setup=False)
        at = self.dir / f'setup {ODD}'
        self.make_setup(at, self.wasm2c)
        self.record(at)
        self.mod('m', module())
        got, said = self.run_game('ask:m', 'done:m')
        self.unlink_setup(at)
        self.assertEqual(got['m'], READY, said)
        self.whole(1)

    def test_a_mod_with_two_files(self):
        """Its script and the one that draws: it comes in when both are ready, and one that can't be is what its row says."""
        d = self.mod('m', module(), {'script': 'main.wasm', 'draw': 'box.wasm', 'requires': ['wasm-mods']})
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], (2, "The mod's .wasm file is missing."), said)
        (d / 'box.wasm').write_bytes(OTHER)
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], READY, said)          # though its script's was there from the start
        self.whole(2)
        self.mod('m', module(), {'draw': 'main.wasm', 'requires': ['wasm-mods']})   # only one that draws, made already
        got, said = self.run_game('ask:m')
        self.assertEqual(got['m'], (0, ''), said)

    def test_a_mod_with_a_page(self):
        """The file of "menu" is made like the others, beside them or alone (docs/mod-screens.md)."""
        menu = {'list': 'intel', 'label': 'x', 'screen': 'page.wasm'}
        d = self.mod('m', module(), {'script': 'main.wasm', 'menu': menu, 'requires': ['wasm-mods']})
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], (2, "The mod's .wasm file is missing."), said)
        (d / 'page.wasm').write_bytes(OTHER)
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], READY, said)
        self.whole(2)
        self.mod('n', OTHER, {'menu': {**menu, 'screen': 'main.wasm'}, 'requires': ['wasm-mods']})   # only a page, made already
        got, said = self.run_game('ask:n')
        self.assertEqual(got['n'], (0, ''), said)

    def test_what_can_be_switched_in_play(self):
        yes = [{}, {'card': {'tagline': 'x', 'romfs': 1}, 'applies': 'restart', 'depends': ['other'], 'conflicts': [{'id': 'b', 'version': '1.x'}]},
               {'was': {'settings': {'a': ['b']}}, 'settings': {'title': 'x'}, 'logic': {}, 'api': 2},
               {'tutorial': {'tab': 'field', 'title': 'title', 'pages': [{'picture': 'tutorial/1.jpg', 'text': 'one'}]}},
               {'credits': [{'names': ['Ann']}], 'saves_need': {'which': 'none'}, 'positions': {'back': [1]}}]
        no = [{'api': 1}, {'features': ['x']}, {'build': 'facial-hair'}, {'rows': {}}, {'a-later-key': 1}]
        for i, more in enumerate(yes + no):
            self.mod(f'm{i}', module(), {'script': 'main.wasm', 'requires': ['wasm-mods'], **more})
        _, out = self.run_game(*(f'in_play:m{i}' for i in range(len(yes + no))))
        for i, more in enumerate(yes + no):
            with self.subTest(more=more):
                self.assertIn(f'm{i} in play: {int(i < len(yes))}', out)

    def test_a_run_that_only_looks(self):
        self.mod('m', module())
        got, said = self.run_game('look', 'ask:m', 'sleep:300', 'ask:m')
        self.assertEqual(got['m'], (1, 'the game makes it ready for this PC at its next start'), said)
        self.assertFalse(self.built.exists())
        self.run_game('ask:m', 'done:m')
        self.mod('junk', b'not wasm')
        got, said = self.run_game('look', 'ask:m', 'ask:junk')
        self.assertEqual(got['m'], (0, ''), said)
        self.assertEqual(got['junk'][0], 2, said)   # told without making anything
        self.assertIn("can't be used", got['junk'][1])

    def test_where_setup_is_looked_for(self):
        for name, at in (('beside', lambda g: g), ('above', lambda g: g.parent), ('update', lambda g: g / 'update' / 'setup-9.9.9')):
            with self.subTest(at=name):
                self.new_game(f'{name}/game', setup=False)
                where = at(self.game)
                self.make_setup(where, self.wasm2c)
                if name == 'update' and not WIN:   # there it is an AppImage
                    shutil.rmtree(where), where.mkdir()
                    self.appimage(where / 'XCX-Setup.AppImage', self.setup_dir)
                self.mod('m', module())
                try:
                    got, said = self.run_game('ask:m', 'done:m')
                finally:
                    self.unlink_setup(where)
                self.assertEqual(got['m'], READY, said)
        for name, versions in (('updates', ('0.10.0', '0.9.0', '0.2.1')), ('candidates', ('0.3.0', '0.3.0-rc10', '0.3.0-rc9')),
                               ('candidate', ('0.3.0-rc2', '0.3.0-rc1', '0.2.9'))):
            self.new_game(name, setup=False)   # the newest of the update's, in whatever order the folder lists them
            self.mod('m', module())
            at = [self.game / 'update' / f'setup-{v}' for v in versions]
            for a in at:
                if WIN:
                    self.make_setup(a, self.wasm2c if a == at[0] else Path(self.top.name) / f'other{EXE}')
                else:
                    a.mkdir(parents=True), self.appimage(a / 'XCX-Setup.AppImage', self.setup_dir)
            try:
                got, said = self.run_game('ask:m', 'done:m')
            finally:
                for a in at:
                    self.unlink_setup(a)
            self.assertEqual(got['m'], READY, said)
            if not WIN:
                self.assertEqual([(a / 'XCX-Setup.AppImage.asked').exists() for a in at], [True, False, False])
        for bad in ('', 'setup', '../setup', 7):   # no whole path: as if nothing was written there
            self.new_game(f'bad{bad!r}'.replace('/', '_').replace("'", ''), setup=False)
            (self.game / 'xcx-install.json').write_text(json.dumps({'setup': bad}))
            self.mod('m', module())
            got, said = self.run_game('ask:m', 'done:m')
            self.assertIn('Get the newest XCX Setup', got['m'][1], said)

    @staticmethod
    def appimage(at, setup, code=0, before=''):
        """Stands in for one: gives out the files of a Setup's folder as an AppImage's own runtime does, and counts how often it is asked."""
        at.write_text(f'#!/bin/sh\necho "$2" >> "{at}.asked"\nmkdir -p squashfs-root/bin\n{before}\ncase "$2" in\n'
                      f'llvm) ln -s "{setup}/llvm" squashfs-root/llvm;;\n*) cp "{setup}/$2" squashfs-root/bin/ || exit 1;;\nesac\nexit {code}\n')
        at.chmod(0o755)

    @unittest.skipIf(WIN, 'an AppImage is a Linux thing')
    def test_an_appimage(self):
        image = self.dir / 'XCX-Setup.AppImage'
        asked = Path(f'{image}.asked')
        self.appimage(image, self.setup_dir)
        self.record(image)
        self.mod('one', module()), self.mod('two', OTHER)
        got, said = self.run_game('ask:one', 'ask:two', 'done:one', 'done:two')
        self.assertEqual((got['one'], got['two']), (READY, READY), said)
        self.assertEqual(asked.read_text().split(), ['llvm', 'bin/wasm2c'])   # once for both
        self.whole(2)
        self.run_game('ask:one', 'ask:two', 'sleep:300')
        self.assertEqual(len(asked.read_text().split()), 2)   # and not at a start with nothing to make
        first = self.game, self.built
        for name in ('xcx-setup.appimage', 'xcx-setup'):   # renamed by the player
            other = self.dir / name
            self.new_game(f'game of {name}', setup=False)
            self.appimage(other, self.setup_dir)
            self.record(other)
            self.mod('one', module())
            got, said = self.run_game('ask:one', 'done:one')
            self.assertEqual(got['one'], READY, said)
        self.game, self.built = first
        asked.unlink()
        self.mod('junk', b'not wasm')
        got, said = self.run_game('ask:junk', 'done:junk')
        self.assertIn("can't be used", got['junk'][1], said)
        self.assertFalse(asked.exists())            # nor for a file that is refused anyway
        asked.touch()
        old = self.dir / 'old'
        self.make_setup(old, None)
        self.appimage(image, old, code=0)
        image.write_text(image.read_text() + '# another size\n')
        asked.unlink()
        for _ in range(2):   # the mods stay on with what they have, and it is unpacked once, not at each start
            got, said = self.run_game('ask:one', 'ask:two', 'sleep:1500', 'ask:one', 'ask:two')
            self.assertEqual((got['one'][0], got['two'][0]), (0, 0), said)
            self.assertEqual(len(asked.read_text().split()), 2, said)
        self.mod('new', module(custom=sec(0, text('new'))))
        got, said = self.run_game('ask:new', 'done:new')
        self.assertIn('needs a newer XCX Setup', got['new'][1])
        newer = self.game / 'update' / 'setup-9.9.9'   # what the game's own update brought counts then
        newer.mkdir(parents=True)
        self.appimage(newer / 'XCX-Setup.AppImage', self.setup_dir)
        got, said = self.run_game('ask:new', 'done:new')
        self.assertEqual(got['new'], READY, said)

    @unittest.skipIf(WIN, 'an AppImage is a Linux thing')
    def test_an_appimage_that_fails(self):
        image = self.dir / 'XCX-Setup.AppImage'
        asked = Path(f'{image}.asked')
        self.record(image)
        self.mod('one', module()), self.mod('two', OTHER)
        self.appimage(image, self.setup_dir, before='exit 1')
        got, said = self.run_game('ask:one', 'ask:two', 'done:one', 'done:two')
        self.assertIn('Get XCX Setup again', got['one'][1], said)
        self.assertIn('Get XCX Setup again', got['two'][1], said)
        self.assertEqual(len(asked.read_text().split()), 1)   # not once for each mod
        self.appimage(image, self.setup_dir, before='[ "$2" = llvm ] || sleep 20')   # the game ends in the middle of it
        self.run_game('ask:one', 'sleep:700', 'stop')
        self.assertFalse((self.built / 'setup-old.txt').exists())
        self.appimage(image, self.setup_dir)
        got, said = self.run_game('ask:one', 'done:one')
        self.assertEqual(got['one'], READY, said)

    def test_the_oldest_go_past_a_hundred(self):
        self.mod('m', module())
        self.run_game('ask:m', 'done:m')
        note = next(self.built.glob('*.json'))
        text_of, lib = note.read_text(), json.loads(note.read_text())['library']
        for i in range(120):   # younger ones of mods that are gone
            sha = hashlib.sha256(str(i).encode()).hexdigest()
            (self.built / f'{sha}{LIB}').write_bytes(b'x')
            (self.built / f'{sha}{note.name[64:]}').write_text(text_of.replace(lib, f'{sha}{LIB}'))
            sha = sha[::-1]   # and as many of another user
            (self.built / f'{sha}{LIB}').write_bytes(b'x')
            (self.built / f'{sha}-{"0" * 16}{LIB}.json').write_text(text_of.replace(lib, f'{sha}{LIB}'))
        os.utime(note, (1e9, 1e9))
        self.mod('n', OTHER)
        got, said = self.run_game('ask:m', 'ask:n', 'done:n', 'sleep:4000')   # the worker cleans up after its last mod
        self.assertEqual((got['m'][0], got['n'][0]), (0, 0), said)
        self.assertTrue(note.is_file() and (self.built / lib).is_file())   # the oldest, but on
        self.assertEqual({p.name for p in self.built.glob(f'*{LIB}')}, {json.loads(p.read_text())['library'] for p in self.built.glob('*.json')})
        self.assertEqual(len(list(self.built.glob(f'*-{"0" * 16}{LIB}.json'))), 100)
        self.assertIn(len(list(self.built.glob('*.json'))), (201, 202))

    def test_libraries_that_are_not_ours(self):
        d = self.mod('m', module())
        for name in ('main.wasm.dll', 'main.dll', 'main.so', 'mod.lib'):
            (d / name).write_bytes(b'MZ')
        self.run_game('ask:m', 'done:m')
        self.whole(1)
        note = next(self.built.glob('*.json'))
        lib = self.built / json.loads(note.read_text())['library']
        good = lib.read_bytes()
        for spoil in (lambda: lib.write_bytes(good[:-1] + b'x'), lambda: lib.unlink(), lambda: note.write_text('{}'),
                      lambda: note.write_text(note.read_text().replace('"builder": "', '"builder": "0')),
                      lambda: note.write_text(note.read_text().replace(lib.name, '../mods/m/main.dll'))):
            spoil()
            got, said = self.run_game('ask:m', 'done:m')
            self.assertEqual(got['m'], READY, said)
            self.assertIn('made ready in', said)
            self.whole(1)

    def test_libraries_of_another_pc(self):
        """A mods-built/ that comes with a download, its notes right in all but the key: none of it is loaded, and the mod works."""
        self.mod('m', module())
        self.run_game('ask:m', 'done:m')
        note = next(self.built.glob('*.json'))
        lib = self.built / json.loads(note.read_text())['library']
        good, theirs = lib.read_bytes(), b'MZ' + b'\0' * 100
        for key in (self.key.read_bytes(), b'k' * 32):   # signed with the PC's own key it is taken, so it is the key that keeps it out
            lib.write_bytes(theirs)
            note.write_text(signed(note, key, sha256=hashlib.sha256(theirs).hexdigest()))
            got, said = self.run_game('ask:m', 'done:m')
            self.assertEqual(got['m'], READY if key == b'k' * 32 else (0, ''), said)
        self.assertEqual(lib.read_bytes(), good)
        self.whole(1)
        self.key.unlink()   # and so it is with the PC's own when the key is gone
        got, said = self.run_game('ask:m', 'done:m')
        self.assertEqual(got['m'], READY, said)
        got, said = self.run_game('ask:m', 'sleep:300')
        self.assertEqual(got['m'], (0, ''), said)

    def test_two_users_of_one_game_folder(self):
        """Each has a key, so each makes the library once and then keeps it, whoever plays in between."""
        self.mod('m', module())
        keys = [self.key.read_bytes() if self.key.is_file() else b'1' * 32, b'2' * 32]
        for turn in range(3):
            for key in keys:
                self.key.parent.mkdir(exist_ok=True), self.key.write_bytes(key)
                got, said = self.run_game('ask:m', 'done:m')
                self.assertEqual(got['m'], READY if turn == 0 else (0, ''), said)
        self.whole(2)

    def test_another_compiler_makes_it_again(self):
        self.mod('m', module())
        self.run_game('ask:m', 'done:m')
        note = next(self.built.glob('*.json'))
        note.write_text(signed(note, self.key.read_bytes(), compiler='older'))
        got, said = self.run_game('ask:m', 'logged:1')
        self.assertEqual(got['m'][0], 0)             # on all the while: what is there fits
        self.assertIn('made ready in', said)
        self.assertNotIn('older', note.read_text())
        self.whole(1)


if __name__ == '__main__':
    unittest.main()
