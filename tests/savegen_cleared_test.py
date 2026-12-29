"""The cleared game a state after chapter 13 is (tools/savegen/cleared.py), on made-up tables."""
import sys
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
import savegen_fixture as F  # noqa: E402
import savegen_learn_test as LT  # noqa: E402
import cleared  # noqa: E402
import gameconst as K  # noqa: E402
import missions  # noqa: E402
import relations  # noqa: E402
import rules  # noqa: E402
import savegen  # noqa: E402
import visited  # noqa: E402
import world  # noqa: E402

ACTS = [2465, 2477, 2503]
STORY = 12032                                       # the fixture's end of chapter 12
FIGURES = {0x9AFA0: ('u16', 0x101), 0x9AFA2: ('u16', 0x101), 0x9AFA4: ('u16', 0x101), 0x9AFA6: ('u16', 0x101),
           0x9AFA8: ('u16', 0x101)}
TIPS = {K.TIP_SEEN + n for n in (71, 73, 76)}       # the seen bytes of tips 250, 252 and 255 there


def spec():
    """The fixture, with an objective and a counter on the last act's step."""
    sp = F.spec()
    sp['FLD_questlist'][0].append(K.TASK_ID)
    F.put_cells(sp, 'FLD_questlist', 2504, {K.TASK_ID: 40})
    kind, target = rules.OBJECTIVES[0]
    sp['FLD_QuestTask'] = ([kind, target], {40: {kind: rules.FIGHT, target: 3}})
    sp['FLD_QuestSuppress'] = ([rules.FIGHT_COUNTER, rules.FIGHT_COUNT],
                               {3: {rules.FIGHT_COUNTER: 601, rules.FIGHT_COUNT: 4}})
    return sp


STEP = {(1, rules.OBJECTIVE_BASE + 120): 0, (8, 601): 0, (1, K.TAKEN_BASE + 2504): 0}


class ClearedTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.game = savegen.Game(F.tables(spec()))

    def make(self, *args, game=None):
        args = savegen.build_parser().parse_args(['--bdat', 'made up', 'state', *args])
        return savegen.make_state(game or self.game, args)

    def test_the_story_is_back_at_the_end_of_chapter_12(self):
        st = self.make('--after', '13.3')
        self.assertEqual((st.story, st.lines()[1]), (STORY, 'scenario=%d' % STORY))
        self.assertNotIn(cleared.STORY, st.flags)
        self.assertIn('the game is cleared: story 12032 again instead of 15035, and chapter 13 can be played again',
                      st.notes)

    def test_chapter_13_can_be_played_again(self):
        st = self.make('--after', '13.3')
        for mid in ACTS:
            for row, column in ((mid, K.MISSION_INDEX), (mid + 1, K.STEP_INDEX)):
                self.assertEqual(st.flags[2, self.game.q[row][column]], 0, row)
                self.assertEqual(st.flags[1, K.TAKEN_BASE + row], 0, row)
        self.assertEqual({k: st.flags.get(k) for k in STEP}, STEP)
        self.assertFalse({*ACTS} & ({*st.done} | {*st.accept}))
        self.assertTrue({81, 73} <= {*st.done} and {81, 73} <= {*st.accept})        # chapters 12 and 11 stay

    def test_what_the_clear_adds(self):
        st = self.make('--after', '13.3')
        flags = [st.flags.get((1, i)) for i in (41200, 40097, 40098, 40099, 40088, 35623, 41202)]
        self.assertEqual(flags, [1, 1, 1, 1, 1, 0, None])
        self.assertEqual({k: st.data.get(k) for k in FIGURES}, FIGURES)
        self.assertEqual({k for k in st.data_or if st.data_or[k] & 1} & TIPS, TIPS)

    def test_a_member_of_chapter_13_stays(self):
        st = self.make('--after', '13.3')
        self.assertEqual((st.flags[1, 2019], 19 in st.roster), (1, True))

    def test_no_grant_undoes_the_clear(self):
        """Grants come after the flags: a city status that is one of the flags reset goes."""
        st = savegen.State(self.game)
        keep = ['item 29 103 1', 'status CITY_MULTI_STS 77 1', 'status CITY_MULTI 43 1']
        st.story, st.grants = 15035, ['status CITY_MULTI_STS 43 1', *keep]
        st.notes = ['mission 2465: under way', 'mission 81: under way']
        cleared.apply(st, rules.MissionRules(self.game), lambda row: None)
        self.assertEqual((st.grants, st.notes[0]), (keep, 'mission 81: under way'))

    def test_a_mission_the_clear_resets_is_refused(self):
        sp = spec()
        sp[cleared.TABLE][1][99] = {cleared.WIDTH: 2, 'flag_index': 100 + 2100, 'value': 0}
        game = savegen.Game(F.tables(sp))
        self.assertEqual(self.make('--after', '13.3', game=game).flags[1, K.TAKEN_BASE + 2100], 0)
        with self.assertRaises(SystemExit) as e:
            self.make('--after', '13.3', '--missions', '2100', game=game)
        self.assertIn("mission 2100 can't be in a state after chapter 13", str(e.exception))

    def test_a_mission_in_progress_the_clear_resets_is_refused(self):
        st = savegen.State(self.game)
        st.story, st.mission = 15035, {'id': 2503}
        with self.assertRaises(SystemExit) as e:
            cleared.apply(st, rules.MissionRules(self.game), lambda row: None)
        self.assertIn("mission 2503 can't be in a state after chapter 13", str(e.exception))

    def test_only_after_the_last_act(self):
        for args in (['--after', '12'], ['--after', '13.2']):
            st = self.make(*args)
            self.assertNotIn(cleared.CLEARED, st.flags)
            self.assertFalse({*FIGURES} & {*st.data} or TIPS & {*st.data_or})
        self.assertEqual(self.make('--after', '13.2').story, 14034)

    def test_a_mission_only_offered_during_chapter_13_is_reported(self):
        st = self.make('--after', '13.3')
        st.story, st.mission, st.mission_offer, st.bypassed = 15035, {'id': 700}, [901, 902, 903], []
        sp = spec()
        F.put(sp, 'FLD_ConditionList_Scenario', 300, S_FLG_MIN=13021, S_FLG_MAX=15035)
        F.put(sp, 'FLD_ConditionList_Scenario', 301, S_FLG_MIN=STORY, S_FLG_MAX=0)
        F.put(sp, 'FLD_ConditionList_Scenario', 302, S_FLG_MIN=11001, S_FLG_MAX=STORY)
        F.cond(sp, 901, (1, 300))
        F.cond(sp, 903, (1, 302))
        F.cond(sp, 902, (1, 301))
        st.g = savegen.Game(F.tables(sp))
        cleared.apply(st, rules.MissionRules(st.g), lambda row: None)
        self.assertEqual(st.bypassed, [('mission 700 offer', 'story 13021..15035 (cleared: 12032)')])


