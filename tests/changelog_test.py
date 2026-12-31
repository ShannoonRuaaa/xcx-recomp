"""tools/gather_changelog.py groups the changelog/<PR>.md files into release notes and keeps CHANGELOG.md in order.

Also checks the repository's own changelog/ folder, so a pull request with a malformed file fails here. No game files.

    python tests/changelog_test.py
"""
import io
import shutil
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import gather_changelog as gc  # noqa: E402


class Folder:
    """A temporary changelog folder with the given {file name: text}."""

    def __init__(self, files):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name) / 'changelog'
        self.dir.mkdir()
        (self.dir / 'README.md').write_text('# How to\narea: not an entry\n', encoding='utf-8')
        for name, text in files.items():
            (self.dir / name).write_text(text, encoding='utf-8')
        self.changelog = Path(self.tmp.name) / 'CHANGELOG.md'
        self.mods = Path(self.tmp.name) / 'mods'   # none: the shipped ones have their own test below

    def run(self, *args):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = gc.main(['--dir', str(self.dir), '--changelog', str(self.changelog), '--mods', str(self.mods),
                            '--notes', str(self.changelog.with_name('release-notes.json')), *args])
        return code, out.getvalue(), err.getvalue()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.tmp.cleanup()


class GatherTest(unittest.TestCase):
    FILES = {
        '261.md': 'area: Graphics\n- A Bloom setting on the Graphics tab (#261, by TechnoOerba)\n',
        '240.md': 'area: crashes\n\n- Crash when skipping the cutscene after the first New Game choice (#240, #172)\n',
        '212.md': 'area: Setup and install\n- Play from Setup (#212)\n- A Linux `.tar.gz` next to the AppImage (#212, by A, B)\n',
        '230.md': 'area: Graphics\n- Fullscreen gets the whole monitor (#230, #148, by A and B)\n',
        '276.md': 'area: Internal\n- A dev-only state setter (XCX_DEV_STATE) (#276)\n',
        '280.md': 'area: Documentation\n- The Bloom page shows each amount (#280, by A)\n',
    }

    def test_groups_by_area_in_release_order(self):
        with Folder(self.FILES) as f:
            code, out, _ = f.run()
        self.assertEqual(code, 0)
        self.assertEqual(out, (
            '**Crashes**\n'
            '- Crash when skipping the cutscene after the first New Game choice (#240, #172)\n\n'
            '**Graphics**\n'
            '- Fullscreen gets the whole monitor (#230, #148, by A and B)\n'
            '- A Bloom setting on the Graphics tab (#261, by TechnoOerba)\n\n'
            '**Setup and install**\n'
            '- Play from Setup (#212)\n'
            '- A Linux `.tar.gz` next to the AppImage (#212, by A, B)\n\n'
            + gc.CONTRIBUTORS_HINT + '\n\n'
            '<!-- xcx: window end -->\n\n'
            '<details>\n'
            '<summary>All documentation and internal changes</summary>\n\n'
            '**Documentation**\n'
            '- The Bloom page shows each amount (#280, by A)\n\n'
            '**Internal**\n'
            '- A dev-only state setter (XCX_DEV_STATE) (#276)\n\n'
            '</details>\n\n'))   # the empty line keeps a heading pasted below a heading

    def test_release_page_without_hidden_changes(self):
        # the marker alone: the list of pull requests GitHub adds below it stays out of the game's window too
        with Folder({'5.md': 'area: Mods\n- Five (#5)\n'}) as f:
            _, out, _ = f.run()
        self.assertEqual(out, '**Mods**\n- Five (#5)\n\n<!-- xcx: window end -->\n')

    def test_the_game_knows_the_marker(self):
        word = gc.WINDOW_END.removeprefix('<!-- xcx: ').removesuffix(' -->')
        self.assertIn(f'find_marker(body, "{word}")', (ROOT / 'runtime/update_check.c').read_text(encoding='utf-8'))
        for page in ('changelog/README.md', 'docs/in-game-updates.md', 'docs/installer.md'):
            self.assertIn(f'`{gc.WINDOW_END}`', (ROOT / page).read_text(encoding='utf-8'))

    def test_release_page_with_only_hidden_changes(self):
        with Folder({'6.md': 'area: Internal\n- Six (#6)\n'}) as f:
            _, out, _ = f.run()
        self.assertTrue(out.startswith(gc.CONTRIBUTORS_HINT + '\n\n' + gc.WINDOW_END + '\n\n<details>\n'))
        self.assertNotIn('**Documentation**', out)

    def test_pr_order_is_numeric(self):
        with Folder({'99.md': 'area: Mods\n- Ninety-nine (#99)\n', '100.md': 'area: Mods\n- One hundred (#100)\n'}) as f:
            _, out, _ = f.run()
        self.assertLess(out.index('Ninety-nine'), out.index('One hundred'))

    def test_bad_files_are_all_named(self):
        bad = {
            'bloom.md': 'area: Graphics\n- x\n',
            '261.txt': 'area: Graphics\n- x\n',
            '1.md': 'area: Sound\n- x\n',
            '2.md': '- no area line\n',
            '3.md': 'area: Graphics\n',
            '4.md': 'area: Graphics\nA line without the dash.\n',
            '5.md': 'area: Graphics\n- one\n- two\n- three\n',
            '007.md': 'area: Graphics\n- x\n',
            '8.md': 'area: Graphics\n- A full stop after the brackets (#8).\n',
        }
        with Folder(bad) as f:
            code, out, err = f.run('--check')
        self.assertEqual(code, 1)
        self.assertEqual(out, '')
        for needle in ('bloom.md: the file name', '261.txt: the file name', 'unknown area "Sound"',
                       '2.md: the first line', '3.md: no change lines', '4.md: each change', '5.md: 3 change lines',
                       '007.md: the file name', '8.md: the brackets end the line'):
            self.assertIn(needle, err)

    def test_own_number_is_first(self):
        # the refused ending, and the one the error says to type
        for bad, want in (('', '(#722, by <GitHub name>)'),
                          (' (by s-ilent)', '(#722, by s-ilent)'),
                          (' (#396, by A and B)', '(#722, #396, by A and B)'),
                          (' (#690, #722, by A)', '(#722, #690, by A)'),
                          (' (#7220, by A)', '(#722, #7220, by A)'),
                          (' (#690)', '(#722, #690, by <GitHub name>)'),
                          (' (722, by A)', '(#722, by A)'),
                          (' (#722 by A)', '(#722, by A)'),
                          (' (#722, by )', '(#722, by <GitHub name>)'),
                          (' (#722, by A).', '(#722, by A)'),
                          (' (#722, by A, #690)', '(#722, #690, by A)'),
                          (' (by A and B, #396)', '(#722, #396, by A and B)'),
                          (' (by #690, A)', '(#722, #690, by A)'),
                          (' (fixes #690, by A)', '(#722, #690, by A)'),
                          (' (#690 and #691, by A)', '(#722, #690, #691, by A)'),
                          (' (PR #722; By A)', '(#722, by A)'),
                          (' (#722, #722, by A)', '(#722, by A)'),
                          (' (by A) (#722)', '(#722, by A)'),
                          (' (by A) (#690)', '(#722, #690, by A)'),
                          (' (#690) (#722, by A)', '(#722, #690, by A)'),
                          (' (#690, 691, by A)', '(#722, #690, #691, by A)'),
                          (' (XCX_DEV_STATE)', '(#722, by <GitHub name>)'),
                          (' (sped up by 3x)', '(#722, by <GitHub name>)'),
                          (' (#722, by A) and more', '(#722, by <GitHub name>)')):
            with self.subTest(bad=bad), Folder({'722.md': f'area: Mods\n- A change{bad}\n'}) as f:
                code, out, err = f.run('--check')
                self.assertEqual((code, out), (1, ''))
                self.assertIn('722.md: ', err)
                self.assertIn(f': "{want}"', err)
                self.assertEqual('never for a design issue' in err, want.count('#') > 1)
                f.dir.joinpath('722.md').write_text(f'area: Mods\n- A change {want}\n', encoding='utf-8')
                self.assertEqual(f.run('--check'), (0, '', ''))   # what the error says passes

    def test_accepted_endings(self):
        for good in ('(#722, by ulvvi)', '(#722, #690, by ulvvi and TechnoOerba)', '(#722, #690, #691, by A, B and C)',
                     '(XCX_DEV_STATE) (#722, by A)', '(#722)', '(#722, #690)'):   # no "by": the maintainer's own lines
            with self.subTest(good=good), Folder({'722.md': f'area: Mods\n- A change {good}\n'}) as f:
                self.assertEqual(f.run('--check'), (0, '', ''))

    def test_every_bad_line_of_a_file_is_named(self):
        with Folder({'8.md': 'area: Mods\n- One (by A)\n- Two (by B)\n'}) as f:
            err = f.run('--check')[2]
        self.assertIn('8.md: ', err.splitlines()[1])
        self.assertIn('"(#8, by A)"', err.splitlines()[0])
        self.assertIn('"(#8, by B)"', err.splitlines()[1])

    def test_released_sections_keep_their_older_endings(self):
        old = '\n## 0.1.22 (2026-11-20)\n\n**Crashes**\n- No number (by A)\n- An issue (#3, by B)\n- Bare.\n'
        with Folder({'5.md': 'area: Mods\n- Five (#5, by A)\n'}) as f:
            f.changelog.write_text(gc.CHANGELOG_HEADER + old, encoding='utf-8')
            self.assertEqual(f.run('--release', '0.1.23', '--date', '2026-12-01')[0], 0)
            self.assertTrue(f.changelog.read_text(encoding='utf-8').endswith(old))

    def test_leading_zero_and_plain_name_cannot_count_twice(self):
        with Folder({'7.md': 'area: Mods\n- Seven (#7)\n', '007.md': 'area: Mods\n- Seven again\n'}) as f:
            code, out, err = f.run()
        self.assertEqual((code, out), (1, ''))
        self.assertIn('007.md: the file name', err)

    def test_bad_date_is_refused(self):
        with Folder(self.FILES) as f:
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                gc.main(['--dir', str(f.dir), '--changelog', str(f.changelog), '--release', '0.1.23',
                         '--date', '29.11.2026'])
            self.assertFalse(f.changelog.exists())

    def test_missing_folder_is_reported(self):
        with Folder({}) as f:
            missing = f.dir.parent / 'nowhere'
            out2, err2 = io.StringIO(), io.StringIO()
            with redirect_stdout(out2), redirect_stderr(err2):
                code2 = gc.main(['--dir', str(missing), '--changelog', str(f.changelog)])
        self.assertEqual(code2, 1)
        self.assertIn('No changelog folder', err2.getvalue())

    def test_check_passes_quietly(self):
        with Folder(self.FILES) as f:
            self.assertEqual(f.run('--check'), (0, '', ''))
            self.assertEqual(len(list(f.dir.glob('*.md'))), 7)

    def test_bom_crlf_and_other_languages(self):
        line = '- Русский — menu (#7, #58)'
        with Folder({}) as f:
            (f.dir / '7.md').write_bytes(('﻿area: Game and menus\r\n' + line + '\r\n').encode('utf-8'))
            code, out, _ = f.run()
        self.assertEqual(code, 0)
        self.assertEqual(out, '**Game and menus**\n' + line + '\n\n' + gc.WINDOW_END + '\n')

    def test_release_prepends_and_deletes(self):
        with Folder(self.FILES) as f:
            f.changelog.write_text(gc.CHANGELOG_HEADER + '\n## 0.1.22 (2026-11-20)\n\n**Crashes**\n- Old.\n',
                                   encoding='utf-8')
            code, out, err = f.run('--release', '0.1.23', '--date', '2026-12-01')
            self.assertEqual(code, 0)
            self.assertIn('**Graphics**', out)
            self.assertIn('<details>', out)
            self.assertIn('deleted 6 changelog files', err)
            self.assertEqual(sorted(p.name for p in f.dir.iterdir()), ['README.md', 'releases'])
            text = f.changelog.read_text(encoding='utf-8')
        self.assertTrue(text.startswith(gc.CHANGELOG_HEADER))
        self.assertLess(text.index('## 0.1.23 (2026-12-01)'), text.index('## 0.1.22 (2026-11-20)'))
        self.assertIn('- Play from Setup (#212)\n', text)
        self.assertIn('**Documentation**\n- The Bloom page shows each amount (#280, by A)\n\n'
                      '**Internal**\n- A dev-only state setter (XCX_DEV_STATE) (#276)\n', text)
        self.assertNotIn('<!--', text)

    def test_release_creates_changelog(self):
        with Folder({'5.md': 'area: Mods\n- Five (#5)\n'}) as f:
            f.run('--release', '0.2.0', '--date', '2027-01-02')
            text = f.changelog.read_text(encoding='utf-8')
        self.assertEqual(text, gc.CHANGELOG_HEADER + '\n## 0.2.0 (2027-01-02)\n\n**Mods**\n- Five (#5)\n')

    def test_release_refuses_a_version_it_has(self):
        with Folder({'5.md': 'area: Mods\n- Five (#5)\n'}) as f:
            f.changelog.write_text(gc.CHANGELOG_HEADER + '\n## 0.2.0 (2027-01-02)\n\n**Mods**\n- Old.\n',
                                   encoding='utf-8')
            before = f.changelog.read_text(encoding='utf-8')
            code, _, err = f.run('--release', '0.2.0')
            self.assertEqual(code, 1)
            self.assertIn('already has a section for 0.2.0', err)
            self.assertEqual(f.changelog.read_text(encoding='utf-8'), before)
            self.assertTrue((f.dir / '5.md').exists())

    def test_bad_file_stops_release_before_any_change(self):
        with Folder({'5.md': 'area: Mods\n- Five (#5)\n', '6.md': 'area: Nope\n- Six.\n'}) as f:
            code, _, _ = f.run('--release', '0.2.0')
            self.assertEqual(code, 1)
            self.assertFalse(f.changelog.exists())
            self.assertTrue((f.dir / '5.md').exists())

    def test_bad_arguments(self):
        with Folder({'5.md': 'area: Mods\n- Five (#5)\n'}) as f:
            for args in (['--date', '2027-01-02'], ['--release', 'v0.2.0']):
                with self.assertRaises(SystemExit) as cm:
                    f.run(*args)
                self.assertEqual(cm.exception.code, 2)
            self.assertFalse(f.changelog.exists())
            self.assertTrue((f.dir / '5.md').exists())

    def test_empty_folder(self):
        with Folder({}) as f:
            self.assertEqual(f.run()[0], 0)
            self.assertEqual(f.run('--release', '0.2.0')[0], 1)
            self.assertFalse(f.changelog.exists())


