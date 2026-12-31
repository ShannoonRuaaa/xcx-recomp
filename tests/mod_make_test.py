"""The game makes a mod's files itself (runtime/mod_make.c, on the worker of runtime/wasm_make.c), with tests/wasm_make_check.c in place of the
game and a stand-in for Setup's Python that writes made-up heads: how far it is, a failure and Try again, switching off in the middle, what an
older version made, another PC's files, removing. No game files, and tools/beard_mod.py is not run (tests/beard_mod_test.py).

    python tests/mod_make_test.py    (needs clang, or XCX_CLANG=<path>; it skips without, unless XCX_REQUIRE_CLANG=1)
"""
import ast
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
import beard_manifest
import build_mod as B
from wasm_mod_build_test import CC, own_key

WIN = os.name == 'nt'
EXE = '.exe' if WIN else ''
READY = (3, 'it is ready and is used from the next start of the game')   # made in this run
BUSY = (1, 'the game is still making it ready for this PC')
FAILED = (2, "Making this mod's files from your game files failed. The game's log says more.")
# What the stand-in does is in the file mode beside it: <ms a head> <heads> <exit code>. It adds a line to the file runs beside it.
PYTHON = r'''
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define nap(ms) Sleep(ms)
#define make_dir(p) CreateDirectoryA(p, NULL)
#else
#include <sys/stat.h>
#include <unistd.h>
#define nap(ms) usleep((ms) * 1000)
#define make_dir(p) mkdir(p, 0777)
#endif
static const char *const heads[] = {HEADS};
static FILE *open_at(const char *dir, const char *name, const char *how) {
    char path[2000];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return fopen(path, how);
}
static int put(const char *dir, const char *name, const char *text) {
    FILE *f = open_at(dir, name, "wb");
    return f && fputs(text, f) >= 0 && !fclose(f);
}
static int raise_it(void) {   // ended from outside, as by the end of the user's session
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 0xC000013A);
#else
    raise(SIGTERM);
#endif
    return 95;
}
int main(int n, char **a) {
    char here[2000], path[2000];
    int ms = 0, count = 0, code = 0;
    snprintf(here, sizeof here, "%s", a[0]);
    for (char *p = here + strlen(here); p > here && *p != '/' && *p != '\\'; p--) *p = 0;
    FILE *f = open_at(here, "mode", "r");
    if (!f || fscanf(f, "%d %d %d", &ms, &count, &code) != 3) return 90;
    fclose(f);
    if ((f = open_at(here, "runs", "a"))) fputs("run\n", f), fclose(f);
    const char *const flags[] = {"-B", "-s", "-X", "utf8"};
    if (n != 10) return 91;
    for (int i = 0; i < 4; i++)
        if (strcmp(a[i + 1], flags[i])) return 91;
    a += 3;
    if (strcmp(a[3], "--romfs") || strcmp(a[5], "--out")) return 91;
    if (!(f = fopen(a[2], "r")) || fclose(f) || !(f = open_at(a[4], "romfs.bin", "rb")) || fclose(f)) return 92;
    const char *const dirs[] = {"", "/romfs", "/romfs/chr", "/romfs/chr/fc"};
    for (int i = 0; i < 4; i++) snprintf(path, sizeof path, "%s%s", a[6], dirs[i]), make_dir(path);
    for (int i = 0; i < count; i++) {
        char name[40];
        nap(ms);
        snprintf(name, sizeof name, "%s.wimdo", heads[i]);
        if (!put(path, name, "do")) return 93;
        snprintf(name, sizeof name, "%s.wismt", heads[i]);
        if (!put(path, name, "smt")) return 93;
    }
    if (code == 77) return raise_it();
    if (code) return fputs("Traceback\nValueError: the reason\n", stderr), code;
    return put(a[6], "facial-hair-styles.txt", "styles") && put(a[6], "mod.json", "{}") ? 0 : 94;
}
'''


