"""The shared example mods (tools/data/mod-check/cases/): what the game and Setup do with each,
against what its case.json says they should, and that the author's notes tell of every loss and of nothing else.

    python tests/mod_check_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

The game is the files that read a mod for real (tests/mod_check_judge.c). Setup is installer/mods.py.
tools/data/mod-check/README.md has the format.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RT = ROOT / 'runtime'
DATA = ROOT / 'tools' / 'data' / 'mod-check'
TEMPLATE = ROOT / 'examples' / 'mods' / 'template'
sys.path[:0] = [str(ROOT), str(ROOT / 'tools')]
import gen_mod_rules   # noqa: E402
from installer import mods   # noqa: E402

SOURCES = ['mod_notes', 'mod_catalog_notes', 'mod_catalog_card', 'mod_catalog_paths', 'mod_catalog_version', 'mod_catalog_category', 'mod_page', 'ui_text', 'mod_state',
           'mod_ids', 'mod_strict', 'bdat_merge', 'gimk_merge', 'mod_settings', 'mod_package', 'mod_events', 'mod_feats', 'mod_feats_text', 'mod_was', 'folder_json', 'mod_check', 'sha256', 'platform/tool_run',
           'wasm_check', 'wasm_build', 'wasm_key', 'wasm_kit', 'wasm_lib', 'wasm_make', 'mod_in_play', 'wasm_setup', 'mod_make']
WASM = (b'\0asm\1\0\0\0' b'\1\4\1\x60\0\0' b'\3\2\1\0' b'\5\4\1\1\1\1'   # the least the game takes: a memory and an empty init
        b'\7\x11\2\6memory\2\0\4init\0\0' b'\x0a\4\1\2\0\x0b')
DRAWS = (b'\0asm\1\0\0\0' b'\1\x09\2\x60\0\0\x60\1\x7f\1\x7f' b'\3\3\2\0\1' b'\5\4\1\1\1\1'   # and a draw(ms) that says 0
         b'\7\x18\3\6memory\2\0\4init\0\0\4draw\0\1' b'\x0a\x09\2\2\0\x0b\4\0\x41\0\x0b')
PAGE = (b'\0asm\1\0\0\0' b'\1\x0d\3\x60\0\0\x60\2\x7f\x7f\0\x60\1\x7f\0' b'\3\5\4\0\0\1\2' b'\5\4\1\1\1\1'   # and one with an empty page
        b'\7\x3c\5\6memory\2\0\4init\0\0\x0bscreen_open\0\1\x0cscreen_input\0\2\x0bscreen_draw\0\3' b'\x0a\x0d\4' + b'\2\0\x0b' * 4)
BOTH = (b'\0asm\1\0\0\0' b'\1\x12\4\x60\0\0\x60\2\x7f\x7f\0\x60\1\x7f\0\x60\1\x7f\1\x7f' b'\3\6\5\0\0\1\2\3' b'\5\4\1\1\1\1'   # the page and the draw
        b'\7\x43\6\6memory\2\0\4init\0\0\x0bscreen_open\0\1\x0cscreen_input\0\2\x0bscreen_draw\0\3\4draw\0\4'
        b'\x0a\x12\5' + b'\2\0\x0b' * 4 + b'\4\0\x41\0\x0b')
CASE_KEYS = {'about', 'folder', 'pad', 'game', 'notes', 'setup'}
GAME = {'whole': 'used', 'names': 'used', 'rules': 'none', 'page': 'none', 'was': 'none', 'card': 'used', 'script': 'none', 'coop': 'unknown'}
# the part a note's effect speaks of (the lesser effects lose less than a part)
LOST_BY = {'mod': ['whole'], 'names': ['names', 'rules'], 'rules': ['rules'], 'settings': ['page'], 'script': ['script'],
           'file': ['card', 'names', 'rules', 'page', 'script'], 'all-but-script': ['card', 'names', 'rules', 'page']}


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


def cases():
    return [(c.name, c / 'mod', json.loads((c / 'case.json').read_text(encoding='utf-8'), object_pairs_hook=gen_mod_rules.no_twins))
            for c in sorted((DATA / 'cases').iterdir())]


class Laid:
    """The cases' mods in folders of their own, made once for a class."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='mod_check_'))
        cls.addClassCleanup(shutil.rmtree, cls.tmp, ignore_errors=True)
        cls.cases = [(name, cls.lay_out(name, mod, case), case) for name, mod, case in cases()]

    @classmethod
    def lay_out(cls, name, mod, case):
        folder = cls.tmp / name / case.get('folder', 'reef')
        shutil.copytree(mod, folder)
        for path, size in case.get('pad', {}).items():   # big files, not kept in the repository
            data = (folder / path).read_bytes()
            (folder / path).write_bytes(data + (b' ' if path.endswith('.json') else b'\0') * (size - len(data)))
        return folder


