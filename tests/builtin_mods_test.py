"""Built-in mods (docs/builtin-mods.md).

- runtime/builtin_mods.c through tests/builtin_mods_check.c, on made-up file lists: a first install (default off and
  default on), a part turned off by the player staying off (also when the record is lost), hand-edited and extra files
  put back as built, a deleted folder restored, a part the build no longer ships turned off and deleted (also by a
  build that ships none), links never followed, record lines that aren't ids or aren't ours left alone, many parts.
- tools/gen_builtin_mods.py: runtime/builtin_mods_files.inc is current, and every built-in mod in
  tools/data/builtin-mods/ says builtin = 1, default = on|off, a name and a description in English, Russian and
  Simplified Chinese (the menu languages).
- installer/mods.py: a built-in (one the game lists in builtin-mods.txt) is listed with its own description and can't
  be removed; a copied folder that says builtin = 1 is an ordinary mod.
Needs clang for the first part (MSYS2 UCRT64, or the llvm folder of XCX Setup on PATH).
"""
import configparser
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
from installer import mods  # noqa: E402
import gen_builtin_mods  # noqa: E402


def clang():
    env = os.environ.get('XCX_CLANG', '')   # a path, or a name on PATH (CI's Linux job says "clang")
    found = (shutil.which(env) if env else None) or env or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def fixture(files):
    """The C list builtin_mods.c includes, for files = [(mod, path, bytes)]."""
    out = []
    for i, (_, _, data) in enumerate(files):
        out.append(f'static const unsigned char builtin_file_{i}[] = {{{", ".join(str(b) for b in data) or ""}{", " if data else ""}0}};')
    out.append('static const BuiltinFile builtin_files[] = {')
    for i, (mod, path, _) in enumerate(files):
        out.append(f'    {{"{mod}", "{path}", builtin_file_{i}, sizeof builtin_file_{i} - 1}},')
    out += ['    {0, 0, 0, 0}', '};', f'#define BUILTIN_COUNT {len(files)}', '']
    return '\n'.join(out)


ON_INI = b'name = Test on\nbuiltin = 1\ndefault = on\n'
OFF_INI = b'name = Test off\nbuiltin = 1\ndefault = off\n'
BUILD_A = [('t.on', 'mod.json', b'{"id": "t.on"}'), ('t.on', 'library.ini', ON_INI),
           ('t.on', 'romfs/bdat/a.json', b'{"patch": true}'),
           ('t.off', 'mod.json', b'{"id": "t.off"}'), ('t.off', 'library.ini', OFF_INI),
           ('t.off', 'romfs/x/y.xpatch', b'XPAT\x01'), ('t.off', 'romfs/empty.txt', b'')]
BUILD_B = [f for f in BUILD_A if f[0] == 't.off']   # a later build that no longer ships t.on
BUILD_NONE = []
# More parts than the record held in 4 KB, with long ids.
MANY = [f'p{i:03d}.' + 'x' * 55 for i in range(80)]
BUILD_MANY = [f for mid in MANY for f in ((mid, 'mod.json', b'{}'), (mid, 'library.ini', OFF_INI))]


def link_dir(target, link):
    """A link to a folder: a junction on Windows (no rights needed), a symbolic link elsewhere."""
    if os.name == 'nt':
        import _winapi
        _winapi.CreateJunction(str(target), str(link))
    else:
        os.symlink(target, link, target_is_directory=True)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX Setup\'s llvm folder on PATH)')