class Scripts(unittest.TestCase):
    """What runtime/mod_make.c carries, against the tool itself."""
    def setUp(self):
        self.c = (R / 'mod_make.c').read_text(encoding='utf-8')

    def test_the_files_are_the_tools(self):
        table = re.search(r'beard_files\[\] = \{.*?\n(.*?)NULL', self.c, re.S)[1]
        self.assertEqual(re.findall(r'FC\("(\w+)"\)', table), list(beard_manifest.HEADS))
        self.assertIn(f'"{beard_manifest.MANIFEST_NAME}"', table)
        self.assertIn(f'{{"facial-hair", 1, {len(beard_manifest.HEADS)}, ', self.c)

    def test_every_script_it_needs_is_there(self):
        carried = set(re.findall(r'\{"((?:tools|installer)/\w+\.py)"', self.c))
        for name in sorted(carried):
            for node in ast.walk(ast.parse((ROOT / name).read_text(encoding='utf-8'))):
                wants = [a.name for a in node.names] if isinstance(node, ast.Import) else [node.module] + [f'{node.module}.{a.name}' for a in node.names] if isinstance(node, ast.ImportFrom) else []
                for module in wants:
                    for top in ('', 'tools/'):
                        file = top + module.replace('.', '/') + '.py'
                        if (ROOT / file).is_file():
                            self.assertIn(file, carried, f'{name} imports it')


