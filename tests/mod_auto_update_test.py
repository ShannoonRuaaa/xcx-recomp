"""Mods that update by themselves (runtime/mod_auto_update.c, docs/mod-catalog-code.md "Updates by themselves"): what comes without the
player, what is left to them, and that a failure, a kill or the player coming in between loses nothing. On made-up mods and a made-up library.

    python tests/mod_auto_update_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import hashlib
import http.server
import json
import os
import re
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]

import mod_library_keep_test as keep  # noqa: E402
from mod_library_keep_test import put, tree  # noqa: E402

LIBRARY = re.search(r'#define LIBRARY "(.*)"', (ROOT / 'runtime/mod_library.c').read_text(encoding='utf-8')).group(1)
DAY = 86400
NOW = 1_800_000_000


def mod(id_, version, manifest=None, files=None, kind='romfs', **listed):
    """(entry, files) of a mod in the library. manifest: more of its mod.json; listed: more of its entry."""
    text = dict({'id': id_, 'version': version, 'logic': {}, 'applies': 'restart'}, **(manifest or {}))
    held = {'mod.json': json.dumps(text).encode(), 'README.md': b'read me ' + version.encode(), **(files or {})}
    entry, at = keep.base.ModsTest.hosted(id_, held, kind=kind, about={k: v for k, v in text.items() if k in ('depends', 'conflicts')})
    return dict(entry, version=version, install=2 if any(f.endswith('.wasm') for f in held) else 1, **listed), at


def archive(id_, version, files):
    """The same for a mod that comes as one archive: here the lines tests/mod_library_scan.c reads instead of a zip."""
    files = dict(files, **{'README.md': b'read me ' + version.encode()})
    data = b''.join(b'%d %s\n' % (len(d), n.encode()) + d for n, d in files.items())
    url = f'archives/{id_}-{version}.zip'
    return {'id': id_, 'kind': 'romfs', 'name': id_.title(), 'version': version, 'author': 'a', 'description': 'd', 'install': 1, 'needs': [],
            'url': LIBRARY + url, 'archive': 'zip', 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}, {url: data}


@unittest.skipUnless(keep.base.clang(), 'clang is not installed')
class AutoUpdate(keep.Game):
    """The library's own tests are not run again: only what is below."""
    PARTS = ('romfs_mods.c', 'file_patch.c', f'platform/{"win32" if os.name == "nt" else "linux"}.c', 'platform/common.c', 'sha256.c', 'mod_read.c',
             'mod_catalog_card.c', 'mod_catalog_category.c', 'mod_catalog_paths.c', 'mod_catalog_version.c', 'wasm_check.c')

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        tmp, rt = Path(cls.build.name), ROOT / 'runtime'
        win = os.name == 'nt'
        stub = tmp / 'ids.c'
        stub.write_text('#include <stddef.h>\n#include "mod_ids.h"\nBdatId *mod_ids_of(const char *mod, int *n) { (void)mod; *n = 0; return NULL; }\n'
                        'void mod_manifest_free(ModManifest *m) { (void)m; }\n')
        cc = [keep.base.clang(), '-O1', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', '-DFILE_PATCH_NO_SERVE']
        if not win:
            cc.append('-D__builtin_cpu_supports(feature)=0')
        subprocess.run([*cc, '-w', '-Dmain=scan_main', '-Dromfs_mods_next_waits=test_next_waits', '-c', str(ROOT / 'tests/mod_library_scan.c'), '-o', str(tmp / 'scan.o')], check=True)
        subprocess.run([*cc, '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-c', str(ROOT / 'tests/mod_auto_update_check.c'), '-o', str(tmp / 'check.o')], check=True)
        cls.look_exe = tmp / 'mod_auto_update_check.exe'
        subprocess.run([*cc, '-w', str(tmp / 'scan.o'), str(tmp / 'check.o'), str(stub),
                        *(str(rt / f) for f in cls.PARTS),
                        *(['-lwinmm', '-lbcrypt'] if win else ['-lpthread', '-lm', '-ldl']), '-o', str(cls.look_exe)], check=True)

    def setUp(self):
        super().setUp()
        self.record = self.dest / 'mod-auto-update.txt'
        self.now = NOW

    def look(self, days=1, code=0, **env):
        """A run of the game that many days after the last one, for as long as it takes to look."""
        self.now += days * DAY
        env = dict({k: v for k, v in os.environ.items() if not k.startswith('XCX_')}, **{**dict(XCX_MOD_DIR=str(self.root),
                   XCX_TEST_SERVE=str(self.lib), XCX_TEST_LOG='1'), **env})
        r = subprocess.run([str(self.look_exe), str(self.record), str(self.now)], env=env, capture_output=True, text=True, encoding='utf-8', timeout=120)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        self.out = r.stdout.splitlines()
        self.fetched = [line[8:] for line in self.out if line.startswith('fetched ')]
        self.log = [line[17:] for line in self.out if line.startswith('log mod updates: ')]
        self.rows = {line.split()[1]: line.split()[2:] for line in self.out if line.startswith('row ')}
        return self.log

    def clear(self):
        shutil.rmtree(self.root)
        self.root.mkdir()
        self.record.unlink(missing_ok=True)

    def files(self):
        return [f for f in self.fetched if f.startswith('mods/')]

    def next_start(self):
        self.run_game(XCX_TEST_START='swap')

    def here(self, id_):
        return tree(self.root / id_).get('README.md', b'').decode()[8:]

    def waiting(self):
        at = self.root / '.queue/ready'
        return {p.name: tree(p)['README.md'].decode()[8:] for p in at.iterdir()} if at.is_dir() else {}

    def have(self, *mods, on=()):
        """These are installed from the library, those in on are on."""
        self.library(*mods)
        for entry, _ in mods:
            self.assertEqual(self.install(entry['id']), '')
        if on:
            (self.root / 'romfs-enabled.txt').write_text('\n'.join(on) + '\n')

    def held(self, why, id_='shelf', **env):
        """The look leaves the update of id_ to the player and says why; nothing waits and nothing is left over."""
        self.look(**env)
        self.assertTrue([line for line in self.log if line.startswith(f'{id_} ') and 'is left to the player' in line and why in line], self.log)
        self.assertNotIn(id_, self.waiting())
        self.assertEqual([p for p in self.leftovers() if 'install' in p], [])
        self.assertEqual(self.rows[id_][1:3], ['0', '1'], 'its ordinary Update is there')

    # ---- it comes

    def test_an_update_waits_for_the_next_start(self):
        for on in ((), ('shelf',)):
            with self.subTest(on=on):
                self.clear()
                self.have(mod('shelf', '1.0'), on=on)
                before = tree(self.root / 'shelf')
                self.library(mod('shelf', '1.1'))
                self.look()
                self.assertEqual((tree(self.root / 'shelf'), self.waiting()), (before, {'shelf': '1.1'}))   # nothing changes in this run
                self.assertEqual(self.rows['shelf'], ['1.0', '11.1', '0', str(len(on))])
                self.assertEqual(self.log[-1], 'looked at the library: 1 wait for the next start, 0 left to the player, 0 failed')
                self.next_start()
                self.assertEqual((self.here('shelf'), self.leftovers()), ('1.1', []))
                self.assertEqual(tree(self.root / '.versions/shelf'), before)   # for Versions, and for the safe start
                self.look()
                self.assertEqual(self.files(), [])

    def test_a_script_that_a_manual_update_would_restart_waits_too(self):
        live = lambda v: mod('shelf', v, {'script': 'main.lua', 'applies': 'live'}, {'main.lua': b'return ' + v.encode()}, kind='lua')
        self.have(live('1.0'))
        (self.root / 'enabled.txt').write_text('shelf\n')
        self.library(live('1.1'))
        self.look()
        self.assertEqual((self.here('shelf'), self.waiting()), ('1.0', {'shelf': '1.1'}))

    def test_once_a_day(self):
        self.have(mod('shelf', '1.0'))
        self.look()
        self.assertEqual(self.fetched, ['index-4.json'])
        self.library(mod('shelf', '1.1'))
        self.look(days=0.9)
        self.assertEqual((self.fetched, self.log), ([], []))
        self.look(days=0.2)
        self.assertEqual(self.waiting(), {'shelf': '1.1'})
        self.look(days=-30)   # the clock was wrong
        self.assertEqual(self.fetched, ['index-4.json'])

    def test_no_request_when_it_is_off(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.look(XCX_TEST_SETTING='off')
        self.assertEqual(self.out, ['only waited'])
        self.assertFalse(self.record.exists())
        self.assertEqual((self.waiting(), self.leftovers()), ({}, []))

    def test_no_request_without_a_mod_of_somebody_elses(self):
        self.library(mod('shelf', '1.1'))
        self.look()
        self.assertEqual((self.fetched, self.log), ([], []))

    def test_which_starts_have_it(self):
        wants = lambda driven=0, **env: subprocess.run(
            [str(self.look_exe), 'wanted', str(driven)], capture_output=True, text=True, check=True,
            env=dict({k: v for k, v in os.environ.items() if not k.startswith(('XCX_', 'RECOMP'))}, XCX_MOD_DIR=str(self.root), **env)).stdout.strip()
        self.assertEqual(wants(), 'wanted 1')
        self.assertEqual(wants(RECOMPLAUNCHER='1'), 'wanted 0')
        self.assertEqual(wants(XCX_TEST_SECOND='1'), 'wanted 0')
        self.assertEqual(wants(XCX_TEST_WITHOUT='1'), 'wanted 0')
        self.assertEqual(wants(1), 'wanted 0')

    # ---- it is left to the player

    def test_files_the_player_changed(self):
        self.have(mod('shelf', '1.0'))
        put(self.root / 'shelf', {'README.md': b'mine'})
        self.library(mod('shelf', '1.1'))
        self.held('its files were changed')
        self.assertEqual(self.files(), [])   # told without a download

    def test_a_copy_put_there_by_hand(self):
        put(self.root / 'shelf', mod('shelf', '1.0')[1])   # nothing the game reads
        put(self.root / 'desk', {k.split('/')[-1]: v for k, v in mod('desk', '1.0')[1].items()})
        self.library(mod('desk', '1.1'))
        self.held('put there by hand', 'desk')

    def test_what_a_version_keeps_in_saves(self):
        flag, value = {'flags': [{'name': 'a', 'type': 1}]}, lambda **v: {'logic': {'values': v}}
        need = lambda which, **more: {'saves_need': dict(which=which, **more)}
        feats = lambda *ids: {'logic': {'feats': {'title': 'T', 'records': [{'id': i, 'name': i, 'goals': [1, 2, 3, 4]} for i in ids]}}}
        changes = [
            ({}, flag), (flag, {}), (flag, {'flags': [{'name': 'b', 'type': 1}]}), ({}, {'rows': [{'table': 'T', 'name': 'x'}]}),
            ({'regions': [{'name': 'a'}]}, {'regions': [{'name': 'a'}, {'name': 'b'}]}), ({}, {'rewards': [{'name': 'r'}]}),
            ({}, {'sites': [{'name': 's'}]}), ({}, {'zones': [{'name': 'z'}]}), ({}, {'features': ['x.y']}),
            ({}, value(n={'keep': 'save'})), (value(n={'keep': 'save'}), value(m={'keep': 'save'})), (value(n={'keep': 'save'}), value(n={})),
            (feats('a', 'b'), feats('a')), (feats('a'), feats('b')), ({}, {'id': 'another'}),
            ({}, need('every', text='x')), (need('none'), need('new')), (dict(flag, **need('new')), dict(flag, **need('marked', flag='a'))), ({}, {'saves_need': {}}),
        ]
        for old, new in changes:
            with self.subTest(old=old, new=new):
                self.clear()
                self.have(mod('shelf', '1.0', old))
                self.library(mod('shelf', '1.1', new))
                self.held('save' if 'id' not in new else 'another id')

    def test_what_a_save_never_knows(self):
        value = lambda **v: {'logic': {'values': v}}
        need = {'saves_need': {'which': 'every', 'text': 'x'}}
        feat = lambda name: {'logic': {'feats': {'title': name, 'records': [{'id': 'a', 'name': name, 'goals': [1, 2, 3, 4]}]}}}
        for old, new in (({}, {'saves_need': {'which': 'none'}}), (need, {'saves_need': {'which': 'every', 'text': 'y'}}), (need, {}),
                         (value(n={}), value(m={'max': 2})), ({}, {'flags': []}), (feat('A'), feat('B')), ({}, {'credits': [{'names': ['x']}]}),
                         ({'flags': [{'name': 'a', 'type': 1}]}, {'flags': [{'type': 1, 'name': 'a'}]})):
            with self.subTest(old=old, new=new):
                self.clear()
                self.have(mod('shelf', '1.0', old))
                self.library(mod('shelf', '1.1', new))
                self.look()
                self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)

    def test_a_mod_json_that_can_not_be_read(self):
        self.have(mod('desk', '1.0'))
        entry, files = mod('desk', '1.1')
        broken = b'{"id": "desk", '
        files['mods/desk/mod.json'] = broken
        for f in entry['files']:
            if f['name'] == 'mod.json':
                f.update(size=len(broken), sha256=hashlib.sha256(broken).hexdigest())
        self.library((entry, files))
        self.held("its mod.json can't be read", 'desk')

    def test_an_archive_without_a_mod_json(self):
        """Its tables may hold any number, which a save would know; its models and sounds hold none."""
        base = {'romfs/chr/a.bin': b'1', 'romfs/sound/a.bin': b'1', 'romfs/bdat/b.json': b'1', 'cheats/x.txt': b'1'}
        for name in base:
            with self.subTest(name=name):
                self.clear()
                self.have(archive('shelf', '1.0', base))
                self.library(archive('shelf', '1.1', dict(base, **{name: b'2'})))
                if name.startswith(('romfs/chr', 'romfs/sound')):
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('nobody can tell what its new files do')

    def test_an_archive_with_a_mod_json_on_both_sides(self):
        """The game loads no such mod that uses a number it doesn't declare, so the two mod.json tell all."""
        base = lambda v: {'mod.json': json.dumps({'id': 'shelf', 'version': v}).encode(), 'romfs/bdat/b.json': v.encode()}
        self.have(archive('shelf', '1.0', base('1.0')))
        self.library(archive('shelf', '1.1', base('1.1')))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)

    def test_game_files_a_mod_json_does_not_tell_of(self):
        comes = ('romfs/bdat/b.json', 'romfs/gimmick/g.json', 'romfs/zone/z.json', 'romfs/chr/a.bin', 'romfs/monolib/shader/a.wishp', 'romfs/ui/image/a.wilay',
                 'variants/dark/bdat/b.json', 'variants/a/b/c/chr/a.bin', 'variants/look/sound/sound/a.bin')
        waits = ('romfs/script/jp/e.sb', 'romfs/script/jp/e.sb.xpatch', 'romfs/map/m.bin', 'romfs/any.bin', 'romfs/ui/any.bin', 'variants/dark/script/jp/e.sb', 'variants/dark/any.bin',
                 'variants/look/sound/script/jp/e.sb', 'variants/other/chr/a.bin')
        variants = [{'when': 'a=true', 'romfs': f'variants/{name}'} for name in ('dark', 'a/b/c', 'look/sound')]
        for file in comes + waits:
            with self.subTest(file=file):
                self.clear()
                base = lambda v: {'mod.json': json.dumps({'id': 'shelf', 'version': v, 'variants': variants}).encode(), 'romfs/bdat/x.json': b'1', file: v.encode()}
                self.have(archive('shelf', '1.0', base('1.0')))
                self.library(archive('shelf', '1.1', base('1.1')))
                if file in comes:
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('nobody can tell')

    def test_a_mod_that_is_all_or_nothing(self):
        def base(v, whole, data):
            return {'mod.json': json.dumps(dict({'id': 'shelf', 'version': v}, **whole)).encode(), 'romfs/bdat/x.json': data}
        yes, no = {'all_or_nothing': True}, {'all_or_nothing': False}
        for old, new, data, comes in ((yes, yes, b'2', False), (yes, yes, b'1', True), ({}, yes, b'1', False), (yes, no, b'2', True), ({}, {'all_or_nothing': 1}, b'1', False)):
            with self.subTest(old=old, new=new, data=data):
                self.clear()
                self.have(archive('shelf', '1.0', base('1.0', old, b'1')))
                self.library(archive('shelf', '1.1', base('1.1', new, data)))
                if comes:
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('whole or not at all')

    def test_a_mod_json_the_mod_state_refuses(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1', {'version': '1.1 "b"'}))
        self.held("can't be used", XCX_TEST_REFUSED='1.1')

    def test_a_script_that_may_write_what_a_save_keeps(self):
        lua = lambda v, text: mod('shelf', v, {'script': 'main.lua', 'flags': [{'name': 'n', 'type': 8}]}, {'main.lua': text}, kind='lua')
        plain = b'return {}'
        for old, new, comes in ((b'host.feats.register {}', b'host.feats.register { records = {} }', False), (plain, b'local a = host.action', False),
                                (b'host.action.flag("n", 1)', plain, False), (plain, b'if e.saved_version == "1.0" then up() end', False),
                                (plain, b'return { 1 }', True), (plain, b'return {} --\0 action', False)):
            with self.subTest(old=old, new=new):
                self.clear()
                self.have(lua('1.0', old))
                self.library(lua('1.1', new))
                if comes:
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('nobody can tell')

    def test_rules_for_what_a_save_keeps(self):
        rules = lambda n, **more: dict({'logic': dict({'rules': [{'on': 'enemy.defeated', 'do': [f'add n {n}']}]}, **more)})
        flags, keep_, passing = {'flags': [{'name': 'n', 'type': 8}]}, {'values': {'n': {'keep': 'save'}}}, {'values': {'n': {}}}
        for old, new, comes in ((dict(rules(1), **flags), dict(rules(2), **flags), False), (rules(1, **keep_), rules(2, **keep_), False),
                                (rules(1, **passing), rules(2, **passing), True), (dict(rules(1), **flags), dict(rules(1), **flags), True)):
            with self.subTest(old=old, new=new):
                self.clear()
                self.have(mod('shelf', '1.0', old))
                self.library(mod('shelf', '1.1', new))
                if comes:
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('it changes the rules')

    def test_rules_that_give_an_item(self):
        rule = lambda do, where='do': {'logic': {'rules': [{'on': 'enemy.defeated', 'do': ['toast t'], where: [do]}], 'texts': {'t': 'T'}}}
        for old, new, comes in ((rule('toast t'), rule('give 3 1201 1'), False), (rule('give 3 1201 1'), rule('give 3 1201 99'), False),
                                (rule('toast t'), rule('give 3 1201 1', 'else'), False), (rule('give 3 1201 1'), rule('toast t'), False),
                                (rule('give 3 1201 1'), rule('give 3 1201 1'), True)):
            with self.subTest(old=old, new=new):
                self.clear()
                self.have(mod('shelf', '1.0', old))
                self.library(mod('shelf', '1.1', new))
                if comes:
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('it changes the rules')

    def test_the_numbers_a_rule_gives_by(self):
        logic = lambda most, **more: {'logic': dict({'values': {'n': {'max': most}}, 'rules': [{'on': 'enemy.defeated', 'do': ['give 3 1201 n']}]}, **more)}
        for old, new, comes in ((logic(1), logic(99), False), (logic(1), logic(1, tables={'t': [[0, 1]]}), False),
                                (logic(1, texts={'t': 'a'}), logic(1, texts={'t': 'b'}), True)):
            with self.subTest(old=old, new=new):
                self.clear()
                self.have(mod('shelf', '1.0', old))
                self.library(mod('shelf', '1.1', new))
                if comes:
                    self.look()
                    self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
                else:
                    self.held('it changes the rules')

    def test_a_mod_json_that_says_something_twice(self):
        give = '[{"on": "enemy.defeated", "do": ["give 3 1201 99"]}]'
        for logic in ('"logic": {}, "logic": {"rules": %s}' % give, '"logic": {"rules": [], "rules": %s}' % give,
                      '"logic": {"rules": [{"on": "enemy.defeated", "do": ["toast t"], "do": ["give 3 1201 99"]}]}',
                      '"flags": [{"name": "a", "type": 8, "name": "c"}]'):
            with self.subTest(logic=logic):
                self.clear()
                text = json.dumps({'id': 'shelf', 'name': 'Shelf', 'version': '1.1'})
                self.have(mod('shelf', '1.0'))
                self.library(mod('shelf', '1.1', files={'mod.json': (text[:-1] + ', ' + logic + '}').encode()}))
                self.held('names something twice')

    def test_a_need_that_is_not_here(self):
        for depends, listed in ((['cloud'], {}), ([{'id': 'desk', 'version': '>=2'}], {}), ([], {'requires': ['cloud']})):
            with self.subTest(depends=depends, listed=listed):
                self.clear()
                self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
                self.library(mod('shelf', '1.1', {'depends': depends}, **listed), mod('desk', '1.0'))
                self.held('it needs ')

    def test_a_need_only_the_files_name(self):
        """The list's words are a hint: what counts is the mod.json that came."""
        self.have(mod('shelf', '1.0'))
        entry, files = mod('shelf', '1.1', {'depends': ['cloud']})
        self.library((dict(entry, about={}), files))
        self.held('it needs cloud')
        self.assertTrue(self.files())

    def test_a_need_that_is_off(self):
        """Also of a mod that is off itself: turned on, it has to work."""
        for on in (['shelf'], []):
            with self.subTest(on=on):
                self.clear()
                self.have(mod('shelf', '1.0'), mod('desk', '1.0'), on=on)
                self.library(mod('shelf', '1.1', {'depends': ['desk']}), mod('desk', '1.0'))
                self.held('it needs desk')
                (self.root / 'romfs-enabled.txt').write_text('\n'.join([*on, 'desk']) + '\n')
                self.look()
                self.assertEqual(self.waiting(), {'shelf': '1.1'})
        self.clear()   # a need it had before, and that is off with it
        self.have(mod('shelf', '1.0', {'depends': ['desk']}), mod('desk', '1.0'))
        self.library(mod('shelf', '1.1', {'depends': ['desk']}), mod('desk', '1.0'))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'})

    def test_a_clash_with_a_mod_that_is_on(self):
        for on in (['shelf', 'desk'], ['desk']):
            with self.subTest(on=on):
                self.clear()
                self.have(mod('shelf', '1.0'), mod('desk', '1.0'), on=on)
                self.library(mod('shelf', '1.1', {'conflicts': ['desk']}), mod('desk', '1.0'))
                self.held("it doesn't go with desk")

    def test_a_clash_with_a_version_that_waits(self):
        old, news = [mod('shelf', '1.0'), mod('desk', '1.0')], [mod('shelf', '2.0', {'conflicts': [{'id': 'desk', 'version': '>=2'}]}), mod('desk', '2.0')]
        both = lambda: self.assertEqual(self.waiting(), {'desk': '2.0'}, self.log)
        for order in (1, -1):   # in one look
            self.clear()
            self.have(*old, on=['shelf', 'desk'])
            self.library(*news[::order])
            self.look()
            both()
            self.assertIn("shelf 2.0 is left to the player: it doesn't go with desk, which is on", self.log)
        self.clear()   # the one that is not wanted waits since yesterday; either way around
        self.have(*old, on=['shelf', 'desk'])
        self.library(news[0], old[1])
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '2.0'}, self.log)
        self.library(*news)
        self.held("it doesn't go with shelf", 'desk')
        self.clear()   # and the player's own update waits
        self.have(*old, on=['shelf', 'desk'])
        self.library(old[0], news[1])
        self.run_game('install desk', XCX_TEST_START='finish')
        both()
        self.library(*news)
        self.held("it doesn't go with desk")

    def test_what_is_here_can_not_be_read_now(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1', {'credits': [{'names': ['unreadable']}]}))
        self.look(XCX_TEST_UNREADABLE='unreadable')
        self.assertIn("did not come, tried again another day: the game's files it changes can't be read now", self.log[0])
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'})

    def test_a_group_that_is_too_large(self):
        many = lambda v: [mod(f'm{i:02}', v, {'depends': [{'id': f'm{(i + 1) % 33:02}', 'version': v}]}) for i in range(33)]
        self.have(*many('1.0'))
        self.library(*many('1.1'))
        self.look()
        self.assertEqual((self.files(), self.waiting()), ([], {}))
        self.assertIn('m00 1.1 is left to the player: too many mods would have to be updated together with it', self.log)

    def test_the_only_version_that_works_for_another_mod(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0', {'depends': [{'id': 'shelf', 'version': '1.0'}]}))
        self.library(mod('shelf', '1.1'), mod('desk', '1.0', {'depends': [{'id': 'shelf', 'version': '1.0'}]}))
        self.held('desk needs the version that is here')

    def test_a_script_in_a_mod_that_had_none(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1', {'script': 'main.lua'}, {'main.lua': b'x'}, kind='lua'))
        self.held('it adds a script')

    def test_a_module_whose_library_is_not_made_yet(self):
        """The next start makes it, so that says nothing against a version that waits, and nothing is made of one before it is in its place."""
        put(self.root / 'shelf', {'mod.json': b'{"id": "shelf", "script": "main.wasm", "requires": ["wasm-mods"]}', 'main.wasm': b'\0asm\1\0\0\0'})
        r = subprocess.run([str(self.look_exe), 'would', 'shelf'], capture_output=True, text=True, check=True, env=dict(os.environ, XCX_MOD_DIR=str(self.root)))
        self.assertEqual(r.stdout.strip(), 'next 0 now 1')

    def test_a_newer_game(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
        self.library(mod('shelf', '1.1', needs=['from-the-future']), mod('desk', '1.1', {'requires': ['from-the-future']}))
        self.look(XCX_TEST_LACKS='from-the-future')
        self.assertIn('shelf 1.1 is left to the player: it needs a newer XCX Recomp', self.log)   # told without a download
        self.assertIn('desk 1.1 is left to the player: this game would leave it out: from-the-future', self.log)   # only its mod.json says so
        self.assertEqual((self.waiting(), {f.split('/')[1] for f in self.files()}), ({}, {'desk'}))

    def test_a_requirement_only_the_mod_json_has(self):
        self.have(mod('desk', '1.0'))
        self.library(mod('desk', '1.1', {'requires': ['from-the-future']}))
        self.look(XCX_TEST_LACKS='from-the-future')
        self.assertIn('this game would leave it out: from-the-future', self.log[0])
        self.assertEqual(self.waiting(), {})

    def test_a_mod_that_went_back(self):
        self.have(mod('shelf', '1.0'), on=['shelf'])
        self.library(mod('shelf', '1.1'))
        self.look()
        self.next_start()
        self.run_game('back shelf')   # off in that run, so at once
        self.assertEqual(self.here('shelf'), '1.0')
        self.held('the mod went back')
        self.library(mod('shelf', '1.2'))   # nor the one after it
        self.held('the mod went back')
        shutil.rmtree(self.root / '.versions/shelf')   # the kept ones took too much room
        self.held('the mod went back')
        self.assertEqual(self.install('shelf'), '')   # by the player: from here on by itself again
        self.library(mod('shelf', '1.3'))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.3'})

    def test_the_note_of_what_went_back_can_not_be_read(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        put(self.root, {'.versions/went-back.txt/in the way': b''})   # stands in for a file that can't be read
        self.look()
        self.assertEqual((self.waiting(), self.fetched), ({}, ['index-4.json']), self.log)
        self.assertIn("went-back.txt can't be read", self.log[0])
        shutil.rmtree(self.root / '.versions/went-back.txt')
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)

    def test_an_interrupted_update_is_not_put_right_during_play(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
        (self.root / 'desk').rename(self.root / '.was-desk-1700000000000')
        put(self.root, {'.install-~old/x': b'', '.install-~old.zip': b''})
        self.library(mod('shelf', '1.1'))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'})
        self.assertFalse((self.root / 'desk').exists())
        self.assertTrue((self.root / '.was-desk-1700000000000').exists())
        self.assertFalse([p.name for p in self.root.iterdir() if p.name.startswith('.install')])

    def test_back_and_forward_again(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.install('shelf')
        self.run_game('back shelf;back shelf')
        self.assertEqual(self.here('shelf'), '1.1')
        self.library(mod('shelf', '1.2'))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.2'})

    def test_a_mod_that_went_back_before_this_was_noted(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.install('shelf')
        self.run_game('back shelf')
        (self.root / '.versions/went-back.txt').unlink()
        self.held('the mod went back')

    def test_a_mod_that_went_back_and_got_another_version_from_setup(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.install('shelf')
        self.run_game('back shelf')
        new = mod('shelf', '1.2')   # as XCX Setup does it, which knows nothing of the mark
        self.library(new)
        other = Path(self.tmp.name) / 'setup'
        self.root, was = other / 'mods', self.root
        self.root.mkdir(parents=True)
        self.assertEqual(self.install('shelf'), '')
        shutil.rmtree(was / 'shelf')
        shutil.move(self.root / 'shelf', was / 'shelf')
        self.root = was
        self.library(mod('shelf', '1.3'))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.3'}, self.log)

    def test_a_way_back_that_waits(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.install('shelf')
        (self.root / 'romfs-enabled.txt').write_text('shelf\n')
        self.run_game('back shelf', XCX_TEST_START='finish')
        self.assertEqual(self.here('shelf'), '1.1')
        self.library(mod('shelf', '1.2'))
        self.look()
        self.assertEqual(self.waiting(), {})
        self.next_start()
        self.assertEqual(self.here('shelf'), '1.0')
        self.held('the mod went back')

    def test_a_mod_of_another_site(self):
        self.have(mod('shelf', '1.0'))
        entry = {'id': 'shelf', 'kind': 'romfs', 'name': 'Shelf', 'version': '1.1', 'author': 'a', 'download': 'manual', 'homepage': 'https://example.org/shelf'}
        self.library((entry, {}))
        self.look()
        self.assertEqual((self.files(), self.waiting()), ([], {}))

    def test_a_zip_that_would_lose_its_script_is_fetched_once(self):
        files = {'romfs/bdat/a.bdat': b'x'}
        self.have(archive('shelf', '1.0', files))
        self.library(archive('shelf', '1.1', {**files, 'mod.json': b'{"id": "shelf", "script": "main.lua"}'}))
        self.held('its mod.json names a script')
        self.look()
        self.assertEqual((self.files(), self.here('shelf'), self.waiting()), ([], '1.0', {}), self.log)

    def test_a_mod_with_game_files_in_a_zip(self):
        def way3(version, data):
            lines = b''.join(b'%d %s\n' % (len(d), n.encode()) + d for n, d in {'romfs/chr/a.bin': data, 'main.lua': b'not this'}.items())
            url = f'archives/shelf-{version}.zip'
            entry, files = mod('shelf', version, {'script': 'main.lua'}, {'main.lua': b'x=1'}, kind='lua')
            pin = {'url': LIBRARY + url, 'size': len(lines), 'sha256': hashlib.sha256(lines).hexdigest()}
            return dict(entry, install=3, zip=pin), {**files, url: lines}
        self.have(way3('1.0', b'1'))
        entry, files = way3('1.1', b'2')
        self.library((dict(entry, zip=dict(entry['zip'], sha256='0' * 64)), files))
        self.look()
        self.assertIn('did not come, tried again another day', '\n'.join(self.log))
        self.assertEqual((self.here('shelf'), self.waiting()), ('1.0', {}))
        self.library((entry, files))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
        self.next_start()
        self.assertEqual((self.root / 'shelf/romfs/chr/a.bin').read_bytes(), b'2')

    def test_a_held_version_is_fetched_once(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
        saves, need = {'saves_need': {'which': 'every'}}, {'depends': [{'id': 'desk', 'version': '2.0'}]}
        entry, files = mod('desk', '1.1', need)
        self.library(mod('shelf', '1.1', saves), mod('desk', '1.0'))
        self.held('which saves need it')
        self.assertTrue(self.files())
        self.assertIn('read shelf', self.out)
        self.look()
        self.assertEqual(self.files(), [])
        self.assertNotIn('read shelf', self.out)   # nor is the mod that is here read again
        self.assertIn('1 left to the player', self.log[-1])
        self.look(XCX_TEST_GAME='0.5.0')   # another game judges it anew
        self.assertTrue(self.files())
        self.library(mod('shelf', '1.2'), mod('desk', '1.0'))
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.2'})

    # ---- together

    def test_a_new_version_of_what_was_missing(self):
        """An answer that hangs on another mod is asked again when that one changes."""
        need = {'depends': [{'id': 'desk', 'version': '>=2'}]}
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'), on=['desk'])
        entry, files = mod('shelf', '1.1', need)
        self.library((dict(entry, about={}), files), mod('desk', '1.0'))
        self.held('it needs desk >=2')
        self.library((dict(entry, about={}), files), mod('desk', '2.0'))
        self.look()
        self.look()
        self.assertEqual(self.waiting().get('desk'), '2.0', self.log)
        self.next_start()
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)

    def test_two_that_need_each_others_new_version(self):
        pair = lambda v, more=None: (mod('shelf', v, {'depends': [{'id': 'desk', 'version': v}]}),
                                     mod('desk', v, dict({'depends': [{'id': 'shelf', 'version': v}]}, **(more or {}))))
        self.have(*pair('1.0'), mod('lamp', '1.0'), on=['shelf', 'desk'])
        self.library(*pair('1.1', {'saves_need': {'which': 'every'}}), mod('lamp', '1.1'))
        self.held('which saves need it', 'desk')
        self.assertEqual(self.waiting(), {'lamp': '1.1'}, self.log)
        self.assertEqual(self.rows['shelf'][1:3], ['0', '1'])
        self.library(*pair('1.2'), mod('lamp', '1.1'))
        self.look()
        self.assertEqual(self.waiting(), {'lamp': '1.1', 'shelf': '1.2', 'desk': '1.2'}, self.log)
        lines = [line.split() for line in (self.root / '.queue/journal.txt').read_text().splitlines()[1:]]
        group = {line[-1]: line[0] for line in lines}
        self.assertEqual(group['shelf'], group['desk'])
        self.assertNotEqual(group['shelf'], group['lamp'])
        self.next_start()
        self.assertEqual([self.here(i) for i in ('shelf', 'desk', 'lamp')], ['1.2', '1.2', '1.1'])

    def test_one_of_two_can_not_be_fetched(self):
        pair = lambda v: (mod('shelf', v, {'depends': [{'id': 'desk', 'version': v}]}), mod('desk', v))
        self.have(*pair('1.0'))
        self.library(*pair('1.1'))
        self.look(XCX_TEST_UNSERVED='mods/desk/mod.json')
        self.assertEqual((self.waiting(), [p for p in self.leftovers() if 'install' in p]), ({}, []), self.log)
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1', 'desk': '1.1'}, self.log)

    # ---- failures: one line, nothing left over, and tried again the next day

    def fails(self, *mods, says, **env):
        self.look(**env)
        self.assertEqual(sum(says in line for line in self.log), 1, self.log)
        self.assertEqual((self.here('shelf'), self.waiting(), [p for p in self.leftovers() if 'install' in p]), ('1.0', {}, []))
        self.look(days=0.5)
        self.assertEqual(self.fetched, [])
        self.look(days=0.5)
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)

    def test_offline(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.fails(says='the library could not be reached', XCX_TEST_SERVE=str(self.lib / 'nowhere'))

    def test_a_file_out_of_reach_or_not_the_listed_one(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
        self.library(mod('shelf', '1.1'), mod('desk', '1.1'))
        put(self.lib, {'mods/shelf/README.md': b'evil me 1.1'})
        self.look()
        self.assertEqual(self.waiting(), {'desk': '1.1'}, 'one that fails never holds up the others')
        self.assertIn('shelf 1.1 did not come, tried again another day: the download is not the file the library lists', '\n'.join(self.log))
        put(self.lib, {'mods/shelf/README.md': b'read me 1.1'})
        self.look(XCX_TEST_UNSERVED='mods/shelf/README.md')
        self.assertIn('shelf 1.1 did not come, tried again another day: offline', self.log)
        self.look()
        self.assertEqual(self.waiting(), {'desk': '1.1', 'shelf': '1.1'})

    def test_a_list_that_can_not_be_read(self):
        for text, says in (('{"format": 4, "mods": [', 'could not be read'), ('{"format": 99, "mods": []}', 'is for a newer XCX Recomp')):
            with self.subTest(says=says):
                self.clear()
                self.record.unlink(missing_ok=True)
                self.have(mod('shelf', '1.0'))
                for name in ('index-4.json', 'index.json'):
                    (self.lib / name).write_text(text)
                self.look()
                self.assertEqual(self.log, [f"the library's list {says}; tried again at the next daily look"])
                self.assertEqual(self.waiting(), {})

    def test_a_full_disk(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.fails(says="the disk doesn't have enough room", XCX_TEST_FREE='1000')

    def test_a_disk_the_archive_fits_but_not_what_is_in_it(self):
        self.have(mod('shelf', '1.0'))
        self.library(archive('shelf', '1.1', {'mod.json': b'{}', 'romfs/chr/a.bin': b'new'}))
        free = str((256 + 20) << 20)
        self.fails(says="the disk doesn't have enough room", XCX_TEST_FREE=free, XCX_TEST_UNPACKED=str(40 << 20))
        self.assertTrue(any(url.endswith('.zip') for url in self.fetched), self.fetched)

    def test_a_disk_that_fills_up(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.fails(says='library.ini could not be written', XCX_TEST_BREAK='full:library.ini')

    def test_a_folder_that_can_not_be_written(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        put(self.root, {'.install-~': b''})   # stands in for a folder that takes no new ones: this one can't be made
        self.look()
        self.assertEqual((self.log, self.fetched), (["the mods folder can't be written to; tried again at the next daily look"], []))
        (self.root / '.install-~').unlink()
        self.look()
        self.assertEqual(self.waiting(), {'shelf': '1.1'})

    def test_a_record_that_can_not_be_written(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.record.mkdir()
        self.look()
        self.assertEqual(self.fetched, [])
        self.assertIn('so the library is not looked at', self.log[0])

    def test_the_game_ends_at_any_file(self):
        for at in ('index-4.json', 'mods/shelf/mod.json', 'mods/shelf/README.md', 'mods/desk/mod.json'):
            with self.subTest(at=at):
                self.clear()
                self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
                self.library(mod('shelf', '1.1'), mod('desk', '1.1'))
                self.look(code=77, XCX_TEST_KILL=at)
                self.look(days=0)
                self.assertEqual(self.fetched, [], 'not again on the same day')
                self.look()
                self.assertEqual((self.waiting(), [p for p in self.leftovers() if 'install' in p]), ({'shelf': '1.1', 'desk': '1.1'}, []))
                self.next_start()
                self.assertEqual((self.here('shelf'), self.here('desk'), self.leftovers()), ('1.1', '1.1', []))

    def test_the_game_ends_at_any_change_to_the_disk(self):
        for n in range(1, 60):
            self.clear()
            self.have(mod('shelf', '1.0'))
            self.library(mod('shelf', '1.1'))
            self.now += DAY
            env = dict({k: v for k, v in os.environ.items() if not k.startswith('XCX_')}, XCX_MOD_DIR=str(self.root), XCX_TEST_SERVE=str(self.lib),
                       XCX_TEST_BREAK=f'kill:{n}')
            code = subprocess.run([str(self.look_exe), str(self.record), str(self.now)], env=env, capture_output=True, timeout=120).returncode
            self.assertEqual(self.here('shelf'), '1.0')
            self.next_start()
            self.assertIn(self.here('shelf'), ('1.0', '1.1'))
            self.look()
            self.next_start()
            self.assertEqual((self.here('shelf'), self.leftovers()), ('1.1', []), n)
            if not code:
                self.assertGreater(n, 5)
                return
        self.fail('never got to its end')

    # ---- the player comes in between

    def test_the_player_updates_the_same_mod(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.look(XCX_TEST_PLAYER='mods/shelf/README.md|install shelf')
        self.assertIn('taken 1', self.out)   # no "busy"
        self.assertEqual((self.here('shelf'), self.waiting(), self.leftovers()), ('1.1', {}, []), self.log)

    def test_the_player_installs_another(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'), mod('desk', '1.0'))
        self.look(XCX_TEST_PLAYER='mods/shelf/README.md|install desk')
        self.assertIn('taken 1', self.out)
        self.assertEqual((self.here('desk'), self.waiting()), ('1.0', {'shelf': '1.1'}), self.log)   # begun again afterwards

    def test_the_player_removes_the_mod(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
        self.library(mod('shelf', '1.1'), mod('desk', '1.1'))
        self.look(XCX_TEST_PLAYER='mods/shelf/README.md|remove shelf')
        self.assertFalse((self.root / 'shelf').exists())
        self.assertEqual((self.waiting(), [p for p in self.leftovers() if 'install' in p]), ({'desk': '1.1'}, []), self.log)

    def test_the_player_goes_back(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.install('shelf')
        self.library(mod('shelf', '1.2'))
        self.look(XCX_TEST_PLAYER='mods/shelf/README.md|back shelf')
        self.assertEqual((self.here('shelf'), self.waiting()), ('1.0', {}), self.log)
        self.assertTrue([line for line in self.log if 'the mod went back' in line], self.log)

    def test_the_player_stays_on_the_version_that_runs(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
        self.library(mod('shelf', '1.1'), mod('desk', '1.1'))
        self.look(XCX_TEST_PLAYER='mods/shelf/README.md|stay desk')
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)
        self.next_start()
        self.held('or was to stay on it', 'desk')

    def test_the_setting_goes_off(self):
        """At once: no request after it, and what is begun is dropped."""
        for at, asked in (('index-4.json', ['index-4.json']), ('mods/desk/mod.json', ['index-4.json', 'mods/desk/mod.json'])):
            with self.subTest(at=at):
                self.clear()
                self.have(mod('shelf', '1.0'), mod('desk', '1.0'))
                self.library(mod('shelf', '1.1'), mod('desk', '1.1'))
                self.look(XCX_TEST_PLAYER=f'{at}|setting off')
                self.assertEqual((self.fetched, self.waiting(), self.out[-1]), (asked, {}, 'only waited'))
                self.assertEqual([p for p in self.leftovers() if 'install' in p], [])
        self.clear()   # nor the older lists
        self.have(mod('shelf', '1.0'))
        (self.lib / 'index-4.json').write_text('{')
        self.look(XCX_TEST_PLAYER='index-4.json|setting off')
        self.assertEqual(self.fetched, ['index-4.json'])

    def test_the_player_turns_a_mod_on(self):
        for at in ('mods/shelf/README.md', 'put'):   # while it downloads, and in the moment it is put in its place
            with self.subTest(at=at):
                self.clear()
                self.have(mod('shelf', '1.0'), mod('desk', '1.0'), on=['shelf'])
                self.library(mod('shelf', '1.1', {'conflicts': ['desk']}), mod('desk', '1.0'))
                self.look(XCX_TEST_PLAYER=f'{at}|on desk')
                self.assertEqual((self.waiting(), self.leftovers()), ({}, []), self.log)
                self.assertIn("it doesn't go with desk" if at != 'put' else 'a mod was switched meanwhile', self.log[0])
                self.look()
                self.assertIn('0 wait for the next start, 1 left to the player', self.log[-1])

    def test_the_player_turns_off_what_it_needs(self):
        self.have(mod('shelf', '1.0'), mod('desk', '1.0'), on=['shelf', 'desk'])
        self.library(mod('shelf', '1.1', {'depends': ['desk']}), mod('desk', '1.0'))
        self.look(XCX_TEST_PLAYER='mods/shelf/README.md|off desk')
        self.assertEqual(self.waiting(), {}, self.log)

    # ---- what the menu shows

    def test_the_menu_hears_nothing_but_good_news(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.look(XCX_TEST_OFFLINE_FIRST='1')
        menu = [line for line in self.out if line.startswith('menu ')]
        self.assertIn('could not be reached', menu[0])
        self.assertEqual(menu[1], 'menu 0 ""')   # the list was read since

    def test_the_catalog_opened_afterwards_knows_what_waits(self):
        """For its look ahead at the data tables: opening it is what tells that look, so nothing has to before."""
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.look(XCX_TEST_CATALOG='1')
        self.assertIn('catalog 0 .queue/ready/shelf', self.out)

    def test_the_player_removes_a_mod_whose_update_waits(self):
        self.have(mod('shelf', '1.0'))
        self.library(mod('shelf', '1.1'))
        self.look()
        self.remove('shelf')
        self.next_start()
        self.assertEqual((self.here('shelf'), self.leftovers()), ('', []))


for name in dir(keep.Game):   # the library's own tests
    if name.startswith('test_') and name not in AutoUpdate.__dict__:
        setattr(AutoUpdate, name, None)


class Unreliable(http.server.BaseHTTPRequestHandler):
    """/<what>/<file>: ok, cut (half of it, then the connection is gone), wrong (as long, but other bytes), stall (half, then nothing), reset (no
    answer), or a status."""
    root, over = None, None

    def log_message(self, *args):
        pass

    def do_GET(self):
        what, name = self.path.strip('/').split('/')
        self.close_connection = True
        if what == 'reset':
            return
        if what.isdigit():
            return self.send_error(int(what))
        data = (self.root / name).read_bytes()
        self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(bytes(b ^ 1 for b in data) if what == 'wrong' else data if what == 'ok' else data[:len(data) // 2])
        self.wfile.flush()
        if what == 'stall':
            (self.root / 'stalled').touch()
            self.over.wait(60)


@unittest.skipIf(os.name == 'nt', 'Windows downloads without curl')
@unittest.skipUnless(keep.base.clang() and shutil.which('curl') and shutil.which('openssl'), 'needs clang, curl and openssl')
class OverTheNetwork(AutoUpdate):
    """With the game's own transfer (runtime/mod_fetch.c) from a server on this machine, whose certificate only this game is told of. On
    Windows a program can't be told of one."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        tmp, rt = Path(cls.build.name), ROOT / 'runtime'
        text = (ROOT / 'tests/mod_library_scan.c').read_text(encoding='utf-8')
        for name in ('mod_fetch', 'mod_fetch_ex'):   # its stand-ins step aside
            assert f'const char *{name}(const char *url' in text
            text = text.replace(f'const char *{name}(const char *url', f'const char *scan_{name}(const char *url')
        (tmp / 'scan_net.c').write_text(text, encoding='utf-8')
        cc = [keep.base.clang(), '-O1', '-std=gnu11', '-w', f'-I{rt}', f'-I{rt / "platform"}', f'-I{ROOT / "tests"}', '-DFILE_PATCH_NO_SERVE',
              '-D__builtin_cpu_supports(feature)=0']
        subprocess.run([*cc, '-Dmain=scan_main', '-Dromfs_mods_next_waits=test_next_waits', '-c', str(tmp / 'scan_net.c'), '-o', str(tmp / 'scan_net.o')], check=True)
        cls.look_exe = tmp / 'net_check'
        subprocess.run([*cc, str(tmp / 'scan_net.o'), str(tmp / 'check.o'), str(tmp / 'ids.c'), *(str(rt / f) for f in cls.PARTS), str(rt / 'mod_fetch.c'),
                        '-lpthread', '-lm', '-ldl', '-o', str(cls.look_exe)], check=True)
        cls.cert, key = tmp / 'cert.pem', tmp / 'key.pem'
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj', '/CN=127.0.0.1', '-addext',
                        'subjectAltName=IP:127.0.0.1', '-keyout', str(key), '-out', str(cls.cert)], check=True, capture_output=True)
        cls.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Unreliable)
        cls.server.daemon_threads = True
        cls.server.handle_error = lambda *args: None   # one that hangs up is what this is about
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cls.cert, key)
        cls.server.socket = context.wrap_socket(cls.server.socket, server_side=True)
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()
        cls.address = f'https://127.0.0.1:{cls.server.server_address[1]}'

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        super().tearDownClass()

    def setUp(self):
        super().setUp()
        self.web = self.lib.parent / 'web'
        self.web.mkdir()
        Unreliable.root, Unreliable.over = self.web, threading.Event()
        self.addCleanup(Unreliable.over.set)

    def serve(self, list_='ok', **how):
        """The library has 1.1 of each of these, and its server does that with the file."""
        entries = []
        for id_, what in how.items():
            entry, files = archive(id_, '1.1', {'mod.json': json.dumps({'id': id_, 'version': '1.1', 'logic': {}, 'pad': 'x' * 5000}).encode()})
            (self.web / f'{id_}.zip').write_bytes(*files.values())
            entries.append(dict(entry, url=f'{self.address}/{what}/{id_}.zip'))
        (self.web / 'index-4.json').write_text(json.dumps({'format': 4, 'mods': entries}), encoding='utf-8')
        none = self.web / 'none.json'
        none.write_text('{"format": 4, "mods": []}', encoding='utf-8')
        self.net = dict(XCX_MOD_INDEX=f'{self.address}/{list_}/index-4.json', XCX_MOD_INDEX3=str(none), CURL_CA_BUNDLE=str(self.cert))

    def nothing_came(self, *ids):
        self.assertEqual((self.waiting(), [p for p in self.leftovers() if 'install' in p]), ({}, []), self.log)
        for id_ in ids:
            self.assertEqual(self.here(id_), '1.0')

    def test_each_failure_and_the_next_day(self):
        broken = {'cut': 'the download failed', 'reset': 'the download failed', '404': 'the file is no longer at its link', '500': 'the server refused the download',
                  'wrong': 'the download is not the file the library lists'}
        ids = {f'mod-{what}': what for what in broken}
        self.have(mod('fine', '1.0'), *(mod(id_, '1.0') for id_ in ids))
        self.serve(fine='ok', **ids)
        self.look(**self.net)
        self.assertEqual(self.waiting(), {'fine': '1.1'}, self.log)
        for id_, what in ids.items():
            self.assertTrue([line for line in self.log if line.startswith(f'{id_} 1.1 did not come, tried again another day: {broken[what]}')], (id_, self.log))
            self.assertEqual(self.here(id_), '1.0')
        self.assertEqual([p for p in self.leftovers() if 'install' in p], [])
        self.serve(fine='ok', **dict.fromkeys(ids, 'ok'))
        self.look(**self.net)
        self.assertEqual(self.waiting(), dict.fromkeys(['fine', *ids], '1.1'), self.log)
        self.next_start()
        self.assertEqual([self.here(id_) for id_ in ids], ['1.1'] * len(ids))

    def test_no_connection(self):
        self.have(mod('shelf', '1.0'))
        for list_ in ('closed', '500', 'cut', 'reset'):
            with self.subTest(list_=list_):
                self.serve(list_, shelf='ok')
                if list_ == 'closed':
                    with socket.socket() as s:   # a port nothing listens on
                        s.bind(('127.0.0.1', 0))
                        self.net['XCX_MOD_INDEX'] = f'https://127.0.0.1:{s.getsockname()[1]}/ok/index-4.json'
                self.look(**self.net)
                self.assertEqual(len([line for line in self.log if line.endswith('tried again at the next daily look')]), 1, self.log)
                self.nothing_came('shelf')
        self.serve(shelf='ok')
        self.look(**self.net)
        self.assertEqual(self.waiting(), {'shelf': '1.1'}, self.log)

    def test_the_game_ends_while_a_file_comes(self):
        self.have(mod('shelf', '1.0'))
        self.serve(shelf='stall')
        self.now += DAY
        env = dict({k: v for k, v in os.environ.items() if not k.startswith('XCX_')}, XCX_MOD_DIR=str(self.root),
                   XCX_TEST_SERVE='', **self.net)
        with subprocess.Popen([str(self.look_exe), str(self.record), str(self.now)], env=env, stdout=subprocess.DEVNULL) as game:
            half, end = (self.web / 'shelf.zip').stat().st_size // 2, time.monotonic() + 30
            while not (self.web / 'stalled').exists() and time.monotonic() < end:
                time.sleep(0.05)
            while not any(p.is_file() and p.stat().st_size >= half for p in self.root.glob('.install-*')) and time.monotonic() < end:
                time.sleep(0.05)
            part = [p.name for p in self.root.glob('.install-*')]
            game.kill()
        self.assertTrue(part, 'it was in the middle')
        Unreliable.over.set()
        self.assertEqual(self.here('shelf'), '1.0')
        self.next_start()
        self.assertEqual(self.here('shelf'), '1.0')
        self.serve(shelf='ok')
        self.look(**self.net)
        self.assertEqual((self.waiting(), [p for p in self.leftovers() if 'install' in p]), ({'shelf': '1.1'}, []), self.log)

    def test_a_stalled_file_ends_with_the_setting(self):
        """The player turns "Check for updates" off while nothing comes any more: the look lets go at once."""
        self.have(mod('desk', '1.0'))
        self.serve(desk='stall')
        begun = time.monotonic()
        self.look(XCX_TEST_OFF_WHEN=str(self.web / 'stalled'), **self.net)
        self.assertTrue((self.web / 'stalled').exists())
        self.assertLess(time.monotonic() - begun, 20)
        self.nothing_came('desk')


for name in dir(AutoUpdate):
    if name.startswith('test_') and name not in OverTheNetwork.__dict__:
        setattr(OverTheNetwork, name, None)


if __name__ == '__main__':
    unittest.main()
