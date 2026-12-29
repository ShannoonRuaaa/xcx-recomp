"""The values real saves hold after each chapter (tools/savegen/held.py) and the map's rules (places.py), on made-up
tables."""
import sys
import unittest
import zlib
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
import savegen_fixture as F  # noqa: E402
import savegen_learn_test as LT  # noqa: E402
import gameconst as K  # noqa: E402
import held  # noqa: E402
import places  # noqa: E402
import savegen  # noqa: E402

HEXES = [(1, i) for i in range(2410, 2422)]
CHAPTERS = (0, *K.CHAPTER_ROWS)
# The place flags of the FrontierNav sites, first and last of each run of them
SITES = ((6488, 6492), (6494, 6509), (6572, 6593), (6644, 6665), (6714, 6733), (6775, 6790), (6843, 6845))
LISTS = (held.PROLOGUE, held.PLACES, held.REGIONS, held.BOXES, held.SWITCHES, held.UNEXPLAINED, held.PEOPLE)


class HeldTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.game = savegen.Game(F.tables(F.spec()))

    def state(self, chapters=(), story=5000, flags=None, done=(), game=None):
        st = SimpleNamespace(story=story, chapters_done=list(chapters), flags=dict(flags or {}), done=done,
                             notes=[], bypassed=[])
        held.apply(st, game or self.game)
        return st

    def rules(self, **a):
        """The flags of a state without the prologue's list, which every state has."""
        return {k: v for k, v in self.state(**a).flags.items() if k not in held.after(0)}

    def test_the_lists(self):
        every = [(c, k) for c in CHAPTERS for k in held.after(c)]
        self.assertEqual(len(every), 43)
        self.assertEqual(len({k for _, k in every}), 43)        # none twice
        for listed in LISTS:
            self.assertLessEqual({*listed}, {*CHAPTERS})
        for c in CHAPTERS:
            for (bits, _), value in held.after(c).items():
                self.assertTrue(0 < value < 1 << bits)
        self.assertEqual(max(i for i in held.PROLOGUE[0] if i > 39000), K.SCENE_SEEN - 1)
        for c, listed in held.BOXES.items():
            self.assertTrue(all(6919 <= i <= 7800 for i in listed), c)      # the flags of the box table's rows
        for c, listed in held.REGIONS.items():
            self.assertTrue(all(0 < i - K.REGION_FLAG < 27 for i in listed), c)

    def test_no_place_is_a_frontiernav_site(self):
        """Such a place is found with its probe, which nothing here writes."""
        for i in (i for listed in held.PLACES.values() for i in listed):
            self.assertFalse(any(first <= i <= last for first, last in SITES), i)

    def test_no_entry_changed_by_mistake(self):
        """The sum of all entries: a mistyped digit or an entry moved to another chapter shows here."""
        text = repr([(c, sorted(held.after(c).items())) for c in CHAPTERS])
        self.assertEqual(zlib.crc32(text.encode()), 2317289009,
                         'a list changed: check it against the saves, then update this')

    def test_a_state_has_the_lists_of_its_finished_chapters(self):
        flags = self.state([1, 4], story=3009).flags
        self.assertEqual({k: v for k, v in flags.items() if k not in HEXES},
                         {**held.after(0), **held.after(1), **held.after(4)})
        self.assertEqual(self.state(story=1001).flags, held.after(0))

    def test_what_the_state_says_stays(self):
        flags = self.state([5], flags={(1, 6595): 0}).flags
        self.assertEqual((flags[1, 6595], flags[1, 6596]), (0, 1))

    def test_the_boxes_are_reported(self):
        """Only those the list opens: one the state speaks of already is not its doing."""
        def said(**a):
            return self.state(**a).bypassed
        what = 'treasure boxes opened, contents not granted: %d'
        self.assertEqual(said(chapters=[1, 2, 3]), [])
        self.assertEqual(said(chapters=[4]), [('real saves', what % 2)])
        self.assertEqual(said(chapters=[4, 5]), [('real saves', what % 3)])
        self.assertEqual(said(chapters=[4, 5], flags={(1, 7051): 0}), [('real saves', what % 2)])

    def test_a_listed_place_discovers_its_region(self):
        spec = F.spec()
        spec[places.LOCATIONS][1][1]['flg'] = 6527
        self.assertEqual(self.state([4], game=savegen.Game(F.tables(spec))).flags.get((1, K.REGION_FLAG + 4)), 1)

    def test_members_have_their_mark(self):
        def marks(story, *recruited, **a):
            flags = {(1, 2000 + pc): 1 for pc in recruited}
            return {i - 2500 for bits, i in self.rules(story=story, flags=flags, **a) if bits == 2}
        self.assertEqual(marks(3009, 5, 19), set())
        self.assertEqual(marks(3010, 5, 19), {5, 19})
        joins, leaves = F.LAO_RANGE
        self.assertEqual(marks(joins - 1), set())
        self.assertEqual(marks(joins), {3})          # Lao joins with the story, and keeps it when he has left
        self.assertEqual(marks(leaves + 1, 5), {3, 5})
        self.assertEqual(self.rules(story=3010, flags={(1, 2005): 0}).get((2, 2505)), None)

    def test_a_member_who_joins_with_a_mission(self):
        spec = F.spec()
        F.quest_cond(spec, 50, (77, 2, 3))
        F.cond(spec, 500, (2, 50))
        F.put(spec, 'MNU_MemberChange', 8, in_cond=500)
        game = savegen.Game(F.tables(spec))
        self.assertNotIn((2, 2508), self.state(game=game).flags)
        self.assertEqual(self.state(game=game, done={77: ''}).flags.get((2, 2508)), 1)

    def test_new_la_shows_from_chapter_3_on(self):
        self.assertEqual(self.rules(story=2007), {})
        self.assertEqual(self.rules(story=3001), {})
        self.assertEqual(self.rules(story=3002), dict.fromkeys(HEXES, 1))

    def test_a_region_is_discovered_with_a_place_in_it(self):
        def regions(flags):
            return {i - K.REGION_FLAG for bits, i in self.rules(story=0, flags=flags) if K.REGION_FLAG < i < 6200}
        self.assertEqual(regions({(1, 2402): 1}), {5})
        self.assertEqual(regions({(1, 2401): 1, (1, 2402): 0}), {4})
        self.assertEqual(regions({(1, 0): 1}), set())       # a place without a flag

    def test_places_no_map_has(self):
        spec = F.spec()
        columns, rows = spec[places.LOCATIONS]
        rows[min(places.UNPLACED)] = dict(rows[1])
        self.assertEqual([p['_id'] for p in places.places(F.tables(spec))], [1, 2])


