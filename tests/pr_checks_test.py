"""tools/pr_checks.py on a scratch repository: two commits (a base and a change), then the findings of each check.
No game files.

    python tests/pr_checks_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools'))
import pr_checks  # noqa: E402

ROWS = 'CFG_ROW("ANISO", "graphics", "0", "0|2|4|8|16", LIVE)\nCFG_ROW("BLOOM", "graphics", "0", "0..100", LIVE)\n%s'
INI = '[graphics]\n# aniso = 0\n# bloom = 0\n%s'
PATCHES = '''set a XCX_A 0
set b XCX_B 0
site a main 100 b9400009 52800049
%s'''


class PrChecksTest(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix='pr-checks-'))
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.old_root, pr_checks.ROOT = pr_checks.ROOT, self.dir
        # Under GitHub Actions the tool also writes annotations and the job summary: not for these made-up findings.
        for name in ('GITHUB_ACTIONS', 'GITHUB_STEP_SUMMARY'):
            if name in os.environ:
                self.addCleanup(os.environ.__setitem__, name, os.environ.pop(name))
        self.addCleanup(setattr, pr_checks, 'ROOT', self.old_root)
        self.git('init', '-q')
        self.git('config', 'user.email', 'test@example.invalid')
        self.git('config', 'user.name', 'test')
        self.git('config', 'core.autocrlf', 'false')
        self.git('config', 'diff.noprefix', 'true')   # as a developer may have it set: the tool must not depend on it
        self.commit({'runtime/cfg_rows/graphics.inc': ROWS % '', 'xcx.ini.example': INI % '',
                     'recomp/patches-upd.txt': PATCHES % '', 'runtime/a.c': 'int a;\n'})
        self.base = self.git('rev-parse', 'HEAD').strip()

    def git(self, *args):
        return subprocess.run(['git', '-C', str(self.dir), *args], check=True, capture_output=True, text=True).stdout

    def commit(self, files):
        for name, text in files.items():
            p = self.dir / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text, encoding='utf-8', newline='\n')
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'change')

    def findings(self, files, check):
        self.commit(files)
        fx = pr_checks.Findings()
        pr_checks.CHECKS[check](self.base, self.git('rev-parse', 'HEAD').strip(), fx)
        return [(level, file, line, msg) for level, _, file, line, msg in fx.items]

    def test_a_second_set_on_a_site_is_a_warning(self):
        got = self.findings({'recomp/patches-upd.txt': PATCHES % 'site b main 100 b9400009 52800009\n'}, 'patches')
        self.assertEqual([(lv, line) for lv, _, line, _ in got], [('warning', 3), ('warning', 4)])
        self.assertIn('first in file order wins', got[0][3])

    def test_what_the_generator_refuses_is_an_error(self):
        got = self.findings({'recomp/patches-upd.txt': PATCHES % ('site a main 100 b9400009 52800009\n'
                                                                  'site b main 100 b9400008 52800009\n'
                                                                  'site b main 200 b9400009 52800009\n'
                                                                  'site a main 200 0b9400009 52800049\n')},
                            'patches')
        errors = sorted((line, msg.split(' ', 3)[3]) for lv, _, line, msg in got if lv == 'error')
        self.assertEqual([e[0] for e in errors], [4, 5])   # 0b9400009 is b9400009, as patches.py reads it
        self.assertIn('patched twice by set a', errors[0][1])
        self.assertIn('expects original b9400008', errors[1][1])

    def test_findings_the_base_has_are_left_out(self):
        self.commit({'recomp/patches-upd.txt': PATCHES % 'site b main 100 b9400009 52800009\n'})
        self.base = self.git('rev-parse', 'HEAD').strip()
        got = self.findings({'recomp/patches-upd.txt': '# moved down\n' + PATCHES % 'site b main 100 b9400009 52800009\n'},
                            'patches')
        self.assertEqual(got, [])

    def test_page_slots_read_by_two_sets(self):
        # ldr w8, [x8, #0x10] through @page:x8 in both sets: offset 0x10, 4 bytes
        got = self.findings({'recomp/patches-upd.txt': PATCHES % ('site a main 200 b9400009 @page:x8 b9401108\n'
                                                                  'site b main 300 b9400009 @page:x8 b9401108\n')},
                            'patches')
        slots = [msg for lv, _, _, msg in got if 'page slot' in msg]
        self.assertEqual(len(slots), 2)
        self.assertTrue(all('+0x10' in m for m in slots))

    def test_a_new_setting_row(self):
        got = self.findings({'runtime/cfg_rows/graphics.inc':
                             ROWS % 'CFG_ROW("ABLUR", "graphics", "80", "0..100", LIVE)\n',
                             'xcx.ini.example': INI % '# ablur = 50\n'}, 'settings')
        self.assertEqual(len(got), 1, got)
        self.assertIn('xcx.ini.example says "ablur = 50"', got[0][3])
        self.assertEqual(got[0][1:3], ('runtime/cfg_rows/graphics.inc', 3))

    def test_a_setting_missing_from_the_example(self):
        got = self.findings({'runtime/cfg_rows/look.inc': 'CFG_ROW("TINT", "graphics", "0", NULL, LIVE)\n'},
                            'settings')
        self.assertEqual(len(got), 1, got)
        self.assertIn('no "tint =" line', got[0][3])

    def test_rows_the_example_does_not_list(self):
        # test hook rows are read from the environment, and a row with no section has no place in xcx.ini
        got = self.findings({'runtime/cfg_rows/test_look.inc': 'CFG_ROW("TINT", "graphics", "0", NULL, LIVE)\n',
                             'runtime/cfg_rows/vk.inc': 'CFG_ROW("WAIT", NULL, "0", "0|1", RESTART)\n'},
                            'settings')
        self.assertEqual(got, [])

    def test_scan(self):
        got = self.findings({'runtime/a.c': 'int a;\n#ifdef _WIN32\nHANDLE h = CreateFileA(p);\n#else\n'
                                            'int fd = open(p, O_RDONLY);\nint fe = CreateFileA(p);\n#endif\n'
                                            'void f(char *d) { strcpy(d, "x"); }\n<<<<<<< HEAD\n'
                                            '++ b/x;\nvoid h(char *d) { strcpy(d, "x"); }\n',
                             'runtime/b c.c': 'void k(char *d) { strcpy(d, "x"); }\n',
                             'docs/a.md': 'A heading\n=======\n',
                             'tests/t.c': 'void g(char *d) { strcpy(d, "x"); }\n',
                             # vendored code, unmodified, is not ours to change
                             'third_party/lib/v.c': 'void v(char *d) { strcpy(d, "x"); }\n'}, 'scan')
        hits = sorted((lv, f, line) for lv, f, line, _ in got)
        self.assertEqual(hits, [('error', 'runtime/a.c', 9), ('warning', 'runtime/a.c', 3),
                                ('warning', 'runtime/a.c', 5), ('warning', 'runtime/a.c', 8),
                                ('warning', 'runtime/a.c', 11),   # an added "++ b/..." line is no file header
                                ('warning', 'runtime/b c.c', 1)])

    def test_main_exit_code(self):
        self.commit({'runtime/a.c': 'int a;\n>>>>>>> theirs\n'})
        self.assertEqual(pr_checks.main(['--base', self.base, '--only', 'scan']), 1)
        self.commit({'runtime/a.c': 'int a;\n'})
        self.assertEqual(pr_checks.main(['--base', self.base]), 0)


if __name__ == '__main__':
    unittest.main()
