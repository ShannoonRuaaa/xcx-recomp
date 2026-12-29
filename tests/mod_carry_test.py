"""The one-time copy of our features' old xcx.ini settings to their mods (runtime/mod_carry.h, docs/mod-folders.md).

runtime/mod_carry.c through tests/mod_carry_check.c, with the real xcx.ini reader, settings pages and settings files: every row
with every value, a missing line, an unknown value, the environment, a start cut short, a folder deleted and put back, a mod that
is on already, a settings file that is there, only some folders there, a feature that is not moved yet.

    python tests/mod_carry_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def clang():
    env = os.environ.get('XCX_CLANG', '')
    found = (shutil.which(env) if env else None) or env or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def page(mod, field, options, default):
    return {'version': 1, 'id': mod + '.settings', 'title': 'T', 'fields': [
        {'id': field, 'type': 'enum', 'label': 'L', 'default': default, 'options': [{'id': o, 'label': o} for o in options]}]}


PAGES = {'target-lines': page('target-lines', 'arcs', ['on_you', 'enemies', 'all'], 'all')}
MODS = ['target-lines', 'battle-spoils']


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class Carry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        d, rt = Path(cls.build.name), ROOT / 'runtime'
        subprocess.run([sys.executable, str(ROOT / 'tools/cfg_rows.py'), str(d)], check=True, capture_output=True)
        cls.exe = d / ('carry.exe' if os.name == 'nt' else 'carry')
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        plat = 'win32' if os.name == 'nt' else 'linux'
        subprocess.run([clang(), '-O1', '-std=gnu17', '-w', '-Werror=implicit-function-declaration', f'-I{d}', f'-I{rt}',
                        f'-I{rt / "platform"}', str(ROOT / 'tests/mod_carry_check.c'),
                        *[str(rt / f) for f in ('cfg.c', 'mod_page.c', 'mod_settings.c', 'mod_carry_rows.c', f'platform/{plat}.c',
                                                'platform/common.c')], *libs, '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.game = Path(self.tmp.name)
        self.mods = self.game / 'mods'
        self.mods.mkdir()
        shutil.copy(self.exe, self.game)   # mod-settings is beside the exe

    def tearDown(self):
        self.tmp.cleanup()

    def folder(self, mod, default='off', **manifest):
        d = self.mods / mod
        d.mkdir()
        doc = {'id': mod, 'version': '1', **manifest}
        if mod in PAGES:
            doc.setdefault('settings', PAGES[mod])
        (d / 'mod.json').write_text(json.dumps(doc), encoding='utf-8')
        (d / 'library.ini').write_text(f'name = x\nbuiltin = 1\ndefault = {default}\n', encoding='utf-8')

    def start(self, ini='', **env):
        (self.game / 'xcx.ini').write_text(ini, encoding='utf-8')
        clean = {k: v for k, v in os.environ.items() if not k.upper().startswith('XCX_')}
        r = subprocess.run([str(self.game / self.exe.name), str(self.mods), str(self.game / 'xcx.ini')], env={**clean, **env},
                           capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual((self.game / 'xcx.ini').read_text(encoding='utf-8'), ini)   # never written
        return r.stdout.splitlines()

    def lines(self, name):
        f = self.mods / name
        return [x for x in f.read_text(encoding='utf-8').splitlines() if x and x[0] != '#'] if f.exists() else []

    def on(self):
        return self.lines('romfs-enabled.txt')

    def choices(self, mod):
        f = self.game / 'mod-settings' / f'{mod}.ini'
        return f.read_text(encoding='utf-8').split() if f.exists() else None

    def fresh(self):
        self.tearDown()
        self.setUp()

    def test_every_value(self):
        arcs = lambda o: ['version=1', f'arcs=e:{o}']
        cases = [
            ('target-lines', 'target_lines = off', False, None),
            ('target-lines', 'target_lines = on_you', True, arcs('on_you')),
            ('target-lines', 'target_lines = enemies', True, arcs('enemies')),
            ('target-lines', 'target_lines = all', True, arcs('all')),
            ('battle-spoils', 'battle_spoils = original', False, None),
            ('battle-spoils', 'battle_spoils = streamlined', True, None),
        ]
        for mod, ini, on, choices in cases:
            # an "off" the player wrote stays off whatever the mod's default is, and an "on" stays on
            for default in ('off', 'on'):
                with self.subTest(ini=ini, default=default):
                    self.fresh()
                    self.folder(mod, default)
                    self.assertEqual(self.start(ini)[-1], 'copied 1')
                    self.assertEqual(self.on(), [mod] if on else [])
                    self.assertEqual(self.choices(mod), choices)
                    self.assertEqual(self.lines('carried.txt'), [mod])
                    self.assertEqual(self.start(ini), ['copied 0'])   # once

    def test_missing_or_unknown_is_the_default(self):
        for ini in ('', 'battle_spoils =', 'battle_spoils = STREAMLINED', 'battle_spoils = streamlinedd', '# battle_spoils = streamlined', 'target_lines = all'):
            for default in ('off', 'on'):
                with self.subTest(ini=ini, default=default):
                    self.fresh()
                    self.folder('battle-spoils', default)
                    self.start(ini)
                    self.assertEqual(self.on(), ['battle-spoils'] if default == 'on' else [])
                    self.assertEqual(self.lines('carried.txt'), ['battle-spoils'])

    def test_the_names_are_the_real_pages(self):
        """The choices go to fields and options our folders' own pages have (tools/data/builtin-mods)."""
        want = {'target-lines': ('arcs', ['on_you', 'enemies', 'all'])}
        for mod, (field, options) in want.items():
            f = ROOT / 'tools/data/builtin-mods' / mod / 'mod.json'
            if f.is_file():
                fields = {x['id']: x for x in json.loads(f.read_text(encoding='utf-8')).get('settings', {}).get('fields', [])}
                self.assertEqual([o['id'] for o in fields[field]['options']], options, mod)
                self.assertEqual(fields[field]['default'], PAGES[mod]['fields'][0]['default'], mod)   # what an untouched setting gives

    def test_the_folders_we_ship(self):
        """Every row whose folder is in tools/data/builtin-mods, on a copy of that folder: on with each value, and the choice kept."""
        rows = re.findall(r'^    \{"([^"]+)", "XCX_(\w+)", (?:"([^"]+)"|NULL), (?:"([^"]+)"|NULL)\},', (ROOT / 'runtime/mod_carry_rows.c').read_text(encoding='utf-8'), re.M)
        shipped = [r for r in rows if (ROOT / 'tools/data/builtin-mods' / r[0] / 'mod.json').is_file()]
        self.assertEqual({r[0] for r in rows}, {r[0] for r in shipped})
        for mod, key, words, field in shipped:
            for word in words.split('|') if words else []:
                with self.subTest(mod=mod, word=word):
                    self.fresh()
                    shutil.copytree(ROOT / 'tools/data/builtin-mods' / mod, self.mods / mod)
                    out = self.start(f'{key.lower()} = {word}')
                    self.assertFalse([line for line in out if "can't" in line or 'NOT' in line or 'no settings page' in line], out)
                    self.assertEqual((out[-1], self.on()), ('copied 1', [mod]))
                    self.assertEqual(self.choices(mod), ['version=1', f'{field}=e:{word}'] if field else None)

    def test_a_folder_without_the_field(self):
        self.folder('target-lines', settings=page('target-lines', 'other', ['a', 'b'], 'a'))
        self.start('target_lines = enemies')
        self.assertEqual(self.on(), ['target-lines'])   # the switch counts without the choice
        self.assertIsNone(self.choices('target-lines'))
        self.fresh()
        self.folder('target-lines', settings=None)   # a folder without a page
        (self.mods / 'target-lines/mod.json').write_text('{"id": "target-lines"}', encoding='utf-8')
        self.start('target_lines = enemies')
        self.assertEqual(self.on(), ['target-lines'])
        self.assertIsNone(self.choices('target-lines'))

    def test_environment_is_never_copied(self):
        for m in ('battle-spoils', 'target-lines'):
            self.folder(m)
        # --set puts its value into the environment too (cfg.c, cmdline_set)
        self.start('target_lines = on_you', XCX_BATTLE_SPOILS='streamlined', XCX_TARGET_LINES='all')
        self.assertEqual(self.on(), ['target-lines'])
        self.assertEqual(self.choices('target-lines'), ['version=1', 'arcs=e:on_you'])   # the file's

    def test_cut_short(self):
        ini = 'target_lines = enemies'
        self.folder('target-lines')
        self.start(ini, CARRY_FAIL='end')   # the choice is written, the id and the switch aren't
        self.assertEqual(self.on(), [])
        self.assertEqual(self.lines('carried.txt'), [])
        shutil.rmtree(self.game / 'mod-settings')   # cut before the choice
        self.assertEqual(self.start(ini)[-1], 'copied 1')
        self.assertEqual(self.choices('target-lines'), ['version=1', 'arcs=e:enemies'])
        self.assertEqual(self.on(), ['target-lines'])   # once in the list

    def test_what_cannot_be_written_is_tried_again(self):
        ini = 'target_lines = enemies'
        for fail in ('list', 'record'):
            with self.subTest(fail=fail):
                self.fresh()
                self.folder('target-lines')
                self.assertEqual(self.start(ini, CARRY_FAIL=fail)[-1], 'copied 0')
                self.assertEqual(self.lines('carried.txt'), [])
                self.assertEqual(self.start(ini)[-1], 'copied 1')
                self.assertEqual((self.on(), self.choices('target-lines')), (['target-lines'], ['version=1', 'arcs=e:enemies']))

    def test_a_choice_that_cannot_be_saved_is_tried_again(self):
        ini = 'target_lines = enemies'
        for why in ('mod-settings', 'mod.json'):
            with self.subTest(why=why):
                self.fresh()
                self.folder('target-lines', 'on')
                manifest = self.mods / 'target-lines/mod.json'
                whole = manifest.read_text(encoding='utf-8')
                if why == 'mod.json':
                    manifest.write_text(whole[:40], encoding='utf-8')
                else:
                    (self.game / 'mod-settings').write_text('a file in its place')
                for _ in range(2):   # neither on with the default choice nor recorded, however often
                    out = self.start(ini)
                    self.assertTrue([line for line in out if 'could NOT be saved' in line], out)
                    self.assertFalse([line for line in out if line.startswith('set ')], out)
                    self.assertEqual((out[-1], self.on(), self.lines('carried.txt')), ('copied 0', [], []))
                if why == 'mod.json':
                    manifest.write_text(whole, encoding='utf-8')
                else:
                    (self.game / 'mod-settings').unlink()
                self.assertEqual(self.start(ini)[-1], 'copied 1')
                self.assertEqual((self.on(), self.choices('target-lines')), (['target-lines'], ['version=1', 'arcs=e:enemies']))

    def test_a_page_this_build_refuses(self):
        """The same files give the same refusal at every start: the mod goes on now, and the choice is kept for the build that reads
        the page."""
        shown = page('target-lines', 'arcs', ['on_you', 'enemies', 'all'], 'all')
        shown.update(version=2, id='options')
        shown['fields'][0]['a-later-key'] = ['x']
        self.folder('target-lines', settings=shown)
        out = self.start('target_lines = enemies')
        self.assertTrue([line for line in out if "this build can't read its settings page" in line and 'a-later-key' in line], out)
        self.assertEqual((out[-1], self.on(), self.lines('carried.txt')), ('copied 1', ['target-lines'], ['target-lines']))
        self.assertEqual(self.choices('target-lines'), ['version=1', 'arcs=e:enemies'])
        (self.mods / 'romfs-enabled.txt').write_text('', encoding='utf-8')   # turned off by the player
        self.assertEqual(self.start('target_lines = enemies'), ['copied 0'])
        self.assertEqual(self.on(), [])
        for ini in ('target_lines = off', ''):   # nothing chosen: nothing to keep, and not on
            self.fresh()
            self.folder('target-lines', settings=shown)
            self.assertEqual(self.start(ini)[-1], 'copied 1')
            self.assertEqual((self.on(), self.choices('target-lines')), ([], None))

    def test_a_record_that_cannot_be_written_switches_nothing_on(self):
        self.folder('target-lines')
        for _ in range(2):
            out = self.start('target_lines = enemies', CARRY_FAIL='record')
            self.assertFalse([line for line in out if line.startswith('set ')], out)
            self.assertEqual((out[-1], self.on()), ('copied 0', []))

    def test_a_switch_that_fails_leaves_the_record_as_it_was(self):
        (self.mods / 'carried.txt').write_text('# mine\nold-mod\n', encoding='utf-8')
        self.folder('target-lines')
        self.assertEqual(self.start('target_lines = enemies', CARRY_FAIL='list')[-1], 'copied 0')
        self.assertEqual((self.mods / 'carried.txt').read_text(encoding='utf-8'), '# mine\nold-mod\n')

    def test_the_choices_come_first(self):
        self.folder('target-lines')
        self.start('target_lines = enemies', CARRY_FAIL='list')
        self.assertEqual((self.on(), self.choices('target-lines')), ([], ['version=1', 'arcs=e:enemies']))

    def test_somebody_elses_mod_under_our_id(self):
        ini = 'target_lines = enemies'
        self.folder('target-lines', 'on')
        ours = (self.mods / 'target-lines/library.ini').read_text(encoding='utf-8')
        (self.mods / 'target-lines/library.ini').write_text('name = Theirs\ndefault = on\n', encoding='utf-8')
        self.assertEqual(self.start(ini), ['copied 0'])
        self.assertEqual((self.on(), self.choices('target-lines')), ([], None))
        self.assertFalse((self.mods / 'carried.txt').exists())
        (self.mods / 'target-lines/library.ini').write_text(ours, encoding='utf-8')   # Setup's folder, later
        self.assertEqual(self.start(ini)[-1], 'copied 1')
        self.assertEqual((self.on(), self.choices('target-lines')), (['target-lines'], ['version=1', 'arcs=e:enemies']))

    def test_deleted_and_put_back(self):
        self.folder('battle-spoils')
        self.start('battle_spoils = streamlined')
        (self.mods / 'romfs-enabled.txt').write_text('', encoding='utf-8')   # the player turned it off
        shutil.rmtree(self.mods / 'battle-spoils')
        self.start('battle_spoils = streamlined')
        self.folder('battle-spoils')
        self.assertEqual(self.start('battle_spoils = streamlined'), ['copied 0'])
        self.assertEqual(self.on(), [])

    def test_already_on(self):
        self.folder('battle-spoils')
        (self.mods / 'romfs-enabled.txt').write_text('battle-spoils\nother\n', encoding='utf-8')
        self.start('battle_spoils = original')
        self.assertEqual(self.on(), ['battle-spoils', 'other'])   # never turned off, never moved
        self.assertEqual(self.lines('carried.txt'), ['battle-spoils'])

    def test_settings_file_wins(self):
        self.folder('target-lines')
        (self.game / 'mod-settings').mkdir()
        (self.game / 'mod-settings/target-lines.ini').write_text('version=1\narcs=e:on_you\n', encoding='utf-8')
        self.start('target_lines = enemies')
        self.assertEqual(self.choices('target-lines'), ['version=1', 'arcs=e:on_you'])
        self.assertEqual(self.on(), ['target-lines'])

    def test_only_some_folders(self):
        ini = 'battle_spoils = streamlined\ntarget_lines = all'
        self.assertEqual(self.start(ini), ['copied 0'])   # none: not even the record is made
        self.assertEqual(list(self.mods.iterdir()), [])
        self.folder('target-lines')
        (self.mods / 'battle-spoils').mkdir()   # a folder without its mod.json is not there yet
        self.assertEqual(self.start(ini)[-1], 'copied 1')
        self.assertEqual((self.on(), self.lines('carried.txt')), (['target-lines'], ['target-lines']))
        (self.mods / 'battle-spoils').rmdir()
        self.folder('battle-spoils')
        self.assertEqual(self.start(ini)[-1], 'copied 1')
        self.assertEqual(self.on(), MODS)
        self.assertEqual(self.lines('carried.txt'), MODS)

    def test_not_moved_yet(self):
        self.folder('battle-spoils', 'on')
        self.folder('target-lines')
        self.start('battle_spoils = streamlined\ntarget_lines = all', CARRY_WAITS='battle-spoils')
        self.assertEqual((self.on(), self.lines('carried.txt')), (['target-lines'], ['target-lines']))
        self.start('battle_spoils = streamlined\ntarget_lines = all')   # the build that moves it
        self.assertEqual(self.on(), ['target-lines', 'battle-spoils'])

    def test_record_only_grows(self):
        (self.mods / 'carried.txt').write_bytes(b'# mine\r\nold-mod\r\ntarget-lines')   # edited by hand, no line end
        self.folder('target-lines')
        self.folder('battle-spoils')
        self.start('target_lines = all\nbattle_spoils = streamlined')
        self.assertEqual(self.on(), ['battle-spoils'])
        self.assertEqual(self.lines('carried.txt'), ['old-mod', 'target-lines', 'battle-spoils'])
        self.assertFalse((self.mods / 'builtin-mods.txt').exists())


if __name__ == '__main__':
    unittest.main()
