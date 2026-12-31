"""The credits (tools/credits.py, runtime/credits.c): every setting row has a credit line, every credit line names a real row, value and
person, and the README's People section matches runtime/credits.inc. Then the same checks on small made-up row files,
so each problem is reported. No game files.

    python tests/credits_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import credits  # noqa: E402

PEOPLE = '''CREDIT_COLLABORATOR("alice", "The things alice built")
CREDIT_CONTRIBUTOR("bob", "The things bob built")
CREDIT_PROJECT("Some Recomp", "its authors")
'''
ROWS = '''// a made-up row file
CFG_ROW("MODE", "game", "off", "off|one|two|both", RESTART)
CFG_CREDIT("MODE", NULL, "alice", NULL)
CFG_CREDIT("MODE", "one", "alice|bob", "Some Recomp")
CFG_CREDIT_PARTS("MODE", "both", "one|two")
CFG_ROW("LEVEL", "game", "5", "0..10", LIVE)
CFG_CREDIT("LEVEL", NULL, "bob", NULL)
'''


# The made-up rows tests/credits_check.c reads (through a cfg_rows_list.h of the test's own).
CHECK_ROWS = '''CFG_ROW("ONE", "g", "0", "0|1", LIVE)
CFG_CREDIT("ONE", NULL, "alice", NULL)
CFG_ROW("THREE", "g", "0", "0|1", LIVE)
CFG_CREDIT("THREE", NULL, "alice|bob|carol", "Some Recomp")
CFG_ROW("NONE", "g", "0", "0|1", LIVE)
CFG_ROW("MODE", "g", "off", "off|one|two|both|none", LIVE)
CFG_CREDIT("MODE", NULL, "alice", NULL)
CFG_CREDIT("MODE", "one", "bob", NULL)
CFG_CREDIT_PARTS("MODE", "both", "one|two")
CFG_CREDIT_PARTS("MODE", "none", "two")
'''


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang'), as in tests/mods_manager_test.py
    given = os.environ.get('XCX_CLANG')
    found = (shutil.which(given) if given else None) or given or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


class CCheck(unittest.TestCase):
    def test_credits_c(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'credits'
        work.mkdir(parents=True, exist_ok=True)
        (work / 'rows.inc').write_text(CHECK_ROWS, encoding='utf-8')
        (work / 'cfg_rows_list.h').write_text('#include "rows.inc"\n', encoding='utf-8')
        exe = work / ('credits_check.exe' if os.name == 'nt' else 'credits_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                            '-I', str(work), '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'credits_check.c'),
                            '-o', str(exe)], check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


class Repo(unittest.TestCase):
    def test_repository(self):
        self.assertEqual(credits.problems(), [])

    def test_online_mode(self):
        # Online mode: the row, Simulated and Co-op are credited here (a co-op add-on's own credit wins over Co-op's
        # line, online_route.c); Hybrid as its parts.
        lines = {(k, v): (kind, by, extra) for _, _, kind, k, v, by, extra in credits.cfg_rows.credits()}
        self.assertIn(('ONLINE_MODE', None), lines)
        self.assertEqual(lines[('ONLINE_MODE', 'coop')][1], 'm90403|WarpedEdge|TechnoOerba')
        self.assertEqual(lines[('ONLINE_MODE', 'hybrid')], ('CREDIT_PARTS', None, 'coop|simulated'))


class Made(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / 'runtime' / 'cfg_rows').mkdir(parents=True)
        (self.dir / 'runtime' / 'credits.inc').write_text(PEOPLE, encoding='utf-8')
        self.rows(ROWS)
        (self.dir / 'README.md').write_text('# x\n\n' + credits.section(credits.people(self.inc())) + '\n',
                                            encoding='utf-8')

    def tearDown(self):
        shutil.rmtree(self.dir, ignore_errors=True)

    def inc(self):
        return self.dir / 'runtime' / 'credits.inc'

    def rows(self, text, name='a.inc'):
        (self.dir / 'runtime' / 'cfg_rows' / name).write_text(text, encoding='utf-8')

    def found(self):
        return credits.problems(self.dir / 'runtime', self.dir / 'README.md', self.inc(), self.dir / 'changelog')

    def entry(self, text, name='7.md'):
        (self.dir / 'changelog').mkdir(exist_ok=True)
        (self.dir / 'changelog' / name).write_text('area: Graphics\n' + text + '\n', encoding='utf-8')

    def test_clean(self):
        self.assertEqual(self.found(), [])

    def test_row_without_credit(self):
        self.rows(ROWS + 'CFG_ROW("NEW", "game", "0", "0|1", LIVE)\n')
        self.assertTrue(any('NEW has no credit line' in p for p in self.found()))

    def test_test_rows_need_none(self):
        self.rows('CFG_ROW("TEST_THING", NULL, "0", "0|1", LIVE)\n', 'test_x.inc')
        self.assertEqual(self.found(), [])

    def test_unknown_person(self):
        self.rows(ROWS.replace('"bob", NULL)', '"carol", NULL)'))
        self.assertTrue(any('"carol" is not a collaborator or contributor' in p for p in self.found()))

    def test_unknown_value(self):
        self.rows(ROWS.replace('"MODE", "one", "alice|bob"', '"MODE", "three", "alice|bob"'))
        self.assertTrue(any('has no value "three"' in p for p in self.found()))

    def test_bad_part(self):
        self.rows(ROWS.replace('"one|two")', '"one|both")'))
        self.assertTrue(any('part "both" is not another value' in p for p in self.found()))

    def test_credited_twice(self):
        self.rows(ROWS + 'CFG_CREDIT("MODE", NULL, "bob", NULL)\n')
        self.assertTrue(any('MODE is credited twice' in p for p in self.found()))

    def test_person_over_lines(self):
        # a long line goes on as adjacent C strings, as the compiler joins them
        self.inc().write_text(PEOPLE.replace('CREDIT_CONTRIBUTOR("bob", "The things bob built")',
                                             'CREDIT_CONTRIBUTOR("bob", "The things "\n              "bob built")'),
                              encoding='utf-8')
        self.assertIn(('bob', 'The things bob built'), credits.people(self.inc())['CONTRIBUTOR'])
        self.assertEqual(self.found(), [])

    def test_sorted(self):
        # the most commits first, each entry whole; equal and uncounted ones keep their order, the rest of the file too
        def c(name):
            return f'CREDIT_CONTRIBUTOR("{name}", "What {name} built")\n'
        dave = 'CREDIT_CONTRIBUTOR_AS("dave", "Davey", "What "\n              "dave built")\n'
        head, tail = 'CREDIT_COLLABORATOR("alice", "A")\n\n', '\nCREDIT_PROJECT("Some Recomp", "its authors")\n'
        count = credits.commits([{'login': 'Dave', 'contributions': 9}, {'login': 'alice', 'contributions': 50},
                                 {'name': 'Silent', 'contributions': 4}, {'name': 'who', 'contributions': 99}])
        self.assertEqual(count, {'dave': 9, 'alice': 50, 's-ilent': 4})
        text = head + c('bob') + c('carol') + c('s-ilent') + dave + tail
        self.assertEqual(credits.sorted_inc(text, count), head + dave + c('s-ilent') + c('bob') + c('carol') + tail)
        self.assertEqual(credits.sorted_inc(head + tail, count), head + tail)
        self.assertEqual(credits.sorted_inc(head + c('bob') + '  ' + c('s-ilent') + tail, count),   # an indented entry too
                         head + '  ' + c('s-ilent') + c('bob') + tail)
        with self.assertRaises(ValueError):
            credits.sorted_inc(head + c('bob') + '// a comment\n' + dave, count)

    def test_shown_name(self):
        # a contributor who goes by another name: both in the README, the GitHub name in row files and the changelog
        def named(shown):
            self.inc().write_text(PEOPLE.replace('CREDIT_CONTRIBUTOR("bob", ', f'CREDIT_CONTRIBUTOR_AS("bob", "{shown}", '),
                                  encoding='utf-8')
            sec = credits.section(credits.people(self.inc()))
            (self.dir / 'README.md').write_text(sec + '\n', encoding='utf-8')
            return sec
        self.assertIn('- [Bobby (bob on GitHub)](https://github.com/bob): The things bob built', named('Bobby'))
        self.entry('- A thing (#12, by bob)')
        self.assertEqual(self.found(), [])
        self.entry('- A thing (#12, by Bobby)')
        self.assertTrue(any(p.endswith('use their GitHub name, bob') for p in self.found()))
        self.rows(ROWS.replace('"bob", NULL)', '"Bobby", NULL)'))
        self.assertEqual(sum(p.endswith('use their GitHub name, bob') for p in self.found()), 2)
        self.rows(ROWS)
        self.entry('- A thing (#12, by bob)')
        for bad in ('', 'a|b', 'x' * 40):
            named(bad)
            self.assertTrue(any('the name bob goes by' in p for p in self.found()), bad)

    def test_shown_names_too_long_together(self):
        people = [f'p{i}' for i in range(5)]
        self.inc().write_text(PEOPLE + ''.join(f'CREDIT_CONTRIBUTOR_AS("{n}", "{n * 15}", "x")\n' for n in people),
                              encoding='utf-8')
        self.rows(ROWS.replace('"MODE", NULL, "alice", NULL', f'"MODE", NULL, "{"|".join(people)}", NULL'))
        self.assertTrue(any('go by are over 127 bytes' in p for p in self.found()))

    def test_listed_twice(self):
        self.inc().write_text(PEOPLE + 'CREDIT_CONTRIBUTOR_AS("bob", "Bobby", "Again")\n', encoding='utf-8')
        self.assertTrue(any('bob is listed twice' in p for p in self.found()))

    def test_changelog_names(self):
        # every name a changelog entry credits is a collaborator or contributor; issues, several names, the README skipped
        self.entry('- A thing (#12, by alice, bob and carol)')
        (self.dir / 'changelog' / 'README.md').write_text('- like this (by nobody)\n', encoding='utf-8')
        self.entry('- Another (#8, by bob)', '8.md')
        self.entry('- Fixed (by the way) in the middle, not credited', '9.md')
        self.entry('- With the report it answers (#10, #3, #4, by alice, bob, and dave)', '10.md')
        self.assertEqual(self.found(), [f'changelog/{where}: "{name}" built this but is not a collaborator or '
                                        'contributor in runtime/credits.inc: add a CREDIT_CONTRIBUTOR line for them'
                                        for where, name in (('10.md:2', 'dave'), ('7.md:2', 'carol'))])

    def test_bad_entries(self):
        # an entry that never closes, and a string line on its own, are refused like any other stray line
        for text in ('CREDIT_CONTRIBUTOR("carol", "Never "\n', '"a string alone"\n'):
            self.inc().write_text(PEOPLE + text, encoding='utf-8')
            with self.assertRaises(ValueError):
                credits.people(self.inc())

    def test_name_limits(self):
        for by in ('alice|', 'x' * 40, '|'.join(['alice'] * 17)):
            self.rows(ROWS.replace('"MODE", NULL, "alice", NULL', f'"MODE", NULL, "{by}", NULL'))
            self.assertTrue(any('at most 16 names' in p for p in self.found()), by)

    def test_credit_without_row(self):
        self.rows(ROWS + 'CFG_CREDIT("GONE", NULL, "alice", NULL)\n')
        self.assertTrue(any('GONE, which has no CFG_ROW' in p for p in self.found()))

    def test_readme_out_of_date(self):
        self.inc().write_text(PEOPLE + 'CREDIT_CONTRIBUTOR("carol", "New here")\n', encoding='utf-8')
        self.assertTrue(any('People section differs' in p for p in self.found()))

    def test_row_error_names_the_line(self):
        bad = 'CFG_ROW("X", "game", NULL, "0|1", LIVE)'
        self.rows(ROWS + bad + '\n')
        with self.assertRaises(credits.cfg_rows.RowError) as e:
            credits.cfg_rows.rows(self.dir / 'runtime')
        self.assertIn(bad, str(e.exception))

    def test_bad_people_line(self):
        self.inc().write_text(PEOPLE + 'CREDIT_SOMEONE("x", "y")\n', encoding='utf-8')
        with self.assertRaises(ValueError):
            self.found()


if __name__ == '__main__':
    unittest.main()