@unittest.skipUnless(shutil.which('git'), 'git not on PATH')
class SinceTest(unittest.TestCase):
    """--since against a tag in a scratch repository."""

    def git(self, *args):
        subprocess.run(['git', '-C', str(self.repo), '-c', 'user.name=t', '-c', 'user.email=t@example.com', *args],
                       check=True, capture_output=True)

    # Long enough that git's rename detection pairs the two files.
    BLOOM = 'A Bloom setting on the Graphics tab, with an amount from off to strong, for the sky and lamps'

    def test_new_since_a_tag(self):
        with Folder({'250.md': f'area: Graphics\n- {self.BLOOM} (#250)\n',
                     '251.md': 'area: Mods\n- Older (#251)\n'}) as f:
            self.repo = f.dir.parent
            self.git('init', '-q')
            self.git('add', '.')
            self.git('commit', '-q', '-m', 'one')
            self.git('tag', 'test-1')
            # A release deleted 250.md and 251.md. 280.md is worded like 250.md (git would call that a rename),
            # 281.md is committed, 282.md is not even added.
            (f.dir / '250.md').unlink()
            (f.dir / '251.md').unlink()
            (f.dir / '280.md').write_text(f'area: Graphics\n- {self.BLOOM} (#280)\n', encoding='utf-8')
            (f.dir / '281.md').write_text('area: Crashes\n- Committed (#281)\n', encoding='utf-8')
            self.git('add', '-A')
            self.git('commit', '-q', '-m', 'two')
            (f.dir / '282.md').write_text('area: Crashes\n- Untracked (#282)\n', encoding='utf-8')
            code, out, _ = f.run('--since', 'test-1')
            self.assertEqual(code, 0)
            self.assertEqual(out, '**Crashes**\n- Committed (#281)\n- Untracked (#282)\n\n'
                                  f'**Graphics**\n- {self.BLOOM} (#280)\n\n' + gc.WINDOW_END + '\n')
            # a test build's notes list the hidden areas too, without the reminder that is for releases
            (f.dir / '283.md').write_text('area: Internal\n- A hook (#283)\n', encoding='utf-8')
            _, out, _ = f.run('--since', 'test-1')
            self.assertIn(gc.WINDOW_END + '\n\n<details>\n', out)
            self.assertNotIn(gc.CONTRIBUTORS_HINT, out)
            with self.assertRaises(SystemExit) as cm:
                f.run('--since', 'no-such-tag')
            self.assertIn('git diff failed', str(cm.exception.code))


class RepositoryFilesTest(unittest.TestCase):
    def test_repository_changelog_files_parse(self):
        gc.gather(gc.entry_files(gc.CHANGELOG_DIR))

    def test_repository_highlights_parse(self):
        self.assertGreater(len(gc.menu_settings()), 100)
        gc.parse_highlights(gc.CHANGELOG_DIR / gc.HIGHLIGHTS_NAME)   # its settings must be rows of the menu too

    def test_shipped_mods_can_be_shown(self):
        # What's new lists a new one with its name, tagline and author (docs/builtin-mods.md, "Making one")
        self.assertTrue(gc.shipped_mods(gc.MODS_DIR))

    def test_readme_lists_the_areas(self):
        readme = (gc.CHANGELOG_DIR / 'README.md').read_text(encoding='utf-8')
        for area in gc.AREAS:
            self.assertIn(f'`{area}`', readme)


if __name__ == '__main__':
    unittest.main()
