"""Where finished missions took the player (tools/savegen/visited.py) on made-up tables and placement files.

Mission 900 has a step for each case; the spots its objectives mark are on the map of zone 2 unless said:

    901 a spot in the place Hill      902 leaves by a: Hill, by b: gathers at Crate  903 gathers items at Hill
    904 gathers at the box Chest      905 a spot of zero, and a marker of zone 99   906 Hill's spot, on zone 4's map
    907 gathers further from Chest    908 a spot in Volitaris                      909 goes to Chest
    910 one of two: Hill or Far's     911 a spot in the interior
"""
import contextlib
import io
import json
import math
import struct
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
import savegen_fixture as F  # noqa: E402
import savegen_learn_test as LT  # noqa: E402
import savegen_missions_test as MT  # noqa: E402
import didyoumean  # noqa: E402
import gameconst as K  # noqa: E402
import missions as M  # noqa: E402
import places as P  # noqa: E402
import rules  # noqa: E402
import savegen  # noqa: E402
import visited as V  # noqa: E402
import world as W  # noqa: E402

MISSION = 900
HILL, VALLEY, LAND, SHED, SITE, FAR, COVE, ROOM = range(6500, 6508)       # place flags
# name: flag, kind, zone
PLACES = {'Hill': (HILL, 1, 2), 'Valley': (VALLEY, 4, 2), 'Land': (LAND, 4, 2), 'Shed': (SHED, 2, 2),
          'Site': (SITE, 5, 2), 'Far': (FAR, 1, 4), 'Cove': (COVE, 1, 21), 'Room': (ROOM, 1, 17)}
CHEST, CRATE, BARREL, LOST, TWIN = 1, 2, 3, 4, 5                    # treasure boxes; LOST is on no map
FLAT = (0, 0, 0)
QUARTER = (0, math.pi / 6, 0)
SEGMENT = 9100                                                      # segment n: its flag is SEGMENT + n
# map -> places: (label, position, rotation, size)
AREAS = {1501: [('Hill', (100, 0, 0), FLAT, (20, 10, 20)), ('VALLEY', (100, 0, 0), FLAT, (60, 40, 60)),
                ('Land', (100, 0, 0), FLAT, (400, 400, 400)), ('Site', (100, 0, 0), FLAT, (20, 10, 20)),
                ('Shed', (500, 0, 0), QUARTER, (100, 10, 10)), ('Nowhere', (100, 0, 0), FLAT, (20, 10, 20))],
         1601: [('Far', (100, 0, 0), FLAT, (20, 10, 20)), ('Far', (900, 0, 0), FLAT, (20, 10, 20))],
         4000: [('Room', (1, 1, 1), FLAT, (4, 4, 4))],
         6000: [('Cove', (7, 7, 7), FLAT, (2, 2, 2))]}
CHESTS = {1501: [('Chest', (300, 0, .0625), FLAT, FLAT), ('Crate', (900, 0, 0), FLAT, FLAT),
                 ('Barrel', (500, 0, 0), FLAT, FLAT)],
          1601: [('Twin', (300, 0, 1), FLAT, FLAT)]}


def placement(records, count=None):
    """A placement file with labels: every record has one of its own, behind one nobody uses."""
    n = len(records)
    out = struct.pack('<4sII4x', b'SPT ', 1, 2)
    out += struct.pack('<4sHHI4x', b'GIMK', 1, n if count is None else count, 16 + 56 * n)
    for i, (_, at, rotation, size) in enumerate(records, 1):
        out += struct.pack('<8x9f8xI', *at, *rotation, *size, i)
    out += struct.pack('<4sHHI4x', b'LABL', 5, n + 1, 16 + 16 * (n + 1))
    return out + b''.join(struct.pack('16s', name.encode()) for name in ('unused', *(r[0] for r in records)))


def files():
    return {**{'gimmick/%d/arrangement_locationdata.gimk' % m: placement(r) for m, r in AREAS.items()},
            **{'gimmick/%d/arrangement_tboxpopdata.gimk' % m: placement(r) for m, r in CHESTS.items()}}


