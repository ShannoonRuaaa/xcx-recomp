"""What the story scenes leave in a save (tools/savegen/learn.py) on made-up scripts.

Chapter 5 of savegen_points_test.py with scripts of its own. Its field script plays xs05010000, xs05020000 and
xs05040000; the numbers of the flags, people, items and missions are made up.

    xs05000000  takes the chapter                       xs05005000  does what xs05010000 does, and nothing starts it
    xs05010000  step 33, story 5005                     xs05025000  an event starts it, and it leads into xs05030100
    xs05020000  goes on to xs05020050 or xs05020100     xs05026000  leads there too, but nothing starts it
    xs05020050  story 5006                              xs05060000  nothing starts it, but it moves the story (5007)
    xs05020100  a dead end                              xs05070000  an event starts it; it does nothing for the story
    xs05030100  step 36, story 5008
    xs05040000  goes on to xs05040100: step 37, story 5025, the city scene of the router

In chapter 6 either xs06010000 or xs06010010 plays, and xs06020000 is another mission's. In chapter 7 xs07020000 plays
twice, for steps 50 and 51, each time at the one of two places that is left.
"""
import gc
import json
import sys
import unittest
import weakref
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
import savegen_fixture as F  # noqa: E402
import savegen_missions_test as MT  # noqa: E402
import savegen_points_test as PT  # noqa: E402
import sb_fixture  # noqa: E402
import gameconst as K  # noqa: E402
import learn  # noqa: E402
import missions  # noqa: E402
import points  # noqa: E402
import savegen  # noqa: E402

COUNTER = 12        # the counter of "fight 2 of enemy 42"
CITY = 27057        # setting CITY_MULTI: its 1-bit flags


def spec():
    sp = PT.spec()
    quest = sp['FLD_questlist'][1]
    quest[720]['next_quest_a'] = 721        # a mission of one fight, 720, which a scene ends
    quest[721] = {'prt_quest_id': 720, K.STEP_INDEX: MT.STATE + 721, 'next_quest_a': 10000, K.TASK_ID: 6}
    sp['FLD_EventPopList'][1][14] = {'script_name': 'chapt6.sb', 'script_start_id': 1, 'gameCondId': 950}
    quest[740]['next_quest_a'] = 741        # one that a scene ends and nothing starts
    quest[741] = {'prt_quest_id': 740, K.STEP_INDEX: MT.STATE + 741, 'next_quest_a': 10000}
    return sp


def scene(*sets, more=(), **keys):
    """PT.scene with calls of its own at the end."""
    said = [(v, 'SCENARIO') for v in sets] + [(r, 'QUEST_COMP1') for r in keys.get('ends', ())]
    return sb_fixture.program({'main': [*(('evt_status.set', 0, *x) for x in said), *more,
                                        *(('evt_quest.play', r) for r in keys.get('takes', ())),
                                        *(('evt_quit.script', x) for x in keys.get('then', ()))]})


