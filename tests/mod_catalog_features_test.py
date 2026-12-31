"""Our own mods in the list of mods: their row is their folder's (docs/mod-folders.md), and their code adds whether it can run
on this game build (runtime/mod_catalog_features.h). Target Lines stands for them.

    python tests/mod_catalog_features_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_source_check.c as tests/mod_catalog_card_test.py does, plus what Target Lines declares.
"""
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod_catalog_card_test as card_test   # noqa: E402
from side_by_side import load_tests  # noqa: E402, F401

ROOT = card_test.ROOT


@unittest.skipUnless(card_test.clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogFeaturesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exe = card_test.build_source_check(Path(cls.build.name), ['runtime/catalog_feature_target_lines.c'])

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def run_check(self, lang, *cmds, folders=None, lib='', env=None):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        mods, settings = Path(tmp.name) / 'mods', Path(tmp.name) / 'mod-settings'
        mods.mkdir()
        settings.mkdir()
        (mods / 'lib.tsv').write_text(lib, encoding='utf-8')
        for name, files in (folders or {}).items():
            for rel, text in files.items():
                (mods / name / rel).parent.mkdir(parents=True, exist_ok=True)
                (mods / name / rel).write_text(text, encoding='utf-8')
        cmd_file = Path(tmp.name) / 'commands.txt'
        cmd_file.write_text('\n'.join(cmds) + '\n', encoding='utf-8', newline='\n')
        r = subprocess.run([str(self.exe), str(mods), str(settings), lang, '@' + str(cmd_file)],
                           capture_output=True, text=True, encoding='utf-8', timeout=60,
                           env={**os.environ, 'OURS': 'target-lines', **(env or {})})   # as builtin_mods.c marks it
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn('timeout', r.stdout)
        return r.stdout

    rows = staticmethod(card_test.ModCatalogCardTest.rows)
    settings_of = staticmethod(card_test.ModCatalogCardTest.settings_of)

    FOLDER = {
        'mod.json': json.dumps({
            'id': 'target-lines', 'version': '3', 'features': ['target-lines'], 'scope': 'save', 'coop': 'local',
            'card': {'author': 'TechnoOerba', 'tagline': 'From the folder', 'points': ['a'], 'category': 'battle', 'hue': 9,
                     'cover': 'pictures/cover.jpg', 'gallery': ['pictures/1.jpg'],
                     'text': {'fr': {'name': 'Lignes du dossier', 'tagline': 'Du dossier'}}}})}
    LIB = 'target-lines\tromfs\t1\t1\t0\t\tLines of the folder\tTechnoOerba\t3\tdesc\t\t\t\t\t\t\t\n'

    def moved(self, lang, *cmds):
        return self.run_check(lang, *cmds, folders={'target-lines': self.FOLDER}, lib=self.LIB)

    def test_a_moved_feature_is_its_folder(self):
        out = self.moved('en', 'rows', 'switch:target-lines:0', 'rows')
        rows = self.rows(out)
        self.assertEqual(sum(x.startswith('row target-lines|') for x in out.splitlines()), 2)   # one a set: no second row
        f = rows['target-lines']
        self.assertEqual((f['name'], f['version'], f['tagline'], f['hue']), ('Lines of the folder', '3', 'From the folder', '9'))
        self.assertEqual((f['cover'], f['shots']), ('pictures/cover.jpg', 'pictures/1.jpg'))
        self.assertEqual((f['scope'], f['coop'], f['applies']), ('1', '1', '0'))   # no game files: at once
        self.assertEqual((f['on'], 'P' in f['flags']), ('0', False))   # the switch is the library's, not xcx.ini's
        self.assertIn('B', f['flags'])
        self.assertNotIn('R', f['flags'])

    def test_a_moved_features_name_is_translated(self):
        out = self.moved('fr', 'rows', 'search:lines of')
        f = self.rows(out)['target-lines']
        self.assertEqual((f['name'], f['tagline']), ('Lignes du dossier', 'Du dossier'))
        self.assertIn('\nsearch target-lines', out)   # the English name still finds it

    def test_a_moved_feature_the_game_cant_run(self):
        out = self.moved('en', 'nohooks', 'rows')
        self.assertEqual(self.rows(out)['target-lines']['health'], '2:Needs game version 2.0.0.')

    def test_somebody_elses_mod_in_a_folder_of_that_name(self):
        theirs = self.LIB.replace('romfs\t1\t1\t0', 'romfs\t1\t0\t0')
        out = self.run_check('en', 'nohooks', 'rows', folders={'target-lines': self.FOLDER}, lib=theirs)
        self.assertEqual(self.rows(out)['target-lines']['health'], '0:')   # what our code needs says nothing of it

    def test_core_is_ours_to_say(self):
        """The mark that puts a mod in the Core collection (builtin_mods_core): on our own folder, not on somebody's with its id."""
        for lib, want in ((self.LIB, 'C'), (self.LIB.replace('romfs\t1\t1\t0', 'romfs\t1\t0\t0'), '')):
            out = self.run_check('en', 'facts', folders={'target-lines': self.FOLDER}, lib=lib, env={'CORE': 'target-lines'})
            self.assertIn(f'facts target-lines|||{want}\n', out)
        self.assertIn('facts target-lines|||\n', self.moved('en', 'facts'))   # one of ours that isn't core

    def test_a_moved_feature_whose_folder_is_gone(self):
        out = self.run_check('en', 'rows', lib='another\tromfs\t0\t0\t0\t\tM\n')
        self.assertEqual(sorted(self.rows(out)), ['another'])   # its code alone makes no row


if __name__ == '__main__':
    unittest.main()
