"""Tests of mod archives: the layout planner (installer/mod_layout.py), the game-file check (installer/game_paths.py),
manual library entries, and RAR through xcx-unpack (installer/unpack.c, built by tools/build_unpack.py from
deps/libarchive; its test archives come from libarchive's own test suite).

    python tests/mods_archive_test.py         (the RAR tests need clang: XCX_CLANG, else clang on PATH or MSYS2's)
"""
import binascii
import hashlib
import io
import json
import os
import shutil
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
from installer import archive, mod_layout, mods  # noqa: E402
from installer.archive import Member  # noqa: E402
from installer.game_paths import GamePaths, arh_hashes, xxh64  # noqa: E402

FIXTURES = ROOT / 'deps' / 'libarchive' / 'pristine' / 'libarchive' / 'test'


def clang():
    found = (shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang')
             or ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None))
    return found if found and Path(found).is_file() else None


def members(*names):
    return [Member(n.rstrip('/'), 'dir' if n.endswith('/') else 'file', 1, True) for n in names]


def game(*paths):
    """A GamePaths that knows paths as sts.arh hashes, as an install's would."""
    return GamePaths(hashes={xxh64(('/' + p).encode()) for p in paths})


def fixture(name, out):
    """A libarchive test archive (uuencoded in its test suite), decoded to out/name."""
    data = bytearray()
    for line in (FIXTURES / (name + '.uu')).read_text().splitlines()[1:]:
        if line in ('end', '`', ''):
            break
        data += binascii.a2b_uu(line)
    path = Path(out) / name
    path.write_bytes(data)
    return path


class HashTest(unittest.TestCase):
    def test_xxh64(self):
        # reference values of XXH64 with seed 0
        self.assertEqual(xxh64(b''), 0xEF46DB3751D8E999)
        self.assertEqual(xxh64(b'a'), 0xD24EC4F1A98C6E5B)
        self.assertEqual(xxh64(b'abc'), 0x44BC2CF5AD770999)
        self.assertEqual(xxh64(b'Nobody inspects the spammish repetition'), 0xFBCEA83C8A378BF1)

    def test_arh_and_install(self):
        rows = [xxh64(b'/bdat/common.bdat'), xxh64(b'/chr/np/a.wimdo')]
        arh = struct.pack('<4sIII', b'arh1', len(rows), 16, 0) + b''.join(struct.pack('<QII', h, 1, 1) for h in rows)
        self.assertEqual(arh_hashes(arh), set(rows))
        with tempfile.TemporaryDirectory() as d:
            romfs = Path(d) / 'romfs'
            romfs.mkdir()
            (romfs / 'romfs.bin').write_bytes(b'\0' * 7 + arh)
            (romfs / 'index.json').write_text(json.dumps({'files': [
                {'path': 'sts.arh', 'offset': 7, 'size': len(arh)}, {'path': 'movie/a.webm', 'offset': 0, 'size': 1}]}))
            g = GamePaths.of_install(d)
            self.assertIn('bdat/common.bdat', g)
            self.assertIn('BDAT\\Common.bdat', g)
            self.assertIn('movie/a.webm', g)
            self.assertNotIn('bdat/other.bdat', g)
            self.assertFalse(GamePaths.of_install(Path(d) / 'missing'))


