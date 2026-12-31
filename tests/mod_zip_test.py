"""The F1 Mods tab's library install, runtime/mod_zip.c mod_zip_unpack_romfs, through tests/mod_zip_check.c on zips
built here: game files below the romfs folder go to romfs/, the mod's own files (MOD_ROOT: mod.json, cheats/, minimap/,
mapscreen/, collectopedia/, variants/, card/, its page's README.md, CHANGELOG.md and pictures/) from the folder that
holds the romfs folder go beside it in the game's spelling, as Setup's planner (installer/mod_layout.py) places them; a zip with several romfs folders keeps none; root files
alone are a mod only with their mod.json;
the same file twice in any case, unsafe names (by Setup's own rule, installer/archive.py safe_name), another game's
title id, paths too deep and links refuse the zip. The cases that install plain names are checked against
installer/mod_layout.py's plan of the same names. No game files.

    python tests/mod_zip_test.py -v       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                           one, unless XCX_REQUIRE_CLANG=1 makes that a failure)
"""
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import archive, mod_layout, mods  # noqa: E402
from installer.archive import Member  # noqa: E402


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = (shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang')
             or ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None))
    return found if found and Path(found).is_file() else None


class ModZip(unittest.TestCase):
    exe = None

    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            return
        work = ROOT / 'build' / 'test' / 'mod_zip'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('mod_zip_check.exe' if os.name == 'nt' else 'mod_zip_check')
        cls.env = dict(os.environ)
        if os.name == 'nt':
            cls.env['PATH'] = str(Path(cc).parent) + os.pathsep + cls.env.get('PATH', '')
        subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'runtime'),
                        str(ROOT / 'tests' / 'mod_zip_check.c'), str(ROOT / 'runtime' / 'mod_zip.c'),
                        '-o', str(exe)], check=True, env=cls.env)
        cls.exe = exe

    def setUp(self):
        if self.exe is None:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def unpack(self, entries, **env):
        """entries: names (a file holding its own name; a name ending in '/' a folder entry) or (name, data, how)
        with how 'deflate', 'stored', 'link' or 'raw' (the name kept as given, backslashes too). Returns (output of
        the unpacker, {path below the mod folder: bytes})."""
        z = self.tmp / 'mod.zip'
        with zipfile.ZipFile(z, 'w') as f:
            for e in entries:
                name, data, how = (e, e.encode(), 'deflate') if isinstance(e, str) else e
                info = zipfile.ZipInfo(name)
                if how == 'raw':
                    info.filename = name   # ZipInfo turns os.sep into '/' on Windows
                info.compress_type = zipfile.ZIP_STORED if how == 'stored' else zipfile.ZIP_DEFLATED
                if how == 'link':
                    info.external_attr = 0o120777 << 16
                if name.endswith('/'):
                    info.external_attr = 0o40755 << 16 | 0x10
                    data = b''
                f.writestr(info, data)
        out = self.tmp / 'out'
        if out.exists():
            shutil.rmtree(out)
        out.mkdir()
        r = subprocess.run([str(self.exe), str(z), str(out)], capture_output=True, text=True, env=dict(self.env, **env))
        self.assertEqual(r.returncode, 0, r.stderr)
        got = {p.relative_to(out).as_posix(): p.read_bytes() for p in out.rglob('*') if p.is_file()}
        return r.stdout.strip(), got

    def installs(self, names, want):
        """names unpack to exactly want ({path: the member name whose data it holds}), as Setup would place them."""
        said, got = self.unpack(names)
        self.assertEqual(said, 'ok')
        self.assertEqual(got, {path: name.encode() for path, name in want.items()})
        files = [n for n in names if not n.endswith('/')]
        p = mod_layout.plan([Member(n, 'file', 1, True) for n in files] +
                            [Member(n.rstrip('/'), 'dir', 0, True) for n in names if n.endswith('/')],
                            scripted=lambda card: False)   # no mod.json here names a script
        setup = {'romfs/' + g: n for n, g in p.files.items()} | {r: n for n, r in p.root_files.items()}
        self.assertEqual(setup, want, "Setup's planner places them differently")

    def refuses(self, entries, why):
        said, _ = self.unpack(entries)
        self.assertEqual(said, 'error: ' + why)

    def test_a_stop(self):
        """Cancel while a download is unpacked: between two files, and inside a large one."""
        z, out = self.tmp / 'mod.zip', self.tmp / 'out'
        with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as f:
            for n in 'ab':
                f.writestr(f'romfs/{n}.bin', bytes(8 << 20))
        for when, files in ('1', 1), ('-1', 0), ('-3', 0), ('-12', 0), ('99', 2):
            with self.subTest(when=when):
                shutil.rmtree(out, True)
                out.mkdir()
                r = subprocess.run([str(self.exe), str(z), str(out), when], capture_output=True, text=True, env=self.env)
                self.assertEqual(r.stdout.startswith('error: '), when != '99', r.stdout)
                self.assertEqual(len([p for p in out.rglob('*') if p.is_file()]), files)

    def test_root_files_beside_top_romfs(self):
        self.installs(['romfs/bdat/a.bdat', 'mod.json', 'cheats/EC4E.txt', 'Minimap/6_34.dds', 'MAPSCREEN/44_7.dds',
                       'Collectopedia/items/melon.dds', 'readme.txt', 'exefs/main.npdm'],
                      {'romfs/bdat/a.bdat': 'romfs/bdat/a.bdat', 'mod.json': 'mod.json',
                       'cheats/EC4E.txt': 'cheats/EC4E.txt', 'minimap/6_34.dds': 'Minimap/6_34.dds',
                       'mapscreen/44_7.dds': 'MAPSCREEN/44_7.dds',
                       'collectopedia/items/melon.dds': 'Collectopedia/items/melon.dds'})

    def test_a_features_folder(self):
        """what a feature's folder has beside its page (docs/mod-folders.md): texts, tutorial pictures, artwork"""
        self.installs(['Mod/romfs/bdat/a.bdat', 'Mod/mod.json', 'Mod/Text/en.json', 'Mod/tutorial/1.jpg', 'Mod/art/a.png'],
                      {'romfs/bdat/a.bdat': 'Mod/romfs/bdat/a.bdat', 'mod.json': 'Mod/mod.json',
                       'text/en.json': 'Mod/Text/en.json', 'tutorial/1.jpg': 'Mod/tutorial/1.jpg',
                       'art/a.png': 'Mod/art/a.png'})

    def test_a_script_beside_game_files(self):
        """Refused, as by Setup: installed without its script it would be half a mod. One in a folder beside the mod is no part of it."""
        why = "the zip has a script beside its game files, which can't be installed from a zip"
        game = 'M/romfs/bdat/a.bdat'
        json = lambda name, script='main.lua': (name, b'{"script": "%s"}' % script.encode(), 'deflate')
        for names in (['M/mod.ini', 'M/main.lua'], [json('M/mod.json'), 'M/main.lua'], [json('M/mod.json', 'box.wasm'), 'M/box.wasm'],
                      ['M/Main.LUA', 'M/x.txt', 'M/Mod.INI'], [json('mod.json', 'x.wasm'), 'x.wasm'], [json('m/mod.json'), 'M/a.lua'],
                      [('mod.json', b'{"draw": "a.wasm"}', 'deflate'), 'a.wasm'], [('M/mod.json', b'{"menu": {"screen": "a.wasm"}}', 'deflate'), 'M/a.wasm']):
            for entries in ([game, *names], [*names, game]):
                with self.subTest(entries):
                    self.refuses(entries, why)
        for names in (['M/main.lua'], ['M/mod.ini', 'M/other.lua'], ['N/mod.ini', 'N/main.lua'], ['mod.ini', 'M/main.lua'], ['mod.json', 'a.lua']):
            with self.subTest(names):
                self.installs([game, *names], {'romfs/bdat/a.bdat': game})
        for names in ([json('MM/mod.json'), 'MM/main.lua'], [json('N/mod.json', 'a.wasm'), 'N/a.wasm']):
            with self.subTest(names):
                self.assertEqual(self.unpack([game, *names]), ('ok', {'romfs/bdat/a.bdat': game.encode()}))
        # several romfs folders: the mod of each, and above them
        two = ['v1/romfs/bdat/a.bdat', 'v1b/romfs/bdat/b.bdat', 'V2/romfs/bdat/c.bdat']
        for names in ([json('mod.json'), 'main.lua'], [json('V1/mod.json'), 'v1/main.lua'], ['mod.ini', 'main.lua'], ['v2/mod.ini', 'v2/main.lua']):
            with self.subTest(names):
                self.refuses([*two, *names], why)
        for names in ([], [json('v/mod.json'), 'v/main.lua'], [json('mod.json')], [json('v1/mod.json'), 'v2/main.lua'], ['x/mod.ini', 'x/main.lua']):
            with self.subTest(names):
                self.assertEqual(self.unpack([*two, *names]), ('ok', {'romfs/' + n.split('romfs/')[1]: n.encode() for n in two}))
        # a long mod.json, as Setup reads it: a page or a drawing, but no script past 64 KiB; and one that can't be read
        long = lambda body: ('mod.json', b'{"x": "' + b'x' * 70000 + b'", ' + body + b'}', 'deflate')
        self.refuses(['M/romfs/bdat/a.bdat', long(b'"menu": {"screen": "a.wasm"}'), 'a.wasm'], why)
        self.assertEqual(self.unpack([game, long(b'"script": "main.lua"'), 'main.lua'])[0], 'ok')
        # so many that looking in each would take long
        self.assertEqual(self.unpack([game, *[(f'n{i}/mod.json', b'{}', 'deflate') for i in range(400)]])[0], 'ok')

    def test_the_game_files_of_a_hosted_mod(self):
        """mod_zip_unpack_game_files, for a mod whose own files are in the library: what it takes from a whole mod's zip, as Setup does."""
        own = [('M/mod.json', b'{"script": "main.lua", "draw": "a.wasm"}', 'deflate'), 'M/main.lua', 'M/a.wasm', 'M/mod.ini', 'M/README.md', 'M/CHANGELOG.md',
               'M/cheats/a.txt', 'M/card/a.png', 'M/pictures/a.jpg', 'M/collections/a.json', 'M/text/en.json', 'M/tutorial/1.jpg', 'M/x.dll', 'read me.txt']
        taken = ['M/romfs/bdat/a.bdat', 'M/minimap/a.json', 'M/Mapscreen/b.json', 'M/collectopedia/c.png', 'M/variants/v/bdat/a.json', 'M/art/d.png']
        said, got = self.unpack([*own, *taken], XCX_TEST_GAME_FILES='1')
        self.assertEqual((said, got), ('ok', {n[2:].replace('Mapscreen', 'mapscreen'): n.encode() for n in taken}))
        cases = [([*own, *taken], None), (['romfs/a'], None), (['v1/romfs/a', 'v2/romfs/b', 'minimap/c', 'mod.json', 'main.lua'], None),
                 (own, 'mods.zip_no_romfs'), (['minimap/a.json', 'mod.json'], 'mods.zip_no_romfs'), (['mod.json'], 'mods.zip_no_romfs'), (['romfs/'], 'mods.zip_no_romfs'),
                 (['romfs/a', 'romfs/A'], 'mods.zip_duplicate'), (['romfs/a', 'art/x', 'Art/X'], 'mods.zip_duplicate'),
                 (['romfs/a', '../b'], 'mods.zip_unsafe'), (['0100000000010000/romfs/a'], 'mods.zip_other_game')]
        for entries, why in cases:
            with self.subTest(entries):
                said, got = self.unpack(entries, XCX_TEST_GAME_FILES='1')
                try:
                    p = mod_layout.game_files_plan([Member(n.rstrip('/'), 'dir' if n.endswith('/') else 'file', 1, archive.safe_name(n.rstrip('/')))
                                                    for n in (e if isinstance(e, str) else e[0] for e in entries)])
                    setup = sorted(['romfs/' + g for g in p.files.values()] + list(p.root_files.values()))
                except mod_layout.LayoutError as e:
                    setup = e.id
                self.assertEqual((said == 'ok', setup if why else None), (not why, why), said)
                if not why:
                    self.assertEqual(sorted(got), setup)

    def test_game_files_only_from_a_plain_zip(self):
        """The game and Setup take the same files from a listed zip or both refuse it: none that readers of zips see differently."""
        def zipped(*names, comment=b''):
            out = io.BytesIO()
            with zipfile.ZipFile(out, 'w') as z:
                for n in names:
                    z.writestr(n, n)
                z.comment = comment
            return out.getvalue()
        def end(data, **change):
            at = data.rindex(b'PK\5\6')
            count, size, off, note = struct.unpack('<HIIH', data[at + 10:at + 22])
            v = dict(count=count, size=size, off=off, note=note)
            v.update(change)
            return data[:at + 8] + struct.pack('<HHIIH', v['count'], v['count'], v['size'], v['off'], v['note']) + data[at + 22:]
        def setup_reads(data):   # stricter than the game, which has the same files in it or fails
            try:
                return bool(mods.plain_zip(io.BytesIO(data), len(data)))
            except ValueError:
                return False
        one, two = zipped('romfs/a'), zipped('romfs/a', 'art/b')
        at = two.rindex(b'PK\5\6')
        first = struct.unpack('<I', two[at + 16:at + 20])[0]
        latin = zipped('romfs/a', 'L\xe9eme.txt')
        unmarked = bytearray(latin.replace('L\xe9eme'.encode(), b'L\x82xeme'))
        utf8 = bytearray(latin)
        for z in (unmarked, utf8):
            for sig, off in ((b'PK\3\4', 6), (b'PK\1\2', 8)):
                for m in re.finditer(re.escape(sig), bytes(z)):
                    z[m.start() + off + 1] = 0
        # a second directory between the one the end record points at and the end
        hidden = two[:at] + two[first:at][:46 + 7] + two[at:]
        hidden = end(hidden, count=1, size=53)
        good = {'plain': one, 'comment': zipped('romfs/a', comment=b'made by hand'), 'utf-8': latin}
        bad = {'two directories': hidden, 'a count too low': end(two, count=1), 'a count too high': end(one, count=2), 'data before it': b'PK\3\4 and more' + one,
               'data after it': one + b'more', 'cp437': bytes(unmarked), 'utf-8 without its mark': bytes(utf8), 'zip64': end(one, off=0xffffffff)}
        self.assertEqual({n: why for n, why in ((n, setup_reads(zipped(*n))) for n in (('romfs/x', 'romfs/x/'), ('\xc4/romfs/a', '\xe4/art/b'), ('romfs/a', 'romfs/')))},
                         {('romfs/x', 'romfs/x/'): False, ('\xc4/romfs/a', '\xe4/art/b'): False, ('romfs/a', 'romfs/'): True})
        def resized(method, size):   # romfs/a of 5000 letters that says it has size, with the checksum of as many
            out = io.BytesIO()
            with zipfile.ZipFile(out, 'w', method) as z:
                z.writestr('romfs/a', b'x' * 5000)
            data = bytearray(out.getvalue())
            at = data.index(b'PK\1\2')
            for crc, whole in ((14, 22), (at + 16, at + 24)):
                struct.pack_into('<I', data, crc, zlib.crc32(b'x' * min(size, 5000)))
                struct.pack_into('<I', data, whole, size)
            return bytes(data)
        far = bytearray(two)   # where the second file is, in a Zip64 field that Python follows
        at = far.rindex(b'PK\1\2')
        true = struct.unpack_from('<I', far, at + 42)[0]
        struct.pack_into('<H', far, at + 30, 12)
        struct.pack_into('<I', far, at + 42, 0xffffffff)
        name = at + 46 + struct.unpack_from('<H', far, at + 28)[0]
        far[name:name] = struct.pack('<HHQ', 1, 8, true)
        bad['a Zip64 place'] = end(bytes(far), size=struct.unpack('<I', two[two.rindex(b'PK\5\6') + 12:][:4])[0] + 12)
        beyond = bytearray(two)
        struct.pack_into('<I', beyond, at + 42, len(two) - 3)
        bad['a place at the end'] = bytes(beyond)
        good['its own size'] = resized(zipfile.ZIP_DEFLATED, 5000)
        bad.update({f'a size of {n}, {m}': resized(m, n) for n in (4999, 5001) for m in (zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED)})
        for name, data in {**good, **bad}.items():
            with self.subTest(name), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'a.zip'
                path.write_bytes(data)
                r = subprocess.run([str(self.exe), str(path), str(Path(tmp) / 'game')], capture_output=True, text=True, env=dict(self.env, XCX_TEST_GAME_FILES='1'))
                (Path(tmp) / 'setup').mkdir()
                try:
                    mods.unpack_game_files(path, Path(tmp) / 'setup')
                    setup = True
                except mods.ModError:
                    setup = False
                self.assertEqual((r.stdout.strip() == 'ok', setup), (name in good,) * 2, r.stdout)

    def test_variants_beside_romfs(self):
        """a mod's variants (docs/mod-settings.md, "Variants"): the folder variants/ and all below it, as Setup places it"""
        self.installs(['romfs/bdat/a.bdat', 'mod.json', 'variants/timer-wiiu/bdat/common/BTL_Arts.json',
                       'Variants/scene/chr/x.bin'],
                      {'romfs/bdat/a.bdat': 'romfs/bdat/a.bdat', 'mod.json': 'mod.json',
                       'variants/timer-wiiu/bdat/common/BTL_Arts.json': 'variants/timer-wiiu/bdat/common/BTL_Arts.json',
                       'variants/scene/chr/x.bin': 'Variants/scene/chr/x.bin'})

    def test_card_folder_beside_romfs(self):
        """the pictures of a mod's card (docs/mod-catalog-cards.md), as Setup places them"""
        self.installs(['Mod/romfs/bdat/a.bdat', 'Mod/mod.json', 'Mod/card/cover.webp', 'Mod/Card/shots/1.png'],
                      {'romfs/bdat/a.bdat': 'Mod/romfs/bdat/a.bdat', 'mod.json': 'Mod/mod.json',
                       'card/cover.webp': 'Mod/card/cover.webp', 'card/shots/1.png': 'Mod/Card/shots/1.png'})

    def test_collections_folder_beside_romfs(self):
        """a mod's collections (docs/mod-catalog-cards.md, "Collections"), as Setup places them"""
        self.installs(['romfs/bdat/a.bdat', 'mod.json', 'collections/mira-skies.json', 'Collections/nights.json'],
                      {'romfs/bdat/a.bdat': 'romfs/bdat/a.bdat', 'mod.json': 'mod.json',
                       'collections/mira-skies.json': 'collections/mira-skies.json',
                       'collections/nights.json': 'Collections/nights.json'})

    def test_page_files_beside_romfs(self):
        """a mod's page (docs/mod-page.md): README.md, CHANGELOG.md, each per language in the menu's spelling, and
        pictures/; a README in another folder, or named after something that is no language code, is not the page"""
        self.installs(['Mod/romfs/bdat/a.bdat', 'Mod/mod.json', 'Mod/readme.MD', 'Mod/README.fr.md',
                       'Mod/README.zh-hans.md', 'Mod/readme.PT-br.md', 'Mod/CHANGELOG.md', 'Mod/Changelog.FR.md',
                       'Mod/pictures/1.png', 'Mod/Pictures/more/2.jpg', 'README.md', 'Mod/docs/README.md',
                       'Mod/README.txt', 'Mod/README.example.md', 'Mod/README..md', 'Mod/README.r.md',
                       'Mod/README.fr-.md', 'Mod/README.fr-abc.md', 'Mod/README.r1.md', 'Mod/README.md.bak',
                       'Mod/CHANGELOG.old-one.md', 'Mod/pictures2/a.png'],
                      {'romfs/bdat/a.bdat': 'Mod/romfs/bdat/a.bdat', 'mod.json': 'Mod/mod.json',
                       'README.md': 'Mod/readme.MD', 'README.fr.md': 'Mod/README.fr.md',
                       'README.zh-Hans.md': 'Mod/README.zh-hans.md', 'README.pt-BR.md': 'Mod/readme.PT-br.md',
                       'CHANGELOG.md': 'Mod/CHANGELOG.md', 'CHANGELOG.fr.md': 'Mod/Changelog.FR.md',
                       'pictures/1.png': 'Mod/pictures/1.png', 'pictures/more/2.jpg': 'Mod/Pictures/more/2.jpg'})
        self.refuses(['romfs/bdat/a.bdat', 'README.fr.md', 'readme.FR.md'], 'the zip has the same file twice')

    def test_nested_folder_any_case(self):
        # the mod's folder is the parent of the romfs folder; the entries get the game's spelling, the rest stays
        self.installs(['Region Mod/v2/romfs/bdat/a.bdat', 'Region Mod/v2/Mod.JSON', 'Region Mod/v2/Cheats/Sub/X.txt',
                       'Region Mod/mod.json', 'Region Mod/v2/cheats/'],
                      {'romfs/bdat/a.bdat': 'Region Mod/v2/romfs/bdat/a.bdat', 'mod.json': 'Region Mod/v2/Mod.JSON',
                       'cheats/Sub/X.txt': 'Region Mod/v2/Cheats/Sub/X.txt'})

    def test_romfs_folder_in_two_cases_is_one(self):
        self.installs(['Mod/romfs/bdat/a.bdat', 'mod/ROMFS/bdat/b.bdat', 'MOD/mod.json'],
                      {'romfs/bdat/a.bdat': 'Mod/romfs/bdat/a.bdat', 'romfs/bdat/b.bdat': 'mod/ROMFS/bdat/b.bdat',
                       'mod.json': 'MOD/mod.json'})

    def test_loader_layout(self):
        self.installs(['romfs/mod/bdat/a.bdat', 'mod.json', 'romfs/mod.json'],
                      {'romfs/bdat/a.bdat': 'romfs/mod/bdat/a.bdat', 'romfs/mod.json': 'romfs/mod.json',
                       'mod.json': 'mod.json'})

    def test_several_romfs_folders_keep_no_root(self):
        self.installs(['v1/romfs/bdat/a.bdat', 'v2/romfs/bdat/b.bdat', 'v1/mod.json', 'v2/cheats/x.txt'],
                      {'romfs/bdat/a.bdat': 'v1/romfs/bdat/a.bdat', 'romfs/bdat/b.bdat': 'v2/romfs/bdat/b.bdat'})

    def test_root_files_elsewhere_are_left_out(self):
        # not beside the romfs folder, a 'cheats' file rather than a folder, a folder entry alone
        self.installs(['Mod/romfs/bdat/a.bdat', 'mod.json', 'docs/mod.json', 'Mod/cheats', 'Mod/romfs.txt'],
                      {'romfs/bdat/a.bdat': 'Mod/romfs/bdat/a.bdat'})

    def test_stored_and_backslash_names(self):
        said, got = self.unpack([('Mod\\romfs\\bdat\\a.bdat', b'A', 'raw'), ('Mod\\mod.json', b'{}', 'raw'),
                                 ('Mod/Cheats/x.txt', b'C', 'stored')])
        self.assertEqual(said, 'ok')
        self.assertEqual(got, {'romfs/bdat/a.bdat': b'A', 'mod.json': b'{}', 'cheats/x.txt': b'C'})

    def test_root_files_alone_are_no_mod(self):
        why = 'the zip has no romfs folder, so it holds no game files'
        self.refuses(['cheats/x.txt', 'README.md'], why)
        for more in (['bdat/a.json'], ['main.lua'], ['main.wasm'], ['a.so'], ['sub/readme.txt'], ['a/mod.json'], ['mod.ini'], ['a.dll'],
                     ['a.zip'], ['exefs/main.npdm'], ['notes.json']):
            with self.subTest(more):
                self.refuses(['mod.json'] + more, why)
                files = [Member(n, 'file', 1, True) for n in ['mod.json'] + more]
                self.assertIsNone(mod_layout.from_data([m.name for m in files]))
        self.refuses(['Mod/mod.json', 'Other/a.txt'], why)
        self.refuses(['Mod/mod.json', 'Mo/a.txt'], why)
        # several romfs folders: the game files, and a mod.json that belongs to none of them is left out
        self.installs(['a/romfs/bdat/a.bdat', 'b/romfs/bdat/b.bdat', 'c/mod.json'],
                      {'romfs/bdat/a.bdat': 'a/romfs/bdat/a.bdat', 'romfs/bdat/b.bdat': 'b/romfs/bdat/b.bdat'})

    def test_a_script_mod_alone_says_why(self):
        for names in (["mod.ini", "main.lua"], ["bdat/a.bdat", "Mod/mod.ini", "Mod/main.lua"], [("M/mod.json", b"{\"script\": \"a.wasm\"}", "deflate"), "M/a.wasm"]):
            self.refuses(names, "the zip has a script beside its game files, which can't be installed from a zip")

    def test_no_script_or_program_is_placed(self):
        # beside the romfs folder they are left out. Below it they are files of the game like any other: it asks for
        # none by such a name.
        for name in ('main.lua', 'main.wasm', 'a.dll', 'a.so', 'native/a.dll'):
            self.installs(['Mod/romfs/bdat/a.bdat', 'Mod/mod.json', 'Mod/' + name],
                          {'romfs/bdat/a.bdat': 'Mod/romfs/bdat/a.bdat', 'mod.json': 'Mod/mod.json'})
            self.installs(['romfs/bdat/a.bdat', 'mod.json', 'romfs/' + name],
                          {'romfs/bdat/a.bdat': 'romfs/bdat/a.bdat', 'mod.json': 'mod.json', 'romfs/' + name: 'romfs/' + name})

    def test_a_mod_json_without_game_files_is_a_mod(self):
        """a mod of settings, rules or collections: its mod.json and what the game reads beside it, as Setup places it"""
        self.installs(['mod.json'], {'mod.json': 'mod.json'})
        self.installs(['read me.txt', 'Top/Mod/Mod.json', 'top/mod/Cheats/a.txt', 'Top/Mod/README.de.md', 'Top/shot.png',
                       'Top/Mod/LICENSE', 'Top/Mod/minimap/a.json', 'Top/Mod/collections/a.json', 'Top/Mod/empty/'],
                      {'mod.json': 'Top/Mod/Mod.json', 'cheats/a.txt': 'top/mod/Cheats/a.txt',
                       'README.de.md': 'Top/Mod/README.de.md',
                       'minimap/a.json': 'Top/Mod/minimap/a.json', 'collections/a.json': 'Top/Mod/collections/a.json'})
        self.refuses(['mod.json', 'cheats/a.txt', 'Cheats/A.txt'], 'the zip has the same file twice')

    def test_same_root_file_twice(self):
        self.refuses(['romfs/bdat/a.bdat', 'mod.json', 'MOD.json'], 'the zip has the same file twice')
        self.refuses(['romfs/bdat/a.bdat', 'cheats/x.txt', 'Cheats/X.txt'], 'the zip has the same file twice')
        self.refuses(['romfs/bdat/a.bdat', 'ROMFS/bdat/A.bdat'], 'the zip has the same file twice')

    def test_unsafe_entries(self):
        # every name Setup refuses (installer/archive.py, safe_name), the game refuses too: Windows would write some
        # of them over another file (a trailing dot or space, a stream), or open a device
        for name in ('../mod.json', 'C:/mod.json', '/romfs/a.bdat', 'cheats/a.txt.', 'cheats/a.txt ', 'cheats/CON',
                     'romfs/bdat/aux.bdat', 'romfs/COM1 .txt', 'romfs/a/b:c', 'cheats/sub::$INDEX_ALLOCATION/x.txt',
                     'romfs/a?.bdat', 'romfs/a\x01.bdat', './romfs/a.bdat', 'romfs//a.bdat', 'romfs/./a.bdat',
                     'romfs/LPT¹.bdat', 'romfs/x./a.bdat'):
            with self.subTest(name=name):
                self.assertIsNone(archive.safe_name(name), "Setup's rule")
                self.refuses(['romfs/bdat/a.bdat', (name, b'x', 'raw')], 'the zip has an unsafe entry')
        self.refuses(['romfs/bdat/a.bdat', ('CON/', b'', 'raw')], 'the zip has an unsafe entry')   # a folder too
        self.refuses(['romfs/bdat/a.bdat', ('cheats/x.txt', b'/etc/passwd', 'link')], 'the zip has an unsafe entry')

    def test_other_game(self):
        # Atmosphere's layout names the title; another game's id refuses the zip, as in Setup
        self.installs(['atmosphere/contents/0100453019AA8000/romfs/bdat/a.bdat',
                       'atmosphere/contents/0100453019AA8000/mod.json'],
                      {'romfs/bdat/a.bdat': 'atmosphere/contents/0100453019AA8000/romfs/bdat/a.bdat',
                       'mod.json': 'atmosphere/contents/0100453019AA8000/mod.json'})
        names = ['atmosphere/contents/01006A800016E000/romfs/bdat/a.bdat']
        with self.assertRaises(mod_layout.LayoutError) as e:
            mod_layout.plan([Member(n, 'file', 1, True) for n in names])
        self.assertEqual(e.exception.id, 'mods.zip_other_game')
        self.refuses(names, 'the zip is a mod for another game')

    def test_deep_path(self):
        # 129 parts (a path of 128 parts would pass this check but not Windows' path length in the test's folder)
        self.refuses(['romfs/bdat/a.bdat', 'romfs/' + 'a/' * 127 + 'b.bdat'], 'the zip has a path that is too long')

    def test_name_not_utf8(self):
        # on Windows each such byte would become U+FFFD, so two such names would be one file
        z = self.tmp / 'raw.zip'
        with zipfile.ZipFile(z, 'w') as f:
            f.writestr('romfs/bdat/a.bdat', b'A')
            f.writestr('romfs/bdat/b.bdat', b'B')
        data = z.read_bytes().replace(b'a.bdat', b'\xff.bdat')   # the same length: the zip's offsets stay right
        z.write_bytes(data)
        out = self.tmp / 'out2'
        out.mkdir()
        r = subprocess.run([str(self.exe), str(z), str(out)], capture_output=True, text=True, env=self.env)
        self.assertEqual(r.stdout.strip(), 'error: the zip has an unsafe entry')

    def test_zip_without_root_files_unchanged(self):
        self.installs(['Mod/romfs/chr/np/a.wimdo', 'Mod/readme.txt'],
                      {'romfs/chr/np/a.wimdo': 'Mod/romfs/chr/np/a.wimdo'})


if __name__ == '__main__':
    unittest.main()