class StateTest(LT.LearnCase):
    def test_the_state_file(self):
        on, _, _, report = self.made('--after', '5')
        off, _, _, _ = self.made('--after', '5', '--learned', 'off')
        want = {k: v for c in range(6) for k, v in held.after(c).items()}
        self.assertEqual({k: on.get(k) for k in want}, want)
        self.assertEqual([k for k in [*want, *HEXES] if k in off], [])
        self.assertTrue({*HEXES} <= {*on})
        self.assertIn('real saves: treasure boxes opened, contents not granted: 3', report['bypassed'])
        marks = {(2, 2500 + pc) for pc in (2, 3, 5, 7, 11, 12, 14)}     # the party of chapter 5
        self.assertEqual({k for k in on if k[0] == 2 and 2500 < k[1] <= 2530}, marks)
        self.assertIn("real saves also hold (tools/savegen/held.py): %d listed flags, %d for party members, New LA's "
                      "hexes and regions" % (len(want), len(HEXES) + len(marks)), '\n'.join(report['notes']))

    def test_inside_a_chapter(self):
        """Its own list comes when it is finished."""
        flags, _, _, _ = self.made('--at', 'ch5-step05')
        self.assertEqual((flags.get((1, 7051)), flags.get((1, 7050))), (1, None))


if __name__ == '__main__':
    unittest.main()