class PlanTest(unittest.TestCase):
    G = game('bdat/common.bdat', 'bdat/us/common_ms.bdat', 'chr/np/a.wimdo')

    def test_romfs_layouts_as_before(self):
        p = mod_layout.plan(members('romfs/chr/np/a.wimdo', 'exefs/main.npdm', 'readme.txt'), self.G)
        self.assertEqual((p.how, p.files), ('romfs', {'romfs/chr/np/a.wimdo': 'chr/np/a.wimdo'}))
        self.assertEqual(sorted(w for _, w in p.left_out), ['doc', 'exefs'])
        self.assertFalse(mod_layout.needs_confirm(p))
        p = mod_layout.plan(members('My Mod/romfs/mod/bdat/common.bdat'), self.G)
        self.assertEqual((p.how, list(p.files.values())), ('loader', ['bdat/common.bdat']))

    def test_a_large_archive_is_planned_in_one_pass(self):
        # 4000 files in 800 folders without a romfs folder: every folder is a candidate top, and reading all files
        # for each of them took about 14 s; one pass over the files and their folders takes milliseconds
        import time
        files = [f'My Mod v2/chr/pc/pc{i:04d}/tex{j}.wismt' for i in range(800) for j in range(5)]
        g = game(*(f.split('/', 1)[1] for f in files[::3]))
        start = time.perf_counter()
        p = mod_layout.plan(members(*files), g)
        q = mod_layout.plan(members(*files), None)
        self.assertLess(time.perf_counter() - start, 1.0)
        self.assertEqual((p.how, p.top, p.matched, len(p.files)), ('matched', 'My Mod v2', 1334, 4000))
        self.assertEqual((q.how, q.top, len(q.files)), ('guessed', 'My Mod v2', 4000))

    def test_folder_named_after_the_mod(self):
        # the Nexus Mods "Tweaks mod" layout: no romfs folder, the game's folders inside one named after the mod
        names = ('tweaks mod/', 'tweaks mod/bdat/', 'tweaks mod/bdat/common.bdat', 'tweaks mod/bdat/us/common_ms.bdat')
        p = mod_layout.plan(members(*names), self.G)
        self.assertEqual((p.how, p.top, p.matched), ('matched', 'tweaks mod', 2))
        self.assertEqual(sorted(p.files.values()), ['bdat/common.bdat', 'bdat/us/common_ms.bdat'])
        self.assertTrue(p.sure and mod_layout.needs_confirm(p))
        p = mod_layout.plan(members(*names), None)   # game files unknown: a guess from the folder names
        self.assertEqual((p.how, p.top), ('guessed', 'tweaks mod'))
        self.assertFalse(p.sure)

    def test_mod_root_files(self):
        # what the game reads from mods/<id>/ beside romfs/ (mod.json, cheats/, minimap/, mapscreen/, collectopedia/)
        # comes from beside the archive's romfs folder, in any case, and is installed in the game's spelling; the same
        # names elsewhere stay left out
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        p = mod_layout.plan(members('My Mod/romfs/bdat/common.bdat', 'My Mod/Mod.JSON', 'My Mod/Cheats/EC4E.txt',
                                    'My Mod/Minimap/6_34.dds', 'My Mod/MapScreen/44_7.dds',
                                    'My Mod/Collectopedia/items/melon.dds',
                                    'My Mod/readme.txt', 'other/mod.json'), self.G)
        self.assertEqual((p.how, p.root, p.files),
                         ('romfs', 'My Mod', {'My Mod/romfs/bdat/common.bdat': 'bdat/common.bdat'}))
        self.assertEqual(p.root_files, {'My Mod/Mod.JSON': 'mod.json', 'My Mod/Cheats/EC4E.txt': 'cheats/EC4E.txt',
                                        'My Mod/Minimap/6_34.dds': 'minimap/6_34.dds',
                                        'My Mod/MapScreen/44_7.dds': 'mapscreen/44_7.dds',
                                        'My Mod/Collectopedia/items/melon.dds': 'collectopedia/items/melon.dds'})
        self.assertEqual(sorted(p.left_out), [('My Mod/readme.txt', 'doc'), ('other/mod.json', 'doc')])
        self.assertFalse(mod_layout.needs_confirm(p))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('cheats/EC4E.txt, collectopedia/items/melon.dds, mapscreen/44_7.dds, minimap/6_34.dds, '
                            'mod.json' in line for line in lines), lines)
        # the Switch layout, and romfs at the archive's top
        p = mod_layout.plan(members('atmosphere/contents/0100453019AA8000/romfs/bdat/common.bdat',
                                    'atmosphere/contents/0100453019AA8000/mod.json'), self.G)
        self.assertEqual(p.root_files, {'atmosphere/contents/0100453019AA8000/mod.json': 'mod.json'})
        p = mod_layout.plan(members('romfs/mod/bdat/common.bdat', 'mod.json', 'romfs/mod.json'), self.G)
        self.assertEqual((p.how, p.root_files), ('loader', {'mod.json': 'mod.json'}))
        self.assertEqual(p.files['romfs/mod.json'], 'mod.json')   # inside romfs it is a game file, as before
        # one folder in two spellings is one folder, as on Windows
        p = mod_layout.plan(members('My Mod/romfs/bdat/common.bdat', 'my mod/RomFS/chr/np/a.wimdo', 'MY MOD/mod.json'),
                            self.G)
        self.assertEqual((p.root, p.root_files), ('My Mod', {'MY MOD/mod.json': 'mod.json'}))
        # two romfs folders (two versions in one archive): no folder is the mod's, so nothing is taken from beside them
        p = mod_layout.plan(members('a/romfs/bdat/common.bdat', 'b/romfs/chr/np/a.wimdo', 'a/mod.json'), self.G)
        self.assertEqual((p.root, p.root_files, p.left_out), (None, {}, [('a/mod.json', 'doc')]))

    def test_mod_root_files_without_romfs(self):
        # no romfs folder: they sit in the folder read as the top of the game's folders, matched or guessed
        names = ('tweaks mod/bdat/common.bdat', 'tweaks mod/mod.json', 'tweaks mod/cheats/EC4E.txt')
        for g, how in ((self.G, 'matched'), (None, 'guessed')):
            p = mod_layout.plan(members(*names), g)
            self.assertEqual((p.how, p.top, p.files), (how, 'tweaks mod', {names[0]: 'bdat/common.bdat'}))
            self.assertEqual(p.root_files, {names[1]: 'mod.json', names[2]: 'cheats/EC4E.txt'})
            self.assertEqual((p.added, p.left_out), ([], []))
        # an archive of only such files is a mod with its mod.json, without questions; without one it holds nothing
        for g in (self.G, None):
            p = mod_layout.plan(members('read me.txt', 'm/mod.json', 'm/cheats/EC4E.txt'), g)
            self.assertEqual((p.how, p.files, p.left_out), ('data', {}, [('read me.txt', 'doc')]))
            self.assertEqual(p.root_files, {'m/mod.json': 'mod.json', 'm/cheats/EC4E.txt': 'cheats/EC4E.txt'})
            self.assertFalse(mod_layout.needs_confirm(p))
            self.assertEqual(mod_layout.describe(p, lambda i, **k: i)[0], 'layout.data')
        p = mod_layout.plan(members('m/mod.json', 'm/Collections/mira-skies.json'), None)   # a mod of collections alone
        self.assertEqual((p.how, p.files, p.root_files['m/Collections/mira-skies.json']), ('data', {}, 'collections/mira-skies.json'))
        with self.assertRaises(mod_layout.LayoutError) as e:
            mod_layout.plan(members('README.md', 'cheats/EC4E.txt'), self.G)
        self.assertEqual(e.exception.id, 'mods.zip_no_romfs')
        with self.assertRaises(mod_layout.LayoutError) as e:
            mod_layout.plan(members('romfs/bdat/common.bdat', 'cheats/a.txt', 'Cheats/A.txt'), self.G)
        self.assertEqual(e.exception.id, 'mods.zip_duplicate')

    def assert_lua(self, script, names, *args):
        with self.assertRaises(mod_layout.LayoutError) as e:
            mod_layout.plan(members(*names), *args)
        self.assertEqual((e.exception.id, e.exception.params), ('mods.zip_script', {'name': script}))

    def test_a_lua_mod_is_refused(self):
        # a script is no game file: unpacked under romfs/ it would never run
        sd = 'm/atmosphere/contents/0100453019AA8000/romfs/bdat/common.bdat'
        cases = [(('main.lua', 'mod.ini'), 'main.lua'),
                 (('hello/', 'hello/mod.ini', 'hello/main.lua', 'readme.txt'), 'hello/main.lua'),
                 (('Hello/Mod.JSON', 'hello/Run.LUA'), 'hello/Run.LUA'),
                 (('pack/a/mod.json', 'pack/a/main.lua', 'pack/docs/guide.txt'), 'pack/a/main.lua'),   # not at the top
                 (('m/mod.json', 'm/main.lua', 'm/bdat/common.bdat'), 'm/main.lua'),   # with game files, no romfs
                 (('m/mod.json', 'm/main.lua', 'm/files/bdat/common.bdat'), 'm/main.lua'),
                 (('m/mod.json', 'm/main.lua', 'm/romfs/bdat/common.bdat'), 'm/main.lua'),
                 (('m/build.lua', 'm/main.lua', 'm/mod.json'), 'm/main.lua'),   # the message names main.lua first
                 (('bdat/common.bdat', 'extra/mod.ini', 'extra/main.lua'), 'extra/main.lua'),   # would go under romfs/
                 (('m/mod.json', 'm/main.lua', sd), 'm/main.lua'),   # above the folder that holds romfs
                 (('mod.ini', 'main.lua', 'romfs/mod/bdat/common.bdat'), 'main.lua'),
                 (('m/mod.json', 'm/main.wasm'), 'm/main.wasm'),   # a WebAssembly script runs from there too
                 (('m/mod.json', 'm/main.wasm', 'm/romfs/bdat/common.bdat'), 'm/main.wasm'),
                 (('m/mod.json', 'm/Count.WASM', 'm/bdat/common.bdat'), 'm/Count.WASM'),
                 (('m/a.wasm', 'm/build.lua', 'm/main.wasm', 'm/mod.json'), 'm/main.wasm')]
        for names, script in cases:
            for g in (self.G, None):
                with self.subTest(names=names, known=bool(g)):
                    self.assert_lua(script, names, g)

    def test_many_mods_in_one_archive_are_looked_at_in_one_pass(self):
        import time
        names = members(*(f'm{i}/{n}' for i in range(8000) for n in ('mod.json', 'a.lua')))
        start = time.perf_counter()
        with self.assertRaises(mod_layout.LayoutError):
            mod_layout.plan(names, None, None, lambda card: card == 'm7999/mod.json')
        self.assertLess(time.perf_counter() - start, 1.0)

    def test_what_is_no_lua_mod_is_still_read(self):
        cases = [('m/mod.json', 'm/romfs/bdat/common.bdat'),                      # data beside game files
                 ('m/mod.ini', 'm/bdat/common.bdat'),                             # another tool's mod.ini
                 ('m/mod.ini', 'm/tool.lua', 'm/bdat/common.bdat'),               # its script is always main.lua
                 ('m/mod.ini', 'm/main.wasm', 'm/bdat/common.bdat'),
                 ('m/romfs/bdat/common.bdat', 'm/tools/build.lua', 'm/mod.json'),   # a tool the author left in
                 ('m/romfs/mod.json', 'm/romfs/x.lua', 'm/romfs/bdat/common.bdat'),   # inside the game's files
                 ('m/romfs/bdat/common.bdat', 'extra/mod.ini', 'extra/main.lua'),   # beside the mod: left out
                 ('m/bdat/common.bdat', 'extra/mod.ini', 'extra/main.lua')]
        for names in cases:
            for g in (self.G, None):
                with self.subTest(names=names, known=bool(g)):
                    p = mod_layout.plan(members(*names), g)
                    self.assertIn('bdat/common.bdat', p.files.values())
                    self.assertFalse(any(f.endswith('main.lua') for f in p.files.values()))
        # two versions beside a Lua mod: the player still picks one, and a version that is a Lua mod is refused then
        names = ('a/bdat/common.bdat', 'b/bdat/common.bdat', 'b/mod.ini', 'b/main.lua', 'x/mod.ini', 'x/main.lua')
        for g in (self.G, None):
            with self.assertRaises(mod_layout.LayoutError) as e:
                mod_layout.plan(members(*names), g)
            self.assertEqual(e.exception.params['tops'], ['a', 'b'])
            self.assertEqual(list(mod_layout.plan(members(*names), g, 'a').files), ['a/bdat/common.bdat'])
            self.assert_lua('b/main.lua', names, g, 'b')

    def test_a_lua_archive_leaves_the_mods_folder_alone(self):
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        hello = ROOT / 'examples' / 'mods' / 'hello'
        ini = {'hello/mod.ini': (hello / 'mod.ini').read_bytes(), 'hello/main.lua': (hello / 'main.lua').read_bytes()}
        card = {'hello/mod.json': b'{"version": "1.0.0", "script": "main.lua"}', 'hello/main.lua': b'',
                'hello/romfs/bdat/common.bdat': b'x'}
        wasm = {'hello/mod.json': b'{"version": "1.0.0", "script": "main.wasm"}', 'hello/main.wasm': b'\0asm\1\0\0\0'}
        for files, script in ((ini, 'main.lua'), (card, 'main.lua'), (wasm, 'main.wasm'),
                              ({**wasm, 'hello/romfs/bdat/common.bdat': b'x'}, 'main.wasm'),
                              ({**wasm, 'hello/mod.json': b'{"draw": "main.wasm"}'}, 'main.wasm'),   # one that only draws
                              ({**wasm, 'hello/mod.json': b'{"menu": {"list": "intel", "label": "x", "screen": "main.wasm"}}'}, 'main.wasm'),   # one with a page
                              ({**wasm, 'hello/mod.json': b'{"draw": "main.wasm"' + b' ' * 70000 + b'}'}, 'main.wasm')):
            with tempfile.TemporaryDirectory() as d:
                path = Path(d) / 'hello.zip'
                with zipfile.ZipFile(path, 'w') as z:
                    for name, data in files.items():
                        z.writestr(name, data)
                for add in (mods.preview, mods.add_archive):
                    with self.assertRaises(mods.ModError) as e:
                        add(d, path)
                    self.assertEqual(e.exception.id, 'mods.zip_script')
                self.assertEqual(list((Path(d) / 'mods').iterdir()), [])
                self.assertIn('hello/' + script, en[e.exception.id].format(**e.exception.params))

    def test_a_copy_added_as_game_files_is_removed_first(self):
        # what an older Setup made of a Lua mod's archive: after Remove, the mod unpacked by hand switches as a Lua mod
        with tempfile.TemporaryDirectory() as d:
            root = Path(d) / 'mods'
            (root / 'hello' / 'romfs').mkdir(parents=True)
            (root / 'hello' / 'romfs' / 'main.lua').write_bytes(b'')
            mods.save_record(root, {'hello': {'kind': 'romfs', 'version': '', 'name': 'hello', 'source': 'zip'}})
            mods.remove(d, 'hello')
            shutil.copytree(ROOT / 'examples' / 'mods' / 'hello', root / 'hello')
            mods.set_enabled(d, 'hello', True)
            self.assertEqual((mods.read_list(root / 'enabled.txt'), mods.read_list(root / 'romfs-enabled.txt')),
                             (['hello'], []))

    def test_a_card_without_a_script_is_no_lua_mod(self):
        # a .lua file beside a mod.json that names none, or one the game would not read, is left out as before
        for data in (b'{"id": "m", "requires": []}', b'{"script": "main.lua"}' + b' ' * 65536):
            with self.subTest(size=len(data)), tempfile.TemporaryDirectory() as d:
                path = Path(d) / 'm.zip'
                with zipfile.ZipFile(path, 'w') as z:
                    z.writestr('m/mod.json', data)
                    z.writestr('m/build.lua', b'')
                    z.writestr('m/romfs/bdat/common.bdat', b'x')
                mid = mods.add_archive(d, path)
                got = {p.relative_to(Path(d) / 'mods' / mid).as_posix() for p in (Path(d) / 'mods' / mid).rglob('*')
                       if p.is_file()}
                self.assertEqual(got, {'mod.json', 'romfs/bdat/common.bdat', 'library.ini'})

    def test_loose_and_added_files(self):
        p = mod_layout.plan(members('bdat/common.bdat', 'README.md'), self.G)
        self.assertEqual((p.how, p.top, p.left_out, p.root_files), ('matched', '', [], {'README.md': 'README.md'}))
        p = mod_layout.plan(members('bdat/common.bdat', 'README.txt'), self.G)   # not the page's file
        self.assertEqual((p.how, p.top, p.left_out), ('matched', '', [('README.txt', 'doc')]))
        p = mod_layout.plan(members('m/chr/np/a.wimdo', 'm/chr/np/new.wimdo', 'm/preview.png'), self.G)
        self.assertEqual((p.top, p.added, p.left_out), ('m', ['chr/np/new.wimdo'], [('m/preview.png', 'doc')]))

    def test_json_tables(self):
        # an option that ships changed tables as bdat-toolset JSON: kept with its own names under the archive's
        # layout, named as tables rather than as files the game lacks
        p = mod_layout.plan(members('probe tweak/bdat/common/SYS_Probe.json', 'probe tweak/bdat/common.bdat'),
                            self.G)
        self.assertEqual(p.files, {'probe tweak/bdat/common/SYS_Probe.json': 'bdat/common/SYS_Probe.json',
                                   'probe tweak/bdat/common.bdat': 'bdat/common.bdat'})
        self.assertEqual((p.tables, p.new_files), (['bdat/common/SYS_Probe.json'], []))
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('bdat-toolset' in line for line in lines))
        self.assertTrue(mod_layout.needs_confirm(p))

    def test_file_patches(self):
        # patches (<path>.xpatch) are named as file patches rather than as files the game lacks, as JSON tables are;
        # a patch of a data table is not one (the game merges tables instead)
        g = game('bdat/common.bdat', 'script/jp/tev025301.sb', 'gimmick/world_info.bin')
        p = mod_layout.plan(members('fix/romfs/script/jp/tev025301.sb.xpatch',
                                    'fix/romfs/gimmick/world_info.bin.XPATCH', 'fix/romfs/script/jp/nothere.sb.xpatch',
                                    'fix/romfs/bdat/common.bdat.xpatch'), g)
        # (a patch of a file the archive lacks is never used: it is named with the files the game lacks)
        self.assertEqual(p.file_patches, ['gimmick/world_info.bin.XPATCH', 'script/jp/tev025301.sb.xpatch'])
        self.assertEqual(p.new_files, ['bdat/common.bdat.xpatch', 'script/jp/nothere.sb.xpatch'])
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('2 of these are file patches' in line for line in lines))
        self.assertTrue(any(line.startswith('Not files of the game') and 'nothere.sb.xpatch' in line for line in lines))
        self.assertTrue(mod_layout.needs_confirm(p))
        # without a romfs folder the patches alone place the mod, under the folder above the game's own
        p = mod_layout.plan(members('MyMod/script/jp/tev025301.sb.xpatch', 'MyMod/readme.txt'), g)
        self.assertEqual((p.how, p.top, p.matched), ('matched', 'MyMod', 1))
        self.assertEqual(p.file_patches, ['script/jp/tev025301.sb.xpatch'])
        # a patch of a file the game doesn't have is no evidence: such an archive is only guessed, for the player to
        # confirm
        p = mod_layout.plan(members('MyMod/script/jp/nothere.sb.xpatch'), g)
        self.assertEqual((p.how, p.matched), ('guessed', 0))
        self.assertTrue(mod_layout.needs_confirm(p))
        # nor is a patch of a loose file of the RomFS (the movies): the game patches only files of its archive
        loose = GamePaths(loose=['movie/op.usm'], hashes=g.hashes)
        p = mod_layout.plan(members('MyMod/movie/op.usm.xpatch'), loose)
        self.assertEqual((p.how, p.matched), ('guessed', 0))
        self.assertTrue(mod_layout.in_game('movie/op.usm', loose))
        # in a romfs folder it is listed with the files the game lacks, not counted as a patch the game puts on
        p = mod_layout.plan(members('MyMod/romfs/movie/op.usm.xpatch', 'MyMod/romfs/script/jp/tev025301.sb.xpatch'), loose)
        self.assertEqual((p.file_patches, p.new_files), (['script/jp/tev025301.sb.xpatch'], ['movie/op.usm.xpatch']))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('1 of these are file patches' in line for line in lines))
        self.assertTrue(any(line.startswith('Not files of the game') and 'op.usm.xpatch' in line for line in lines))

    def test_map_pieces(self):
        # a map mod as pieces: pieces.txt and its chunks under map/ma9990.pieces/, named as map pieces rather than as
        # files the game lacks; the folder in any case; files deeper in the folder or in another .pieces folder are
        # not pieces
        g = game('bdat/common.bdat', 'map/ma9990.wismhd')
        p = mod_layout.plan(members('island/romfs/map/ma9990.pieces/pieces.txt',
                                    'island/romfs/Map/MA9990.pieces/terrain-1-52.xbc1',
                                    'island/romfs/map/ma9990.pieces/old/x.bin',
                                    'island/romfs/map/ma0101.pieces/pieces.txt'), g)
        self.assertEqual(p.map_pieces, ['Map/MA9990.pieces/terrain-1-52.xbc1', 'map/ma9990.pieces/pieces.txt'])
        self.assertEqual(p.new_files, ['map/ma0101.pieces/pieces.txt', 'map/ma9990.pieces/old/x.bin'])
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('2 of these are map pieces' in line for line in lines))
        self.assertTrue(mod_layout.needs_confirm(p))
        # without a romfs folder the pieces alone place the mod, as tables do
        p = mod_layout.plan(members('island/map/ma9990.pieces/pieces.txt', 'island/map/ma9990.pieces/a.xbc1'), g)
        self.assertEqual((p.how, p.top, p.matched, p.new_files), ('matched', 'island', 2, []))
        # with a game that has no map header they are no evidence: an archive of only pieces is refused
        with self.assertRaises(mod_layout.LayoutError) as e:
            mod_layout.plan(members('island/map/ma9990.pieces/pieces.txt'), game('bdat/common.bdat'))
        self.assertEqual(e.exception.id, 'mods.zip_no_romfs')

    def test_a_placement_patch_beside_records(self):
        # a patch of a placement file the same package has records for is never used (the game combines that file from
        # whole copies and records): named with the files the game lacks, not as a file patch; one of another
        # placement file stays a file patch
        g = game('gimmick/1501/arrangement_itempopdata.gimk', 'gimmick/1501/arrangement_npcpopdata.gimk')
        p = mod_layout.plan(members('pack/romfs/gimmick/1501/arrangement_itempopdata/points.json',
                                    'pack/romfs/gimmick/1501/arrangement_itempopdata.gimk.xpatch',
                                    'pack/romfs/gimmick/1501/arrangement_npcpopdata.gimk.xpatch'), g)
        self.assertEqual(p.file_patches, ['gimmick/1501/arrangement_npcpopdata.gimk.xpatch'])
        self.assertEqual(p.new_files, ['gimmick/1501/arrangement_itempopdata.gimk.xpatch'])
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('1 of these are file patches' in line for line in lines), lines)
        self.assertTrue(any(line.startswith('Not files of the game') and 'itempopdata.gimk.xpatch' in line
                            for line in lines), lines)

    def test_placement_records(self):
        # a region mod's records as JSON (gimmick/<zone>/arrangement_<x>/<any>.json): placed by the placement file they
        # belong to, named as placement records rather than as files the game lacks; records of a file the game does
        # not have, or a JSON file one folder deeper, are no evidence
        g = game('bdat/common.bdat', 'gimmick/1501/arrangement_itempopdata.gimk')
        p = mod_layout.plan(members('frontier pack/gimmick/1501/arrangement_itempopdata/points.json',
                                    'frontier pack/gimmick/1501/arrangement_nosuch/points.json'), g)
        self.assertEqual((p.how, p.top, p.matched), ('matched', 'frontier pack', 1))
        self.assertEqual(p.placements, ['gimmick/1501/arrangement_itempopdata/points.json',
                                        'gimmick/1501/arrangement_nosuch/points.json'])
        self.assertEqual(p.new_files, [])
        self.assertFalse(mod_layout.in_game('gimmick/1501/arrangement_itempopdata/x/points.json', g))
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('2 of these are placement records' in line for line in lines))
        self.assertTrue(mod_layout.needs_confirm(p))
        # without the game's files known, gimmick/ is a folder the game is known to have
        p = mod_layout.plan(members('pack/gimmick/1501/arrangement_itempopdata/points.json'), None)
        self.assertEqual((p.how, p.top), ('guessed', 'pack'))

    def test_region_paint(self):
        # a region mod's paint files under zone/zone0001/, named as paint files rather than as files the game lacks;
        # the folder in any case; a file deeper in the folder or not JSON is not one
        g = game('bdat/common.bdat', 'zone/zone0001.atr')
        p = mod_layout.plan(members('isle/romfs/zone/zone0001/isle.json', 'isle/romfs/Zone/ZONE0001/Reef.JSON',
                                    'isle/romfs/zone/zone0001/old/x.json', 'isle/romfs/zone/zone0001/notes.txt'), g)
        self.assertEqual(p.paint_files, ['Zone/ZONE0001/Reef.JSON', 'zone/zone0001/isle.json'])
        self.assertEqual(p.new_files, ['zone/zone0001/notes.txt', 'zone/zone0001/old/x.json'])
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('2 of these are region paint files' in line and 'zone/zone0001/' in line for line in lines), lines)
        self.assertTrue(mod_layout.needs_confirm(p))
        # without a romfs folder the paint files alone place the mod
        p = mod_layout.plan(members('isle/zone/zone0001/isle.json'), g)
        self.assertEqual((p.how, p.top, p.matched, p.new_files), ('matched', 'isle', 1, []))

    def test_region_chart(self):
        # a chart past the region map: zone/chart.json and its paint files in zone/chart/, any case; deeper is not one
        g = game('bdat/common.bdat', 'zone/zone0001.atr')
        p = mod_layout.plan(members('ice/romfs/zone/chart.json', 'ice/romfs/Zone/Chart/Ice.JSON',
                                    'ice/romfs/zone/chart/old/x.json', 'ice/romfs/zone/chart/notes.txt'), g)
        self.assertEqual(p.chart_files, ['Zone/Chart/Ice.JSON', 'zone/chart.json'])
        self.assertEqual(p.paint_files, [])
        self.assertEqual(p.new_files, ['zone/chart/notes.txt', 'zone/chart/old/x.json'])
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        lines = mod_layout.describe(p, lambda i, **k: en[i].format(**k))
        self.assertTrue(any('2 of these are a region chart' in line and 'zone/chart/' in line for line in lines), lines)
        self.assertTrue(mod_layout.needs_confirm(p))
        # without a romfs folder the chart alone places the mod
        p = mod_layout.plan(members('ice/zone/chart.json', 'ice/zone/chart/a.json'), g)
        self.assertEqual((p.how, p.top, p.matched, p.new_files), ('matched', 'ice', 2, []))

    def test_tables_only(self):
        # the Tweaks mod's options: whole tables as JSON in bdat/<file>/, no game file at all; placed by the bdat
        # file each table belongs to, the archive's names kept as they are
        p = mod_layout.plan(members('probe tweaks/', 'probe tweaks/bdat/common/ITM_BeaconList.json',
                                    'probe tweaks/bdat/us/common_ms/ITM_BeaconList_ms.json'), self.G)
        self.assertEqual((p.how, p.top, p.matched, p.added), ('matched', 'probe tweaks', 2, []))
        self.assertEqual(sorted(p.files.values()), ['bdat/common/ITM_BeaconList.json',
                                                    'bdat/us/common_ms/ITM_BeaconList_ms.json'])
        # a table of a bdat file the game does not have is no evidence
        p = mod_layout.plan(members('x/bdat/nosuch/T.json'), self.G)
        self.assertEqual(p.how, 'guessed')

    def test_several_versions(self):
        names = members('Lite/bdat/common.bdat', 'Full/bdat/common.bdat', 'readme.txt')
        for g in (self.G, None):
            with self.assertRaises(mod_layout.LayoutError) as e:
                mod_layout.plan(names, g)
            self.assertEqual((e.exception.id, e.exception.params['tops']), ('layout.several', ['Full', 'Lite']))
        p = mod_layout.plan(names, self.G, top='Lite')
        self.assertEqual((p.files, p.left_out[-1]), ({'Lite/bdat/common.bdat': 'bdat/common.bdat'},
                                                     ('readme.txt', 'doc')))

    def test_refusals(self):
        cases = ((members('readme.txt'), 'mods.zip_no_romfs'), ([], 'archive.empty'),
                 ([Member('romfs/x', 'link', 0, True)], 'mods.zip_unsafe'),
                 ([Member('../romfs/x', 'file', 1, False)], 'mods.zip_unsafe'),
                 ([Member('romfs/x', 'file', 1, True, True)], 'archive.encrypted'),
                 (members('romfs/A.bin', 'romfs/a.bin'), 'mods.zip_duplicate'),
                 (members('0100000000010000/romfs/x'), 'mods.zip_other_game'))
        for m, error in cases:
            with self.assertRaises(mod_layout.LayoutError) as e:
                mod_layout.plan(m, self.G)
            self.assertEqual(e.exception.id, error)

    def test_describe_uses_every_line_the_catalog_has(self):
        en = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        used = []
        cat = lambda i, **k: used.append(i) or en[i].format(**k)
        for m, g in ((members('m/chr/np/a.wimdo', 'm/chr/np/b', 'exefs/x', 'r.txt', 'other/y'), self.G),
                     (members(*(f'romfs/f{i}' for i in range(20))), None),
                     (members('romfs/mod/a'), None), (members('m/bdat/a'), None)):
            mod_layout.describe(mod_layout.plan(m, g), cat)
        self.assertTrue(set(used) <= set(en))


class ManualTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self.tmp.name) / 'XCX'
        self.dest.mkdir()
        self.zip = Path(self.tmp.name) / 'all tweaks mod-10-1-0-1745514276.zip'
        with zipfile.ZipFile(self.zip, 'w') as z:
            z.writestr('tweaks mod/bdat/common.bdat', b'one')
        data = self.zip.read_bytes()
        self.entry = {'id': 'tweaks', 'kind': 'romfs', 'download': 'manual', 'name': 'Tweaks', 'version': '1',
                      'page': 'https://example.invalid/files', 'file': self.zip.name, 'size': len(data),
                      'sha256': hashlib.sha256(data).hexdigest()}

    def tearDown(self):
        self.tmp.cleanup()

    def test_a_mod_without_game_files(self):
        # a mod.json with rules or settings alone installs; one that names a script or a drawing does not, and leaves nothing behind
        path = Path(self.tmp.name) / 'Rules.zip'
        for card, script in ((b'{"rules": []}', False), (b'{"script": "a.lua"}', True),
                             (b'{"script": "a.wasm"}', True), (b'{"draw": "a.wasm"}', True),
                             (b'{"menu": {"screen": "a.wasm"}}', True)):
            with zipfile.ZipFile(path, 'w') as z:
                z.writestr('Rules/mod.json', card)
                z.writestr('Rules/readme.txt', b'read me')
            if script:
                with self.assertRaises(mods.ModError) as e:
                    mods.add_archive(self.dest, path)
                self.assertEqual(e.exception.id, 'mods.zip_no_romfs')
                self.assertEqual([p.name for p in (self.dest / 'mods').iterdir() if p.is_dir()], [])
                continue
            mid = mods.add_archive(self.dest, path)
            folder = self.dest / 'mods' / mid
            self.assertEqual(sorted(p.name for p in folder.iterdir()), ['library.ini', 'mod.json'])
            self.assertEqual(mods.kind_of(self.dest / 'mods', mid), 'romfs')
            mods.remove(self.dest, mid)

    def test_install_from_the_players_download(self):
        with self.assertRaises(mods.ModError) as e:
            mods.install(self.dest, self.entry)
        self.assertEqual(e.exception.id, 'mods.manual_needs_file')
        other = Path(self.tmp.name) / 'other.zip'
        shutil.copy(self.zip, other)
        with open(other, 'ab') as f:
            f.write(b'x')
        with self.assertRaises(mods.ModError) as e:
            mods.install(self.dest, self.entry, file=other)
        self.assertEqual((e.exception.id, e.exception.params['picked']), ('mods.file_mismatch', 'other.zip'))
        self.assertFalse((self.dest / 'mods' / 'tweaks').exists())
        mods.install(self.dest, self.entry, file=self.zip)
        self.assertTrue((self.dest / 'mods' / 'tweaks' / 'romfs' / 'bdat' / 'common.bdat').is_file())

    def test_mod_root_files_are_installed(self):
        # #374: a content mod's mod.json (the names its data tables use) and its cheats/ go to mods/<id>/, nested
        # however deep the archive has them; from Add archive and from a manual library entry alike
        path = Path(self.tmp.name) / 'Region Mod v2.zip'
        with zipfile.ZipFile(path, 'w') as z:
            z.writestr('Region Mod v2/Region Mod/romfs/bdat/common.bdat', b'table')
            z.writestr('Region Mod v2/Region Mod/mod.json', b'{"regions": ["glacier"]}')
            z.writestr('Region Mod v2/Region Mod/cheats/EC4ED46BBC4A9EBB.txt', b'[cheat]')
            z.writestr('Region Mod v2/readme.txt', b'read me')
            z.writestr('Region Mod v2/README.md', b'how to unpack')   # above the mod's folder: not its page
            for name in ('README.md', 'README.zh-Hans.md', 'CHANGELOG.md', 'CHANGELOG.fr.md', 'pictures/cover.png'):
                z.writestr('Region Mod v2/Region Mod/' + name, name.encode())
        data = path.read_bytes()
        entry = dict(self.entry, id='region', file=path.name, size=len(data), sha256=hashlib.sha256(data).hexdigest())
        mods.install(self.dest, entry, file=path)
        for mid in (mods.add_archive(self.dest, path), 'region'):
            folder = self.dest / 'mods' / mid
            self.assertEqual(sorted(p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file()),
                             ['CHANGELOG.fr.md', 'CHANGELOG.md', 'README.md', 'README.zh-Hans.md',
                              'cheats/EC4ED46BBC4A9EBB.txt', 'library.ini', 'mod.json', 'pictures/cover.png',
                              'romfs/bdat/common.bdat'])
            self.assertEqual((folder / 'README.md').read_bytes(), b'README.md')   # the mod's, not the note above it
            self.assertEqual((folder / 'mod.json').read_bytes(), b'{"regions": ["glacier"]}')

    def test_index_keeps_complete_manual_entries(self):
        index = Path(self.tmp.name) / 'index.json'
        broken = dict(self.entry, id='broken', page='http://example.invalid')
        index.write_text(json.dumps({'format': 2, 'mods': [self.entry, broken]}))
        self.assertEqual([e['id'] for e in mods.fetch_index(str(index))], ['tweaks'])

    def test_names_from_downloads(self):
        self.assertEqual(mods.archive_name(self.zip), 'all tweaks mod')
        self.assertEqual(mods.archive_name('Tatsu Potato v1.zip'), 'Tatsu Potato v1')
        self.assertEqual(mods.archive_name('Mod-1-2.zip'), 'Mod-1-2')
        self.assertEqual(mods.add_archive(self.dest, self.zip), 'all-tweaks-mod')