def spec():
    sp = LT.spec()
    quest, task = sp['FLD_questlist'][1], sp['FLD_QuestTask'][1]
    targets = sp['FLD_TargetList'][1]

    def spot(row, x, y=0, z=0, zone=2):
        targets[row] = {'posX1': x, 'posY1': y, 'posZ1': z, 'zone1': zone}
    spot(20, 109, 4, -9)
    spot(21, 300, 0, 3)
    spot(22, 0)
    spot(23, 109, zone=99)
    spot(24, 105, zone=4)
    spot(25, 902)
    spot(26, 300, 0, -3)
    spot(28, 905, zone=4)
    spot(29, 1, 1, 1, zone=17)
    spot(27, 7, 7, 7, zone=21)

    def step(row, *objectives, **more):
        task[row] = {k: v for cols, values in zip(M.OBJ_COLS, objectives) for k, v in zip(cols, values)}
        task[row].update(more)
        quest[row] = {'prt_quest_id': MISSION, K.STEP_INDEX: 100 + row, K.TASK_ID: row, 'next_quest_a': row + 1}
    quest[MISSION]['next_quest_a'] = 901
    step(901, (1, 0, 20, 0, 0))
    step(902, (1, 0, 20, 0, 0), (V.GATHER, 30, 25, 0, 0), **{rules.EXIT_B[1]: 1})
    step(903, (V.GATHER, 30, 20, 0, 0))
    step(904, (V.GATHER, 30, 21, 0, 0))
    step(905, (1, 0, 22, 0, 0), (1, 0, 23, 0, 0))
    step(906, (1, 0, 24, 0, 0))
    step(907, (V.GATHER, 30, 26, 0, 0))
    step(908, (1, 0, 27, 0, 0))
    step(909, (1, 0, 21, 0, 0), (2, 41, 21, 0, 0))
    step(910, (1, 0, 20, 0, 0), (1, 0, 28, 0, 0), **{rules.ANY: 1})
    step(911, (1, 0, 29, 0, 0))
    quest[911]['next_quest_a'] = 10000
    sp[P.LOCATIONS] = (['flg', P.KIND, P.MENU_ROW, M.TEXT_COL], {
        i: {'flg': flag, P.KIND: kind, P.MENU_ROW: 10 + i, M.TEXT_COL: name}
        for i, (name, (flag, kind, _)) in enumerate(PLACES.items(), 1)})
    sp[P.LOCATION_MENU] = ([P.MENU_ZONE], {10 + i: {P.MENU_ZONE: z} for i, (_, _, z) in enumerate(PLACES.values(), 1)})
    sp[W.BOXES] = ([M.TEXT_COL], {CHEST: {M.TEXT_COL: 'chest'}, CRATE: {M.TEXT_COL: 'Crate'},
                                 BARREL: {M.TEXT_COL: 'Barrel'}, LOST: {M.TEXT_COL: 'Lost'},
                                 TWIN: {M.TEXT_COL: 'Twin'}})
    sp['SEG_NormalList'] = (['flg_evt_stat', 'evt_clear_type', 'evt_clear_value1'], {
        1: {'flg_evt_stat': SEGMENT + 1, 'evt_clear_type': 2, 'evt_clear_value1': MISSION},
        2: {'flg_evt_stat': SEGMENT + 2, 'evt_clear_type': 2, 'evt_clear_value1': 901},
        3: {'flg_evt_stat': SEGMENT + 3, 'evt_clear_type': 3, 'evt_clear_value1': MISSION},
        4: {'evt_clear_type': 2, 'evt_clear_value1': MISSION}})
    return sp


class VisitedCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.dir = Path(tmp.name)
        cls.folder, cls.ms = cls.game_of(cls.dir / 'game', files())

    @staticmethod
    def game_of(folder, placed):
        folder = F.fake_game(folder, spec(), {'bdat/us/common_ms.bdat': MT.text(MT.NAMES), **LT.FILES, **placed})
        return folder, M.Missions(savegen.Game(savegen.Tables(folder)), folder)

    def state(self, *finished, flags=(), **values):
        """A state with these steps left by a, or `s902=3` for another value, after visited.apply."""
        st = savegen.State(self.ms.g)
        st.flags.update({(1, f): 1 for f in flags})
        st.flags.update({(2, 100 + row): 2 for row in finished})
        st.flags.update({(2, 100 + int(k[1:])): v for k, v in values.items()})
        V.apply(st, self.ms)
        return st

    def found(self, *a, **kw):
        return {f for f in range(6500, 6508) if self.state(*a, **kw).flags.get((1, f))}

    def opened(self, *a, **kw):
        return {b for b in range(1, 6) if self.state(*a, **kw).flags.get((1, K.BOX_OPENED + b))}