class CheckTest(Laid, unittest.TestCase):
    def test_the_cases_are_well_formed(self):
        for name, _, case in self.cases:
            with self.subTest(name):
                self.assertLessEqual(set(case), CASE_KEYS)
                self.assertLessEqual({'about', 'game', 'notes'}, set(case))
                self.assertFalse(name.startswith('good-') and case['notes'])

    def test_setup(self):
        for name, folder, case in self.cases:
            with self.subTest(name):
                if 'setup' in case:
                    need = mods.saves_need(folder)
                    self.assertEqual({'kind': mods.kind_of(folder.parent, folder.name), 'saves': need and need[0]},
                                     {'saves': None, **case['setup']})


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class GameTest(Laid, unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        exe = cls.tmp / ('judge.exe' if os.name == 'nt' else 'judge')
        plat, libs = ('win32', ['-lwinmm', '-lbcrypt']) if os.name == 'nt' else ('linux', ['-lpthread', '-lm', '-ldl'])
        san = [] if os.name == 'nt' else ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(clang()).parent) + os.pathsep + env.get('PATH', '')
        subprocess.run([clang(), '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Wno-sign-compare', '-Wno-missing-field-initializers',
                        # Ubuntu's clang warns on runtime/simd_fp.h (through host.h); load_logic of mod_rules.c is another test's
                        '-Wno-bitwise-instead-of-logical', '-Wno-unused-function', *san, f'-I{RT}',
                        f'-I{RT / "platform"}', str(ROOT / 'tests/mod_check_judge.c'), *(str(RT / f'{s}.c') for s in SOURCES),
                        str(RT / f'platform/{plat}.c'), str(RT / 'platform/common.c'), *libs, '-o', str(exe)], check=True, env=env)
        cls.exe, cls.env = exe, env
        cls.said = {name: cls.ask(exe, env, folder) for name, folder, _ in cls.cases}

    @staticmethod
    def ask(exe, env, folder):
        r = subprocess.run([str(exe), str(folder.parent), folder.name], capture_output=True, encoding='utf-8', env=env, timeout=120)
        if r.returncode:
            raise AssertionError(f'{folder}: {r.returncode} {r.stdout[-2000:]} {r.stderr[-2000:]}')
        rows = [line.split(' ') for line in r.stdout.splitlines()]
        got = {row[0]: row[1:] for row in rows if row[0] != 'note'}
        state = {'1': 'used', '0': 'none', '-1': 'lost'}
        game = {'whole': 'lost' if got['numbers'][0] == '1' or got['requires'][0] != '0' or got['wasm'][0] == '2' else 'used', 'names': state[got['state'][0]],
                'rules': state[got['rules'][0]], 'page': state[got['page'][0]], 'was': state[got['was'][0]], 'script': state[got['script'][0]],
                'card': 'used' if got['card'][0] == '1' else 'lost' if (folder / 'mod.json').is_file() else 'none', 'coop': got['card'][1]}
        notes = [f'{level} {code} {effect} {file}:{line} {" ".join(key)}'.rstrip() for _, level, code, effect, file, line, *key in
                 (row for row in rows if row[0] == 'note')]
        return game, notes

    def check_mod(self, *args, cwd=None):
        r = subprocess.run([str(self.exe), '--check-mod', *map(str, args)], capture_output=True, encoding='utf-8', env=self.env, cwd=cwd, timeout=60)
        self.assertEqual(r.stderr, '')   # the game's log lines are not for an author
        self.assertNotIn('[host]', r.stdout)
        return r.returncode, r.stdout.splitlines()

    def test_check_mod(self):
        """xcx.exe --check-mod: the notes, each with its place first, and an exit code."""
        for name, folder, case in self.cases:
            with self.subTest(name):
                code, lines = self.check_mod(folder)
                self.assertEqual(code, int(any(n.startswith('error ') for n in case['notes'])), lines)
                self.assertEqual(len(lines), len(case['notes']) + 1)
                for line, note in zip(lines, case['notes']):
                    level, what, _, place = note.split(' ', 3)
                    file, _, rest = place.partition(':')
                    at, _, key = rest.partition(' ')
                    self.assertTrue(line.startswith(f'{folder}/{file}' + (f':{at}:' if at != '0' else ': ')), line)
                    self.assertIn(f' {level}: {key}', line)
                    self.assertTrue(line.endswith(f' [{what}]'), line)
        folder = self.tmp / '03-value-name' / 'reef'
        _, (line, last) = self.check_mod('reef/', cwd=folder.parent)
        self.assertRegex(line, r'^reef/mod\.json:\d+:\d+: error: logic\.rules\[1\]\.do\[1\]: The rules have a mistake: "m" is no value of this mod \(values: n\)\. [A-Z]')
        self.assertEqual(last, 'reef: 1 error, 0 warnings, 0 info')
        # from the mod's own folder or one inside it: the name is not in what was typed
        inside = folder / 'inside'
        inside.mkdir()
        for typed, cwd in (('.', folder), ('./', folder), ('./.', folder), ('..', inside), ('../', inside), ('../.', inside), ('../reef', folder)):
            with self.subTest(typed):
                code, lines = self.check_mod(typed, cwd=cwd)
                self.assertEqual((code, len(lines)), (1, 2), lines)
                self.assertTrue(lines[0].startswith(typed.rstrip('/') + '/mod.json:'), lines)
        self.assertEqual(self.check_mod('nowhere/..', cwd=folder)[0], 1 if os.name == 'nt' else 2)   # Windows never looks for "nowhere"

    def test_the_mod_to_start_from(self):
        """examples/mods/template, as it is and under a name of the author's own: no notes, and nothing left out."""
        shutil.copytree(TEMPLATE, self.tmp / 'own' / 'template')
        mine = self.tmp / 'own' / 'someone.rain'
        shutil.copytree(TEMPLATE, mine)
        (mine / 'mod.json').write_text((mine / 'mod.json').read_text(encoding='utf-8').replace('"id": "template"', '"id": "someone.rain"'), encoding='utf-8')
        for name in ('template', 'someone.rain'):
            game, notes = self.ask(self.exe, self.env, self.tmp / 'own' / name)
            self.assertEqual(notes, [])
            self.assertEqual(game, {**GAME, 'rules': 'used', 'page': 'used', 'coop': 'shared'})
            self.assertEqual(self.check_mod(self.tmp / 'own' / name)[0], 0)

    def made(self, where, data, script=None, body=b'return {}'):
        folder = self.tmp / where / 'reef'
        folder.mkdir(parents=True)
        (folder / 'mod.json').write_text(data if isinstance(data, str) else json.dumps({'id': 'reef', **data}), encoding='utf-8')
        if script:
            (folder / script).write_bytes(body)
        return folder

    def test_a_wasm_script(self):
        """It has to say what it needs, and is always api 2 (mod_package.c json_manifest)."""
        for n, (data, codes) in enumerate((
                ({'requires': ['wasm-mods']}, []), ({'requires': ['wasm-mods'], 'api': 2}, []), ({}, ['wasm-requires']),
                ({'requires': ['game-events']}, ['wasm-requires']), ({'requires': ['wasm-mods'], 'api': 1}, ['wasm-api']),
                ({'api': 1}, ['wasm-requires', 'wasm-api']))):
            with self.subTest(data):
                folder = self.made(f'wasm-{n}', {'script': 'main.wasm', **data}, 'main.wasm', WASM)
                game, notes = self.ask(self.exe, self.env, folder)
                self.assertEqual(game['script'], 'lost' if codes else 'used')
                self.assertEqual([x.split(' ')[:3] for x in notes], [['error', c, 'script'] for c in codes])
        # "requires" twice: the first counts
        folder = self.made('wasm-twice', '{"script": "main.wasm", "requires": [], "requires": ["wasm-mods"]}', 'main.wasm', WASM)
        game, notes = self.ask(self.exe, self.env, folder)
        self.assertEqual((game['script'], [x.split(' ')[1] for x in notes]), ('lost', ['wasm-requires', 'key-twice']))
        # a broken file: the script would run but for that
        broken = '{"script": "main.wasm", %s"name": "Reef",}'
        for n, (key, effect) in enumerate((('"requires": ["wasm-mods"], ', 'all-but-script'), ('', 'file'))):
            game, notes = self.ask(self.exe, self.env, self.made(f'wasm-broken-{n}', broken % key, 'main.wasm', WASM))
            self.assertEqual((game['script'], notes[0].split(' ')[2]), ('lost' if effect == 'file' else 'used', effect))
        # one the game can't use leaves out the whole mod, also when nothing of it would run or the rest of mod.json is broken
        for n, (code, script) in enumerate((('wasm-file', b'hello'), ('wasm-file', b''), ('wasm-file', WASM[:8]), ('script-big', b'\0' * ((1 << 20) + 1)), ('script-missing', None),
                                            ('wasm-file', 'folder'))):
            for how in ('plain', 'ini', 'broken'):
                with self.subTest(code, n=n, how=how):
                    data = {'script': 'main.wasm', 'requires': ['wasm-mods']}
                    folder = self.made(f'wasm-bad-{n}-{how}', '{"script": "main.wasm", "requires": ["wasm-mods"],}' if how == 'broken' else data)
                    if script == 'folder':
                        (folder / 'main.wasm').mkdir()
                    elif script is not None:
                        (folder / 'main.wasm').write_bytes(script)
                    if how == 'ini':
                        (folder / 'main.lua').write_text('return {}')
                        (folder / 'mod.ini').write_text('id=reef\napi=2\nlanguage=lua55-basic-v1\nversion=1.0.0\n', newline='\n')
                    game, notes = self.ask(self.exe, self.env, folder)
                    want = [['error', code, 'mod']] + ([['error', 'json-last-comma', 'file']] if how == 'broken' else [])
                    self.assertEqual(game['whole'], 'lost')
                    self.assertEqual([x.split(' ')[:3] for x in notes], want)

    def test_a_mod_that_draws(self):
        """"draw" (mod_draw.c): a wrong name or no "wasm-draw" costs the box, a file the game can't use the whole mod (wasm_make.c)."""
        need = {'requires': ['wasm-draw']}
        for n, (data, body, want) in enumerate((
                ({'draw': 'box.wasm', **need}, DRAWS, []), ({'draw': 'box.wasm'}, DRAWS, [['error', 'draw-requires', 'value']]),
                ({'draw': 'box.wasm', 'requires': ['wasm-mods']}, DRAWS, [['error', 'draw-requires', 'value']]),
                *(({'draw': bad, **need}, DRAWS, [['error', 'bad-draw-name', 'value']]) for bad in ('Box.wasm', 'box.lua', '.wasm', '../box.wasm', 'b' * 70 + '.wasm', 5)),
                ({'draw': 'box.wasm', **need}, WASM, [['error', 'draw-none', 'value']]),   # a module the game takes, with nothing to draw
                ({'draw': 'box.wasm', **need}, None, [['error', 'script-missing', 'mod']]),
                ({'draw': 'box.wasm', **need}, b'hello', [['error', 'wasm-file', 'mod']]),
                ({'draw': 'box.wasm', **need}, b'\0' * ((1 << 20) + 1), [['error', 'script-big', 'mod']]),
                # one file for both: what is wrong with it is said once
                ({'script': 'box.wasm', 'draw': 'box.wasm', 'requires': ['wasm-mods', 'wasm-draw']}, DRAWS, []),
                ({'script': 'box.wasm', 'draw': 'box.wasm', 'requires': ['wasm-mods', 'wasm-draw']}, WASM, [['error', 'draw-none', 'value']]),
                ({'script': 'box.wasm', 'draw': 'box.wasm', 'requires': ['wasm-mods', 'wasm-draw']}, b'hello', [['error', 'wasm-file', 'mod']]))):
            with self.subTest(data, n=n):
                folder = self.made(f'draw-{n}', data, 'box.wasm' if body is not None else None, body)
                game, notes = self.ask(self.exe, self.env, folder)
                self.assertEqual([x.split(' ')[:3] for x in notes], want)
                self.assertEqual(game['whole'], 'lost' if any(w[2] == 'mod' for w in want) else 'used')

    def test_a_mod_with_a_page(self):
        """"menu" (mod_screen_row.h): what is wrong in it costs the row, a file the game can't use the whole mod (wasm_make.c)."""
        def menu(**more):
            return {'menu': {'list': 'intel', 'label': 'Goals', 'screen': 'page.wasm', **more}, 'requires': ['mod-screens']}
        no_row, no_draw, lost = [['error', 'menu-refused', 'value']], [['error', 'draw-none', 'value']], [['error', 'wasm-file', 'mod']]
        for n, (data, body, want) in enumerate((
                (menu(), PAGE, []), ({**menu(), 'requires': ['wasm-mods']}, PAGE, no_row), ({**menu(), 'menu': 'page.wasm'}, PAGE, no_row),
                (menu(list='main'), PAGE, no_row), (menu(label=''), PAGE, no_row), (menu(label='b' * 96), PAGE, no_row), (menu(label='b' * 95), PAGE, []),
                *((menu(screen=bad), PAGE, no_row) for bad in ('Page.wasm', 'page.lua', '.wasm', '../page.wasm', 5)),
                (menu(), WASM, no_row),   # a module without a page
                (menu(), None, [['error', 'script-missing', 'mod']]), (menu(), b'hello', lost),
                (menu(), b'\0' * ((1 << 20) + 1), [['error', 'script-big', 'mod']]),
                (menu(list='main'), b'hello', no_row + lost),   # the file is asked for without a row too
                # one file for all: what is wrong with it is said once
                *(({**menu(), 'script': 'page.wasm', 'draw': 'page.wasm', 'requires': ['wasm-mods', 'wasm-draw', 'mod-screens']}, body, want)
                  for body, want in ((BOTH, []), (PAGE, no_draw), (DRAWS, no_row), (WASM, no_row + no_draw), (b'hello', lost))))):
            with self.subTest(data, n=n):
                folder = self.made(f'menu-{n}', data, 'page.wasm' if body is not None else None, body)
                game, notes = self.ask(self.exe, self.env, folder)
                self.assertEqual([x.split(' ')[:3] for x in notes], want)
                self.assertEqual(game['whole'], 'lost' if any(w[2] == 'mod' for w in want) else 'used')

    def link(self, at, to):
        """1 when it could be made: Windows lets anybody link a folder (a junction), a file only some."""
        try:
            if os.name == 'nt' and to.is_dir():
                subprocess.run(['cmd', '/c', 'mklink', '/J', str(at), str(to)], check=True, capture_output=True)
            else:
                at.symlink_to(to, target_is_directory=to.is_dir())
        except (OSError, subprocess.CalledProcessError):
            if os.name != 'nt':
                raise
            return False
        return True

    def test_a_script_behind_a_link(self):
        """The script's loader opens nothing through a link; the readers of rules and settings do."""
        work = self.made('link-work', {'script': 'main.lua'}, 'main.lua')
        rules = self.made('link-rules', {'name': 'Reef'})
        for name, target, codes in (('link-a', work, ['script-link']), ('link-b', rules, [])):
            (self.tmp / name).mkdir()
            if not self.link(self.tmp / name / 'reef', target):
                self.skipTest('no links here')
            game, notes = self.ask(self.exe, self.env, self.tmp / name / 'reef')
            self.assertEqual((game['script'], [x.split(' ')[1] for x in notes]), ('lost' if codes else 'none', codes))
        broken = self.made('link-broken-work', '{"script": "main.lua",}', 'main.lua')   # runs from its own folder only
        (self.tmp / 'link-broken').mkdir()
        self.link(self.tmp / 'link-broken' / 'reef', broken)
        for folder, want in ((broken, ['all-but-script']), (self.tmp / 'link-broken' / 'reef', ['file', 'script'])):
            self.assertEqual([x.split(' ')[2] for x in self.ask(self.exe, self.env, folder)[1]], want)
        code, lines = self.check_mod(self.tmp / 'link-a' / 'reef')
        self.assertEqual(code, 1)
        self.assertIn('"reef" is a link', lines[0])
        for file in ('mod.json', 'main.lua'):
            with self.subTest(file):
                folder = self.made(f'link-{file}', {'script': 'main.lua'}, 'main.lua')
                (folder / file).unlink()
                if not self.link(folder / file, work / file):
                    self.skipTest('links to files need a privilege on Windows')
                game, notes = self.ask(self.exe, self.env, folder)
                self.assertEqual((game['script'], [x.split(' ')[1] for x in notes]), ('lost', ['script-link']))
                self.assertIn(f'"{file}" is a link', self.check_mod(folder)[1][0])

    def test_check_mod_without_a_mod(self):
        empty = self.tmp / 'empty' / 'reef'
        empty.mkdir(parents=True)
        odd = self.tmp / 'My Mod'
        odd.mkdir()
        for args, why in (([], 'usage'), ([self.tmp / 'gone'], 'no such folder'), ([empty], 'no mod.json'), ([odd], "doesn't take this folder's name"),
                          ([Path(self.tmp.anchor)], ''), ([empty, empty], 'usage')):
            with self.subTest(args):
                code, lines = self.check_mod(*args)
                self.assertEqual((code, len(lines)), (2, 1))
                self.assertIn(why, lines[0])

    def test_check_mod_writes_nothing(self):
        folder = self.tmp / 'good-rules' / 'reef'
        before = sorted(folder.parent.rglob('*'))
        self.check_mod(folder)
        self.assertEqual(sorted(folder.parent.rglob('*')), before)

    def test_game(self):
        for name, _, case in self.cases:
            with self.subTest(name):
                self.assertEqual(self.said[name][0], {**GAME, **case['game']})

    def test_notes(self):
        for name, _, case in self.cases:
            with self.subTest(name):
                self.assertEqual(self.said[name][1], case['notes'])

    def test_notes_tell_of_every_loss_and_nothing_else(self):
        for name in self.said:
            game, notes = self.said[name]
            with self.subTest(name):
                old = [n for n in notes if n.split(':', 1)[1].partition(' ')[2].startswith('was')]
                self.assertEqual(game['was'] == 'lost', bool(old))   # entries, not a part: no error
                lost = {part for part, how in game.items() if how == 'lost' and part != 'was'}
                errors = [n.split(' ')[2] for n in notes if n.startswith('error ')]
                if any(n.startswith('error json-') and n.split(' ')[2] == 'mod' for n in notes):   # the file is broken, and the whole mod is out
                    lost = {'whole'}
                self.assertLessEqual(lost, {part for e in errors for part in LOST_BY.get(e, [])})
                self.assertEqual('all-but-script' in errors, game['script'] == 'used' and game['card'] == 'lost' and game['whole'] == 'used')
                for e in errors:
                    self.assertTrue(lost & set(LOST_BY.get(e, lost)), f'a note says "{e}" is lost')


if __name__ == '__main__':
    unittest.main()