class PartsTest(unittest.TestCase):
    """An entry in parts: a full version and optional pieces, each its own download, as on Nexus Mods."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        self.dest = t / 'XCX'
        self.dest.mkdir()
        self.files = {}
        for pid, members in (('all', {'tweaks mod/bdat/common.bdat': b'all'}),
                             ('probe', {'probe tweak/bdat/common.bdat': b'probe'}),
                             ('sensor', {'sensor/bdat/common.bdat': b'sensor'})):
            path = t / f'{pid} part-10-1-0-1745514623.zip'
            with zipfile.ZipFile(path, 'w') as z:
                for n, d in members.items():
                    z.writestr(n, d)
            self.files[pid] = path
        self.stranger = t / 'other.zip'
        with zipfile.ZipFile(self.stranger, 'w') as z:
            z.writestr('romfs/x.bin', b'x')

        def part(pid, includes=()):
            data = self.files[pid].read_bytes()
            return {'id': pid, 'name': pid.title(), 'page': 'https://example.invalid/files', 'file': self.files[pid].name,
                    'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data), 'includes': list(includes)}
        self.entry = {'id': 'tweaks', 'kind': 'romfs', 'download': 'manual', 'name': 'Tweaks', 'version': '1',
                      'author': 'A', 'homepage': 'https://example.invalid',
                      'parts': [part('all', ['probe', 'sensor']), part('probe'), part('sensor')]}

    def tearDown(self):
        self.tmp.cleanup()

    def test_picks_are_matched_by_hash(self):
        # any order, any names: the hash says which part a file is; a stranger is reported, not installed
        picked = [self.stranger, self.files['sensor'], self.files['all']]
        matched, unknown = mods.match_files(self.entry, picked)
        self.assertEqual(sorted(matched), ['tweaks.all', 'tweaks.sensor'])
        self.assertEqual(unknown, [self.stranger])
        result = mods.install(self.dest, self.entry, files=picked)
        self.assertEqual((sorted(result['installed']), result['unknown']),
                         (['tweaks.all', 'tweaks.sensor'], [self.stranger]))
        info = mods.read_info(self.dest / 'mods' / 'tweaks.all')
        self.assertEqual((info['name'], info['group'], info['group_name'], info['part'], info['includes']),
                         ('Tweaks: All', 'tweaks', 'Tweaks', 'all', 'probe,sensor'))
        self.assertTrue((self.dest / 'mods' / 'tweaks.sensor' / 'romfs' / 'bdat' / 'common.bdat').is_file())
        with self.assertRaises(mods.ModError) as e:
            mods.install(self.dest, self.entry, files=[self.stranger])
        self.assertEqual(e.exception.id, 'mods.file_mismatch')

    def test_status_and_overlaps(self):
        mods.install(self.dest, self.entry, files=[self.files['all'], self.files['probe']])
        mods.set_enabled(self.dest, 'tweaks.all', True)
        row = next(r for r in mods.status(self.dest, [self.entry]) if r['id'] == 'tweaks')
        self.assertEqual([(p['mid'], p['installed'], p['enabled']) for p in row['parts']],
                         [('tweaks.all', True, True), ('tweaks.probe', True, False), ('tweaks.sensor', False, False)])
        self.assertTrue(row['installed'] and row['enabled'])
        # the parts are not listed again as mods outside the library
        self.assertEqual([r['id'] for r in mods.status(self.dest, [self.entry])], ['tweaks'])
        self.assertEqual(mods.overlaps(row, 'tweaks.probe'), ['All'])     # all contains probe, and all is on
        self.assertEqual(mods.overlaps(row, 'tweaks.sensor'), ['All'])
        mods.set_enabled(self.dest, 'tweaks.probe', True)
        row = next(r for r in mods.status(self.dest, [self.entry]) if r['id'] == 'tweaks')
        self.assertEqual(mods.overlaps(row, 'tweaks.all'), ['Probe'])     # the other way round

    def test_index_checks_parts(self):
        index = Path(self.tmp.name) / 'index.json'
        bad = json.loads(json.dumps(self.entry))
        bad['id'] = 'bad'
        bad['parts'][1]['page'] = 'http://example.invalid'
        long = json.loads(json.dumps(self.entry))
        long['id'] = 'x' * 62
        index.write_text(json.dumps({'format': 2, 'mods': [self.entry, bad, long]}))
        self.assertEqual([e['id'] for e in mods.fetch_index(str(index))], ['tweaks'])


@unittest.skipUnless(clang(), 'needs clang (XCX_CLANG, PATH or MSYS2 UCRT64)')
class RarTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import build_unpack
        cls.tmp = tempfile.TemporaryDirectory()
        cls.root = Path(cls.tmp.name)
        build_unpack.build(clang(), cls.root / 'bin' / archive.UNPACK)
        cls.layout = SimpleNamespace(dev=False, root=cls.root)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_reads_and_unpacks(self):
        for name, file, size in (('test_read_format_rar5_stored.rar', 'helloworld.txt', 29),
                                 ('test_read_format_rar5_compressed.rar', 'test.bin', 1200)):
            path = fixture(name, self.root)
            self.assertEqual(archive.kind_of(path), 'rar')
            self.assertEqual([(m.name, m.type, m.size) for m in archive.members(path, self.layout)],
                             [(file, 'file', size)])
            out = self.root / ('out-' + name)
            self.assertEqual(archive.extract(path, self.layout, {file: 'bdat/' + file}, out, 1 << 20), 1)
            self.assertEqual((out / 'bdat' / file).stat().st_size, size)

    def test_only_picked_entries_are_written_and_counted(self):
        # an entry left out of the names (another version of the mod, a read-me) is skipped: not written, and its
        # bytes don't count toward the limit, which the preview checked against the picked files only
        path = fixture('test_read_format_rar5_stored.rar', self.root)
        exe = self.root / 'bin' / archive.UNPACK
        names = self.root / 'names.txt'
        names.write_text('other/file.txt\n', encoding='utf-8')
        out = self.root / 'picked-none'
        out.mkdir()
        self.assertEqual(archive.run_tool(exe, 'extract', path, out, 1, names), {'files': 0, 'bytes': 0})
        self.assertEqual(list(out.iterdir()), [])
        (self.root / 'picked-all').mkdir()
        with self.assertRaises(archive.ArchiveError) as e:   # without the names, everything counts
            archive.run_tool(exe, 'extract', path, self.root / 'picked-all', 1)
        self.assertEqual(e.exception.id, 'mods.zip_too_big')
        names.write_text('helloworld.txt\n', encoding='utf-8')
        out = self.root / 'picked-one'
        out.mkdir()
        self.assertEqual(archive.run_tool(exe, 'extract', path, out, 1 << 20, names), {'files': 1, 'bytes': 29})

    def test_mod_root_files_from_a_rar(self):
        # xcx-unpack writes the game files to romfs/ and mod.json beside it in one pass, as the zip path does
        src = fixture('test_read_format_rar5_stored.rar', self.root)
        path = rar5_renamed(src, b'helloworld.txt', b'MyMod/mod.json', self.root / 'root.rar')
        self.assertEqual([m.name for m in archive.members(path, self.layout)], ['MyMod/mod.json'])
        p = mod_layout.Plan({}, 'romfs', root='MyMod', root_files={'MyMod/mod.json': 'mod.json'})
        folder = self.root / 'rar-mod'
        folder.mkdir()
        self.assertEqual(mods.unpack_romfs(path, folder, plan=p, layout=self.layout), 1)
        self.assertEqual([q.name for q in folder.iterdir()], ['mod.json'])
        self.assertEqual((folder / 'mod.json').stat().st_size, 29)
        path = rar5_renamed(src, b'helloworld.txt', b'romfs/bdat/x.b', self.root / 'game.rar')
        p = mod_layout.plan(archive.members(path, self.layout))
        folder = self.root / 'rar-game'
        folder.mkdir()
        self.assertEqual(mods.unpack_romfs(path, folder, plan=p, layout=self.layout), 1)
        self.assertTrue((folder / 'romfs' / 'bdat' / 'x.b').is_file())

    def test_refuses_links_and_passwords(self):
        for name, error in (('test_read_format_rar5_symlink.rar', 'mods.zip_unsafe'),
                            ('test_read_format_rar5_hardlink.rar', 'mods.zip_unsafe'),
                            ('test_read_format_rar.rar', 'mods.zip_unsafe'),
                            ('test_read_format_rar5_unicode.rar', 'mods.zip_unsafe'),
                            ('test_read_format_rar5_encrypted.rar', 'archive.encrypted')):
            path = fixture(name, self.root)
            with self.assertRaises(mod_layout.LayoutError) as e:
                mod_layout.plan(archive.members(path, self.layout))
            self.assertEqual(e.exception.id, error, name)
            # xcx-unpack refuses them as well, so a plan that skipped the check still writes nothing
            out = self.root / ('x-' + name)
            out.mkdir()
            with self.assertRaises(archive.ArchiveError):
                archive.run_tool(self.root / 'bin' / archive.UNPACK, 'extract', path, out, 1 << 20)

    def test_limit_and_broken_archives(self):
        path = fixture('test_read_format_rar5_compressed.rar', self.root)
        out = self.root / 'small'
        out.mkdir()
        with self.assertRaises(archive.ArchiveError) as e:
            archive.run_tool(self.root / 'bin' / archive.UNPACK, 'extract', path, out, 100)
        self.assertEqual(e.exception.id, 'mods.zip_too_big')
        with self.assertRaises(archive.ArchiveError) as e:
            archive.members(fixture('test_read_format_rar_invalid1.rar', self.root), self.layout)
        self.assertEqual(e.exception.id, 'archive.bad')

    def test_7z_and_unknown_files(self):
        seven = self.root / 'a.7z'
        seven.write_bytes(b"7z\xbc\xaf'\x1c" + b'\0' * 26)
        other = self.root / 'a.bin'
        other.write_bytes(b'hello')
        for path, error in ((seven, 'archive.no_7z'), (other, 'archive.unknown')):
            with self.assertRaises(archive.ArchiveError) as e:
                archive.members(path, self.layout)
            self.assertEqual(e.exception.id, error)


def rar5_renamed(src, old, new, out):
    """A copy of the RAR5 archive src with the entry name old (bytes) replaced by new, of the same length, and every
    header's CRC32 made right again: an archive as a crafted one would come, which no RAR tool writes."""
    import zlib
    assert len(old) == len(new)
    data = bytearray(Path(src).read_bytes())
    at = data.index(old)
    data[at:at + len(old)] = new

    def vint(pos):
        value = shift = 0
        while True:
            b = data[pos]
            value |= (b & 0x7F) << shift
            pos += 1
            shift += 7
            if not b & 0x80:
                return value, pos
    pos = 8   # after the signature
    while pos + 4 < len(data):
        size, start = vint(pos + 4)
        end = start + size
        data[pos:pos + 4] = struct.pack('<I', zlib.crc32(data[pos + 4:end]))
        _type, q = vint(start)
        flags, q = vint(q)
        if flags & 1:
            _extra, q = vint(q)
        body = 0
        if flags & 2:
            body, q = vint(q)
        pos = end + body
    Path(out).write_bytes(data)
    return Path(out)