class PlacedTest(VisitedCase):
    def test_records_and_labels(self):
        self.assertEqual(V.placed(placement(AREAS[1601][:1] + CHESTS[1501][:1])), [
            ('FAR', (100, 0, 0), FLAT, (20, 10, 20)), ('CHEST', (300, 0, .0625), FLAT, FLAT)])
        self.assertEqual(V.placed(placement([])), [])

    def test_a_record_without_a_label_is_left_out(self):
        data = bytearray(placement(CHESTS[1501]))
        struct.pack_into('<I', data, 32 + 56 + 52, 4)
        self.assertEqual([r[0] for r in V.placed(data)], ['CHEST', 'BARREL'])

    def test_a_damaged_file_is_refused(self):
        good = placement(CHESTS[1501])
        for n, bad in enumerate((good[:200], b'XPT ' + good[4:], placement(CHESTS[1501], count=2),
                                 good[:16] + b'GIMX' + good[20:], good[:30],
                                 placement([('Chest', (300, 0, 0), (0, math.inf, 0), FLAT)]))):
            _, ms = self.game_of(self.dir / ('bad%d' % n), {'gimmick/1501/arrangement_tboxpopdata.gimk': bad})
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(didyoumean.UsageError) as e:
                V.Visited(ms)
            self.assertIn('gimmick/1501/arrangement_tboxpopdata.gimk in the game files is damaged', str(e.exception))


class AreaTest(unittest.TestCase):
    def test_it_is_turned_about_the_vertical_axis(self):
        """A long box, turned by 30 degrees: its far end is on one side only."""
        area = V.Area((500, 0, 0), QUARTER, (100, 10, 10))
        along = [d * 45 for d in (math.cos(math.pi / 6), math.sin(math.pi / 6))]
        self.assertTrue(area.holds((500 + along[0], 0, -along[1])))
        self.assertFalse(area.holds((500 + along[0], 0, along[1])))
        self.assertFalse(area.holds((545, 0, 0)))
        self.assertFalse(area.holds((500 + along[0] * 1.2, 0, -along[1] * 1.2)))        # past the end

    def test_it_can_be_turned_the_other_way(self):
        area = V.Area((0, 0, 0), (0, -math.pi / 6, 0), (100, 10, 10))
        self.assertTrue(area.holds((39, 0, 22.5)))
        self.assertFalse(area.holds((39, 0, -22.5)))

    def test_its_size_is_from_end_to_end(self):
        area = V.Area((10, 20, 30), FLAT, (2, 4, 6))
        self.assertTrue(area.holds((11, 22, 33)))
        for spot in ((11.1, 20, 30), (10, 22.1, 30), (10, 20, 33.1), (8.9, 20, 30), (10, 17.9, 30), (10, 20, 26.9)):
            self.assertFalse(area.holds(spot), spot)


class StepTest(VisitedCase):
    def test_a_marked_spot_finds_its_places(self):
        """Hill, with Valley and Land around it; the site there waits for its probe."""
        self.assertEqual(self.found(901), {HILL, VALLEY, LAND})
        self.assertEqual(self.found(), set())
        self.assertEqual(self.found(s901=1), set())         # taken, not finished

    def test_only_the_exit_taken_counts(self):
        self.assertEqual((self.found(902), self.opened(902)), ({HILL, VALLEY, LAND}, set()))
        self.assertEqual((self.found(s902=3), self.opened(s902=3)), (set(), {CRATE}))

    def test_gathering_finds_no_place(self):
        self.assertEqual(self.found(903), set())

    def test_a_spot_at_a_box_opens_it(self):
        self.assertEqual(self.opened(904), {CHEST})
        self.assertEqual(self.found(904), {LAND})
        self.assertEqual(self.opened(907), set())           # just over three meters off

    def test_a_box_stays_closed_until_the_step_that_empties_it(self):
        """The steps before it lead there as well."""
        self.assertEqual((self.opened(909), self.found(909)), (set(), {LAND}))
        self.assertEqual(self.opened(909, s904=1), set())
        self.assertEqual(self.opened(909, 904), {CHEST})

    def test_no_spot_and_no_such_zone(self):
        self.assertEqual((self.found(905), self.opened(905)), (set(), set()))

    def test_a_spot_counts_on_its_own_map(self):
        self.assertEqual(self.found(906), {FAR})
        self.assertEqual((self.found(908), self.found(911)), ({COVE}, {ROOM}))

    def test_of_objectives_where_one_is_enough_the_first_counts(self):
        self.assertEqual(self.found(910), {HILL, VALLEY, LAND})

    def test_regions(self):
        flags = self.state(906).flags
        self.assertEqual({i for b, i in flags if b == 1 and i < 6400}, {K.REGION_FLAG + 4})