class Installer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exes = {name: cls.compile(name, files) for name, files in
                    (('a', BUILD_A), ('b', BUILD_B), ('none', BUILD_NONE), ('many', BUILD_MANY))}

    @classmethod
    def compile(cls, name, files):
        d = Path(cls.build.name)
        inc = d / f'files_{name}.inc'
        inc.write_text(fixture(files), encoding='utf-8', newline='\n')
        exe = d / (f'builtin_mods_check_{name}' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':   # platform/linux.c's clipboard calls SDL, which these tests don't need (as cheats_state_test)
            sdl = d / 'sdl'
            (sdl / 'SDL3').mkdir(parents=True, exist_ok=True)
            (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
                '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (sdl / 'sdl_stub.c').write_text(
                '#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                        f'-I{rt / "platform"}', f'-DBUILTIN_MODS_FILES="{inc.as_posix()}"', *stub,
                        str(ROOT / 'tests/builtin_mods_check.c'), str(rt / f'platform/{plat}.c'),
                        str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
        return exe

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.mods = Path(self.tmp.name) / 'mods'

    def tearDown(self):
        self.tmp.cleanup()

    def run_build(self, name='a', env=None):
        r = subprocess.run([str(self.exes[name]), str(self.mods)], capture_output=True, text=True, timeout=60,
                           env=dict(os.environ, **(env or {})))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def enabled(self):
        p = self.mods / 'romfs-enabled.txt'
        return p.read_text(encoding='utf-8').split() if p.exists() else []

    def test_first_install(self):
        out = self.run_build()
        for mod, path, data in BUILD_A:
            self.assertEqual((self.mods / mod / path).read_bytes(), data, path)
        self.assertEqual(self.enabled(), ['t.on'])   # default on goes on; default off stays off
        self.assertIn('set t.on 1', out)
        self.assertEqual((self.mods / 'builtin-mods.txt').read_text(encoding='utf-8').split('\n')[1:3],
                         ['t.on', 't.off'])

    def test_choice_kept(self):
        self.run_build()
        (self.mods / 'romfs-enabled.txt').write_text('t.off\n', encoding='utf-8')   # the player swapped them
        out = self.run_build()
        self.assertEqual(self.enabled(), ['t.off'])
        self.assertFalse([line for line in out if line.startswith('set ')], out)

    def test_files_put_back(self):
        self.run_build()
        (self.mods / 't.on/romfs/bdat/a.json').write_bytes(b'{"patch": false}')   # hand-edited
        (self.mods / 't.on/romfs/bdat/extra.json').write_bytes(b'{}')             # added by hand
        (self.mods / 't.off/romfs/x/y.xpatch').unlink()                           # lost
        out = self.run_build()
        self.assertEqual((self.mods / 't.on/romfs/bdat/a.json').read_bytes(), b'{"patch": true}')
        self.assertFalse((self.mods / 't.on/romfs/bdat/extra.json').exists())
        self.assertEqual((self.mods / 't.off/romfs/x/y.xpatch').read_bytes(), b'XPAT\x01')
        self.assertEqual(out.count('reload'), 1)   # once, for both parts
        quiet = self.run_build()   # nothing to do: nothing written, nothing logged
        self.assertEqual(quiet, [])

    def test_deleted_folder_restored(self):
        self.run_build()
        shutil.rmtree(self.mods / 't.on')
        self.run_build()
        self.assertEqual((self.mods / 't.on/mod.json').read_bytes(), b'{"id": "t.on"}')
        self.assertEqual(self.enabled(), ['t.on'])

    def test_no_longer_shipped(self):
        self.run_build('a')
        out = self.run_build('b')
        self.assertFalse((self.mods / 't.on').exists())
        self.assertIn('set t.on 0', out)
        self.assertEqual(self.enabled(), [])
        self.assertTrue((self.mods / 't.off/mod.json').exists())

    def record(self):
        return (self.mods / 'builtin-mods.txt').read_text(encoding='utf-8').splitlines()[1:]

    def test_lost_record_keeps_choice(self):
        self.run_build()
        (self.mods / 'romfs-enabled.txt').write_text('', encoding='utf-8')   # the player turned t.on off
        (self.mods / 'builtin-mods.txt').unlink()
        out = self.run_build()
        self.assertEqual(self.enabled(), [])   # its folder is there: not a first install, default = on not applied
        self.assertFalse([line for line in out if line.startswith('set ')], out)
        self.assertEqual(self.record(), ['t.on', 't.off'])

    def test_record_lines_not_ours(self):
        self.run_build()
        hand = self.mods / 'by.hand'
        (hand / 'romfs').mkdir(parents=True)
        (hand / 'library.ini').write_text('name = By hand\n', encoding='utf-8')
        with open(self.mods / 'builtin-mods.txt', 'a', encoding='utf-8') as f:
            f.write('t.off.\nT.on\n../t.on\nby.hand\n')   # Windows reads "t.off." as t.off's folder
        out = self.run_build()
        self.assertEqual((self.mods / 't.off/romfs/x/y.xpatch').read_bytes(), b'XPAT\x01')
        self.assertTrue((self.mods / 't.on/mod.json').is_file())
        self.assertTrue((hand / 'library.ini').is_file())   # not a built-in's folder: it stays
        self.assertFalse([line for line in out if line.startswith('set ')], out)
        self.assertEqual(self.record(), ['t.on', 't.off'])

    def test_linked_part_folder(self):
        outside = Path(self.tmp.name) / 'outside'
        (outside / 'romfs' / 'bdat').mkdir(parents=True)
        (outside / 'romfs' / 'bdat' / 'a.json').write_bytes(b'theirs')
        (outside / 'romfs' / 'keep.txt').write_bytes(b'keep')
        self.mods.mkdir()
        link_dir(outside, self.mods / 't.on')
        out = self.run_build()
        self.assertEqual((outside / 'romfs' / 'bdat' / 'a.json').read_bytes(), b'theirs')
        self.assertEqual((outside / 'romfs' / 'keep.txt').read_bytes(), b'keep')
        self.assertFalse((outside / 'mod.json').exists())
        self.assertTrue(any('t.on is a link' in line for line in out), out)
        self.assertTrue((self.mods / 't.off/mod.json').is_file())   # the other part as usual

    def test_link_under_romfs(self):
        self.run_build()
        outside = Path(self.tmp.name) / 'outside'
        outside.mkdir()
        (outside / 'keep.txt').write_bytes(b'keep')
        link_dir(outside, self.mods / 't.on/romfs/linked')
        out = self.run_build()
        self.assertFalse(os.path.lexists(self.mods / 't.on/romfs/linked'), out)
        self.assertEqual((outside / 'keep.txt').read_bytes(), b'keep')

    def test_case_and_folder_in_place_of_a_file(self):
        self.run_build()
        bdat = self.mods / 't.on/romfs/bdat'
        (bdat / 'a.json').rename(bdat / 'A.json')   # same bytes, another case
        (self.mods / 't.off/romfs/x/y.xpatch').unlink()
        (self.mods / 't.off/romfs/x/y.xpatch').mkdir()   # a folder where the file belongs
        (self.mods / 't.off/romfs/x/y.xpatch/z').write_bytes(b'z')
        self.run_build()
        self.assertEqual((bdat / 'a.json').read_bytes(), b'{"patch": true}')
        self.assertEqual((self.mods / 't.off/romfs/x/y.xpatch').read_bytes(), b'XPAT\x01')

    def test_build_with_none(self):
        self.run_build('a')
        out = self.run_build('none')
        self.assertFalse((self.mods / 't.on').exists())
        self.assertFalse((self.mods / 't.off').exists())
        self.assertIn('set t.on 0', out)
        self.assertIn('set t.off 0', out)
        self.assertEqual(self.record(), [])

    def test_many_parts(self):
        self.run_build('many')
        self.assertEqual(self.record(), MANY)   # whole, past the 4 KB the record once had
        self.assertGreater((self.mods / 'builtin-mods.txt').stat().st_size, 4096)
        for mid in (MANY[0], MANY[41], MANY[-1]):
            self.assertTrue((self.mods / mid / 'romfs').is_dir())
        self.assertEqual(self.run_build('many'), [])

    def test_switched_off(self):
        self.assertEqual(self.run_build(env={'XCX_BUILTIN_MODS': '0'}), [])
        self.assertFalse(self.mods.exists())


class Sources(unittest.TestCase):
    def test_inc_current(self):
        r = subprocess.run([sys.executable, str(ROOT / 'tools/gen_builtin_mods.py'), '--check'], capture_output=True,
                           text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_every_builtin_described(self):
        for d in sorted(p for p in gen_builtin_mods.SOURCES.glob('*') if p.is_dir()):
            with self.subTest(mod=d.name):
                ini = configparser.ConfigParser(interpolation=None)
                ini.read_string('[m]\n' + (d / 'library.ini').read_text(encoding='utf-8'))
                m = ini['m']
                self.assertEqual(m.get('builtin'), '1')
                self.assertIn(m.get('default'), ('on', 'off'))
                for key in ('name', 'description', 'description.ru', 'description.zh-Hans'):
                    self.assertTrue(m.get(key, '').strip(), f'library.ini has no {key}')
                # The Mods tab's fields (runtime/mod_library.h ModLibRow): a longer text is not shown at all.
                for key, cap in (('description', 400), ('description.ru', 800), ('description.zh-Hans', 800)):
                    self.assertLess(len(m[key].encode('utf-8')), cap, f'{key} is too long for the Mods tab')
                manifest = json.loads((d / 'mod.json').read_text(encoding='utf-8'))
                self.assertEqual(manifest.get('id'), d.name)
                # used whole or not at all (docs/mod-all-or-nothing.md): never half a part after a game update
                self.assertIs(manifest.get('all_or_nothing'), True, 'mod.json lacks "all_or_nothing": true')


class Setup(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self.tmp.name)
        part = self.dest / 'mods' / 'classic.test'
        (part / 'romfs').mkdir(parents=True)
        (part / 'library.ini').write_text('name = Classic: Test\nauthor = Someone\nbuiltin = 1\ndescription = What it does.\n'
                                          'description.ru = Что он делает.\n', encoding='utf-8')
        hand = self.dest / 'mods' / 'by.hand'   # a copy of a built-in: its library.ini still says builtin = 1
        (hand / 'romfs').mkdir(parents=True)
        (hand / 'library.ini').write_text('name = Copy\nbuiltin = 1\n', encoding='utf-8')
        # what the game wrote at its last start (runtime/builtin_mods.c)
        (self.dest / 'mods' / 'builtin-mods.txt').write_text('# comment\nclassic.test\n', encoding='utf-8')

    def tearDown(self):
        self.tmp.cleanup()

    def test_listed_with_its_description(self):
        rows = {r['id']: r for r in mods.installed(self.dest)}
        self.assertTrue(rows['classic.test']['builtin'])
        self.assertEqual(rows['classic.test']['descriptions'], {'en': 'What it does.', 'ru': 'Что он делает.'})
        self.assertEqual(rows['classic.test']['author'], 'Someone')
        self.assertEqual({r['id']: r['author'] for r in mods.status(self.dest, [])}['classic.test'], 'Someone')
        self.assertFalse(rows['by.hand']['builtin'])
        self.assertTrue(mods.is_builtin(self.dest, 'classic.test'))
        self.assertFalse(mods.is_builtin(self.dest, 'by.hand'))

    def test_not_removed(self):
        with self.assertRaises(mods.ModError) as e:
            mods.remove(self.dest, 'classic.test')
        self.assertEqual(e.exception.id, 'mods.builtin')
        self.assertTrue((self.dest / 'mods' / 'classic.test').is_dir())
        mods.remove(self.dest, 'by.hand')
        self.assertFalse((self.dest / 'mods' / 'by.hand').exists())


if __name__ == '__main__':
    unittest.main()
