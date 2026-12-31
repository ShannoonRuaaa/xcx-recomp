"""Saves that need a mod which isn't running (runtime/saves_need.c, docs/mod-state.md): which mods a slot misses, the rows'
labels, and the question before such a save loads: the held press of Continue and of the Load screen, and the same press
given to the game again. Runs through tests/mod_state_check.c with the helpers of tests/saves_need_test.py. Needs clang, as
that one.
"""
import os
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
import saves_need_test   # noqa: E402

LOADED, FAULTED = saves_need_test.LOADED, saves_need_test.FAULTED
A, DOWN, CONTINUE = 4, 0x20, 1   # the game's confirm bit, another button, the title's choice


class SavesAsk(saves_need_test.SavesNeed):
    def setUp(self):
        super().setUp()
        self.game = self.working / 'sts/game'

    def made(self, slot, time, *mods, data=None, age=0):
        """A save in a slot, made with these mods on, written `age` minutes ago."""
        self.enable('isle', *mods)
        self.run_script(*self.save(slot, time, data or f'save-{slot}'))
        (self.game / f'{slot}.tmb').write_text(f'picture-{slot}')
        for name in (slot, f'{slot}.tmb'):
            os.utime(self.game / name, (1800000000 - age * 60,) * 2)
        self.enable('isle')

    def one(self, out, kind):
        return [' '.join(a) for a in self.answers(out, kind)]

    # ---- what a slot misses

    def test_the_mods_a_slot_misses(self):
        self.need('fresh', 'every')
        self.made('gamedata01', 1000, 'land')
        self.made('gamedata02', 2000)
        self.made('gamedata30', 3000, 'land', 'fresh')
        self.made('gamedataa', 4000, 'land')
        ask = ['missing 0', 'missing 1', 'missing 2', 'missing 9', 'missing 30', 'missing 31']
        self.assertEqual(self.one(self.run_script('title', *ask), 'missing'),
                         ['0 1 1 land', '1 1 1 land', '2 0 0', '9 0 0', '30 2 2 fresh land', '31 0 0'])
        self.enable('isle', 'land')
        self.assertEqual(self.one(self.run_script('title', *ask), 'missing'),
                         ['0 1 0', '1 1 0', '2 0 0', '9 0 0', '30 2 1 fresh', '31 0 0'])
        self.enable('isle')
        out = self.run_script('title', *ask, env={'XCX_MOD_STATE': '0'})
        self.assertEqual([r.split()[1:] for r in self.one(out, 'missing')], [['0', '0']] * 6)

    def test_a_mod_turned_on_waits_for_the_next_start(self):
        self.made('gamedata01', 1000, 'land')
        out = self.run_script('title', 'present 5', 'enable isle land', 'present 60', 'missing 1')
        self.assertEqual(self.one(out, 'missing'), ['1 1 1 land'])

    def test_a_lua_mod_is_not_missing_before_the_lua_host_reports(self):
        self.mod('land', {'id': 'land', 'name': 'Land', 'script': 'main.lua', 'saves_need': {'which': 'every'}})
        self.made('gamedata01', 1000, 'land')
        self.enable('isle', 'land')
        (self.mods / 'enabled.txt').write_text('land\n')
        out = self.run_script('fresh', 'missing 1', f'lua land {LOADED}', 'missing 1', f'lua land {FAULTED}', 'missing 1')
        self.assertEqual(self.one(out, 'missing'), ['1 1 0'] * 3)
        out = self.run_script('fresh', 'missing 1', 'luahost', 'missing 1')   # over the limit, say
        self.assertEqual(self.one(out, 'missing'), ['1 1 0', '1 1 1 land'])

    def test_a_save_made_now_is_seen_and_a_replaced_one_too(self):
        self.made('gamedata01', 1000, 'land')
        out = self.run_script('missing 1', *self.save('gamedata01', 3000, 'mine'), 'missing 1')
        self.assertEqual(self.one(out, 'missing'), ['1 1 1 land', '1 0 0'])
        self.made('gamedata01', 1000, 'land')
        (self.game / 'gamedata01').write_text('another save')
        self.assertEqual(self.one(self.run_script('missing 1'), 'missing'), ['1 0 0'])

    # ---- how many saves need a mod, for the catalog

    def test_the_count_has_each_save_once_and_the_one_in_play(self):
        self.made('gamedata01', 1000, 'land')
        self.enable('isle', 'land', 'camp')
        self.run_script('fset camp camp-save 1', *self.save('gamedata02', 2000))
        out = self.run_script('count land', 'count camp', 'count land camp', 'count isle', *self.load('gamedata01', 1000),
                              'fset camp camp-save 1', 'count camp', 'count camp land',
                              *self.save('gamedata03', 3000), 'count camp', 'count camp land')
        # the mark is set in play and not saved: that save counts for camp already; for both mods it is the loaded one
        self.assertEqual(self.one(out, 'count'), ['2', '1', '2', '0', '2', '2', '2', '3'])

    def test_a_new_game_not_saved_yet_counts(self):
        self.enable('isle', 'fresh')
        out = self.run_script('count fresh', *self.new_game(), 'count fresh', *self.save('gamedata01', 6000), 'count fresh')
        self.assertEqual(self.one(out, 'count'), ['0', '1', '1'])

    def test_a_name_the_row_can_not_draw_is_the_id(self):
        # the first and last characters of the ranges, built here: no such text in a test
        for char, drawn in ((0x2e80, False), (0x4e00, False), (0xac00, False), (0x1f600, False), (0xe9, True), (0x2019, True), (0x2122, True)):
            self.need('land', 'every')
            (self.mods / 'land/mod.json').write_text(
                '{"id": "land", "name": "A %s mod", "saves_need": {"which": "every"}}' % chr(char), encoding='utf-8')
            self.enable('land')
            self.run_script(*self.save())
            self.enable()
            got = self.one(self.run_script('label gamedata01'), 'label')[0]
            self.assertEqual(got == 'gamedata01 Needs land', not drawn, hex(char))

    def test_labels(self):
        self.made('gamedata01', 1000, 'land')
        self.made('gamedata02', 1000)
        self.made('gamedata03', 1000, 'land', 'fresh')
        self.enable('isle', 'land', 'camp')
        self.run_script('fset camp camp-save 1', *self.save('gamedata04', 1000))
        self.enable('isle')
        for name, shown in (('[ST:col p1=red]Big   ', 'ST:col p1=redBig'), ('n' * 24, 'n' * 24), ('n' * 25, 'n' * 24 + '...'),
                            ('\u00e9' * 25, '\u00e9' * 24 + '...')):
            self.need('land', 'every')
            (self.mods / 'land/mod.json').write_text(
                '{"id": "land", "name": "%s", "saves_need": {"which": "every"}}' % name, encoding='utf-8')
            self.made('gamedata06', 1000, 'land')
            out = self.run_script('label gamedata06', env={'PYTHONUTF8': '1'})
            text = self.one(out, 'label')[0].encode('cp1252', 'replace').decode('utf-8', 'replace') if os.name == 'nt' and not sys.flags.utf8_mode \
                else self.one(out, 'label')[0]
            self.assertEqual(text, 'gamedata06 Needs ' + shown)
        out = self.run_script('label gamedata01', 'label gamedata02', 'label gamedata04', 'label gamedata09')
        self.assertEqual(self.one(out, 'label'), ['gamedata01 Needs The land mod', 'gamedata02',
                                                  'gamedata04 Needs The camp mod +1', 'gamedata09'])

    # ---- the slot Continue loads

    def test_the_slot_with_the_save_time_the_title_holds(self):
        self.made('gamedataa', 1000, 'land')
        self.made('gamedata02', 5000, 'land', age=50)   # an old file with the newest save, as after a copy
        self.made('gamedata04', 7000, 'land')
        out = self.run_script('title', 'newest 1000', 'newest 5000', 'newest 7000', 'newest 6000', 'page 1', 'newest 7000')
        self.assertEqual(self.one(out, 'newest'), ['0', '2', '4', '-1', '4'])   # slot 4 is on the second page, whichever is shown

    def test_without_a_time_the_newest_file(self):
        self.assertEqual(self.one(self.run_script('title', 'newest 0'), 'newest'), ['-1'])
        self.made('gamedataa', 1000, age=9)
        self.made('gamedata03', 1000, age=3)
        self.made('gamedata05', 1000, age=1)
        out = self.run_script('title', 'newest 0', 'page 1', 'newest 0', 'page 2', 'newest 0')
        self.assertEqual(self.one(out, 'newest'), ['3', '5', '0'])

    # ---- the title

    def test_continue_is_held_until_the_answer(self):
        self.made('gamedata01', 1000, 'land')
        press, idle = f'titlepad {A} {CONTINUE} 1', f'titlepad 0 {CONTINUE} 1'
        start = ['title', 'time 1000']
        out = self.run_script(*start, 'asking', press, 'asking', press, 'reply 1', 'asking', idle, idle, press)
        self.assertEqual(self.one(out, 'asking'), ['-', '1', '-'])
        # held: no choice; nothing reaches the game while the question is up; the press again, once; the next asks anew
        self.assertEqual(self.one(out, 'titlepad'), [f'{A} 4', '0 -', f'{A} {CONTINUE}', '0 -', f'{A} 4'])
        out = self.run_script(*start, press, 'reply 0', idle, press, 'asking')
        self.assertEqual(self.one(out, 'titlepad'), [f'{A} 4', '0 -', f'{A} 4'])
        self.assertEqual(self.one(out, 'asking'), ['1'])

    def test_the_cursor_stays_on_continue_until_the_press_is_given_again(self):
        # the game reads its cursor again after the press: one that moved to New Game meanwhile starts a new game
        self.made('gamedata01', 1000, 'land')
        left, press, idle = 0x2000, f'titlepad {A} {CONTINUE} 1', f'titlepad 0 {CONTINUE} 1'
        move = f'titlemove {left}'
        out = self.run_script('title', 'time 1000', move, press, move, 'asking', move, 'reply 1', move, idle, move)
        self.assertEqual(self.one(out, 'titlemove'), [str(left), '0', '0', '0', str(left)])
        self.assertEqual(self.one(out, 'titlepad'), [f'{A} 4', f'{A} {CONTINUE}'])
        out = self.run_script('title', 'time 1000', press, 'reply 0', move)   # canceled
        self.assertEqual(self.one(out, 'titlemove'), [str(left)])
        for row in (0, 2, 3):   # somewhere else all the same: nothing is chosen
            out = self.run_script('title', 'time 1000', press, 'reply 1', f'titlepad 0 {row} 1')
            self.assertEqual(self.one(out, 'titlepad'), [f'{A} 4', f'{A} 4'], row)

    def test_a_menu_that_never_comes_lets_the_save_load(self):
        self.made('gamedata01', 1000, 'land')
        press, idle = f'titlepad {A} {CONTINUE} 1', f'titlepad 0 {CONTINUE} 1'
        out = self.run_script('title', 'time 1000', press, 'present 120', idle, 'present 240', idle, idle)
        self.assertEqual(self.one(out, 'titlepad'), [f'{A} 4', '0 -', f'{A} {CONTINUE}', '0 -'])
        # one that has seen the question is waited for, however long the answer takes
        out = self.run_script('title', 'time 1000', press, 'asking', 'present 3600', idle)
        self.assertEqual(self.one(out, 'titlepad'), [f'{A} 4', '0 -'])
        out = self.run_script('title', f'loadpad 1 {A}', 'present 360', 'loadpad 1 0', 'loadpad 1 0')
        self.assertEqual(self.one(out, 'loadpad'), ['0', str(A), '0'])

    def test_a_file_held_for_a_moment_is_looked_at_again(self):
        self.made('gamedata01', 1000, 'land')
        out = self.run_script('holdfile mods/state-gamedata01.json', 'missing 1', 'holdfile', 'missing 1')
        self.assertEqual([x.split()[2] for x in out if x.startswith('missing ')], ['0', '0'])   # not at once: the menu asks each frame
        out = self.run_script('holdfile mods/state-gamedata01.json', 'missing 1', 'holdfile', 'present 20', 'missing 1')
        self.assertEqual([x.split()[2] for x in out if x.startswith('missing ')], ['0', '1'])

    def test_a_press_waits_for_a_held_file(self):
        self.made('gamedata01', 1000, 'land')
        held = ['holdfile mods/state-gamedata01.json', 'letgo 3']
        out = self.run_script('title', 'time 1000', *held, f'titlepad {A} {CONTINUE} 1', 'asking')
        self.assertEqual(self.one(out, 'asking'), ['1'])
        out = self.run_script('title', *held, f'loadpad 1 {A}', 'asking')
        self.assertEqual(self.one(out, 'asking'), ['1'])
        out = self.run_script('title', 'time 1000', held[0], f'titlepad {A} {CONTINUE} 1', 'asking')   # held for good: it loads
        self.assertEqual(self.one(out, 'titlepad') + self.one(out, 'asking'), [f'{A} {CONTINUE}', '-'])

    def test_a_slot_counts_as_written_until_its_file_is(self):
        # so no other thread reads the file while it is made (Windows: the write would fail)
        self.enable('isle', 'land')
        out = self.run_script('spywrite', *self.save(), 'slotwriting gamedata01')
        self.assertEqual(self.one(out, 'spywrite') + self.one(out, 'slotwriting'), ['1', '0'])
        # written again meanwhile: the next Commit has it too
        out = self.run_script('spywrite again', *self.save(), 'slotwriting gamedata01')
        self.assertEqual(self.one(out, 'spywrite') + self.one(out, 'slotwriting'), ['1', '1'])

    def test_other_choices_and_saves_go_straight_through(self):
        self.made('gamedata01', 1000, 'land')
        self.made('gamedata02', 2000)
        for time, choice, usable in ((1000, 0, 1), (1000, 2, 1), (1000, 3, 1), (1000, CONTINUE, 0), (2000, CONTINUE, 1)):
            out = self.run_script('title', f'time {time}', f'titlepad {A} {choice} {usable}', 'asking')
            self.assertEqual(self.one(out, 'titlepad') + self.one(out, 'asking'), [f'{A} {choice}', '-'], (time, choice, usable))
        self.enable('isle', 'land')
        out = self.run_script('title', 'time 1000', f'titlepad {A} {CONTINUE} 1', 'asking')
        self.assertEqual(self.one(out, 'titlepad') + self.one(out, 'asking'), [f'{A} {CONTINUE}', '-'])

    # ---- the Load screen

    def test_a_slot_of_the_load_screen_is_held_until_the_answer(self):
        self.made('gamedataa', 1000, 'land')
        self.made('gamedata05', 1000, 'land')
        out = self.run_script('title', f'loadpad 0 {A}', 'asking', f'loadpad 0 {A | DOWN}', 'reply 1', 'loadpad 0 0',
                              'loadpad 0 0', 'page 1', f'loadpad 2 {A | DOWN}', 'asking', 'reply 0', 'loadpad 2 0')
        self.assertEqual(self.one(out, 'loadpad'), ['0', '0', str(A), '0', '0', '0'])   # nothing beside the held A: B would close the screen
        self.assertEqual(self.one(out, 'asking'), ['0', '5'])

    def test_a_list_without_a_save_time_is_asked_about(self):
        self.made('gamedata01', 1000, 'land')
        p = self.game.parent.parent / 'mods' / 'state-gamedata01.json'
        text = p.read_text().replace('"save_time": 1000', '"save_time": 0')
        body = text[:text.index('  "checksum"')]
        p.write_bytes((body + f'  "checksum": "{saves_need_test.fnv64(body.encode()):016x}"\n}}\n').encode())
        out = self.run_script('title', f'loadpad 1 {A}', 'asking')
        self.assertEqual(self.one(out, 'asking'), ['1'])
        self.assertNotIn("can't be read", '\n'.join(out))

    def test_a_pick_whose_screen_is_gone_is_dropped(self):
        self.made('gamedata01', 1000, 'land')
        for answer in ([], ['reply 1']):
            out = self.run_script('title', f'loadpad 1 {A}', *answer, 'titlemove 32', 'screenopens', 'asking', 'loadpad 2 0')
            self.assertEqual(self.one(out, 'titlemove'), ['32'])   # the title's cursor is not the Load screen's
            self.assertEqual(self.one(out, 'asking') + self.one(out, 'loadpad'), ['-', '0', '0'])   # and no row gets the old press

    def test_the_load_screen_leaves_other_presses_alone(self):
        self.made('gamedata01', 1000, 'land')
        self.made('gamedata02', 1000)
        # another button, a save that needs nothing, a row the game shows as empty, the Save screen
        out = self.run_script('title', f'loadpad 1 {DOWN}', f'loadpad 2 {A}', f'loadpad 1 {A} 0', f'loadpad 1 {A} 1 1', 'asking')
        self.assertEqual(self.one(out, 'loadpad') + self.one(out, 'asking'), [str(DOWN), str(A), str(A), str(A), '-'])

    def test_an_answer_is_for_the_screen_that_asked(self):
        self.made('gamedata01', 1000, 'land')
        out = self.run_script('title', 'time 1000', f'loadpad 1 {A}', 'reply 1', f'titlepad 0 {CONTINUE} 1', 'loadpad 1 0')
        self.assertEqual(self.one(out, 'titlepad') + self.one(out, 'loadpad'), ['0 -', '0', str(A)])


# SavesNeed's helpers are reused here, not its tests
for _name in [n for n in dir(saves_need_test.SavesNeed) if n.startswith('test_')]:
    if _name not in SavesAsk.__dict__:
        setattr(SavesAsk, _name, None)
del _name


if __name__ == '__main__':
    sys.exit(unittest.main())