class BoxTest(VisitedCase):
    def test_an_opened_box_finds_its_places(self):
        self.assertEqual(self.found(flags=[K.BOX_OPENED + BARREL]), {SHED})
        self.assertEqual(self.found(flags=[K.BOX_OPENED + LOST]), set())

    def test_the_boxes_it_opens_are_reported(self):
        said = ('finished missions', 'treasure boxes opened, contents not granted: 1')
        self.assertEqual(self.state(904).bypassed, [said])
        self.assertEqual(self.state(904, flags=[K.BOX_OPENED + CHEST]).bypassed, [])
        self.assertEqual(self.state(901).bypassed, [])


class SegmentTest(VisitedCase):
    def test_a_finished_mission_or_step_clears_its_segment(self):
        def cleared(*a, **kw):
            return {i - SEGMENT: v for (b, i), v in self.state(*a, **kw).flags.items() if b == 2 and i > SEGMENT}
        self.assertEqual(cleared(MISSION), {1: 3})
        self.assertEqual(cleared(901), {2: 3})
        self.assertEqual(cleared(s900=3), {1: 3})
        self.assertEqual(cleared(s900=1), {})
        self.assertNotIn((2, 0), self.state(MISSION).flags)

    def test_the_note_counts_what_is_new(self):
        note = lambda *a, **kw: self.state(*a, **kw).notes[-1].split(': ')[1]
        self.assertEqual(note(MISSION, 901, 904), '3 more places, 1 treasure boxes, 2 map segments')
        self.assertEqual(note(901, flags=[HILL, LAND], s9002=3), '1 more places, 0 treasure boxes, 0 map segments')


class CommandTest(VisitedCase):
    def run_state(self, *args):
        """(lines, report) of a state command."""
        out, report = self.dir / 'o.txt', self.dir / 'r.json'
        with contextlib.redirect_stderr(io.StringIO()):
            savegen.main(['--game', self.folder, 'state', *args, '--out', str(out), '--report', str(report)])
        return out.read_text().splitlines(), json.loads(report.read_text())

    def test_a_state(self):
        args = '--after', '3', '--missions', str(MISSION)
        lines, report = self.run_state(*args)
        want = ['flag:1:%d=1' % f for f in (HILL, VALLEY, LAND, FAR, COVE, ROOM, K.BOX_OPENED + CHEST)]
        want += ['flag:2:%d=3' % (SEGMENT + n) for n in (1, 2)]
        self.assertEqual([x for x in want if x not in lines], [])
        self.assertIn('finished missions: treasure boxes opened, contents not granted: 1', report['bypassed'])
        self.assertTrue([n for n in report['notes'] if '6 more places, 1 treasure boxes, 2 map segments' in n])
        off, _ = self.run_state(*args, '--learned', 'off')
        self.assertEqual([x for x in want if x in off], [])

    def test_a_box_the_map_options_open(self):
        """They come first, so where such a box stands counts as visited."""
        def survey(st, *_):
            st.flags[(1, K.BOX_OPENED + BARREL)] = 1
            return {}
        with mock.patch.object(W, 'apply', survey):
            self.assertIn('flag:1:%d=1' % SHED, self.run_state('--after', '3')[0])


if __name__ == '__main__':
    unittest.main()