class NameTest(unittest.TestCase):
    """The names an archive may write (installer/archive.py, safe_name; installer/unpack.c, safe_name is the same)."""

    def test_names(self):
        for name in ('romfs/bdat/common.bdat', 'a\\b.txt', 'com.bdat', 'console.txt', 'COM.x/a', '.hidden', 'dir/',
                     'COM⁴.txt'):
            self.assertIsNotNone(archive.safe_name(name), name)
        for name in ('', '/abs', 'C:/x', 'a/../b', '..', './a', 'a/./b', 'a\x01', 'CON', 'aux.bdat', 'x/com1.txt',
                     'LPT9', 'Nul .txt', 'prn/a', 'a./b', 'a /b', 'end.', 'end ', 'COM¹', 'lpt³.txt',
                     'x/Com² .bdat', 'a<b', 'a>b', 'a"b', 'a|b', 'a?b', 'a*b'):
            self.assertIsNone(archive.safe_name(name), name)

    def test_library_ini_values_fit_the_game(self):
        # the game drops a value that doesn't fit its field (mod_library.c, ini_value): long Cyrillic names are cut
        with tempfile.TemporaryDirectory() as t:
            mods.write_info(Path(t), 'romfs', 'Твики: ' + 'длинное название ' * 6, group='tweaks',
                            group_name='Я' * 60, part='probe')
            values = dict(line.split(' = ', 1) for line in
                          (Path(t) / 'library.ini').read_text(encoding='utf-8').splitlines())
        self.assertEqual(len(values['name'].encode()), 95)
        self.assertEqual(values['group_name'], 'Я' * 47)   # 94 bytes: a whole letter more would be 96

    def test_a_name_twice_is_refused(self):
        for names in (('a/b.bdat', 'a/b.bdat'), ('a\\b.bdat', 'a/b.bdat')):
            listed = [Member(n.replace('\\', '/'), 'file', 1, True) for n in names]
            with self.assertRaises(mod_layout.LayoutError) as e:
                mod_layout.check_members(listed)
            self.assertEqual(e.exception.id, 'mods.zip_duplicate', names)