FILES = {'script/jp/%s.sb' % n: data for n, data in {
    'chapt5': sb_fixture.program({
        'first': [('fld.playEvent', 'xs05010000'), ('fld.setFlag1', 1, 501), ('fld.setFlag1', 1, 61),
                  ('fld.addItem', 3, 5, 29), ('fld.addMiranium', 1000),
                  ('fld.addInnerEquipToItemBox', 4), ('fld.removeInnerEquipFromItemBox', 4),
                  *PT.fight(5001), ('call', 'won')],
        'won': [('fld.playEvent', 'xs05020000')],
        'second': [('fld.playEvent', 'xs05040000')],
        'aside': [('fld.playEvent', 'xs05070000'), ('fld.setFlag1', 1, 502)],
        'way': [('fld.playEvent', 'xs05025000')],
        'lesson': [('fld.setFlag1', 1, 503)]}, {4: 'first', 9: 'second', 10: 'aside', 11: 'way', 12: 'lesson'}),
    'xs01090100': scene(), 'xs01100100': scene(), 'xs03010100': scene(), 'xs04010000': scene(),
    'xs03020000': scene(2010, takes=[20]),
    # 706 is a step's row, which starts nothing; 730 has no steps
    'xs04040100': scene(4006, takes=[706, 730], more=[('fld.setFlag4', 1, 510)]),
    'xs05000000': scene(5002, takes=[PT.FIVE]),
    'xs05010000': scene(5005, ends=[33], more=[
        ('fld.setFlag4', 7, 510), ('evt_status.set', 1, 22, 'NPC_NAME'), ('evt_status.set', 5, 8, 'RELATE_HIDE'),
        ('evt_status.set', 9999, 0, 'MONEY')], takes=[700, 710, 720]),
    'xs05005000': scene(5005, ends=[33], more=[('fld.setFlag1', 1, 504)]),
    'xs05020000': scene(more=[('fld.setFlag1', 1, 71)], then=['xs05020050', 'xs05020100']),
    'xs05020050': scene(5006, ends=[34, 701]),
    'xs05020100': scene(more=[('fld.setFlag1', 1, 505)]),
    'xs05025000': scene(then=['xs05030100'], more=[('fld.setFlag1', 1, 506)]),
    'xs05026000': scene(then=['xs05030100'], more=[('fld.setFlag1', 1, 507)]),
    'xs05030100': scene(5008, ends=[36], more=[
        ('fld.setFlag4', 3, 510), ('evt_status.set', 6, 8, 'RELATE_HIDE'),
        ('if', [('fld.getFlag1', 71)], [('fld.setFlag1', 1, 508)]),
        ('evt_cond.begin', 0), ('evt_cond.state', 0, 800, 'QUEST'), ('evt_cond.exec',),         # nothing hangs on it
        ('if', [('evt_cond.begin', 0), ('evt_cond.exec',)], [('fld.setFlag1', 1, 509)]),
        ('if', [('evt_cond.begin', 0), ('evt_cond.state', 0, 800, 'QUEST'), ('evt_cond.exec',)], [
            ('if', [('evt_cond.begin', 0), ('evt_cond.exec',)], [('evt_status.set', 7, 8, 'RELATE_HIDE')]),
            ('if', [], [('evt_status.set', 7, 8, 'RELATE_HIDE')]),
            ('evt_status.set', 7, 8, 'RELATE_HIDE')]),
        ('if', [], [('fld.setFlag1', 1, 512)])]),
    'xs05040000': scene(then=['xs05040100']),
    'xs05040100': scene(5025, ends=[37, 711, 721, 741]),
    'xs05060000': scene(5007),
    'xs05070000': scene(more=[('fld.setFlag1', 1, 511)]),
    'chapt6': sb_fixture.program({'show': [('fld.playEvent', sb_fixture.ARG)], 'end': [
        ('call', 'show', 'xs06010000'), ('call', 'show', 'xs06010010'), ('call', 'show', 'xs06020000'),
        ('fld.addItem', 2, 103, 29),
                                          ('fld.addItem', 1, 6, 29)]}, {1: 'end'}),
    'xs06010000': scene(6005), 'xs06010010': scene(6005), 'xs06010180': scene(6006), 'xs06020000': scene(ends=[721]),
    'xs07020000': sb_fixture.program({'%s%d' % (time, place): [('fld.setFlag1', 1, flag), ('fld.setFlag1', 1, n)]
                                      for time, flag, n0 in (('first', 72, 520), ('second', 73, 530))
                                      for place, n in ((1, n0 + 1), (2, n0 + 2))}),
    'chapt7': sb_fixture.program({'fight': [
        ('fld.setFlag1', 1, 541), ('fld.playEvent', 'xs07010000'), ('fld.setFlag1', 1, 542),
        ('fld.playEvent', 'xs07020000'), ('if', [('fld.getFlag1', 71)], [('fld.setFlag1', 1, 543)])]}),
    'xs07010000': scene(7001),
    'xs99100100': scene(then=['xs99110100', 'xs99110110', 'xs99110120']),
    'xs99110100': scene(then=['xs06010000']),
    'xs99110110': scene(then=['xs05040100']),
    'xs99110120': scene(then=['xs04040100']),
}.items()}
PLAYED = ['xs05000000', 'xs05010000', 'xs05020000', 'xs05020050', 'xs05025000', 'xs05030100', 'xs05040000',
          'xs05040100', 'xs05060000']


