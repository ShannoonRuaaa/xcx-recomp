"""Saves that need a mod (docs/mod-state.md): mod.json's "saves_need", the list in a slot's state file, a New Game, and
which mods run. Plays runtime/mod_state.c through tests/mod_state_check.c, as tests/mod_state_test.py does. Needs clang
(on PATH, MSYS2 UCRT64 on Windows, or XCX_CLANG=<path to clang>).
"""
import json
import os
import shutil
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
if os.environ.get('XCX_CLANG'):   # mod_state_test.py looks for clang on PATH
    os.environ['PATH'] = os.pathsep.join([str(Path(os.environ['XCX_CLANG']).parent), os.environ['PATH']])
import mod_state_test   # noqa: E402

FLAG = mod_state_test.FLAG
LOADED, DISABLED, INCOMPATIBLE, FAULTED = 1, 2, 3, 4   # runtime/mod_settings.h


def fnv64(data):
    h = 0xcbf29ce484222325
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


def slot_id(text):
    return f'{len(text)}-{fnv64(text.encode()):016x}'


class SavesNeed(mod_state_test.ModState):
    def setUp(self):
        super().setUp()
        self.need('camp', 'marked', flag='camp-save')
        self.need('land', 'every')
        self.need('fresh', 'new')
        self.enable('isle')

    def need(self, mod, which, **more):
        self.mod(mod, {'id': mod, 'name': f'The {mod} mod', 'version': '1.0.0',
                       'saves_need': {'which': which, **more},
                       'flags': [{'name': f'{mod}-save', 'type': 1}]})
        (self.mods / mod / 'romfs').mkdir(exist_ok=True)   # game files: only a start reads them (runtime/mod_in_play.c)

    def save(self, slot='gamedata01', time=1000, data='first'):
        return [f'data {slot} {data}', *super().save(slot, time)]

    def slot_needs(self, slot='gamedata01', *before):
        """What a new session says the slot's save needs, asked before anything else."""
        return self.needs_in(self.run_script(*before, f'slotneeds {slot}'))[-1]

    def needs_in(self, out):
        lists = []
        for line in out:
            if line.startswith('slotneeds '):
                lists.append([])
            elif line.startswith('need '):
                lists[-1].append(line.split(' ', 3)[1])
        return lists

    def new_game(self):
        return ['title', 'present 30', 'time 0', 'present 30', 'world', 'present 600', 'time 5000', 'present 600']

    def file(self, slot='gamedata01'):
        return (self.committed / 'mods' / f'state-{slot}.json').read_bytes()

    # ---- which

    def test_every_save_written_while_the_mod_runs_needs_it(self):
        self.enable('isle', 'land')
        out = self.run_script(*self.save(data='abc'), 'slotneeds gamedata01', 'needed land', 'needed isle')
        self.assertIn('need land 1.0.0 The land mod', out)
        self.assertEqual(self.answers(out, 'needed'), [['land', '1'], ['isle', '0']])
        self.assertEqual(self.state()['needs'], {'mods': {'land': {'name': 'The land mod', 'version': '1.0.0'}},
                                                 'save_time': 1000, 'slot_file': slot_id('abc')})
        self.assertEqual(list(self.state()), ['format', 'mods', 'needs', 'player', 'save_time', 'slot', 'written_by',
                                              'checksum'])

    def test_a_save_only_loaded_is_not_changed(self):
        self.run_script(*self.save())
        before = self.file()
        self.enable('isle', 'land')
        out = self.run_script(*self.load(), 'present 200', 'slotneeds -', 'slotneeds gamedata01', 'needed land')
        self.assertEqual(self.needs_in(out), [[], []])
        self.assertEqual(self.answers(out, 'needed'), [['land', '0']])
        self.assertEqual(self.file(), before)

    def test_marked_saves_need_it_once_the_flag_is_set(self):
        self.enable('isle', 'camp')
        out = self.run_script(*self.save(), 'slotneeds gamedata01', 'needed camp', 'fset camp camp-save 1',
                              'needed camp', 'slotneeds gamedata01', *self.save('gamedata02', 2000),
                              'slotneeds gamedata01', 'slotneeds gamedata02', 'slotneeds -')
        self.assertEqual(self.needs_in(out), [[], [], [], ['camp'], ['camp']])
        self.assertEqual(self.answers(out, 'needed'), [['camp', '0'], ['camp', '1']])   # marked: the next save lists it

    def test_the_list_only_grows(self):
        self.enable('isle', 'camp')
        self.run_script('fset camp camp-save 1', *self.save())
        self.enable('isle', 'land', 'camp')
        self.run_script(*self.load(), 'fset camp camp-save 0', *self.save())
        self.assertEqual(self.slot_needs(), ['camp', 'land'])

    def test_a_mark_set_just_before_the_mod_is_turned_off_counts(self):
        self.enable('isle', 'camp')
        self.run_script('present 1', 'fset camp camp-save 1', 'enable isle', 'present 60', *self.save())
        self.assertEqual(self.slot_needs(), ['camp'])

    def test_an_ordinary_save_is_as_it_was(self):
        # the same play with mods that declare nothing and with mods whose "which" doesn't apply: the same bytes
        play = [f'set 1 {FLAG} 7', *self.save()]
        for mod in ('camp', 'fresh'):
            self.mod(mod, {'id': mod, 'version': '1.0.0', 'flags': [{'name': f'{mod}-save', 'type': 1}]})
        self.enable('isle', 'camp', 'fresh')
        self.run_script(*play)
        plain = self.file()
        self.need('camp', 'marked', flag='camp-save')
        self.need('fresh', 'new')
        self.run_script(*play)
        self.assertEqual(self.file(), plain)
        self.assertNotIn(b'needs', plain)

    # ---- off, deleted, forgotten

    def test_the_list_stays_while_the_mod_is_off(self):
        self.enable('isle', 'land')
        self.run_script(*self.save())
        self.enable()
        out = self.run_script(*self.load(), *self.save(time=2000, data='second'), 'needed land', 'running land')
        self.assertEqual(self.state()['needs']['mods'], {'land': {'name': 'The land mod', 'version': '1.0.0'}})
        self.assertEqual(self.state()['needs']['slot_file'], slot_id('second'))
        self.assertEqual(self.answers(out, 'needed'), [['land', '1']])
        self.assertEqual(self.answers(out, 'running'), [['land', '0']])
        self.assertEqual(self.slot_needs(), ['land'])

    def test_a_file_held_while_its_save_loads_keeps_the_list(self):
        # a backup tool has the state file open as the save loads: taken for none, the next save would write an empty one over it
        self.enable('isle', 'land')
        self.run_script(*self.save())
        self.enable()
        # ... or a program that copies files has just made it empty, to write it
        for time, how in ((2000, 'holdfile'), (3000, 'emptyfile')):
            self.run_script(f'{how} mods/state-gamedata01.json', 'letgo 3', *self.load(time=time - 1000),
                            *self.save(time=time, data=f'at-{time}'))
            self.assertEqual(self.slot_needs(), ['land'], how)

    def test_a_deleted_mod_keeps_its_name(self):
        self.enable('isle', 'land')
        self.run_script(*self.save())
        shutil.rmtree(self.mods / 'land')
        out = self.run_script('slotneeds gamedata01', 'running land', *self.load(), *self.save(time=2000), 'slotneeds -')
        self.assertEqual(out.count('need land 1.0.0 The land mod'), 2)
        self.assertEqual(self.answers(out, 'running'), [['land', '0']])

    def test_an_updated_mod_gets_its_name_and_version(self):
        self.enable('land')
        self.run_script(*self.save())
        self.mod('land', {'id': 'land', 'version': '2.0.0'})   # and it no longer says it needs saves
        self.run_script(*self.load(), *self.save(time=2000))
        self.assertEqual(self.state()['needs']['mods'], {'land': {'name': 'land', 'version': '2.0.0'}})

    def test_forget_keeps_the_list(self):
        self.enable('isle', 'camp')
        out = self.run_script('fset camp camp-save 1', *self.save(), 'forget camp', 'has camp', 'needed camp',
                              *self.save(time=2000), 'slotneeds gamedata01')
        self.assertEqual(self.answers(out, 'forget'), [['1']])
        self.assertEqual(self.answers(out, 'needed'), [['camp', '1']])
        self.assertEqual(self.needs_in(out), [['camp']])

    # ---- the slot's file

    def test_a_slot_replaced_by_another_save_needs_nothing(self):
        self.enable('isle', 'land')
        self.run_script(*self.save(data='ours'))
        self.enable('isle')
        self.assertEqual(self.slot_needs('gamedata01', 'data gamedata01 theirs'), [])
        # loaded all the same (the save's time is the file's): the list doesn't come back with the next save
        out = self.run_script(*self.load(), *self.save(time=2000, data='next'), 'slotneeds gamedata01')
        self.assertIn('gamedata01 holds another save than its state file', '\n'.join(out))
        self.assertNotIn('needs', self.state())

    def test_a_deleted_slot_needs_nothing(self):
        self.enable('isle', 'land')
        self.run_script(*self.save())
        (self.working / 'sts/game/gamedata01').unlink()
        self.assertEqual(self.slot_needs(), [])
        self.assertEqual(self.slot_needs('gamedata02'), [])
        self.assertEqual(self.slot_needs('../gamedata01'), [])

    def carried(self, slot='gamedata01'):
        """The slot's state file as an older build leaves it after a save of its own at 3000: a part it doesn't know goes
        after "slot", as it was, with the save time of the save it was written for."""
        p = self.working / 'mods' / f'state-{slot}.json'
        text = p.read_text()
        at, end = text.index('  "needs"'), text.index('  "player"')
        part, text = text[at:end], text[:at] + text[end:]
        text = text.replace('\n  "save_time": 1000', '\n  "save_time": 3000')
        text = text.replace('  "written_by"', part + '  "written_by"')
        body = text[:text.index('  "checksum"')]
        p.write_bytes((body + f'  "checksum": "{fnv64(body.encode()):016x}"\n}}\n').encode())

    def test_an_empty_state_file_is_not_called_held(self):
        self.run_script(*self.save())
        for where in (self.committed, self.working):
            (where / 'mods').mkdir(exist_ok=True)
            (where / 'mods' / 'state-gamedata01.json').write_text('')
        out = '\n'.join(self.run_script(*self.load()) + self.run_script('slotneeds gamedata01'))
        self.assertNotIn("can't be read", out)   # nobody holds it: there is nothing in it

    def test_a_list_an_older_build_carried_counts(self):
        self.enable('isle', 'land')
        self.run_script(*self.save(data='ours'))
        self.carried()
        self.enable('isle')
        self.assertEqual(self.slot_needs('gamedata01', 'data gamedata01 played-on'), ['land'])
        self.run_script(*self.load(time=3000), *self.save(time=4000, data='again'))
        self.assertEqual(self.state()['needs'], {'mods': {'land': {'name': 'The land mod', 'version': '1.0.0'}},
                                                 'save_time': 4000, 'slot_file': slot_id('again')})
        self.assertEqual(self.file().count(b'"needs"'), 1)

    def test_a_carried_list_goes_when_a_save_that_needs_nothing_takes_the_slot(self):
        # a manual slot and the autosave; the save has nothing of any mod, so it gets no state file of its own
        for slot in ('gamedata01', 'gamedataa'):
            self.enable('isle', 'land')
            self.run_script(*self.save(slot, data='ours'))
            self.carried(slot)
            self.enable()
            self.assertEqual(self.slot_needs(slot, f'data {slot} played-on'), ['land'])
            out = self.run_script(*self.load('gamedata09', 4000), *self.save(slot, 5000, 'plain'), f'slotneeds {slot}')
            self.assertEqual(self.needs_in(out), [[]], slot)
            self.assertEqual(self.slot_needs(slot), [], slot)
            self.assertFalse((self.working / 'mods' / f'state-{slot}.json').exists(), slot)

    def test_a_state_file_without_a_list_stays_when_a_plain_save_takes_the_slot(self):
        self.enable('isle')
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        before = (self.working / 'mods/state-gamedata01.json').read_bytes()
        self.enable()
        self.run_script(*self.load('gamedata09', 4000), *self.save(time=5000, data='plain'))
        self.assertEqual((self.working / 'mods/state-gamedata01.json').read_bytes(), before)

    def test_a_slot_being_written_answers_for_the_save_in_play(self):
        self.enable('isle', 'land')
        out = self.run_script(*self.save(data='ours'), 'data gamedata01 half', 'written gamedata01', 'slotneeds gamedata01',
                              'commit', 'slotneeds gamedata01')
        self.assertEqual(self.needs_in(out), [['land'], ['land']])

    def test_a_damaged_state_file_needs_nothing(self):
        self.enable('isle', 'land')
        self.run_script(*self.save())
        p = self.working / 'mods' / 'state-gamedata01.json'
        p.write_bytes(p.read_bytes().replace(b'The land', b'One land'))
        self.assertEqual(self.slot_needs(), [])

    def test_mod_state_off_needs_nothing(self):
        self.enable('isle', 'land')
        self.run_script(*self.save())
        out = self.run_script('slotneeds gamedata01', 'running land', 'needed land', env={'XCX_MOD_STATE': '0'})
        self.assertEqual(out, ['slotneeds 0', 'running land 0', 'needed land 0'])

    # ---- New Game

    def test_a_new_game_after_a_loaded_save(self):
        # the loaded save's list goes with its state; the New Game's own stays when the game stamps its real time
        self.enable('isle', 'camp', 'fresh')
        self.run_script('fset camp camp-save 1', *self.save())
        self.assertEqual(self.slot_needs(), ['camp'])   # not a New Game's: "new" doesn't apply
        out = self.run_script(*self.load(), 'slotneeds -', *self.new_game(), 'slotneeds -', 'loads',
                              *self.save('gamedata02', 6000), 'slotneeds gamedata02')
        self.assertEqual(self.needs_in(out), [['camp'], ['fresh'], ['fresh']])
        self.assertEqual(sum('a New Game:' in line for line in out), 1)
        self.assertEqual(self.answers(out, 'loads')[0][1], '1')

    def test_a_new_game_in_a_profile_without_saves(self):
        self.enable('isle', 'fresh')
        out = self.run_script('fresh', 'present 30', *self.new_game(), 'slotneeds -', *self.save(time=6000))
        self.assertEqual(self.needs_in(out), [['fresh']])
        self.assertEqual(self.slot_needs(), ['fresh'])

    def test_a_flag_set_in_a_first_new_game_stays_when_its_time_is_stamped(self):
        self.enable('isle', 'camp')
        out = self.run_script('fresh', 'present 30', 'title', 'time 0', 'present 30', 'world', 'present 60',
                              'fset camp camp-save 1', 'present 600', 'time 5000', 'present 600', *self.save(time=6000),
                              'slotneeds gamedata01')
        self.assertEqual(self.needs_in(out), [['camp']])

    def test_a_new_game_whose_time_goes_to_0_only_in_the_world(self):
        self.enable('isle', 'land', 'fresh')
        self.run_script(*self.save())
        out = self.run_script(*self.start_newest(), 'world', 'present 60', 'time 0', 'present 600', 'time 5000',
                              'present 600', 'slotneeds -')
        self.assertEqual(self.needs_in(out), [['fresh']])

    def test_a_new_game_whose_time_is_stamped_before_the_state_is_emptied(self):
        self.enable('isle', 'land', 'fresh')
        self.run_script(*self.save())
        for title in (30, 1):
            out = self.run_script(*self.load(), 'title', 'present 30', 'time 0', f'present {title}', 'world', 'present 45',
                                  'time 5000', 'present 600', 'slotneeds -')
            self.assertEqual(self.needs_in(out), [['fresh']])

    def start_newest(self, time=1000):
        # the game puts the newest save's data in place by itself at start-up
        return ['fresh', 'present 5', 'read gamedata01', 'present 5', f'time {time}', 'present 5', 'title', 'present 30']

    def test_two_new_games_in_one_session(self):
        self.enable('isle', 'fresh', 'camp')
        out = self.run_script(*self.new_game(), 'fset camp camp-save 1', *self.save(time=6000), *self.new_game(),
                              'slotneeds -', *self.save('gamedata02', 7000))
        self.assertEqual(self.needs_in(out), [['fresh']])
        self.assertEqual(sum('a New Game:' in line for line in out), 2)

    def test_a_time_of_0_at_the_title_is_not_a_new_game(self):
        self.enable('isle', 'fresh')
        self.run_script(*self.save())
        self.run_script(f'set 1 {FLAG} 1', *self.save('gamedata02', 2000))
        for before in ([], ['time 0', 'present 600']):
            out = self.run_script('title', *before, *self.load(), 'present 600', 'slotneeds -')
            self.assertEqual(self.needs_in(out), [[]])
            self.assertFalse(any('a New Game:' in line for line in out))

    def test_a_moment_of_0_while_a_save_loads_is_not_a_new_game(self):
        self.enable('isle', 'fresh')
        out = self.run_script('fresh', 'present 5', 'title', 'time 0', 'present 5', 'world', 'present 5', 'time 3000',
                              'present 600', 'slotneeds -')
        self.assertEqual(self.needs_in(out), [[]])

    def test_a_save_loaded_without_a_state_file_is_not_a_new_game(self):
        self.enable('isle', 'fresh')
        out = self.run_script(*self.load(time=3000), 'present 600', 'slotneeds -', *self.save(time=4000))
        self.assertEqual(self.needs_in(out), [[]])
        self.assertNotIn('needs', self.state())

    # ---- what runs

    def test_a_mod_turned_on_later_waits_for_a_restart(self):
        self.enable('isle')
        out = self.run_script('running isle', 'running land', 'enable isle land', 'present 60', 'running land',
                              *self.save(), 'slotneeds gamedata01', 'enable land', 'present 60', 'running isle',
                              'enable isle', 'present 60', 'running isle')
        self.assertEqual(self.answers(out, 'running'),
                         [['isle', '1'], ['land', '0'], ['land', '0'], ['isle', '0'], ['isle', '1']])
        self.assertEqual(self.needs_in(out), [[]])
        self.assertEqual(self.answers(self.run_script('running land'), 'running'), [['land', '0']])   # off again
        self.enable('isle', 'land')
        self.assertEqual(self.answers(self.run_script('running land'), 'running'), [['land', '1']])

    def test_a_mod_that_switches_in_play_runs_at_once(self):
        # no game files, and nothing in its mod.json that only a start reads: what is saved from then on needs it
        (self.mods / 'land' / 'romfs').rmdir()
        out = self.run_script('present 1', 'running land', 'enable isle land', 'present 60', 'running land', *self.save(),
                              'enable isle', 'present 60', 'running land')
        self.assertEqual(self.answers(out, 'running'), [['land', '0'], ['land', '1'], ['land', '0']])
        self.assertEqual(self.slot_needs(), ['land'])

    def test_a_mod_left_out_does_not_run(self):
        self.mod('land', {'id': 'land', 'requires': ['globe'], 'saves_need': {'which': 'every'}})
        self.enable('isle', 'land')
        out = self.run_script('running land', *self.save(), 'slotneeds gamedata01', 'cap globe 1', 'present 60',
                              'running land')
        self.assertEqual(self.answers(out, 'running'), [['land', '0'], ['land', '0']])   # its tables were not read
        self.assertEqual(self.needs_in(out), [[]])
        self.assertEqual(self.answers(self.run_script('cap globe 1', 'running land'), 'running'), [['land', '1']])

    def test_a_mod_with_a_script_runs_while_its_script_does(self):
        self.mod('land', {'id': 'land', 'version': '1.0.0', 'script': 'main.lua', 'saves_need': {'which': 'every'}})
        self.enable('land')
        for status, runs in ((LOADED, '1'), (FAULTED, '1'), (INCOMPATIBLE, '0'), (DISABLED, '0'), (None, '0')):
            lua = ['luahost'] if status is None else [f'lua land {status}']
            out = self.run_script(*lua, 'running land', *self.save(), 'slotneeds gamedata01')
            self.assertEqual(self.answers(out, 'running'), [['land', runs]], status)
            self.assertEqual(self.needs_in(out), [['land'] if runs == '1' else []], status)
        self.enable()   # its data is left out or off: its script may run on, the mod doesn't
        self.assertEqual(self.answers(self.run_script(f'lua land {LOADED}', 'running land'), 'running'), [['land', '0']])

    def test_a_lua_mod_with_a_mod_ini(self):
        for mod in ('land', 'fresh', 'camp'):
            (self.mods / mod / 'mod.ini').write_text(f'id={mod}\napi=1\n')
        self.enable()
        lua = [f'lua {m} {LOADED}' for m in ('land', 'fresh', 'camp')]
        out = self.run_script(*lua, f'lua isle {DISABLED}', 'running land', 'running isle', *self.save(),
                              'slotneeds gamedata01', *self.new_game(), 'slotneeds -', *self.save('gamedata02', 6000),
                              'slotneeds gamedata02')
        self.assertEqual(self.answers(out, 'running'), [['land', '1'], ['isle', '0']])
        self.assertEqual(self.needs_in(out), [['land'], ['fresh'], ['fresh', 'land']])
        self.assertIn("camp/mod.json: \"saves_need\" left out: the mod's flags are kept only while its data is on",
                      '\n'.join(out))

    def test_lua_mods_count_as_running_until_the_lua_host_has_listed_them(self):
        # the game looks at the saves about two seconds after its start: a mod that is on is not called missing then
        self.mod('land', {'id': 'land', 'script': 'main.lua', 'saves_need': {'which': 'every'}})
        (self.mods / 'fresh' / 'mod.ini').write_text('id=fresh\napi=1\n')
        (self.mods / 'camp' / 'mod.ini').write_text('id=camp\napi=1\n')
        self.enable('land')
        (self.mods / 'enabled.txt').write_text('# mine\nland\r\nfresh \n')
        ask = ['running land', 'running fresh', 'running camp']
        out = self.run_script(*ask, 'luahost', *ask, f'lua land {LOADED}', f'lua fresh {LOADED}', *ask)
        self.assertEqual([r[1] for r in self.answers(out, 'running')], list('110' '000' '110'))

    def test_a_capability_registered_before_the_title_lets_a_mod_start_with_the_game(self):
        # a Lua mod's script can have the list read before the boot has registered every capability
        self.mod('land', {'id': 'land', 'requires': ['globe'], 'saves_need': {'which': 'every'}})
        self.enable('isle', 'land')
        for scene, runs in (('fresh', '1'), ('world', '0')):
            out = self.run_script(scene, 'running land', 'cap globe 1', 'present 60', 'running land')
            self.assertEqual(self.answers(out, 'running'), [['land', '0'], ['land', runs]], scene)

    # ---- mod.json

    def test_none_is_a_word_of_its_own_and_marks_no_save(self):
        self.mod('land', {'id': 'land', 'saves_need': {'which': 'none'}})
        self.enable('land')
        out = self.run_script(*self.save(), 'slotneeds gamedata01', 'running land')
        self.assertNotIn('saves_need', '\n'.join(out))
        self.assertEqual(self.needs_in(out), [[]])

    def test_bad_declarations_are_left_out_and_the_rest_counts(self):
        flags = [{'name': 'seen', 'type': 1}, {'name': 'asked', 'type': 1, 'answer': 'always'}]
        for bad, why in (({'which': 'some'}, 'its "which" is not'), ({}, 'its "which" is not'),
                         ({'which': 7}, 'its "which" is not'), ('every', 'it is not an object'),
                         ([1], 'it is not an object'), ({'which': 'marked'}, 'needs a "flag"'),
                         ({'which': 'marked', 'flag': 3}, 'needs a "flag"'),
                         ({'which': 'marked', 'flag': 'gone'}, 'declares no flag "gone"'),
                         ({'which': 'marked', 'flag': 'asked'}, 'flag "asked" has an answer'),
                         ({'which': 'every', 'flag': 'seen'}, 'goes with "marked" only'),
                         ({'which': 'new', 'flag': 'seen'}, 'goes with "marked" only'),
                         ({'which': 'none', 'flag': 'seen'}, 'goes with "marked" only')):
            self.mod('land', {'id': 'land', 'saves_need': bad, 'version': '3', 'flags': flags})
            self.enable('land')
            out = self.run_script('fset land seen 1', *self.save(), 'slotneeds gamedata01', 'running land')
            self.assertIn('land/mod.json: "saves_need" left out: ', '\n'.join(out), bad)
            self.assertIn(why, '\n'.join(out), bad)
            self.assertEqual(self.needs_in(out), [[]], bad)
            self.assertEqual(self.answers(out, 'fset'), [['1']], bad)
            self.assertEqual(self.state()['mods']['land']['version'], '3', bad)

    def test_text_and_unknown_members(self):
        for text, said in (('Saves need this.', False), ('x' * 500, True), (5, True)):
            self.mod('land', {'id': 'land', 'saves_need': {'which': 'every', 'text': text, 'later': [1, {'a': 2}]}})
            self.enable('land')
            out = self.run_script(*self.save(), 'slotneeds gamedata01')
            self.assertEqual('text of "saves_need" left out' in '\n'.join(out), said)
            self.assertEqual(self.needs_in(out), [['land']])

    def test_a_name_the_file_can_not_hold_is_the_id(self):
        for name in ('Say "hi"', 'n' * 200, 5, ''):
            self.mod('land', {'id': 'land', 'name': name, 'saves_need': {'which': 'every'}})
            self.enable('land')
            self.run_script(*self.save())
            self.assertEqual(self.state()['needs']['mods'], {'land': {'name': 'land', 'version': ''}})
            json.loads(self.file())


# ModState's helpers are reused here, not its tests
for _name in [n for n in dir(mod_state_test.ModState) if n.startswith('test_')]:
    if _name not in SavesNeed.__dict__:
        setattr(SavesNeed, _name, None)
del _name


if __name__ == '__main__':
    sys.exit(unittest.main())