class ZipExtractTest(unittest.TestCase):
    """Writing a zip's picked members: checked again in the open that writes them."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.zip = self.dir / 'mod.zip'
        with zipfile.ZipFile(self.zip, 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('romfs/bdat/common.bdat', b'x' * 5000)

    def tearDown(self):
        self.tmp.cleanup()

    def extract(self, picks, limit=1 << 20):
        out = self.dir / 'out'
        shutil.rmtree(out, ignore_errors=True)
        out.mkdir()
        return archive.extract(self.zip, None, picks, out, limit)

    def test_writes_the_picks(self):
        self.assertEqual(self.extract({'romfs/bdat/common.bdat': 'bdat/common.bdat'}), 1)
        self.assertEqual((self.dir / 'out' / 'bdat' / 'common.bdat').stat().st_size, 5000)

    def test_the_limit_is_checked_where_the_files_are_written(self):
        with self.assertRaises(archive.ArchiveError) as e:
            self.extract({'romfs/bdat/common.bdat': 'bdat/common.bdat'}, limit=4999)
        self.assertEqual(e.exception.id, 'mods.zip_too_big')

    def test_a_pick_the_archive_no_longer_has_is_refused(self):
        with self.assertRaises(archive.ArchiveError) as e:
            self.extract({'romfs/bdat/common.bdat': 'bdat/common.bdat', 'romfs/gone.bin': 'gone.bin'})
        self.assertEqual(e.exception.id, 'archive.bad')

    def test_a_damaged_member_is_an_archive_error(self):
        data = bytearray(self.zip.read_bytes())
        at = data.index(b'romfs/bdat/common.bdat') + len('romfs/bdat/common.bdat') + 3   # into the compressed data
        data[at] ^= 0xFF
        self.zip.write_bytes(data)
        with self.assertRaises(archive.ArchiveError) as e:
            self.extract({'romfs/bdat/common.bdat': 'bdat/common.bdat'})
        self.assertEqual(e.exception.id, 'archive.bad')

    def test_a_copy_is_held_to_the_size_it_was_matched_by(self):
        big = self.dir / 'big.bin'
        big.write_bytes(b'y' * (3 << 20))
        size, _ = mods.copy_hashed(big, self.dir / 'copy.bin', 1000)
        self.assertEqual((size, (self.dir / 'copy.bin').stat().st_size), (1001, 1001))

    def test_ids(self):
        self.assertTrue(mods.valid_id('tweaks.all'))
        for mid in ('tweaks.', 'Tweaks', '1mod', 'a' * 65, 'a b', ''):
            self.assertFalse(mods.valid_id(mid), mid)


class RarMoveTest(unittest.TestCase):
    def test_a_fresh_file_held_for_a_moment_is_waited_for(self):
        with tempfile.TemporaryDirectory() as tmp:
            out, real, tries = Path(tmp) / 'staged' / 'romfs', os.replace, []

            def unpack(_tool, _verb, _path, files, *_rest):
                (files / 'x.bin').write_bytes(b'1')

            def replace(src, dst):   # a virus scanner reads what was just written
                tries.append(dst)
                if len(tries) < 3:
                    raise PermissionError(13, 'in use')
                return real(src, dst)
            with mock.patch.multiple(archive, kind_of=lambda _p: 'rar', unpack_tool=lambda _l: None, run_tool=unpack), \
                    mock.patch.object(os, 'replace', replace):
                self.assertEqual(archive.extract('a.rar', None, {'x.bin': 'bdat/x.bin'}, out, 9), 1)
            self.assertEqual(((out / 'bdat/x.bin').read_bytes(), len(tries)), (b'1', 3))


class IndexTest(unittest.TestCase):
    """The lists the library publishes (index.json, format 2; index-3.json, format 3; index-4.json, format 4) and what
    --mods-index takes."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.entry = {'id': 'plain', 'kind': 'romfs', 'name': 'Plain', 'url': 'https://example.invalid/a.zip',
                      'sha256': '0' * 64, 'size': 1}

    def tearDown(self):
        self.tmp.cleanup()

    def index(self, data):
        path = self.dir / 'index.json'
        path.write_text(json.dumps(data))
        return str(path)

    def test_both_formats_and_the_default(self):
        self.assertEqual(mods.INDEX_FILE, 'index-4.json')
        for fmt in (2, 3, 4):
            self.assertEqual([e['id'] for e in mods.fetch_index(self.index({'format': fmt, 'mods': [self.entry]}))],
                             ['plain'])
        for data in ({'format': 5, 'mods': []}, {'format': 3},
                     {'format': 3, 'mods': [self.entry] * (mods.INDEX_MAX_ENTRIES + 1)}):
            with self.assertRaises(mods.ModError) as e:
                mods.fetch_index(self.index(data))
            self.assertEqual(e.exception.id, 'mods.index_format')

    def test_plain_links_are_refused(self):
        for url in ('http://example.invalid/index.json', 'ftp://example.invalid/i.json'):
            with self.assertRaises(mods.ModError) as e:
                mods.fetch_index(url)
            self.assertEqual((e.exception.id, e.exception.params['url']), ('mods.index_https', url))

    def test_an_empty_part_id_is_refused(self):
        entry = {'id': 'tweaks', 'kind': 'romfs', 'download': 'manual', 'name': 'T',
                 'parts': [{'id': '', 'name': 'Empty', 'page': 'https://example.invalid', 'sha256': '1' * 64,
                            'size': 1}]}
        self.assertEqual(mods.fetch_index(self.index({'format': 3, 'mods': [entry]})), [])

    def test_malformed_entries_are_left_out(self):
        part = {'id': 'one', 'name': 'One', 'page': 'https://example.invalid', 'sha256': 'A' * 64, 'size': 1}
        good = {'id': 'good', 'kind': 'romfs', 'download': 'manual', 'name': 'G', 'parts': [part]}
        bad = [dict(good, parts=5), dict(good, parts=[]), dict(good, parts=['x']), dict(good, download='auto'),
               dict(good, parts=[dict(part, size='1')]), dict(good, parts=[dict(part, size=True)]),
               dict(good, parts=[dict(part, size=0)]), dict(good, parts=[{k: v for k, v in part.items() if k != 'name'}]),
               dict(good, parts=[dict(part, sha256='x' * 64)]), dict(good, parts=[dict(part, includes='one')]),
               dict(good, parts=[dict(part, id='One')]), dict(good, parts=[dict(part, id='a' * 33)]),
               dict(self.entry, size='big')]
        for i, entry in enumerate(bad):
            entry = dict(entry, id=f'bad{i}')
            self.assertEqual(mods.fetch_index(self.index({'format': 3, 'mods': [entry]})), [], entry)
        got = mods.fetch_index(self.index({'format': 3, 'mods': [good]}))
        self.assertEqual(mods.parts_of(got[0])[0]['sha256'], 'a' * 64, 'a hash in capitals is matched as hashlib writes it')

    def test_an_id_two_entries_would_share_keeps_the_first(self):
        # entry foo's part bar installs as foo.bar, which is also another entry's id: one folder can't be two mods
        part = {'id': 'bar', 'name': 'Bar', 'page': 'https://example.invalid', 'sha256': '1' * 64, 'size': 1}
        foo = {'id': 'foo', 'kind': 'romfs', 'download': 'manual', 'name': 'Foo', 'parts': [part]}
        other = dict(self.entry, id='foo.bar')
        again = dict(self.entry)
        got = mods.fetch_index(self.index({'format': 3, 'mods': [foo, other, self.entry, again]}))
        self.assertEqual([e['id'] for e in got], ['foo', 'plain'])

    def test_the_default_library_falls_back_to_the_older_lists(self):
        # a library that has no index-4.json yet: Setup reads index-3.json, or index.json, which every library has
        import urllib.error
        asked = []

        def read(url):
            asked.append(url.rsplit('/', 1)[1])
            if not url.endswith('/index.json'):
                raise urllib.error.HTTPError(url, 404, 'Not Found', {}, None)
            return io.BytesIO(json.dumps({'format': 2, 'mods': [self.entry]}).encode())
        real = mods.opener
        mods.opener = read
        try:
            got = mods.fetch_index()
        finally:
            mods.opener = real
        self.assertEqual((asked, [e['id'] for e in got]), (['index-4.json', 'index-3.json', 'index.json'], ['plain']))

    def test_a_redirect_to_plain_http_is_refused(self):
        class Answer(io.BytesIO):
            def geturl(self):
                return 'http://example.invalid/index-3.json'
        real = mods.urllib.request.urlopen
        mods.urllib.request.urlopen = lambda *a, **k: Answer(b'{}')
        try:
            with self.assertRaises(mods.ModError) as e:
                mods.opener('https://example.invalid/index-3.json')
        finally:
            mods.urllib.request.urlopen = real
        self.assertEqual(e.exception.id, 'mods.bad_link')