class LearnCase(MT.MissionCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.folder = F.fake_game(cls.dir / 'learn', spec(), {'bdat/us/common_ms.bdat': MT.text(MT.NAMES), **FILES})
        cls.game = savegen.Game(savegen.Tables(cls.folder))
        cls.ms = MT.M.Missions(cls.game, cls.folder)
        cls.story = learn.Story(cls.ms)

    def made(self, *args):
        """({flag key: value}, accepted missions, grant lines, report) of a state command that works."""
        out, report, grant = (self.dir / n for n in ('o.txt', 'r.json', 'o.txt.grant.txt'))
        code, _, err = self.command('state', *args, '--out', str(out), '--report', str(report))
        self.assertEqual(code, 0, err)
        lines = out.read_text().splitlines()
        flags = {tuple(map(int, k.split(':')[1:])): int(v) for k, _, v in (x.partition('=') for x in lines)
                 if k.startswith('flag:')}
        return (flags, [int(x[7:]) for x in lines if x.startswith('accept=')],
                grant.read_text().splitlines()[1:] if grant.exists() else [], json.loads(report.read_text()))


class ScenesTest(LearnCase):
    def test_the_scenes_a_player_has_seen(self):
        self.assertEqual(self.story.played(5), PLAYED)

    def test_the_place_of_the_seen_marks(self):
        """By name; the game's list has some scenes again after two of them, and the router's are elsewhere."""
        seen = self.story.seen
        self.assertEqual([seen[n] - K.SCENE_SEEN for n in ('xs01090100', 'xs01100100', 'xs03010100', 'xs04010000',
                                                           'xs05000000')], [0, 2, 3, 8, 10])
        self.assertEqual((K.SCENE_SEEN, seen['xs99110110'], K.CITY_TAKEN), (39457, 39798, 164))

    def test_the_scenes_before_a_step(self):
        """Those whose value and steps are behind it; a scene that has neither goes with the one it leads into."""
        self.assertEqual(self.story.before(5, 5002, 33), PLAYED[:1])
        self.assertEqual(self.story.before(5, 5005, 34), PLAYED[:2])
        self.assertEqual(self.story.before(5, 5006, 35), PLAYED[:4])
        self.assertEqual(self.story.before(5, 5008, 37), [n for n in PLAYED if not n.startswith('xs0504')])

    def test_of_scenes_that_do_the_same_the_first_plays(self):
        self.assertEqual(self.story.played(6), ['xs06010000', 'xs06010180'])

    def test_a_scene_that_plays_once_for_each_step(self):
        self.assertEqual(self.story.before(7, 7002, 50), ['xs07010000'])
        self.assertEqual(self.story.before(7, 7003, 51), ['xs07010000', 'xs07020000'])
        flags = lambda *row: sorted(a[1] for _, a in self.story.writes(7, ['xs07020000'], *row)[0])
        self.assertEqual(flags(51), [72, 521])
        self.assertEqual(flags(), [72, 73, 521, 532])

    def test_a_function_of_the_field_script_is_done_up_to_the_scene_that_played(self):
        flags = lambda *names: [a[1] for name, a in self.story.writes(7, names)[1] if name == 'fld.setFlag1']
        self.assertEqual(flags('xs07010000'), [541])            # what it does between two scenes comes with the second
        self.assertEqual(flags('xs07010000', 'xs07020000'), [541, 542, 543])        # on a condition too

    def test_chapter_12_ends_in_scenes_of_another_number(self):
        self.assertEqual(points.SCENE_PREFIX[12], ('12', '30'))


class StateTest(LearnCase):
    def test_the_flags_the_scenes_and_their_functions_write(self):
        flags, _, _, _ = self.made('--after', '5')
        self.assertEqual({n: flags.get((1, n)) for n in range(501, 513)}, {
            501: 1,                 # the field script's function that plays xs05010000
            502: None, 503: None,       # of functions that play no scene of the story
            504: None, 505: None, 507: None, 511: None,     # of scenes that have not played
            506: 1,
            508: None,              # written on a condition
            509: 1,                 # the condition asks nothing
            510: None,
            512: 1})                # a jump on something else
        self.assertEqual((flags[4, 510], flags[1, 71]), (3, 1))     # the last write
        self.assertNotEqual(flags.get((1, 61)), 1)                  # an event point waits for it: the script's switch

    def test_the_seen_marks(self):
        flags, _, _, _ = self.made('--after', '5')
        self.assertEqual([n for n in FILES_SCENES if flags.get((1, self.story.seen[n]))],
                         ['xs03020000', 'xs04040100'] + PLAYED + ['xs99100100', 'xs99110100', 'xs99110110'])

    def test_the_map_is_written_last_and_with_the_level_asked_for(self):
        order, seen = [], []

        def spy(name, real):
            return mock.patch.object(getattr(savegen, name), 'apply',
                                     lambda *a, **k: (order.append(name), real(*a, **k)))

        def the_map(st, opts, tables, asks):
            order.append('world')
            seen.append((st.flags.get((1, 501)), st.party_level))       # 501: a scene of this chapter writes it
            st.flags[(1, 501)] = 0
            return {}
        with mock.patch.object(savegen.fields, 'leave_out', lambda *_: order.append('left out')), \
                spy('held', savegen.held.apply), spy('rules', savegen.rules.apply), \
                spy('relations', savegen.relations.apply), mock.patch.object(savegen.world, 'apply', the_map), \
                mock.patch.object(savegen.world, 'finished_asks', lambda *_: order.append('asks') or []):
            flags, _, _, _ = self.made('--after', '5', '--level', '20')
        # held goes by who joined, so who is left out comes first
        self.assertEqual((order, seen), (['left out', 'held', 'rules', 'relations', 'asks', 'world'], [(1, 20)]))
        self.assertEqual(flags[1, 501], 0)

    def test_every_kind_of_state_asks_the_map(self):
        """What chapters and missions ask of the map reaches it with any other option; with `--gates off` nothing."""
        for args in (('--after', '5'), ('--at', 'ch5-step02'), ('--after', '5', '--mission', '700'),
                     ('--after', '5', '--learned', 'off'), ('--after', '5', '--links', 'off'),
                     ('--after', '5', '--gear', 'keep'), ('--after', '5', '--members', 'Elma'),
                     ('--after', '5', '--landmarks', 'area')):
            for gates, want in (((), [['one']]), (('--gates', 'off'), [None])):
                got = []
                with self.subTest(args + gates), mock.patch.object(
                        savegen.world, 'finished_asks', lambda *_: ['one']), mock.patch.object(
                        savegen.world, 'apply', lambda st, opts, tables, asks: got.append(asks) or {}):
                    self.made(*args, *gates)
                    self.assertEqual(got, want)

    def test_the_settings_and_items_are_grant_lines(self):
        _, _, grants, _ = self.made('--after', '5')
        self.assertEqual(grants, ['status CITY_MULTI %d 1' % K.CITY_TAKEN,        # chapter 4's
                                  'status NPC_NAME 22 1', 'status RELATE_HIDE 8 6',        # the last write, no MONEY
                                  'status CITY_MULTI %d 1' % (K.CITY_TAKEN + 1), 'item 29 5 3'])

    def test_three_city_scenes_and_items_of_two_chapters(self):
        # one city scene a chapter, picked in the order of the chapters
        flags, _, grants, report = self.made('--after', '6', '--items', 'key:103x4')
        self.assertEqual([x for x in grants if 'CITY' in x],
                         ['status CITY_MULTI %d 1' % (K.CITY_TAKEN + n) for n in range(3)])
        self.assertEqual([flags.get((1, K.SCENE_SEEN_ROUTER + n)) for n in range(5)], [1, 1, 1, 1, None])
        self.assertEqual([x for x in grants if x.startswith('item')], ['item 29 5 3', 'item 29 103 2', 'item 29 6 1',
                                                                       'item 29 103 4'])
        held = {}
        for x in report['expect']['items']:
            held[x['id']] = held.get(x['id'], 0) + x['count']
        self.assertEqual(held, {5: 3, 6: 1, 103: 6})

    def test_what_has_no_grant_line_is_said(self):
        notes = ' '.join(self.made('--after', '5')[3]['notes'])
        self.assertIn('no grant line for it: fld.addMiranium 1000', notes)
        self.assertNotIn('InnerEquip', notes)           # it takes that back
        self.assertIn('11 played', notes)

    def test_the_missions_the_scenes_end_and_start(self):
        flags, accepted, _, _ = self.made('--after', '5')
        state = lambda row: flags.get((2, MT.STATE + row), 0)
        self.assertEqual([state(r) for r in (710, 711, 720, 721)], [2, 2, 2, 2])
        self.assertEqual([state(r) for r in (740, 741)], [0, 0])        # nobody started it
        self.assertEqual([state(r) for r in (700, 701, 702, 703)], [1, 2, 1, 0])        # under way at its second step
        self.assertEqual([flags.get((1, K.TAKEN_BASE + r), 0) for r in (700, 701, 702, 703)], [1, 1, 1, 0])
        five, own = accepted.index(PT.FIVE), [m for m in accepted if m in (700, 710, 720)]
        self.assertEqual(accepted[five + 1:five + 4], own)              # in the log behind the chapter that has them
        self.assertEqual(sorted(own), [700, 710, 720])
        self.assertIn(730, accepted)
        self.assertNotIn(706, accepted)
        self.assertLess(accepted.index(730), five)

    def test_the_mission_asked_for_keeps_its_own_step(self):
        # the scenes start 700 and end its first step, and they end 720
        flags, _, _, report = self.made('--after', '5', '--mission', '700', '--step', 'first')
        self.assertEqual([flags.get((2, MT.STATE + r), 0) for r in (700, 701, 702)], [1, 1, 0])
        self.assertEqual(flags[1, self.story.seen['xs05010000']], 1)
        flags, _, _, _ = self.made('--after', '5', '--mission', '720')
        self.assertEqual([flags.get((2, MT.STATE + r), 0) for r in (720, 721)], [1, 1])

    def test_a_damaged_script_is_named(self):
        for name in ('chapt5', 'xs05010000', 'xs99100100'):
            path = 'script/jp/%s.sb' % name
            whole = self.folder
            try:
                type(self).folder = F.fake_game(self.dir / ('damaged-' + name), spec(), {
                    'bdat/us/common_ms.bdat': MT.text(MT.NAMES), **FILES, path: FILES[path][:60]})
                self.assertIn(path + ' in the game files is damaged', self.refused('--after', '5'))
            finally:
                type(self).folder = whole

    def test_a_fight_the_scene_ended_was_not_counted(self):
        flags, _, _, _ = self.made('--after', '5')
        self.assertFalse(flags.get((8, COUNTER)))
        flags, _, _, _ = self.made('--after', '5', '--missions', '720', '--learned', 'off')
        self.assertEqual(flags[8, COUNTER], 2)

    def test_a_point_has_the_scenes_before_it(self):
        flags, _, grants, _ = self.made('--at', 'ch5-step02')
        self.assertEqual([n for n in PLAYED if flags.get((1, self.story.seen[n]))], PLAYED[:2])
        self.assertEqual(flags[4, 510], 7)
        self.assertIn('status RELATE_HIDE 8 5', grants)

    def test_the_chapter_that_starts_by_itself(self):
        """After chapter 2 a state stands in chapter 3, behind its first scene."""
        flags, _, _, _ = self.made('--after', '2')
        self.assertEqual(flags[1, self.story.seen['xs03020000']], 1)

    def test_another_option_keeps_its_say(self):
        """What the state has already is not written over."""
        st = savegen.build_state(self.game, 5)
        st.flags[4, 510] = 9
        learn.apply(st, self.ms)
        self.assertEqual(st.flags[4, 510], 9)

    def test_off(self):
        flags, _, grants, report = self.made('--after', '5', '--learned', 'off')
        self.assertEqual(grants, [])
        self.assertFalse({(1, 501), (4, 510), (1, self.story.seen['xs05010000'])} & {*flags})
        self.assertNotIn('learn.py', ' '.join(report['notes']))

    def test_a_member_left_out_is_not_recruited_by_a_scene(self):
        """The recruit flags (2000 + pc) and joined flags a scene sets stay only for who joins in this state."""
        gwin, irina, scene = 5, 14, [(1, f) for f in K.JOINED_FLAGS[5, 7, 14]]
        real = learn.apply

        def recruits(st, *args):
            st.flags.update({**{(1, 2000 + pc): 1 for pc in (gwin, irina)}, **dict.fromkeys(scene, 1)})
            return real(st, *args)

        for members, kept, joined in (('Elma', [], False), ('Elma,Gwin', [gwin], False),
                                      ('Gwin,Doug,Irina', [gwin, irina], True)):
            with self.subTest(members), mock.patch.object(learn, 'apply', recruits):
                flags, _, _, _ = self.made('--after', '5', '--members', members)
                self.assertEqual([pc for pc in (gwin, irina) if flags.get((1, 2000 + pc))], kept)
                self.assertEqual([k in flags for k in scene], [joined] * 3)

    def test_leaving_out_keeps_what_the_state_already_had(self):
        st = savegen.build_state(self.game, 5, [11])
        key = (1, K.JOINED_FLAGS[2,][0])
        st.flags[key] = 1
        savegen.fields.leave_out(st, {key})
        self.assertIn(key, st.flags)
        savegen.fields.leave_out(st, set())
        self.assertNotIn(key, st.flags)

    def test_a_second_run_replaces_its_own_grant_file(self):
        self.made('--after', '5')
        self.made('--after', '5')

    def test_a_recipe_can_turn_it_off(self):
        recipe = self.dir / 'recipe.json'
        recipe.write_text(json.dumps({'after': '5', 'learned': 'off'}))
        self.assertEqual(self.made('--recipe', str(recipe))[2], [])
        recipe.write_text(json.dumps({'after': '5', 'learned': 'of'}))
        self.assertIn('off', self.refused('--recipe', str(recipe)))

    def test_only_a_game_folder_has_scripts(self):
        import contextlib
        import io
        table, out, err = self.dir / 'common.bdat', self.dir / 'b.txt', io.StringIO()
        table.write_bytes(F.bdat_bytes(spec()))
        with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
            savegen.main(['--bdat', str(table), 'state', '--after', '5', '--out', str(out), '--report',
                          str(self.dir / 'b.json')])
            with self.assertRaises(SystemExit):
                savegen.main(['--bdat', str(table), 'state', '--after', '5', '--learned', 'on'])
        self.assertIn('needs --game', ' '.join(json.loads((self.dir / 'b.json').read_text())['notes']))
        self.assertIn('--learned on needs --game', err.getvalue())


FILES_SCENES = sorted(Path(p).stem for p in FILES if '/xs' in p)


class MemoryTest(LearnCase):
    def test_a_finished_game_is_freed(self):
        """Nothing outside a state may keep the game it was made from: one program can make many."""
        args = savegen.build_parser().parse_args(['--game', str(self.folder), 'state', '--after', '7'])
        game = savegen.Game(savegen.Tables(self.folder))
        gone = [weakref.ref(x) for x in (game, game.t)]
        st = savegen.make_state(game, args)
        self.assertTrue(st.flags)
        del game, st
        gc.collect()
        self.assertEqual([r() for r in gone], [None, None])

    def test_a_state_leaves_nothing_behind_in_its_game(self):
        """The scripts and chapters of one state go with it, also when the game is used again."""
        args = savegen.build_parser().parse_args(['--game', str(self.folder), 'state', '--after', '7'])
        kept = (missions.Missions, learn.Story, points.Chapter)
        count = lambda: (gc.collect(), sum(isinstance(x, kept) for x in gc.get_objects()))[1]
        before = count()
        for _ in range(2):
            savegen.make_state(self.game, args)
        self.assertEqual(count(), before)

    def test_scripts_and_chapters_are_worked_out_once(self):
        ms = missions.Missions(self.game, self.folder)
        story = learn.Story(ms)
        with mock.patch.object(points, 'read_script', side_effect=points.read_script) as read, \
                mock.patch.object(points, 'Chapter', side_effect=points.Chapter) as chapter, \
                mock.patch.object(learn.Story, '_scenes_played', autospec=True,
                                  side_effect=learn.Story._scenes_played) as played:
            for _ in range(2):
                self.assertEqual(story.played(5), PLAYED)
                story.chapter(5)
                self.assertEqual(points.script(ms, 'no such script'), ({}, {}))
        names = [c.args[1] for c in read.call_args_list]
        self.assertEqual((len(names), chapter.call_count, played.call_count), (len({*names}), 1, 1))
        self.assertIn('no such script', names)


if __name__ == '__main__':
    unittest.main()
