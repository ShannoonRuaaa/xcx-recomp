"""tools/build_game.py: no build rule puts a list of files on its command line.

Windows caps a command line at 32,767 characters. With --out outside the checkout every object is listed by its full
path, so a few hundred of them can pass that, and Ninja then fails with "CreateProcess: The parameter is incorrect". A
rule that takes many files reads them from a response file. The test writes the build.ninja of each kind
of build and looks at every rule used with more than one file. No compiler, Ninja or game files needed.
"""
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_game  # noqa: E402


def rules(text):
    """{rule: {variable: value}} of a build.ninja."""
    out, rule = {}, None
    for line in text.splitlines():
        if line.startswith('rule '):
            rule = out.setdefault(line[5:], {})
        elif rule is not None and line.startswith('  '):
            key, _, value = line.strip().partition(' = ')
            rule[key] = value
        else:
            rule = None
    return out


def most_inputs(text):
    """{rule: the most files one of its build lines takes} (what follows | is a dependency, not in $in)."""
    out = {}
    for line in text.splitlines():
        m = re.match(r'build .*?[^$]: (\S+) (.*)', line)
        if m:
            files = re.split(r'(?<!\$) ', m[2].split(' | ')[0].strip())
            out[m[1]] = max(out.get(m[1], 0), len(files))
    return out


class ManyFilesGoThroughAResponseFile(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx rules ')
        self.addCleanup(tmp.cleanup)
        self.out = Path(tmp.name)
        deps, build_game.DEPS = build_game.DEPS, self.out / 'deps'   # else the Vulkan Memory Allocator is looked up
        self.addCleanup(setattr, build_game, 'DEPS', deps)

    def check(self, rule, **kind):
        text, objs, _ = build_game.ninja_file(self.out / 'gen', self.out, {}, 1, **kind)
        known, used = rules(text), most_inputs(text)
        self.assertEqual(used[rule], sum(len(o) for o in objs.values()))
        for name, files in used.items():
            if files > 1 and name != 'phony':
                with self.subTest(rule=name, files=files):
                    self.assertNotRegex(known[name]['command'], r'\$(in\b|\{in\})')
                    self.assertIn('@$out.rsp', known[name]['command'])
                    self.assertEqual(known[name]['rspfile'], '$out.rsp')
                    self.assertEqual(known[name]['rspfile_content'], '$in_newline')

    def test_whole_build(self):
        self.check('link')

    def test_runtime_library(self):
        self.check('ar', make_lib=True)

    def test_build_on_a_runtime_library(self):
        self.check('link_lib', runtime_lib=self.out / build_game.LIB_NAME)


class LiftedLdScript(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx lifted ')
        self.addCleanup(tmp.cleanup)
        self.out = Path(tmp.name)
        deps, build_game.DEPS = build_game.DEPS, self.out / 'deps'
        self.addCleanup(setattr, build_game, 'DEPS', deps)

    def test_lifted_ld_text_structure_and_escaping(self):
        path = self.out / 'SD, 1TB #1' / 'café|日本語' / '[a]&b@c%d<e>`f'
        text = build_game.lifted_ld_text({'main': ['a'], 'subsdk0': ['b']}, path)
        self.assertIn('.text.lifted : ALIGN(64)', text)
        self.assertIn('} INSERT AFTER .text;', text)
        self.assertIn('.text.hot : ALIGN(64)', text)
        self.assertIn('} INSERT BEFORE .text;', text)
        self.assertLess(text.index('.text.lifted'), text.index('.text.hot'))
        # Globs must stay unquoted; unsafe ASCII and multi-byte UTF-8 are replaced 1:1 per raw byte with '?'.
        self.assertNotIn('"', text)
        self.assertNotIn('#', text)
        self.assertNotIn('|', text)
        self.assertNotIn('runtime', text)
        expected_glob = ''.join(
            chr(b) if b in build_game.LD_GLOB_SAFE else '?'
            for b in __import__('os').fsencode(build_game.flag_path(path / 'obj'))
        )
        self.assertIn(f'    {expected_glob}/main/*.o(.text.hot .text.hot.*)', text)
        self.assertIn(f'    {expected_glob}/subsdk0/*.o(.text.*)', text)
        # Band order: hot -> warm -> unlikely -> catch-all, and main + subsdk0 in every band.
        lines = [l for l in text.splitlines() if f'{expected_glob}/main/*.o(' in l]
        self.assertEqual(len(lines), 4)
        self.assertIn('.text.hot', lines[0])
        self.assertIn('.text.unknown', lines[1])
        self.assertIn('.text.unlikely', lines[2])
        self.assertIn('(.text.*)', lines[3])

    def test_ninja_file_emits_lifted_ld_only_for_linux_module_links(self):
        win_orig = build_game.WIN
        self.addCleanup(setattr, build_game, 'WIN', win_orig)
        mods = {'main': [self.out / 'gen' / 'main' / 'main_0000.c']}
        build_game.WIN = False
        out_dir = self.out / 'with, comma'
        text, _, _ = build_game.ninja_file(self.out / 'gen', out_dir, mods, 1)
        ld = out_dir / 'lifted.ld'
        self.assertTrue(ld.is_file())
        self.assertIn(f'-T {build_game.cmd_path(ld)}', text)
        self.assertNotIn('-Wl,-T,', text)
        self.assertIn(f' | {build_game.ninja_path(ld)}', text)
        # write_if_changed leaves mtime alone when inputs match.
        mtime = ld.stat().st_mtime_ns
        build_game.ninja_file(self.out / 'gen', out_dir, mods, 1)
        self.assertEqual(ld.stat().st_mtime_ns, mtime)
        # runtime_lib (link_lib) keeps both runtime_lib and lifted.ld as implicit deps.
        rlib = self.out / build_game.LIB_NAME
        text_lib, _, _ = build_game.ninja_file(self.out / 'gen', out_dir, mods, 1, runtime_lib=rlib)
        self.assertIn(f' | {build_game.ninja_path(rlib)} {build_game.ninja_path(ld)}', text_lib)
        # Empty modules or make_lib omit lifted.ld.
        for label, kw in (('empty_dict', {'mods': {}}),
                          ('empty_lists', {'mods': {'main': []}}),
                          ('make_lib', {'mods': mods, 'make_lib': True})):
            with self.subTest(case=label):
                sub = self.out / label
                t, _, _ = build_game.ninja_file(self.out / 'gen', sub, kw['mods'], 1,
                                                make_lib=kw.get('make_lib', False))
                self.assertFalse((sub / 'lifted.ld').exists())
                self.assertNotIn('lifted.ld', t)
        # Windows never emits lifted.ld.
        build_game.WIN = True
        w_out = self.out / 'win'
        wt, _, _ = build_game.ninja_file(self.out / 'gen', w_out, mods, 1)
        self.assertFalse((w_out / 'lifted.ld').exists())
        self.assertNotIn('lifted.ld', wt)


if __name__ == '__main__':
    unittest.main()