class CopyFirstTest(unittest.TestCase):
    """A manual install unpacks a copy of the player's file, checked again, never the file itself."""

    def test_files_the_window_matched_are_read_once_more_only(self):
        # the window matched the picks (one read each); the install copies and hashes in the same read, and hashes
        # nothing else
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            dest = t / 'XCX'
            (dest / 'mods').mkdir(parents=True)
            zpath = t / 'mod.zip'
            with zipfile.ZipFile(zpath, 'w') as z:
                z.writestr('romfs/bdat/common.bdat', b'one')
            data = zpath.read_bytes()
            entry = {'id': 'm', 'kind': 'romfs', 'download': 'manual', 'name': 'M', 'page': 'https://example.invalid',
                     'file': zpath.name, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}
            matched, unknown = mods.match_files(entry, [zpath])
            hashed, real = [], mods.file_hash
            mods.file_hash = lambda *a, **k: hashed.append(a) or real(*a, **k)
            try:
                result = mods.install(dest, entry, files=[zpath], matched=matched)
            finally:
                mods.file_hash = real
            self.assertEqual((result['installed'], hashed), (['m'], []))
            self.assertEqual((dest / 'mods' / 'm' / 'romfs' / 'bdat' / 'common.bdat').read_bytes(), b'one')

    def test_a_file_that_changes_is_not_installed(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            dest = t / 'XCX'
            (dest / 'mods').mkdir(parents=True)
            zpath = t / 'mod.zip'
            with zipfile.ZipFile(zpath, 'w') as z:
                z.writestr('romfs/bdat/common.bdat', b'one')
            data = zpath.read_bytes()
            entry = {'id': 'm', 'kind': 'romfs', 'download': 'manual', 'name': 'M', 'page': 'https://example.invalid',
                     'file': zpath.name, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}
            part = mods.parts_of(entry)[0]
            # matched by hash, then changed before the install reads it
            with zipfile.ZipFile(zpath, 'w') as z:
                z.writestr('romfs/bdat/common.bdat', b'two')
            with self.assertRaises(mods.ModError) as e:
                mods.install_part(dest, entry, part, zpath)
            self.assertEqual((e.exception.id, e.exception.params['picked']), ('mods.file_changed', 'mod.zip'))
            self.assertFalse((dest / 'mods' / 'm').exists())
            # replaced by a file of another size: refused before anything is copied
            zpath.write_bytes(data + b'\0' * 4096)
            copied = []
            real = mods.copy_hashed
            mods.copy_hashed = lambda *a, **k: copied.append(a) or real(*a, **k)
            try:
                with self.assertRaises(mods.ModError) as e:
                    mods.install_part(dest, entry, part, zpath)
            finally:
                mods.copy_hashed = real
            self.assertEqual(e.exception.id, 'mods.file_changed')
            self.assertEqual(copied, [], 'a file of the wrong size is not copied')


@unittest.skipUnless(clang(), 'needs clang (XCX_CLANG, PATH or MSYS2 UCRT64)')
class RarNamesTest(unittest.TestCase):
    """xcx-unpack with paths outside the system code page, and crafted entry names it must refuse."""

    @classmethod
    def setUpClass(cls):
        import build_unpack
        cls.tmp = tempfile.TemporaryDirectory()
        cls.root = Path(cls.tmp.name)
        build_unpack.build(clang(), cls.root / 'bin' / archive.UNPACK)
        cls.layout = SimpleNamespace(dev=False, root=cls.root)
        cls.exe = cls.root / 'bin' / archive.UNPACK

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_cyrillic_folders(self):
        folder = self.root / 'Иван' / 'Загрузки'
        folder.mkdir(parents=True)
        path = fixture('test_read_format_rar5_stored.rar', folder)
        self.assertEqual([m.name for m in archive.members(path, self.layout)], ['helloworld.txt'])
        out = self.root / 'Иван' / 'мод'
        self.assertEqual(archive.extract(path, self.layout, {'helloworld.txt': 'bdat/привет.txt'}, out, 1 << 20), 1)
        self.assertEqual((out / 'bdat' / 'привет.txt').stat().st_size, 29)

    def test_crafted_names_are_refused(self):
        src = fixture('test_read_format_rar5_stored.rar', self.root)
        for new in (b'../loworld.txt', b'aux.oworld.txt', b'helloworld.tx.', b'\\\\?\\oworld.txt', b'C:hloworld.txt',
                    b'COM\xc2\xb9.orld.txt', b'a<lloworld.txt'):
            path = rar5_renamed(src, b'helloworld.txt', new, self.root / 'crafted.rar')
            listed = archive.members(path, self.layout)
            self.assertEqual([m.safe for m in listed], [False], new)
            out = self.root / ('out-' + new.hex())
            out.mkdir()
            with self.assertRaises(archive.ArchiveError) as e:
                archive.run_tool(self.exe, 'extract', path, out, 1 << 20)
            self.assertEqual(e.exception.id, 'mods.zip_unsafe', new)
            self.assertEqual(list(out.iterdir()), [], new)
            self.assertFalse((self.root / 'loworld.txt').exists())


if __name__ == '__main__':
    unittest.main()