@unittest.skipUnless(CC or os.environ.get('XCX_REQUIRE_CLANG'), 'no clang')
class Game(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        t = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.addClassCleanup(t.cleanup)
        cls.top = Path(t.name)
        cls.key = own_key(cls)
        cls.exe, cls.python = cls.top / f'xcx{EXE}', cls.top / f'python{EXE}'
        (cls.top / 'python.c').write_text(PYTHON)
        env = dict(os.environ, PATH=str(Path(CC).parent) + os.pathsep + os.environ['PATH'])
        libs = ['-static', '-lbcrypt', '-lwinmm'] if WIN else ['-lm', '-lpthread', '-ldl']
        heads = ','.join(f'"{h}"' for h in beard_manifest.HEADS)
        jobs = [[*B.SOURCES[1:], *(R / f'{n}.c' for n in ('wasm_setup', 'wasm_lib', 'mod_in_play', 'mod_make')), ROOT / 'tests' / 'wasm_make_check.c', '-std=gnu17', '-w', '-DXCX_NO_TEST_HOOKS', '-I', R, '-o', cls.exe, *libs],
                [cls.top / 'python.c', f'-DHEADS={heads}', '-w', *(['-static'] if WIN else []), '-o', cls.python]]
        with ThreadPoolExecutor(2) as pool:
            for r in pool.map(lambda j: subprocess.run([CC, '-O1', *map(str, j)], capture_output=True, text=True, env=env), jobs):
                assert r.returncode == 0, r.stderr

    def setUp(self):
        self.dir = self.top / self.id().split('.')[-1]
        self.game, self.setup = self.dir / 'a game', self.dir / 'setup'
        self.bin = self.setup / 'python' / ('' if WIN else 'bin')
        self.bin.mkdir(parents=True)
        shutil.copy(self.python, self.bin / ('python.exe' if WIN else 'python3'))
        (self.game / 'romfs').mkdir(parents=True)
        (self.game / 'romfs' / 'romfs.bin').write_bytes(b'the game')
        shutil.copy(self.exe, self.game)
        self.built = self.game / 'mods-built'
        self.record(self.setup)
        self.mode(0)
        self.mod('hair')

    def record(self, setup):
        (self.game / 'xcx-install.json').write_text(json.dumps({'setup': str(setup)}, ensure_ascii=False), encoding='utf-8')

    def mode(self, ms, heads=7, code=0):
        (self.bin / 'mode').write_text(f'{ms} {heads} {code}')

    def runs(self):
        f = self.bin / 'runs'
        return len(f.read_text().splitlines()) if f.exists() else 0

    def mod(self, name, **more):
        d = self.game / 'mods' / name
        d.mkdir(parents=True, exist_ok=True)
        (d / 'mod.json').write_text(json.dumps({'build': 'facial-hair', **more}))
        return d

    def start(self, *what):
        return subprocess.Popen([str(self.game / f'xcx{EXE}'), *what], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def run_game(self, *what):
        """The answers as (state, why), in turn, and the text."""
        p = self.start(*what)
        said = p.communicate(timeout=170)[0].decode('utf-8', 'replace').replace('\r', '')
        self.assertEqual(p.returncode, 0, said)
        return [(int(m[1]), m[2]) for m in re.finditer(r'^(?:hair|more) (\d) (.*)$', said, re.M)], said

    def results(self):
        return sorted(p for p in self.built.glob('facial-hair-*') if p.is_dir())

    def only(self, n):
        """n results, and nothing else in mods-built/."""
        self.assertEqual(len(self.results()), n)
        self.assertEqual(sorted(self.built.iterdir()) if self.built.is_dir() else [], self.results())

    def make(self):
        got, said = self.run_game('ask:hair', 'done:hair')
        self.assertEqual(got, [BUSY, READY], said)
        return self.results()[0]

    def test_made_in_one_run_and_used_in_the_next(self):
        self.mode(400)
        got, said = self.run_game('making:hair', 'ask:hair', 'parts:3:hair', 'making:hair', 'done:hair', 'making:hair')
        self.assertEqual(got, [BUSY, READY], said)
        self.assertIn('making hair 1: made 0 busy 0, 0 of 7, used -', said)
        self.assertRegex(said, r'parts [345]\nmaking hair 1: made 0 busy 1, [345] of 7, used -')
        self.assertIn('making hair 1: made 1 busy 0, 7 of 7, used -', said)   # not in this run: the heads are loaded already
        self.assertIn('reloads 1 checks 1', said)
        self.assertRegex(said, r'log: mods: hair/mod.json: its files are made, in \d')
        self.only(1)
        at = self.results()[0]
        self.assertEqual(sorted(p.relative_to(at).as_posix() for p in at.rglob('*') if p.is_file()),
                         sorted(['made.json', beard_manifest.MANIFEST_NAME, *(f'romfs/chr/fc/{h}.{e}' for h in beard_manifest.HEADS for e in ('wimdo', 'wismt'))]))
        self.assertNotIn('mod.json', os.listdir(at))
        got, said = self.run_game('ask:hair', 'making:hair', 'sleep:300')
        self.assertEqual(got, [(0, '')], said)
        self.assertIn(f'used {at.name}\n', said)
        self.assertNotIn('log:', said)
        self.assertEqual(self.runs(), 1)

    def test_what_waits_for_the_next_start(self):
        """Said before the mod is turned on, and to the safe start, for which a run without the files says nothing about the mod."""
        def told(*what):
            got, said = self.run_game(*what)
            return [x.split(' ', 1)[1] if x.startswith('waits') else x.split(' comes in ')[1] for x in said.splitlines() if x.startswith(('waits', 'turned on now'))]
        later, now = 'at the next start', 'now'
        self.mode(100)
        # off and never made; on and being made; made, and too late for this run, also after it is turned off
        self.assertEqual(told('waits', 'making:hair', 'ask:hair', 'waits', 'parts:1:hair', 'making:hair', 'waits', 'done:hair', 'making:hair', 'waits',
                              'off:hair', 'making:hair', 'waits', 'again:hair', 'ask:hair', 'waits'),
                         ['0', later, '1', later, '1', later, '1', later, '0', '1'])
        # there from the start of this run, off or on
        self.assertEqual(told('making:hair', 'ask:hair', 'making:hair', 'waits', 'off:hair', 'making:hair', 'waits'), [now, now, '0', now, '0'])
        # what an older version made is in use while new files are made
        (self.game / 'romfs' / 'romfs.bin').write_bytes(b'the game, updated')
        self.assertEqual(told('making:hair', 'ask:hair', 'making:hair', 'waits', 'logged:1', 'making:hair', 'waits'), [now, now, '0', now, '0'])

    def test_an_update_that_waits_is_of_no_mod_in_this_run(self):
        self.mode(100)
        at = self.mod('hair').parent / '.queue' / 'ready'
        at.mkdir(parents=True)
        shutil.copytree(at.parent.parent / 'hair', at / 'hair')
        got, said = self.run_game('ask:.queue/ready/hair', 'waits', 'ask:hair', 'waits')
        self.assertIn('waits 0\n', said)
        self.assertIn('waits 1\n', said)

    def test_what_can_not_be_made_waits_for_nothing(self):
        self.mode(0, 7, 1)
        got, said = self.run_game('ask:hair', 'done:hair', 'waits', 'making:hair')
        self.assertIn('waits 0\n', said)
        self.assertIn('hair comes in at the next start\n', said)   # should it work the next time

    def test_nothing_is_made_when_mods_are_only_looked_at(self):
        got, said = self.run_game('look', 'ask:hair', 'sleep:300')
        self.assertEqual(got, [(1, 'the game makes it ready for this PC at its next start')], said)
        self.assertEqual(self.runs(), 0)
        self.assertFalse(self.built.exists())

    def test_a_failure_is_kept_until_the_player_tries_again(self):
        self.mode(0, 2, 1)
        got, said = self.run_game('ask:hair', 'done:hair', 'making:hair')
        self.assertEqual(got, [BUSY, FAILED], said)
        self.assertIn('ended with 1: Traceback\nValueError: the reason', said)
        self.assertIn('made 0 busy 0, 0 of 7', said)
        self.assertEqual(self.results(), [])
        got, _ = self.run_game('ask:hair', 'sleep:300')   # the next start says so at once, and doesn't try
        self.assertEqual((got, self.runs()), ([FAILED], 1))
        got, _ = self.run_game('ask:hair', 'again:hair', 'done:hair')
        self.assertEqual((got, self.runs()), ([FAILED, FAILED], 2))
        self.mode(0)
        got, said = self.run_game('ask:hair', 'again:hair', 'ask:hair', 'done:hair')
        self.assertEqual(got, [FAILED, BUSY, READY], said)
        self.only(1)   # the note of the failure is gone

    def test_ended_from_outside_is_tried_at_the_next_start(self):
        self.mode(0, 2, 77)
        got, said = self.run_game('ask:hair', 'done:hair')
        self.assertEqual(got, [BUSY, FAILED], said)
        self.only(0)   # no note
        self.mode(0)
        self.make()

    def test_not_all_heads(self):
        self.mode(0, 6)
        got, said = self.run_game('ask:hair', 'done:hair')
        self.assertEqual(got[1], (2, "Making this mod's files from your game files did not give all of them."), said)
        self.only(0)

    def test_switched_off_while_it_is_made(self):
        self.mode(300)
        got, said = self.run_game('ask:hair', 'parts:1:hair', 'off:hair', 'sleep:1500', 'making:hair')
        self.assertIn('busy 0, 0 of 7', said)
        self.assertNotIn('log:', said)   # no failure
        self.only(0)
        got, said = self.run_game('ask:hair', 'parts:1:hair', 'off:hair', 'sleep:500', 'again:hair', 'ask:hair', 'done:hair')
        self.assertEqual(got, [BUSY, BUSY, READY], said)
        self.only(1)

    def test_off_keeps_what_is_made(self):
        self.make()
        got, said = self.run_game('ask:hair', 'off:hair', 'again:hair', 'ask:hair', 'making:hair')
        self.assertEqual(got, [(0, ''), (0, '')], said)
        self.assertEqual(self.runs(), 1)

    def test_an_update_without_a_builder(self):
        at = self.make()
        (self.mod('next') / 'mod.json').write_text('{}')
        got, said = self.run_game('ask:hair', 'making:hair', 'move:next:hair', 'ask:hair', 'making:hair')
        self.assertEqual(got, [(0, ''), (0, '')], said)
        self.assertRegex(said, rf'(?s)making hair 1: [^\n]*used {at.name}\n.*moved 1\n.*making hair 0: [^\n]*used -')

    def test_a_script_beside_them_is_made_in_the_same_run(self):
        """One that can't be used says so then, not after another start."""
        self.mode(100)
        (self.mod('hair', script='main.wasm') / 'main.wasm').write_bytes(b'not wasm')
        got, said = self.run_game('ask:hair', 'done:hair')
        self.assertEqual(got[-1][0], 2, said)
        self.assertIn("can't be used", got[-1][1])

    def test_removed(self):
        at = self.make()
        other = at.with_name(at.name[:-16] + '0' * 16)
        shutil.copytree(at, other)   # another user's
        got, said = self.run_game('ask:hair', 'unmake:hair', 'making:hair')
        self.assertIn('made 0 busy 0', said)
        self.assertEqual(self.results(), [other])
        shutil.rmtree(other)
        self.mode(300)
        got, said = self.run_game('ask:hair', 'parts:1:hair', 'unmake:hair', 'sleep:500', 'making:hair')
        self.assertIn('made 0 busy 0', said)
        self.only(0)
        got, said = self.run_game('ask:hair', 'done:hair', 'unmake:hair', 'again:hair', 'done:hair')   # and put in again in the same run
        self.assertEqual(got[-1], READY, said)
        self.only(1)

    def test_what_an_older_version_made_is_used_until_there_is_a_new_one(self):
        """Another size of the game's files stands for the older version: the key is of both."""
        old = self.make()
        (self.game / 'romfs' / 'romfs.bin').write_bytes(b'the game, updated')
        self.mode(100)
        got, said = self.run_game('ask:hair', 'making:hair', 'logged:1', 'ask:hair', 'making:hair')
        self.assertEqual(got, [(0, ''), (0, '')], said)
        self.assertEqual(said.count(f'used {old.name}'), 2, said)   # this run goes on with it
        self.only(2)
        new = next(p for p in self.results() if p != old)
        got, said = self.run_game('ask:hair', 'making:hair')
        self.assertIn(f'used {new.name}', said)
        self.assertEqual(self.results(), [new])
        # and when the new one can't be made, the old one stays, with one try
        (self.game / 'romfs' / 'romfs.bin').write_bytes(b'updated again')
        self.mode(0, 0, 1)
        for _ in range(2):
            got, said = self.run_game('ask:hair', 'making:hair', 'sleep:300')
            self.assertEqual(got, [(0, '')], said)
            self.assertIn(f'used {new.name}', said)
        self.assertEqual(self.runs(), 3)

    def test_changed_files_are_made_again(self):
        at = first = self.make()
        head = at / 'romfs' / 'chr' / 'fc' / f'{beard_manifest.HEADS[3]}.wismt'
        for change in (lambda: head.write_bytes(b'not'), head.unlink, lambda: (at / 'made.json').write_text('{}'), lambda: self.key.write_bytes(b'3' * 32)):
            change()
            before = self.runs()
            got, said = self.run_game('ask:hair', 'done:hair')
            self.assertEqual(got, [BUSY, READY], said)
            self.assertEqual(self.runs(), before + 1)
        for at in self.results():
            (at / head.relative_to(first)).write_bytes(b'not')
        self.mode(300)
        self.mod('more')
        got, said = self.run_game('ask:hair', 'parts:1:hair', 'ask:more', 'making:hair', 'making:more', 'done:hair', 'done:more')
        self.assertRegex(said, r'making hair 1: made 0 busy 1, [12] of 7', said)   # the folder of the old ones is still there
        self.assertIn('making more 1: made 0 busy 0, 0 of 7', said)   # and the same for one that waits

    def test_killed_in_the_middle(self):
        self.mode(300)
        p = self.start('ask:hair', 'sleep:50000')
        end = time.time() + 40
        while not list(self.built.glob('work-*/out/romfs/chr/fc/*.wismt')):
            self.assertLess(time.time(), end)
            time.sleep(.01)
        p.kill(), p.communicate()
        self.mode(0)
        time.sleep(.5)
        self.make()
        self.only(1)

    def test_the_game_ends_while_it_is_made(self):
        self.mode(3000)
        _, said = self.run_game('ask:hair', 'sleep:500', 'stop')
        self.assertLess(int(re.search(r'stopped in (\d+) ms', said)[1]), 1500)
        self.only(0)

    def test_what_is_missing(self):
        for what, change in (("did not find them", lambda: self.record(self.dir / 'nowhere')),
                             ("the game's own files were not found", lambda: (self.game / 'romfs' / 'romfs.bin').unlink())):
            change()
            got, said = self.run_game('ask:hair', 'done:hair')
            self.assertEqual(got[1][0], 2, said)
            self.assertIn(what, got[1][1])
            self.record(self.setup)
            self.only(0)
        self.assertEqual(self.runs(), 0)

    def test_a_folder_that_can_not_be_written_to(self):
        self.built.write_text('a file')
        got, said = self.run_game('ask:hair', 'done:hair')
        self.assertEqual(got[1][0], 2, said)
        self.assertRegex(got[1][1], r"can't be written to\.$")

    def test_a_builder_this_game_does_not_have(self):
        self.mod('hair', build='wigs')
        got, said = self.run_game('ask:hair', 'making:hair', 'unmake:hair')
        self.assertEqual(got, [(2, 'This mod needs a newer version of XCX Recomp to make its files.')], said)
        self.assertIn('making hair 0', said)

    def test_two_mods_with_one_builder(self):
        self.mod('more')
        got, said = self.run_game('ask:hair', 'ask:more', 'done:hair', 'done:more')
        self.assertEqual(got[2:], [READY, READY], said)
        self.assertEqual(self.runs(), 1)
        self.only(1)
        # removing one of them leaves the files to the other, on or off
        for ask in (['ask:hair', 'ask:more'], ['ask:more']):
            got, said = self.run_game(*ask, 'unmake:more', 'ask:hair', 'making:hair')
            self.assertEqual(got[-1], (0, ''), said)
            self.only(1)
        shutil.rmtree(self.game / 'mods' / 'hair')
        self.run_game('ask:more', 'unmake:more')
        self.only(0)

    def test_two_mods_whose_builder_fails(self):
        self.mod('more')
        self.mode(0, 2, 1)
        got, said = self.run_game('ask:hair', 'ask:more', 'done:hair', 'done:more')
        self.assertEqual((got[2:], self.runs()), ([FAILED, FAILED], 1), said)

    def test_an_older_result_stays_while_a_mod_uses_it(self):
        old = self.make()
        self.mod('more')
        (self.game / 'romfs' / 'romfs.bin').write_bytes(b'the game, updated')
        got, said = self.run_game('ask:hair', 'logged:1', 'ask:more', 'sleep:500', 'making:hair', 'making:more')
        self.assertIn(old, self.results(), said)
        self.assertIn(f'used {old.name}', said)

    def test_old_notes_of_a_failure_go(self):
        self.mode(0, 0, 1)
        self.run_game('ask:hair', 'done:hair')
        self.assertEqual(len(list(self.built.glob('*.failed'))), 1)
        (self.game / 'romfs' / 'romfs.bin').write_bytes(b'the game, updated')
        self.mode(0)
        self.make()
        self.run_game('ask:hair', 'sleep:300')
        self.only(1)


if __name__ == '__main__':
    unittest.main()
