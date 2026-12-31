"""Changelog fragments -> release-notes.json (tools/gather_changelog.py --release) -> <game folder>/whats-new.json
(installer/whats_new.py, called by Setup's cleanup step). No game files, no game boot.

    python tests/whats_new_test.py
"""
import io
import json
import re
import shutil
import sys
import tempfile
import os
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(0, str(ROOT))
import gather_changelog as gc  # noqa: E402
import make_release as mr  # noqa: E402
from installer import whats_new  # noqa: E402

FRAGMENTS = {
    '261.md': 'area: Graphics\nhighlight: Bloom\nsetting: XCX_BLOOM\n'
              '- A Bloom setting on the Graphics tab (#261, by TechnoOerba)\n- Bloom follows the sun (#261, by WarpedEdge)\n',
    '204.md': 'area: Game and menus\n- 30 manual save slots as pages (#204, by WarpedEdge)\n',
    '300.md': 'area: Crashes\n- Crash after landing (#300, #232)\n',
    '301.md': 'area: Internal\n- Faster tests (#301, by Helper)\n',
    '305.md': 'area: Documentation\n- A page about fog (#305, by Writer)\n',
    '302.md': 'area: Mods\nhighlight: Mod folders\n- Mods load from subfolders (#302, by technooerba, Fainted93)\n',
}

# changelog/highlights.md: what a release puts at the top of the window
HIGHLIGHTS = '''# why Bloom comes first: a note for whoever edits this
notice: Keep your install folder
Updates use the game files in it.
It also works for a second PC.

card: Bloom
setting: XCX_BLOOM
Bright lights glow: windows, lava and Skell engines.

card: Mod folders
opens: catalog
Mods load from subfolders.

also: 30 save slots
setting: XCX_MENU_LANG
Ten to a page
mod: Library Mod
opens: mod:target-lines
by: Someone
From the mod library
also: Faster loads
About a second shorter
also: Split screen
opens: split-screen
Two players
'''


class Release:
    """A temporary repository: changelog/, CHANGELOG.md and the notes file, then Setup's side."""

    def __init__(self, files):
        self.tmp = tempfile.TemporaryDirectory()
        self.base = Path(self.tmp.name)
        self.dir = self.base / 'changelog'
        self.dir.mkdir()
        for name, text in files.items():
            (self.dir / name).write_text(text, encoding='utf-8')
        self.notes = self.base / 'release-notes.json'
        self.mods = self.base / 'mods'
        self.mods.mkdir()

    def mod(self, id, name='A Mod', card=None, **more):
        """A mod that ships with the release, as tools/data/builtin-mods has them."""
        d = self.mods / id
        d.mkdir(exist_ok=True)
        card = {'tagline': 'Does a thing.', 'author': 'Someone', 'cover': 'pictures/cover.jpg'} if card is None else card
        (d / 'mod.json').write_text(json.dumps({'id': id, 'card': {**card, **more}}), encoding='utf-8')
        (d / 'library.ini').write_text(f'name = {name}\nversion = 1.0.0\n', encoding='utf-8')

    def release(self, version='0.2.1', out=None):
        err = out if out is not None else io.StringIO()
        with redirect_stdout(io.StringIO()), redirect_stderr(err):
            return gc.main(['--release', version, '--dir', str(self.dir), '--changelog', str(self.base / 'CHANGELOG.md'),
                            '--notes', str(self.notes), '--mods', str(self.mods)])

    def install(self, release='0.2.1+973c626', dev=False, carry=True):
        """Setup on a folder: the release folder holds the notes when carry, the game folder is returned."""
        pkg, game = self.base / 'pkg', self.base / 'game'
        pkg.mkdir(exist_ok=True)
        game.mkdir(exist_ok=True)
        (pkg / 'release-notes.json').unlink(missing_ok=True)
        if carry and self.notes.is_file():
            (pkg / 'release-notes.json').write_bytes(self.notes.read_bytes())
        layout = SimpleNamespace(root=pkg, dev=dev, release=release)
        return whats_new.write(layout, game), game / 'whats-new.json'

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.tmp.cleanup()


