"""XCX Setup's Mods page on a mod whose saves need it (installer/mods.py saves_need, gui_mods.py on_toggle): the same
sentence the game shows, before the mod goes on.

    python tests/installer_saves_need_test.py -v
"""
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from installer import mods  # noqa: E402


class Cat:
    lang = 'en'

    def __call__(self, key, **params):
        return json.loads((ROOT / 'installer/text/en.json').read_text(encoding='utf-8'))[key].format(**params)


class SavesNeed(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dest = Path(tmp.name)
        self.folder = mods.mods_dir(self.dest) / 'quiet-camps'
        (self.folder / 'romfs').mkdir(parents=True)

    def write(self, need, **more):
        (self.folder / 'mod.json').write_text(json.dumps({'id': 'quiet-camps', 'saves_need': need, **more}), encoding='utf-8')

    def test_reads_the_declaration(self):
        self.assertIsNone(mods.saves_need(self.folder))
        self.write({'which': 'every'})
        self.assertEqual(mods.saves_need(self.folder), ('every', ''))
        self.write({'which': 'marked', 'flag': 'ours', 'text': 'Mine\nonly.'}, card={'text': {'fr': {'saves_need': 'FR'}}})
        self.assertEqual(mods.saves_need(self.folder), ('marked', 'Mine only.'))
        self.assertEqual(mods.saves_need(self.folder, 'fr'), ('marked', 'FR'))
        self.write({'which': 'every', 'text': 'a' * 400})
        self.assertEqual(mods.saves_need(self.folder), ('every', ''))
        for bad in ('every', {}, {'which': 'some'}, {'which': 'none'}, {'which': 'marked'}, {'which': 'every', 'flag': 'ours'}, {'which': 'every', 'flag': ''}, {'which': 'new', 'flag': 1}):
            self.write(bad)
            self.assertIsNone(mods.saves_need(self.folder), bad)
        (self.folder / 'mod.json').write_text('{"id": "quiet-camps", "x": ' + '[' * 200000 + ']' * 200000 + '}', encoding='utf-8')
        self.assertIsNone(mods.saves_need(self.folder), 'nested too deep to read')
        self.write({'which': 'marked', 'flag': 'ours'})
        (self.folder / 'mod.ini').write_text('id=quiet-camps\n')
        self.assertIsNone(mods.saves_need(self.folder))

    def toggle(self, answer, enabled=False):
        """The Mods page's Turn on, without a window: what was asked, and whether the mod was switched."""
        from installer import gui_mods
        entry = {'id': 'quiet-camps', 'name': 'Quiet Camps', 'installed': True, 'enabled': enabled}
        me = mock.Mock(cat=Cat(), dest=self.dest, selected=lambda: (entry, None))
        me.ask = lambda *a, **k: gui_mods.ModsPage.ask(me, *a, **k)
        with mock.patch.object(gui_mods.ui, 'ask', return_value=answer) as ask:
            gui_mods.ModsPage.on_toggle(me)
        return [c.args[1] for c in ask.call_args_list], me.run.called

    def test_asks_before_turning_it_on(self):
        try:
            from installer import gui_mods  # noqa: F401
        except ImportError as e:
            self.skipTest(f'no tkinter: {e}')
        self.write({'which': 'new'})
        asked = ["Turn on Quiet Camps?\n\nGames you start while this mod is on will need it. Your other saves aren't affected."]
        self.assertEqual(self.toggle(True), (asked, True))
        self.assertEqual(self.toggle(False), (asked, False))
        self.assertEqual(self.toggle(False, enabled=True), ([], True))   # off: Setup knows nothing of the saves
        self.write(None)
        self.assertEqual(self.toggle(False), ([], True))


if __name__ == '__main__':
    unittest.main()