class FileTest(LT.LearnCase):
    def test_the_state_file(self):
        for learned in ('on', 'off'):
            flags, accepted, _, report = self.made('--after', '13.3', '--learned', learned)
            self.assertEqual((report['story'], flags.get(cleared.CLEARED)), (STORY, 1), learned)
            self.assertFalse({*map(str, ACTS)} & {*report['missions_done']} or {*ACTS} & {*accepted}, learned)

    def test_the_clear_comes_last(self):
        """What the chapter leaves is worked out at the story value of its own end."""
        order = []

        def noted(name, real):
            return lambda *a, **k: (order.append(name), real(*a, **k))[1]
        with mock.patch.object(rules, 'apply', noted('rules', rules.apply)), \
                mock.patch.object(relations, 'apply', noted('relations', relations.apply)), \
                mock.patch.object(world, 'apply', noted('world', world.apply)), \
                mock.patch.object(visited, 'apply', noted('visited', visited.apply)), \
                mock.patch.object(cleared, 'apply', noted('cleared', cleared.apply)):
            self.made('--after', '13.3')
        self.assertEqual((order[-1], sorted(order)), ('cleared', ['cleared', 'relations', 'rules', 'visited', 'world']))

    def test_a_mission_offered_only_in_the_last_act_is_refused(self):
        out = str(self.dir / 'refused.txt')
        with mock.patch.object(cleared, 'missions_reset', return_value={700}), \
                mock.patch.object(missions.Missions, 'story_range', return_value=(15018, 15027)):
            for after in ((), ('--after', '13.2'), ('--after', '13.3')):
                code, _, err = self.command('state', *after, '--mission', '700', '--out', out)
                self.assertNotEqual(code, 0)
                self.assertIn('mission 700 is offered only while chapter 13.3 is under way', err, after)

    def test_a_mission_the_clear_resets_can_be_in_progress_before(self):
        with mock.patch.object(cleared, 'missions_reset', return_value={700}):
            _, _, _, report = self.made('--mission', '700')
        self.assertEqual(report['mission']['id'], 700)

    def test_with_a_mission_in_progress(self):
        flags, _, _, report = self.made('--after', '13.3', '--mission', '700')
        self.assertEqual((report['story'], flags.get(cleared.CLEARED)), (STORY, 1))


if __name__ == '__main__':
    unittest.main()