class NotesTest(unittest.TestCase):
    def test_fragments_to_whats_new_json(self):
        with Release(FRAGMENTS) as r:
            self.assertEqual(r.release(), 0)
            self.assertEqual(r.install()[0], 'written')
            got = json.loads(r.install()[1].read_text(encoding='utf-8'))
        self.assertEqual(got['version'], '0.2.1')
        self.assertEqual([s['name'] for s in got['sections']], ['Crashes', 'Graphics', 'Game and menus', 'Mods'])
        graphics = next(s for s in got['sections'] if s['name'] == 'Graphics')
        self.assertEqual(graphics['lines'], ['A Bloom setting on the Graphics tab', 'Bloom follows the sun'])
        self.assertEqual(next(s for s in got['sections'] if s['name'] == 'Crashes')['lines'], ['Crash after landing'])

    def test_the_highlights_file_reaches_the_game_folder(self):
        with Release(dict(FRAGMENTS, **{'highlights.md': HIGHLIGHTS})) as r:
            self.assertEqual(r.release(), 0)
            self.assertEqual(r.install()[0], 'written')
            got = json.loads(r.install()[1].read_text(encoding='utf-8'))
            self.assertFalse((r.dir / 'highlights.md').exists())   # the next release picks its own
        self.assertEqual(got['notice'], {'title': 'Keep your install folder',
                                         'text': 'Updates use the game files in it. It also works for a second PC.'})
        self.assertEqual(got['highlights'], [
            {'title': 'Bloom', 'text': 'Bright lights glow: windows, lava and Skell engines.', 'setting': 'XCX_BLOOM', 'opens': ''},
            {'title': 'Mod folders', 'text': 'Mods load from subfolders.', 'setting': '', 'opens': 'catalog'}])
        self.assertEqual(got['also'], [
            {'title': '30 save slots', 'text': 'Ten to a page', 'setting': 'XCX_MENU_LANG', 'opens': ''},
            {'title': 'Faster loads', 'text': 'About a second shorter', 'setting': '', 'opens': ''},
            {'title': 'Split screen', 'text': 'Two players', 'setting': '', 'opens': 'split-screen'}])
        self.assertEqual(got['mods'], [{'id': 'target-lines', 'name': 'Library Mod', 'tagline': 'From the mod library',
                                        'author': 'Someone', 'cover': '', 'text': {}}])

    def test_a_candidate_leaves_the_files_for_its_release(self):
        with Release(dict(FRAGMENTS, **{'highlights.md': HIGHLIGHTS})) as r:
            before = sorted(p.name for p in r.dir.iterdir())
            notes = []
            for version in ('0.4.0-rc1', '0.4.0+1', '0.4.0'):
                self.assertEqual(r.release(version), 0)
                notes.append(json.loads(r.notes.read_text(encoding='utf-8')))
                if version != '0.4.0':
                    self.assertEqual(sorted(p.name for p in r.dir.iterdir()), before)
            self.assertFalse((r.dir / 'highlights.md').exists())
        for key in ('notice', 'highlights', 'also', 'sections', 'contributors'):
            self.assertEqual(notes[0][key], notes[1][key], key)

    def test_a_notice_alone(self):
        with Release(dict(FRAGMENTS, **{'highlights.md': 'notice: Keep it\nYour folder.\n'})) as r:
            self.assertEqual(r.release(), 0)
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
        self.assertEqual((notes['notice'], notes['highlights'], notes['also']),
                         ({'title': 'Keep it', 'text': 'Your folder.'}, [], []))

    def test_notes_from_before_the_notice_and_the_small_items(self):
        old = {'version': '0.2.1', 'highlights': [{'title': 'T', 'text': 't', 'setting': 'XCX_A', 'picture': 'x.png'}],
               'sections': [], 'contributors': ['B', 'A']}
        self.assertEqual(whats_new.clean(old), {'version': '0.2.1', 'also': [], 'mods': [], 'sections': [], 'contributors': ['B', 'A'],
                                                'highlights': [{'title': 'T', 'text': 't', 'setting': 'XCX_A', 'opens': ''}]})
        for notice in (7, [], {}, {'title': ' '}, {'text': 'no title'}):
            self.assertNotIn('notice', whats_new.clean(dict(old, notice=notice)))

    def test_proposals_are_listed_and_not_picked(self):
        with Release(FRAGMENTS) as r:
            err = io.StringIO()
            self.assertEqual(r.release(out=err), 0)
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
        self.assertEqual((notes['highlights'], notes['also'], 'notice' in notes), ([], [], False))
        self.assertIn('A Bloom setting on the Graphics tab', notes['sections'][1]['lines'])
        self.assertIn('#261 Bloom', err.getvalue())
        self.assertIn('#302 Mod folders', err.getvalue())

    def test_a_bad_highlights_file_is_refused_before_anything_is_written(self):
        cases = {
            'Bloom\n': 'line 1: a block starts with one of: notice: <title>, card: <title>, also: <title>, mod: <title>',
            'card:\nText\n': 'line 1: "card:" needs a title',
            'card: Bloom\n': 'line 1: "Bloom" has no text',
            'card: Bloom\nsetting: bloom\nText\n': 'line 2: setting: takes a settings key',
            'card: Bloom\nsetting: XCX_A\nsetting: XCX_B\nText\n': 'line 3: one "setting:" or "opens:"',
            'card: Bloom\nsetting: XCX_A\nopens: catalog\nText\n': 'line 3: one "setting:" or "opens:"',
            'card: Bloom\nopens: Settings\nText\n': 'line 2: opens: takes catalog, split-screen or mod:<id>',
            'card: Bloom\nopens: mod:\nText\n': 'line 2: opens: takes catalog, split-screen or mod:<id>',
            'card: Bloom\nText\nsetting: XCX_A\n': 'line 3: unknown "setting:" (setting: and opens: go before the text)',
            'card: Bloom\npicture: a.png\nText\n': 'line 2: unknown "picture:"',
            'card: Bloom\nText\nSetting: XCX_A\n': 'line 3: unknown "setting:"',
            'card: Bloom\nsetting: XCX_NO_SUCH_ROW\nText\n': 'line 2: XCX_NO_SUCH_ROW is no setting of the F1 menu',
            'card: Bloom\nopens: mod:a.\nText\n': 'line 2: opens: takes catalog, split-screen or mod:<id>',
            'card: Bloom\nopens: mod:' + 'a' * 65 + '\nText\n': 'line 2: opens: takes catalog, split-screen or mod:<id>',
            'card: ' + '\u00e9' * 48 + '\nx\n': 'a title of 96 bytes; 95 at most',
            'notice: T\n' + '\u20ac' * 214 + '\n': '642 bytes of text; 639 at most',
            'notice: Read this\nsetting: XCX_A\nText\n': 'line 2: a notice has no button',
            'notice: A\nx\nnotice: B\nx\n': '2 "notice:" blocks; the window shows 1 at most',
            'card: T\nx\n' * 4: '4 "card:" blocks; the window shows 3 at most',
            'also: T\nopens: mod:a\nx\n': 'line 2: a mod is no small item',
            'mod: T\nby: A\nx\n': 'line 1: "T" needs "opens: mod:<id>"',
            'mod: T\nopens: mod:a\nx\n': 'line 1: "T" needs "by: <author>"',
            'mod: T\nopens: catalog\nby: A\nx\n': 'line 2: a mod takes "opens: mod:<id>"',
            'mod: T\nopens: split-screen\nby: A\nx\n': 'line 2: a mod takes "opens: mod:<id>"',
            'mod: T\nsetting: XCX_BLOOM\nby: A\nx\n': 'line 2: a mod takes "opens: mod:<id>"',
            'mod: T\nopens: mod:a\nby: A\nby: B\nx\n': 'line 4: "by:" twice',
            'mod: T\nopens: mod:a\nby: A\nx\nmod: U\nopens: mod:a\nby: A\nx\n': 'line 5: mod:a twice',
            'mod: T\nopens: mod:a\nby: A\n' + '\u20ac' * 54 + '\n': '162 bytes of text; 160 at most',
            'mod: T\nopens: mod:a\nby: ' + 'A' * 65 + '\nx\n': 'an author of 65 bytes; 64 at most',
            'hide:\n': 'line 1: "hide:" needs pull request numbers',
            'hide: 261 #204\n': 'line 1: hide: takes pull request numbers, like 261 or 261b (got "#204")',
            'hide: 261c\n': 'line 1: hide: takes pull request numbers',
            'hide: 261\nText\n': 'line 2: a block starts with one of',
            'hide: 261\nhide: 999\n': 'line 2: hide: no changelog/999.md',
            'hide: 204b\n': 'line 1: hide: changelog/204.md has one line, so no 204b',
            'person: WarpedEdge\nsetting: XCX_BLOOM\nx\n': 'line 2: a person has no button',
            'person: WarpedEdge\nx\nperson: warpededge\nx\n': 'line 3: "warpededge" twice',
            'person: WarpedEdge\n' + 'x' * 501 + '\n': '501 characters of text; 500 at most for "person:"',
            'person: WarpedEdge\n' + '\u20ac' * 214 + '\n': '642 bytes of text; 639 at most',
            'person: Nobody\nx\n': 'person: Nobody is credited in no changelog line',
            'modders:\n': 'line 1: "modders:" takes one line of up to 160 characters (got 0)',
            'modders: ' + 'x' * 161 + '\n': 'line 1: "modders:" takes one line of up to 160 characters (got 161)',
            'modders: One\nmore\n': 'line 2: a block starts with one of',
            'mod: T\nopens: mod:a\nby: A\ncategory: nonsense\nx\n': 'line 4: "nonsense" is no category of the Mod Catalog',
            'mod: T\nopens: mod:a\nby: A\ncategory: battle classic visuals\nx\n': 'line 4: category: takes one or two categories',
            'also: T\n' + 'x' * 81 + '\n': '81 characters of text; 80 at most for "also:"',
            'card: ' + 'T' * 61 + '\nx\n': 'a title of 61 characters; 60 at most',
        }
        for text, why in cases.items():
            with Release(dict(FRAGMENTS, **{'highlights.md': text})) as r, self.subTest(text=text[:40]):
                err = io.StringIO()
                self.assertEqual(r.release(out=err), 1)
                self.assertIn('highlights.md: ' + why if why.startswith('line') else why, err.getvalue())
                with redirect_stderr(io.StringIO()):
                    self.assertEqual(gc.main(['--check', '--dir', str(r.dir)]), 1)
                self.assertFalse(r.notes.exists())
                self.assertFalse((r.base / 'CHANGELOG.md').exists())
                self.assertEqual(len(list(r.dir.glob('*.md'))), len(FRAGMENTS) + 1)

    def test_a_colon_in_the_text_is_text(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'highlights.md'
            path.write_text('\ufeffcard: Bloom\r\nLights: they glow.\r\nNote: https://x.test/a\r\n', encoding='utf-8')
            self.assertEqual(gc.parse_highlights(path)['card'],
                             [{'title': 'Bloom', 'text': 'Lights: they glow. Note: https://x.test/a', 'setting': '', 'opens': ''}])

    def test_the_window_takes_what_the_file_may_hold(self):
        header = (ROOT / 'runtime' / 'update_check.h').read_text(encoding='utf-8')
        self.assertIn(f'#define UPD_WN_CARDS {gc.BLOCKS["card"][0]} ', header)
        for key, most in gc.MOD_BYTES.items():
            self.assertRegex(header, rf'\b{key}\[{most + 1}\]')
        self.assertIn(f'name[{gc.MOD_BYTES["name"] + 1}], tagline[{gc.MOD_BYTES["tagline"] + 1}]; }} UpdModText;', header)

    def test_split_screens_row_is_on_the_game_tab(self):
        ui = (ROOT / 'runtime' / 'ui' / 'update_ui.cpp').read_text(encoding='utf-8')
        menu = (ROOT / 'runtime' / 'ui' / 'menu.cpp').read_text(encoding='utf-8')
        row = re.search(r'"split-screen"\)\) return "(##\w+)"', ui).group(1)   # Try it looks for it, and says nothing when it is gone
        tab = re.search(r'^static void tab_game\(.*?^}', menu, re.MULTILINE | re.DOTALL).group()
        self.assertIn(f'opt_button("{row}"', tab)

    def test_any_number_of_small_items(self):
        with Release(dict(FRAGMENTS, **{'highlights.md': 'also: T\nx\n' * 60})) as r:
            self.assertEqual(r.release(), 0)
            self.assertEqual(r.install()[0], 'written')
            self.assertEqual(len(json.loads(r.install()[1].read_text(encoding='utf-8'))['also']), 60)

    def test_new_mods_are_the_shipped_ones_no_earlier_release_had(self):
        with Release(FRAGMENTS) as r:
            r.mod('b-mod', 'Beta', text={'zh-Hans': {'name': 'N', 'tagline': 'T', 'points': ['p']}, 'de': {'points': ['p']}})
            r.mod('a-mod', 'alpha')
            r.mod('shared', 'Shared', library=True)
            self.assertEqual(r.release('0.3.0'), 0)
            got = json.loads(r.install('0.3.0')[1].read_text(encoding='utf-8'))
            self.assertEqual(got['mods'], [
                {'id': 'a-mod', 'name': 'alpha', 'tagline': 'Does a thing.', 'author': 'Someone', 'cover': 'pictures/cover.jpg', 'text': {}},
                {'id': 'b-mod', 'name': 'Beta', 'tagline': 'Does a thing.', 'author': 'Someone', 'cover': 'pictures/cover.jpg',
                 'text': {'zh-Hans': {'name': 'N', 'tagline': 'T'}}}])
            # the next release: only what came since; a candidate and its release list the same; the earlier one keeps its own
            r.mod('c-mod', 'Gamma')
            for version in ('0.4.0-rc1', '0.4.0'):
                (r.dir / '900.md').write_text('area: Mods\n- A mod (#900, by Someone)\n', encoding='utf-8')
                err = io.StringIO()
                self.assertEqual(r.release(version, out=err), 0)
                notes = json.loads(r.notes.read_text(encoding='utf-8'))
                self.assertEqual([m['id'] for m in notes['mods']], ['c-mod'], version)
                self.assertIn('New mods: Gamma.', err.getvalue())
                self.assertEqual([m['id'] for m in notes['earlier'][0]['mods']], ['a-mod', 'b-mod'])
            # a patch of the older line, which never had the third mod: nothing new
            shutil.rmtree(r.mods / 'c-mod')
            (r.dir / '901.md').write_text('area: Mods\n- A fix (#901, by Someone)\n', encoding='utf-8')
            self.assertEqual(r.release('0.3.1'), 0)
            self.assertEqual([m['id'] for m in json.loads(r.notes.read_text(encoding='utf-8'))['mods']], [])

    def test_an_empty_name_is_no_name(self):
        with Release(FRAGMENTS) as r:
            r.mod('a-mod', name='')
            err = io.StringIO()
            self.assertEqual(r.release('0.3.0', out=err), 1)
            self.assertIn('a-mod: no name', err.getvalue())

    def test_a_mod_named_among_an_older_releases_features_is_not_new(self):
        old = {'version': '0.3.0', 'also': [{'opens': 'mod:a'}], 'highlights': [{'title': 'T'}, {'opens': 'mod:b'}]}
        shipped = [{'id': i, 'name': i, 'cover': '', 'text': {}} for i in 'abc']
        self.assertEqual([m['id'] for m in gc.new_mods('0.4.0', shipped, [], [old])], ['c'])

    def test_a_mod_written_by_hand(self):
        text = 'mod: Beta Two\nopens: mod:b-mod\nby: Me\nOther words\nmod: Far Mod\nopens: mod:far\nby: You\nFrom the library\n'
        with Release(dict(FRAGMENTS, **{'highlights.md': text})) as r:
            r.mod('b-mod', 'Beta')
            self.assertEqual(r.release('0.3.0'), 0)
            mods = json.loads(r.notes.read_text(encoding='utf-8'))['mods']
        self.assertEqual([(m['id'], m['name'], m['author'], m['cover']) for m in mods],
                         [('b-mod', 'Beta Two', 'Me', 'pictures/cover.jpg'), ('far', 'Far Mod', 'You', '')])

    def test_the_mods_written_by_hand_come_first_in_their_order(self):
        text = ('mod: Gamma\nopens: mod:c-mod\nby: Me\nOther words\nmod: Alpha\nopens: mod:a-mod\nby: Me\nx\n')
        zh = {'zh-Hans': {'name': 'N', 'tagline': 'T'}}
        with Release(dict(FRAGMENTS, **{'highlights.md': text})) as r:
            for id, name in (('d-mod', 'Delta'), ('c-mod', 'Gamma'), ('b-mod', 'Beta'), ('a-mod', 'Alpha')):
                r.mod(id, name, text=zh)
            self.assertEqual(r.release('0.3.0'), 0)
            mods = json.loads(r.install('0.3.0')[1].read_text(encoding='utf-8'))['mods']
        self.assertEqual([m['id'] for m in mods], ['c-mod', 'a-mod', 'b-mod', 'd-mod'])
        self.assertEqual((mods[0]['tagline'], mods[0]['cover'], mods[0]['text']), ('Other words', 'pictures/cover.jpg', zh))

    def test_hidden_lines_leave_the_window_only(self):
        text = 'hide: 261b 204\ncard: Bloom\nGlow\nhide: 302a 301\n'
        with Release(dict(FRAGMENTS, **{'highlights.md': text})) as r:
            out, err = io.StringIO(), io.StringIO()
            with redirect_stdout(out), redirect_stderr(err):
                self.assertEqual(gc.main(['--dir', str(r.dir), '--mods', str(r.mods)]), 0)
            self.assertIn('hide: 3 of 5 changes', err.getvalue())   # Internal and Documentation are never in the window
            self.assertEqual(r.release('0.3.0'), 0)
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
            log = (r.base / 'CHANGELOG.md').read_text(encoding='utf-8')
        self.assertEqual(notes['sections'], [{'name': 'Crashes', 'lines': ['Crash after landing']},
                                             {'name': 'Graphics', 'lines': ['A Bloom setting on the Graphics tab']}])
        self.assertEqual(notes['highlights'][0]['text'], 'Glow')
        self.assertIn('Fainted93', notes['contributors'])
        for page in (out.getvalue(), log):
            for line in ('Bloom follows the sun', '30 manual save slots', 'Mods load from subfolders', 'Faster tests'):
                self.assertIn(line, page)

    def test_what_each_person_did_and_the_lines_for_modders(self):
        text = ('person: warpededge\nBloom that follows\nthe sun.\nmodders: Mods load from subfolders.\n'
                'card: Bloom\nGlow\nmodders: Tests are faster.\n')
        with Release(dict(FRAGMENTS, **{'highlights.md': text})) as r:
            err = io.StringIO()
            with redirect_stdout(io.StringIO()), redirect_stderr(err):
                self.assertEqual(gc.main(['--dir', str(r.dir), '--mods', str(r.mods)]), 0)
            silent = next(l for l in err.getvalue().splitlines() if 'without a line on what they did' in l)
            self.assertIn('TechnoOerba', silent)
            self.assertNotIn('WarpedEdge', silent)
            self.assertEqual(r.release('0.3.0'), 0)
            got = json.loads(r.install('0.3.0')[1].read_text(encoding='utf-8'))
            log = (r.base / 'CHANGELOG.md').read_text(encoding='utf-8')
        self.assertEqual(got['credits'], [{'name': 'WarpedEdge', 'text': 'Bloom that follows the sun.'}])   # the name as the lines have it
        self.assertEqual(got['sections'][-1], {'name': gc.MODDERS_SECTION, 'lines': ['Mods load from subfolders.', 'Tests are faster.']})
        self.assertNotIn(gc.MODDERS_SECTION, log)   # the window's only

    def test_a_mods_categories(self):
        text = 'mod: Far Mod\nopens: mod:far\nby: You\ncategory: battle, classic\nFrom the library\n'
        with Release(dict(FRAGMENTS, **{'highlights.md': text})) as r:
            r.mod('a-mod', category=['visuals', 'battle', 'classic'])
            r.mod('b-mod', category='battle')
            self.assertEqual(r.release('0.3.0'), 0)
            mods = json.loads(r.install('0.3.0')[1].read_text(encoding='utf-8'))['mods']
        self.assertEqual([(m['id'], m['category']) for m in mods],
                         [('far', ['battle', 'classic']), ('a-mod', ['visuals', 'battle']), ('b-mod', ['battle'])])

    def test_setup_leaves_out_broken_credits_and_categories(self):
        notes = {'version': '0.3.0', 'credits': [7, {'name': 'A'}, {'name': 'B', 'text': 'did', 'x': 1}, {'name': 3, 'text': 'x'}],
                 'mods': [{'id': 'a', 'name': 'A', 'category': 'battle'}, {'id': 'b', 'name': 'B', 'category': ['battle', 4]}]}
        got = whats_new.clean(notes)
        self.assertEqual(got['credits'], [{'name': 'B', 'text': 'did'}])
        self.assertNotIn('category', got['mods'][0])
        self.assertEqual(got['mods'][1].get('category', []), ['battle'])
        self.assertNotIn('credits', whats_new.clean({'version': '0.3.0', 'credits': 'x'}))

    def test_a_shipped_mod_the_window_cannot_show_stops_the_run(self):
        for card, why in (({'author': 'A'}, 'a-mod: no tagline'), ({'tagline': 't'}, 'a-mod: no author'),
                          ({'tagline': 'x' * 161, 'author': 'A'}, 'a-mod: the tagline takes 161 bytes; 160 at most'),
                          ({'tagline': 't', 'author': 'A', 'text': {'de': {'name': 'x' * 97}}}, 'a-mod: the name (de) takes 97 bytes'),
                          ({'tagline': 't', 'author': 'A', 'text': {'de': 'x'}}, 'are objects'),
                          ({'tagline': ['t'], 'author': 'A'}, 'are text')):
            with Release(FRAGMENTS) as r, self.subTest(why=why):
                r.mod('a-mod', card=card)
                err = io.StringIO()
                self.assertEqual(r.release('0.3.0', out=err), 1)
                self.assertIn(why, err.getvalue())
                self.assertFalse(r.notes.exists())

    def test_setup_leaves_out_what_is_no_mod(self):
        notes = {'version': '0.3.0', 'mods': [7, {'id': 'a'}, {'name': 'A'}, {'id': ' ', 'name': 'A'},
                                              {'id': 'b', 'name': 'B', 'author': 3, 'extra': 1, 'text': {'de': 4, 'fr': {'name': 'F', 'x': 1}, 'it': {}}}]}
        self.assertEqual(whats_new.clean(notes)['mods'],
                         [{'id': 'b', 'name': 'B', 'tagline': '', 'author': '', 'cover': '', 'text': {'fr': {'name': 'F'}}}])
        self.assertEqual(whats_new.clean({'version': '0.3.0', 'mods': 'x'})['mods'], [])

    def test_no_proposals_no_list_and_no_highlights(self):
        plain = {k: v for k, v in FRAGMENTS.items() if 'highlight:' not in v}
        with Release(plain) as r:
            err = io.StringIO()
            self.assertEqual(r.release(out=err), 0)
            self.assertNotIn('ropose', err.getvalue())
            self.assertEqual(json.loads(r.notes.read_text(encoding='utf-8'))['highlights'], [])

    def test_a_plain_run_lists_proposals_on_stderr_only(self):
        plain = {k: v for k, v in FRAGMENTS.items() if 'highlight:' not in v}
        stripped = {k: '\n'.join(line for line in v.splitlines() if not line.startswith(('highlight:', 'setting:'))) + '\n'
                    for k, v in FRAGMENTS.items()}
        outs = []
        for files in (FRAGMENTS, stripped):
            with Release(files) as r:
                out, err = io.StringIO(), io.StringIO()
                with redirect_stdout(out), redirect_stderr(err):
                    self.assertEqual(gc.main(['--dir', str(r.dir)]), 0)
                outs.append((out.getvalue(), err.getvalue()))
        self.assertEqual(outs[0][0], outs[1][0])
        self.assertIn('#261 Bloom', outs[0][1])
        self.assertNotIn('Proposed', outs[1][1])
        self.assertTrue(plain)

    def test_contributors_once_and_hidden_areas_stay_out_of_sections(self):
        with Release(FRAGMENTS) as r:
            r.release()
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
        # the most lines first, then by name; technooerba (#302) is TechnoOerba (#261), whose first spelling stays
        self.assertEqual(notes['contributors'], ['TechnoOerba', 'WarpedEdge', 'Fainted93', 'Helper', 'Writer'])
        self.assertEqual([s['name'] for s in notes['sections']], ['Crashes', 'Graphics', 'Game and menus', 'Mods'])
        shown = '\n'.join(line for s in notes['sections'] for line in s['lines'])
        self.assertNotIn('Faster tests', shown)
        self.assertNotIn('about fog', shown)

    def test_someone_who_goes_by_another_name(self):
        """The files keep the GitHub name; the notes, the release page and CHANGELOG.md have the other one."""
        lines = {'1.md': 'area: Mods\n- Rooms (#1, by goes-by, Helper and Zoe)\n- goes-by stays in a text (#1)\n',
                 '2.md': 'area: Mods\n- More rooms (#2, by Helper, Zoe, and goes-by)\n',
                 'highlights.md': 'mod: Their mod\nopens: mod:theirs\nby: goes-by\nThe tagline.\n\nperson: goes-by\nCo-op.\n'}
        with mock.patch.object(gc.credits, 'people', lambda: {'SHOWN': {'Goes-By': 'Anders', 'other': 'Else'}}), Release(lines) as r:
            page = gc.render(gc.gather([r.dir / '1.md', r.dir / '2.md']))
            r.release()
            r.install()
            got = json.loads((r.base / 'game' / 'whats-new.json').read_text(encoding='utf-8'))
            page += (r.base / 'CHANGELOG.md').read_text(encoding='utf-8')
        self.assertEqual(got['contributors'], ['Anders', 'Helper', 'Zoe'])   # by the name shown
        self.assertEqual(got['credits'], [{'name': 'Anders', 'text': 'Co-op.', 'github': 'goes-by'}])
        self.assertEqual([m['author'] for m in got['mods']], ['Anders'])
        self.assertEqual(page.count('- Rooms (#1, by Anders, Helper and Zoe)'), 2)   # the release page and CHANGELOG.md
        self.assertEqual(page.count('(#2, by Helper, Zoe, and Anders)'), 2)
        self.assertNotIn('by goes-by', page)
        self.assertIn('- goes-by stays in a text (#1)', page)

    def test_people_have_the_order_of_their_blocks(self):
        files = {'1.md': 'area: Mods\n- One (#1, by Ann, Bob, Cy and Dee)\n- Two (#1, by Dee, Bob)\n',
                 'highlights.md': 'person: Cy\nc\nperson: Ann\na\n'}
        with Release(files) as r:
            r.release()
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
        self.assertEqual(notes['contributors'], ['Cy', 'Ann', 'Bob', 'Dee'])
        self.assertEqual([c['name'] for c in notes['credits']], ['Cy', 'Ann'])

    def test_people_sorted_by_commits(self):
        text = ('# why\ncard: T\nx\n\nperson: Ann\na\nmore\n\nperson: Bob\n# his own note\nb\n# a note that stays\n\nperson: cy\nc\n# hers\nc2\n\nperson: Dee\nd\n\nmodders: m\n')
        want = ('# why\ncard: T\nx\n\nperson: cy\nc\n# hers\nc2\n\nperson: Bob\n# his own note\nb\n# a note that stays\n\nperson: Ann\na\nmore\n\nperson: Dee\nd\n\nmodders: m\n')
        by = lambda login, name='x', parents=1: {'author': {'login': login} if login else None, 'commit': {'author': {'name': name}}, 'parents': [0] * parents}
        pages = [{'total_commits': 8, 'commits': [by('Cy'), by(None, 'C. Y.'), by('Ann', parents=2), by('Ann', parents=2)]},
                 {'total_commits': 8, 'commits': [by('CY'), by('Bob'), by('Bob'), by('Eve')]}]
        asked = []
        def answer(url, timeout):
            asked.append(url)
            return io.BytesIO(json.dumps(pages[len(asked) - 1]).encode())
        with Release({'highlights.md': text}) as r, mock.patch.object(gc.urllib.request, 'urlopen', answer), \
                mock.patch.object(gc, 'git', lambda *a: 'release-0.3\n'), mock.patch.dict(gc.credits.NO_ACCOUNT, {'C. Y.': 'cy'}):
            out, err = io.StringIO(), io.StringIO()
            with redirect_stdout(out), redirect_stderr(err):
                self.assertEqual(gc.main(['--sort-people', 'v0.2.1', '--dir', str(r.dir)]), 0)
            self.assertEqual((r.dir / 'highlights.md').read_text(encoding='utf-8'), want)   # Ann has merges only: as Dee, 0
        self.assertEqual(out.getvalue().splitlines()[0], 'Commits on release-0.3 since v0.2.1:')
        self.assertEqual(' '.join(out.getvalue().splitlines()[1:]).split(), ['3', 'cy', '2', 'Bob', '0', 'Ann', '0', 'Dee'])
        self.assertIn('without a person: block: eve (1)', err.getvalue())
        self.assertEqual([u.partition('/compare/')[2] for u in asked], [f'v0.2.1...release-0.3?per_page=100&page={n}' for n in (1, 2)])
        with mock.patch.object(gc, 'git', lambda *a: 'pr/release-notes\n'):
            self.assertEqual(gc.counted_branch(), 'master')
        self.assertEqual(gc.sorted_people(want, {}), want)

    def test_sorting_people_without_an_answer_changes_nothing(self):
        def fails(url, timeout):
            raise OSError('no network')
        def stops(url, timeout):
            return io.BytesIO(b'{"total_commits": 3, "commits": []}')
        def cut_off(url, timeout):
            raise gc.http.client.IncompleteRead(b'{')
        def a_list(url, timeout):
            return io.BytesIO(b'[1]')
        for answer, said in ((fails, 'no network'), (stops, 'only 0 of 3'), (cut_off, 'IncompleteRead'), (a_list, 'since v0.2.1')):
            with self.subTest(said), Release({'highlights.md': 'person: Ann\na\n'}) as r, mock.patch.object(gc.urllib.request, 'urlopen', answer):
                err = io.StringIO()
                with redirect_stderr(err):
                    self.assertEqual(gc.main(['--sort-people', 'v0.2.1', '--dir', str(r.dir)]), 1)
                self.assertEqual((r.dir / 'highlights.md').read_text(encoding='utf-8'), 'person: Ann\na\n')
                self.assertIn(said, err.getvalue())

    def test_more_contributors_than_the_window_shows(self):
        define = re.search(r'#define UPD_WN_PEOPLE (\d+)', (ROOT / 'runtime' / 'update_check.h').read_text(encoding='utf-8'))
        self.assertEqual(int(define.group(1)), gc.WINDOW_PEOPLE)
        for n in (gc.WINDOW_PEOPLE, gc.WINDOW_PEOPLE + 1):
            with self.subTest(n), Release({f'{i}.md': f'area: Graphics\n- Change (#{i}, by P{i})\n' for i in range(1, n + 1)}) as r:
                err = io.StringIO()
                with redirect_stdout(io.StringIO()), redirect_stderr(err):
                    self.assertEqual(gc.main(['--dir', str(r.dir)]), 0)
                self.assertEqual('raise UPD_WN_PEOPLE' in err.getvalue(), n > gc.WINDOW_PEOPLE)

    def test_no_fragments_no_notes_no_file(self):
        with Release({}) as r:
            self.assertEqual(r.release(), 1)   # gather_changelog: nothing to gather
            self.assertFalse(r.notes.exists())
            self.assertEqual(r.install(), ('none', r.base / 'game' / 'whats-new.json'))
            self.assertFalse((r.base / 'game' / 'whats-new.json').exists())

    def test_only_internal_fragments_give_empty_lists(self):
        with Release({'5.md': 'area: Internal\n- Docs (#5, by Helper)\n'}) as r:
            r.release()
            r.install()
            got = json.loads((r.base / 'game' / 'whats-new.json').read_text(encoding='utf-8'))
        self.assertEqual((got['highlights'], got['sections'], got['contributors']), ([], [], ['Helper']))

    def test_stale_or_wrong_version_is_not_shown(self):
        with Release(FRAGMENTS) as r:
            r.release('0.2.1')
            self.assertEqual(r.install('0.2.1')[0], 'written')
            # a test build of another version: the old file is removed rather than left to describe the wrong version
            self.assertEqual(r.install('0.3.0+abc')[0], 'removed')
            self.assertFalse((r.base / 'game' / 'whats-new.json').exists())

    def fragment(self, r, number, text):
        (r.dir / f'{number}.md').write_text(f'area: Graphics\n- {text} (#{number}, by TechnoOerba)\n', encoding='utf-8')

    def shown(self, r, release):
        """What the game gets for a release: [(version, first line)], the installed one first."""
        self.assertEqual(r.install(release)[0], 'written')
        got = json.loads((r.base / 'game' / 'whats-new.json').read_text(encoding='utf-8'))
        return [(n['version'], n['sections'][0]['lines'][0]) for n in [got, *got.get('earlier', [])]]

    def test_a_release_carries_the_earlier_ones(self):
        with Release({}) as r:
            for i, version in enumerate(['0.3.0', '0.3.1', '0.4.0', '0.10.0']):
                self.fragment(r, i + 1, f'In {version}')
                self.assertEqual(r.release(version), 0)
            self.assertEqual(self.shown(r, '0.10.0+abc'), [(v, f'In {v}') for v in ('0.10.0', '0.4.0', '0.3.1', '0.3.0')])
            self.assertEqual(sorted(p.name for p in (r.dir / 'releases').iterdir()), ['0.10.0.json', '0.3.0.json', '0.3.1.json', '0.4.0.json'])
            self.assertNotIn('earlier', json.loads((r.dir / 'releases' / '0.4.0.json').read_text(encoding='utf-8')))

    def test_the_first_release_carries_none(self):
        with Release(FRAGMENTS) as r:
            r.release('0.3.0')
            self.assertNotIn('earlier', json.loads(r.notes.read_text(encoding='utf-8')))
            r.install('0.3.0')
            self.assertNotIn('earlier', json.loads((r.base / 'game' / 'whats-new.json').read_text(encoding='utf-8')))

    def test_a_patch_from_an_older_line_and_its_merge_back(self):
        with Release({}) as master, Release({}) as line:
            self.fragment(master, 1, 'In 0.3.0')
            master.release('0.3.0')
            shutil.copytree(master.dir / 'releases', line.dir / 'releases')   # release-0.3 is cut from master
            self.fragment(master, 2, 'In 0.4.0')
            master.release('0.4.0')
            self.fragment(line, 3, 'In 0.3.1')
            line.release('0.3.1')
            self.assertEqual(self.shown(line, '0.3.1'), [('0.3.1', 'In 0.3.1'), ('0.3.0', 'In 0.3.0')])
            before = {p.name for p in (master.dir / 'releases').iterdir()}
            new = [p for p in (line.dir / 'releases').iterdir() if p.name not in before]
            self.assertEqual([p.name for p in new], ['0.3.1.json'])   # the merge back adds a file and changes none
            shutil.copy2(new[0], master.dir / 'releases')
            self.fragment(master, 4, 'In 0.5.0')
            master.release('0.5.0')
            self.assertEqual([v for v, _ in self.shown(master, '0.5.0')], ['0.5.0', '0.4.0', '0.3.1', '0.3.0'])

    def test_a_patch_gathered_with_a_newer_release_there_leaves_it_out(self):
        with Release({}) as r:
            for i, version in enumerate(['0.3.0', '0.4.0', '0.3.1']):
                self.fragment(r, i + 1, f'In {version}')
                r.release(version)
            self.assertEqual([v for v, _ in self.shown(r, '0.3.1')], ['0.3.1', '0.3.0'])

    def test_the_same_release_gathered_twice(self):
        with Release({}) as r:
            self.fragment(r, 1, 'In 0.3.0')
            r.release('0.3.0')
            for text in ('First try', 'Second try'):
                (r.base / 'CHANGELOG.md').unlink()   # the release's commit was taken back
                self.fragment(r, 2, text)
                self.assertEqual(r.release('0.3.1'), 0)
            self.assertEqual(self.shown(r, '0.3.1'), [('0.3.1', 'Second try'), ('0.3.0', 'In 0.3.0')])

    def test_a_candidate_is_replaced_by_its_release(self):
        with Release({}) as r:
            for i, version in enumerate(['0.3.0', '0.4.0-rc1', '0.4.0', '0.4.1']):
                if version != '0.4.0':   # it has the candidate's files, and nothing new
                    self.fragment(r, i + 1, f'In {version}')
                err = io.StringIO()
                self.assertEqual(r.release(version, err), 0)
                if version == '0.4.1':
                    self.assertIn("Earlier releases in What's new: 0.4.0, 0.3.0.", err.getvalue())
                if version == '0.4.0':
                    self.assertIn('In 0.4.0-rc1', (r.dir / 'releases' / '0.4.0.json').read_text(encoding='utf-8'))
                if version == '0.4.0-rc1':
                    self.assertEqual([v for v, _ in self.shown(r, version)], ['0.4.0-rc1', '0.3.0'])
            self.assertEqual([v for v, _ in self.shown(r, '0.4.1')], ['0.4.1', '0.4.0', '0.3.0'])

    def test_only_the_newest_earlier_releases_are_carried(self):
        with Release({}) as r:
            for i in range(gc.MAX_EARLIER + 3):
                self.fragment(r, i + 1, 'A line')
                r.release(f'0.3.{i}')
            versions = [v for v, _ in self.shown(r, f'0.3.{gc.MAX_EARLIER + 2}')]
            self.assertEqual(versions, [f'0.3.{i}' for i in range(gc.MAX_EARLIER + 2, 1, -1)])

    def test_the_three_readers_keep_the_same_number(self):
        header = (ROOT / 'runtime' / 'update_check.h').read_text(encoding='utf-8')
        self.assertEqual(int(re.search(r'#define UPD_WN_EARLIER (\d+)', header).group(1)), gc.MAX_EARLIER)
        self.assertEqual(whats_new.MAX_EARLIER, gc.MAX_EARLIER)

    def test_a_broken_release_file_stops_the_run(self):
        good = {'version': '0.3.0', 'highlights': [], 'also': [], 'sections': [], 'contributors': []}
        for name, text in (('0.3.0.json', '{not json'), ('0.3.0.json', '[]'), ('0.3.1.json', json.dumps(good)),
                           ('0.3.0-rc1.json', json.dumps({**good, 'version': '0.3.0-rc1'})), ('notes.txt', 'x'),
                           ('0.3.0.json', json.dumps({**good, 'earlier': []}))):
            with self.subTest(name=name, text=text), Release(FRAGMENTS) as r:
                (r.dir / 'releases').mkdir()
                (r.dir / 'releases' / name).write_text(text, encoding='utf-8')
                err = io.StringIO()
                self.assertEqual(r.release('0.4.0', err), 1)
                self.assertIn(f'releases/{name}', err.getvalue())
                self.assertFalse(r.notes.exists())
                self.assertTrue((r.dir / '261.md').exists())

    def test_setup_leaves_out_each_unusable_earlier_entry_alone(self):
        def one(version):
            return {'version': version, 'highlights': [{'title': 'T', 'text': 't'}], 'sections': 5}
        own = one('0.4.0')
        entries = [one('0.3.0'), 7, {'version': 3}, one('0.3.1'), one('0.3.0'), one('0.4.0'), one('0.5.0'), one('0.3.2-rc1'), one('9' * 5000), None]
        got = whats_new.clean({**own, 'earlier': entries})
        self.assertEqual([n['version'] for n in got['earlier']], ['0.3.1', '0.3.0'])
        self.assertEqual(got['highlights'][0]['title'], 'T')
        for bad in ({}, 'x', 5, None, [[]]):
            self.assertNotIn('earlier', whats_new.clean({**own, 'earlier': bad}))

    def test_dev_checkout_and_package_without_notes_write_nothing(self):
        with Release(FRAGMENTS) as r:
            r.release()
            self.assertEqual(r.install('0.2.1-dev+abc', dev=True)[0], 'none')
            self.assertEqual(r.install(carry=False)[0], 'none')

    def test_broken_notes_file_is_ignored(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.install()
            r.notes.write_text('{not json', encoding='utf-8')
            self.assertEqual(r.install()[0], 'removed')

    def test_bad_highlight_markers_are_refused(self):
        bad = {
            'setting: XCX_A\n- x': 'goes with a "highlight',
            'highlight: T\nsetting: bloom\n- x': 'settings key',
            'highlight: T\nhighlight: U\n- x': 'twice',
        }
        for body, why in bad.items():
            with Release({'9.md': 'area: Graphics\n' + body + '\n'}) as r, self.subTest(body=body):
                err = io.StringIO()
                with redirect_stderr(err), redirect_stdout(io.StringIO()):
                    code = gc.main(['--check', '--dir', str(r.dir)])
                self.assertEqual(code, 1)
                self.assertIn(why, err.getvalue())
        for area in gc.HIDDEN_AREAS:
            with Release({'9.md': f'area: {area}\nhighlight: T\n- x (#9)\n'}) as r, self.subTest(area=area):
                err = io.StringIO()
                with redirect_stderr(err), redirect_stdout(io.StringIO()):
                    self.assertEqual(gc.main(['--check', '--dir', str(r.dir)]), 1)
                self.assertIn(f'{area} changes cannot be highlights', err.getvalue())

    def test_prerelease_notes_match_only_their_own_package(self):
        with Release(FRAGMENTS) as r:
            r.release('0.3.0-rc1')
            self.assertEqual(r.install('0.3.0-rc1+abc123')[0], 'written')
            self.assertEqual(r.install('0.3.0+abc123')[0], 'removed')

    def test_credits_split_at_commas_and_and(self):
        self.assertEqual(gc.split_line('- Text (#12, by A and B, C)'), ('Text', ['A', 'B', 'C']))
        self.assertEqual(gc.split_line('- Text (by A)'), ('Text', ['A']))
        self.assertEqual(gc.split_line('- Text (#12)'), ('Text', []))

    def test_text_that_cannot_be_utf8_leaves_no_file(self):
        with Release(FRAGMENTS) as r:
            (r.dir / 'highlights.md').write_text(HIGHLIGHTS, encoding='utf-8')
            r.release()
            r.install()
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
            notes['highlights'][0]['title'] = '\ud800'
            r.notes.write_text(json.dumps(notes), encoding='utf-8')
            with self.assertRaises(ValueError):
                r.install()
            self.assertEqual(sorted(p.name for p in (r.base / 'game').iterdir()), [])

    def test_deeply_nested_notes_are_ignored(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.notes.write_text('[' * 100000 + ']' * 100000)
            self.assertEqual(r.install()[0], 'none')

    def test_a_failed_write_leaves_no_old_file_and_no_temp(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.install()
            game = r.base / 'game'
            with mock.patch('installer.whats_new.os.replace', side_effect=PermissionError('locked')):
                with self.assertRaises(OSError):
                    r.install()
            self.assertEqual(sorted(p.name for p in game.iterdir()), [])

    def test_bare_highlight_and_a_credit_without_its_comma_are_refused(self):
        cases = {'area: Graphics\nhighlight:\n- x\n': 'needs a title',
                 'area: Graphics\n- Thing (#9 by A)\n': '"(#9, by A)"'}
        for body, why in cases.items():
            with Release({'9.md': body}) as r, self.subTest(body=body):
                err = io.StringIO()
                with redirect_stderr(err), redirect_stdout(io.StringIO()):
                    self.assertEqual(gc.main(['--check', '--dir', str(r.dir)]), 1)
                self.assertIn(why, err.getvalue())

    def test_only_the_exact_release_tag_ships_the_notes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'VERSION').write_text('0.2.1\n')
            (root / 'release-notes.json').write_text('{}')

            def ships(env, tags):
                done = SimpleNamespace(returncode=0, stdout=''.join(t + '\n' for t in (tags or [])))
                with mock.patch.object(mr, 'ROOT', root), mock.patch.dict(os.environ, env, clear=False), \
                        mock.patch.object(mr.subprocess, 'run', return_value=done):
                    return mr.ships_notes()
            clean = {'GITHUB_REF_NAME': '', 'GITHUB_REF_TYPE': ''}
            self.assertTrue(ships({'GITHUB_REF_NAME': 'v0.2.1', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertTrue(ships(clean, ['v0.2.1']))
            self.assertTrue(ships(clean, ['test-x', 'v0.2.1']))
            self.assertTrue(ships({'GITHUB_REF_NAME': '', 'GITHUB_REF_TYPE': 'tag'}, ['v0.2.1']))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'test-fixes', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'release-0.2', 'GITHUB_REF_TYPE': 'branch'}, None))
            self.assertFalse(ships(clean, ['test-0.2.1-rc1']))
            self.assertFalse(ships(clean, []))
            (root / 'VERSION').write_text('0.3.0-rc1\n')           # a release candidate: its tag is test-<VERSION>
            self.assertTrue(ships({'GITHUB_REF_NAME': 'test-0.3.0-rc1', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertTrue(ships(clean, ['test-0.3.0-rc1']))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'test-0.3.0-rc2', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'test-fixes', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'v0.3.0', 'GITHUB_REF_TYPE': 'tag'}, None))
            (root / 'VERSION').write_text('0.2.1\n')
            (root / 'release-notes.json').unlink()
            self.assertFalse(ships({'GITHUB_REF_NAME': 'v0.2.1', 'GITHUB_REF_TYPE': 'tag'}, None))


if __name__ == '__main__':
    unittest.main()
