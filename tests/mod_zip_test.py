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
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import archive, mod_layout  # noqa: E402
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

    def unpack(self, entries):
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
        r = subprocess.run([str(self.exe), str(z), str(out)], capture_output=True, text=True, env=self.env)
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
