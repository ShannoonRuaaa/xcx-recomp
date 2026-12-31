"""runtime/mod_state.c: mods' flags and survey reward marks kept beside the save (docs/mod-state.md).

tests/mod_state_check.c plays the game's side (flag test and set, the reward grant, Commits, loads, the game data)
from a script; these tests check the answers and the files. Needs clang (MSYS2 UCRT64 on Windows).
"""
import json
import re
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from gimk_ref import label_of   # noqa: E402
FLAG = 0xC000 + 1           # the first mod flag id used here
REWARD = 0x8000 + 1         # a mod survey reward row's flag_index
MAP_TRIES = 5               # sessions started per script when the harness can't map the guest addresses (run_script)

sys.path.insert(0, str(ROOT))
from installer import mods  # noqa: E402  (Setup's reader, compared with the game's)


def clang():
    found = shutil.which('clang') or ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
class ModState(unittest.TestCase):
    exe = None

    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        cls.exe = Path(cls.build.name) / ('mod_state_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                        f'-I{rt / "platform"}', str(ROOT / 'tests/mod_state_check.c'), str(rt / 'collect_box.c'),
                        # "@setting:" options read the mod's settings page (runtime/mod_data_pages.c)
                        str(rt / 'mod_data_pages.c'), str(rt / 'mod_page.c'), str(rt / 'mod_settings.c'),
                        str(rt / 'mod_was.c'), str(rt / 'folder_json.c'), str(rt / 'mod_store.c'),
                        str(rt / 'mod_in_play.c'),
                        str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(cls.exe)],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        self.mods, self.committed, self.working = t / 'mods', t / 'save', t / 'work'
        for d in (self.mods, self.committed, self.working):
            d.mkdir()
        self.mod('isle', {'id': 'isle', 'version': '2', 'regions': [24],
                          'flags': [{'name': 'seen', 'type': 1, 'id': FLAG}, {'name': 'boss', 'type': 1, 'id': FLAG + 1}],
                          'rewards': [{'name': 'cache', 'index': REWARD}]})
        self.mod('reef', {'id': 'reef', 'version': '1', 'regions': [25],
                          'flags': [{'name': 'found', 'type': 1, 'id': FLAG + 10}]})
        self.enable('isle', 'reef')

    def tearDown(self):
        self.tmp.cleanup()

    def mod(self, folder, manifest):
        (self.mods / folder).mkdir(exist_ok=True)
        (self.mods / folder / 'mod.json').write_text(json.dumps(manifest) if isinstance(manifest, dict) else manifest)

    def enable(self, *ids):
        (self.mods / 'romfs-enabled.txt').write_text(''.join(f'{i}\n' for i in ids))

    def run_script(self, *lines, env=None):
        """Runs one game session; returns its output lines."""
        e = dict(os.environ, XCX_MOD_DIR=str(self.mods))
        e.pop('XCX_MOD_STATE', None)
        e.update(env or {})
        # mod_state_check.c maps the guest addresses at their real values before it reads the script or touches a file.
        # On Windows, address space layout randomization now and then puts a DLL, heap or stack there first, so a
        # session that could not map them is started again in a new process with a new layout.
        for _ in range(MAP_TRIES):
            r = subprocess.run([str(self.exe), str(self.committed), str(self.working)], input='\n'.join(lines) + '\n',
                               capture_output=True, text=True, env=e, timeout=60)
            if not (r.returncode == 2 and r.stdout.startswith('fatal cannot map the guest addresses')):
                break
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def answers(self, out, kind):
        return [line.split()[1:] for line in out if line.startswith(kind + ' ')]

    def state(self, slot='gamedata01', where=None):
        return json.loads(((where or self.committed) / 'mods' / f'state-{slot}.json').read_text())

    def save(self, slot='gamedata01', time=1000):
        return [f'time {time}', f'written {slot}', 'commit']

    def load(self, slot='gamedata01', time=1000):
        # the game reads the slot, then the loaded game data holds its time a few presents later
        return ['title', 'present 5', f'read {slot}', 'present 10', f'time {time}', 'present 5', f'read {slot}',
                'present 5', 'world', 'present 5']   # the game reads the slot more than once while it loads

    # ---- the hooks

    def test_the_folders_we_ship(self):
        """Each folder of tools/data/builtin-mods, on: its features are, and nothing in its mod.json is refused."""
        # what a build of game version 2.0.0 has (runtime/boot.c); a mod that requires anything else is left out and fails here
        has = [f'cap {x} 1' for x in ('game-events', 'chest-events', 'mod-tutorials', 'mod-screens', 'mod-rules', 'creator-hairstyles', 'creator-facial-hair',
                                         'answer-chest-bonus', 'wasm-draw', 'wasm-mods', 'mod-builds')]
        for f in sorted((ROOT / 'tools/data/builtin-mods').glob('*/mod.json')):
            mod, features = f.parent.name, json.loads(f.read_text(encoding='utf-8')).get('features', [])
            with self.subTest(mod):
                (self.mods / mod).mkdir()
                shutil.copy(f, self.mods / mod)
                self.enable(mod)
                out = self.run_script(*has, *[f'feature {x}' for x in features], f'needs {mod}')
                self.assertEqual([line for line in out if line.startswith('feature ')], [f'feature 1 {mod}'] * len(features), out)
                self.assertIn('needs 0 -', out)
                self.assertFalse([line for line in out if mod in line and any(w in line for w in ('refused', 'ignored', 'unknown', 'not used'))], out)

    def test_flags_are_answered_from_the_mod_state(self):
        out = self.run_script(f'get 1 {FLAG}', f'set 1 {FLAG} 7', f'get 1 {FLAG}', f'set 1 {FLAG} 9',
                              'get 1 100', 'set 1 100 1', f'get 1 {0xFFFF}', f'get 1 {0xC000 - 1}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '7'], ['0', '1'], ['0', '1'], ['0', '1']])
        self.assertEqual(self.answers(out, 'set'), [['1', '0'], ['1', '7'], ['0', '0']])   # x8 = the old value

    def test_a_flag_of_another_type_is_its_own(self):
        out = self.run_script(f'set 1 {FLAG} 5', f'get 2 {FLAG}', f'set 2 {FLAG} 3', f'get 1 {FLAG}', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '5']])
        self.assertEqual(self.state()['mods']['_undeclared']['flags'], {f'flag/2/{FLAG}': 3})

    def test_survey_rewards(self):
        out = self.run_script(f'reward {REWARD} 0', f'reward {REWARD} 0', 'reward 5 0', 'reward 5 4', *self.save())
        # the mark of a mod row comes from the mod state; its claim stores back the word read at the store's address
        # (the check program seeds that word with 0x100 set), so the game's word is never changed; game rows untouched
        self.assertEqual(self.answers(out, 'reward'), [['0'], ['4'], ['0'], ['4']])
        self.assertEqual(self.answers(out, 'claim'), [['256'], ['256'], ['4'], ['4']])
        self.assertEqual(self.state()['mods']['isle']['rewards'], {'cache': 1})

    def test_off_switch(self):
        out = self.run_script(f'set 1 {FLAG} 7', f'get 1 {FLAG}', f'reward {REWARD} 0', *self.save(),
                              env={'XCX_MOD_STATE': '0'})
        self.assertEqual(self.answers(out, 'set'), [['0', '0']])
        self.assertEqual(self.answers(out, 'get'), [['0', '1']])
        self.assertEqual(self.answers(out, 'reward'), [['0']])
        self.assertEqual(self.answers(out, 'claim'), [['4']])
        self.assertFalse((self.committed / 'mods').exists())

    def test_collectopedia_flags_of_mod_rows_are_kept_by_name(self):
        # registered = 8555 + row, reward paid = 8855 + reward row: the game's rows keep their ids, a mod's rows get
        # flags of the mod state, named by its mod.json rows; one row it doesn't name stays under _undeclared
        self.mod('isle', {'id': 'isle', 'version': '2', 'regions': [24],
                          'rows': [{'table': 'ITM_CollectList', 'name': 'melon', 'id': 301},
                                   {'table': 'collepediareward', 'name': 'melon-line', 'id': 116}]})
        reg, rew = 0x10000, 0x20000
        out = self.run_script('cflag 8556', 'cflag 8855', 'cflag 8856', 'cflag 8857', 'creward 8856', 'creward 8970',
                              'creward 8971', f'get 1 {reg + 301}', f'set 1 {reg + 301} 1', f'set 1 {rew + 116} 1',
                              f'set 1 {reg + 302} 1', f'get 1 {reg + 301}', *self.save())
        self.assertEqual(self.answers(out, 'cflag'), [['8556'], ['8855'], [str(reg + 301)], [str(reg + 302)]])
        self.assertEqual(self.answers(out, 'creward'), [['8856'], ['8970'], [str(rew + 116)]])
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '1']])
        state = self.state()['mods']
        self.assertEqual(state['isle']['flags'], {'collect/melon': 1, 'collect-reward/melon-line': 1})
        self.assertEqual(state['_undeclared']['flags'], {'collect/302': 1})
        # read back on the next load, by name
        out = self.run_script(*self.load(), f'get 1 {reg + 301}', f'get 1 {rew + 116}')
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '1']])

    def test_a_collectible_named_without_an_id_is_kept_by_name_once_it_has_its_number(self):
        # its number waits for the merge of ITM_CollectList (rowend); the mod state reads the manifests again then
        self.mod('isle', {'id': 'isle', 'regions': [24], 'rows': [{'table': 'ITM_CollectList', 'name': 'melon'}]})
        reg = 0x10000
        out = self.run_script('waiting isle', f'get 1 {reg + 301}', 'present 40', 'rowend F18610CA 301', 'present 40',
                              f'set 1 {reg + 301} 1', *self.save())
        self.assertIn('waiting isle F18610CA', out)
        self.assertNotIn('was given no number', '\n'.join(out))
        self.assertEqual(self.state()['mods']['isle']['flags'], {'collect/melon': 1})

    def test_collectopedia_game_checks_ignore_mod_rows(self):
        # at the game's "every row of a category registered" and "every reward paid" checks a mod row reads as set
        set_id = 0x30000
        out = self.run_script('cgame 8556', 'cgame 8856', 'cgame 8857', 'cgame 8971', f'get 1 {set_id}',
                              f'set 1 {set_id} 0', f'get 1 {set_id}', *self.save())
        # 8556: a game row for both; 8856: reward row 1 / collectible 301; 8857: 302 / reward row 2; 8971: 416 / 116
        self.assertEqual(self.answers(out, 'cgame'), [['8556', '8556'], [str(set_id), '8856'], [str(set_id), '8857'],
                                                      [str(set_id), str(set_id)]])
        # a set of that id (the checks only test) keeps nothing: it still reads as set, and no flag is stored
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '1']])
        self.assertEqual(self.answers(out, 'set'), [['1', '1']])
        mods = self.state()['mods']
        self.assertNotIn('_undeclared', mods)
        self.assertFalse(any(m.get('flags') for m in mods.values()))

    def test_a_flag_named_like_a_collectopedia_mark_is_not_kept_by_that_name(self):
        # collect/<row> is the mark's own name: a flag of that name would share its stored value, so it is kept by number
        self.mod('isle', {'id': 'isle', 'version': '2', 'regions': [24],
                          'flags': [{'name': 'collect/melon', 'type': 1, 'id': FLAG + 70}],
                          'rewards': [{'name': 'collect-reward/melon-line', 'index': 0x8000 + 70}],
                          'rows': [{'table': 'ITM_CollectList', 'name': 'melon', 'id': 301},
                                   {'table': 'collepediareward', 'name': 'melon-line', 'id': 116}]})
        reg, rew = 0x10000, 0x20000
        out = self.run_script(f'set 1 {reg + 301} 1', f'set 1 {FLAG + 70} 5', f'get 1 {reg + 301}',
                              'reward 32838 0', f'get 1 {rew + 116}', *self.save())
        logs = '\n'.join(out)
        self.assertIn('isle\'s flag "collect/melon" is not kept by its name', logs)
        self.assertIn('isle\'s reward "collect-reward/melon-line" is not kept by its name', logs)
        # the marks: not the flag's 5, and the survey reward's claim doesn't pay the Collectopedia reward
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '0']])
        state = self.state()['mods']
        self.assertEqual(state['isle']['flags'], {'collect/melon': 1})
        self.assertEqual(state['_undeclared']['flags'], {f'flag/1/{FLAG + 70}': 5})

    def test_collectopedia_ids_stay_the_games_with_the_mod_state_off(self):
        out = self.run_script('cflag 8856', 'creward 8971', env={'XCX_MOD_STATE': '0'})
        self.assertEqual(self.answers(out, 'cflag'), [['8856']])
        self.assertEqual(self.answers(out, 'creward'), [['8971']])

    # ---- the item box (runtime/collect_box.c)

    def box(self, out):
        return [(line.split()[0], line.split()[1:]) for line in out if line.split()[0] in ('box', 'block')]

    def box_mod(self):
        # four rows in two mods; "melon/b" is a name of its own, apart from melon's entry words
        self.mod('isle', {'id': 'isle', 'version': '2', 'regions': [24],
                          'rows': [{'table': 'ITM_CollectList', 'name': 'melon', 'id': 301},
                                   {'table': 'ITM_CollectList', 'name': 'fig', 'id': 302},
                                   {'table': 'ITM_CollectList', 'name': 'melon/b', 'id': 304}]})
        self.mod('reef', {'id': 'reef', 'version': '1', 'regions': [25],
                          'rows': [{'table': 'ITM_CollectList', 'name': 'kelp', 'id': 303}]})
        self.run_script(*self.save())   # a save with its state file, which the tests load

    def test_the_item_box_stays_the_games_without_mod_collectibles(self):
        # no enabled mod names a collectible: the list stays on the game's block, full with the game's 300
        self.run_script(*self.save())
        game = [f'{i}:1' for i in range(1, 301)]
        out = self.run_script('boxfill', *self.load(), 'box', 'boxput 301 1')
        self.assertEqual(self.box(out), [('box', ['300', *game]), ('block', game)])
        self.assertEqual(self.answers(out, 'boxput'), [['0']])
        self.assertNotIn('collect box', '\n'.join(out))

    def test_mod_collectibles_get_room_in_the_item_box(self):
        self.box_mod()
        game = [f'{i}:1' for i in range(1, 301)]
        out = self.run_script('boxfill', *self.load(), 'box', 'boxput 301 3', 'boxput 5 2', 'boxput 304 1',
                              'boxput 303 2', 'present 1', 'box', 'vget isle held/melon', 'vget isle held-b/melon',
                              *self.save())
        self.assertIn("collect box: the collectible list has room for 304 (the game's 300 + 4 of mods), "
                      '0 mod collectible(s) held', '\n'.join(out))
        # the game's own entries go to its block, as it would hold them without mods; the mods' to the mod state
        game2 = [('5:2' if g == '5:1' else g) for g in game]
        self.assertEqual(self.box(out), [('box', ['304', *game]), ('block', game),
                                         ('box', ['304', *game2, '301:3', '304:1', '303:2']), ('block', game2)])
        self.assertEqual(self.answers(out, 'boxput'), [['1']] * 4)
        self.assertEqual(self.answers(out, 'vget'), [['1', '3'], ['1', str(0x50 + 301)]])
        mods = self.state()['mods']   # a word of 0 is not stored (unset reads 0)
        self.assertEqual(mods['isle']['values'], {'held/melon': 3, 'held-b/melon': 0x50 + 301,
                                                  'held/melon/b': 1, 'held-b/melon/b': 0x50 + 304})
        self.assertEqual(mods['reef']['values'], {'held/kelp': 2, 'held-b/kelp': 0x50 + 303})
        # the next session: the save's block, and the mods' collectibles back from the mod state (in the rows' order:
        # by mod, then name); then a sale of all the melons and a first fig
        out = self.run_script('boxfill', *self.load(), 'box', 'boxdrop 301', 'present 1', 'vget isle held/melon',
                              'vget isle held/melon/b', 'boxput 302 1', 'present 1', 'vget isle held/fig', 'box')
        self.assertIn('3 mod collectible(s) held', '\n'.join(out))
        self.assertEqual(self.box(out)[0], ('box', ['304', *game, '301:3', '304:1', '303:2']))
        self.assertEqual(self.answers(out, 'vget'), [['1', '0'], ['1', '1'], ['1', '1']])
        self.assertEqual(self.box(out)[2:], [('box', ['304', *game, '302:1', '304:1', '303:2']), ('block', game)])
        self.assertIn('collect box: isle held/melon: none held', '\n'.join(out))

    def test_the_saves_entries_keep_their_slots_and_unnamed_rows_stay_in_the_save(self):
        self.box_mod()
        out = self.run_script('boxfill', *self.load(), 'boxdrop 5', 'present 1', 'blockslot 4', 'blockslot 5',
                              'boxput 320 1', 'present 1', 'blockslot 4', 'boxput 321 1', 'present 1', 'box')
        # a sale leaves its slot empty and the next entry where it was; row 320, which no mod.json names, goes to the
        # save's list as the game keeps it, in the free slot; 321 finds none (300 kinds held) and is logged
        self.assertEqual(self.answers(out, 'slot'), [['4', '0:0'], ['5', '6:1'], ['4', '320:1']])
        self.assertEqual(self.answers(out, 'boxput'), [['1'], ['1']])
        self.assertIn('collect box: row 321 has no room in the save\'s list (300 kinds held): not kept', '\n'.join(out))
        self.assertEqual(self.box(out)[1][1][:6], ['1:1', '2:1', '3:1', '4:1', '320:1', '6:1'])

    def test_a_named_row_in_the_saves_own_list_moves_to_the_mod_state(self):
        # a save whose own list holds two of row 301 (melon) and five of 303 (kelp), from play while the mods were off;
        # the mod state already holds one kelp: the counts add up, and both leave the save's list at once
        self.box_mod()
        self.run_script(*self.load(), 'boxput 303 1', 'present 1', *self.save())
        out = self.run_script('blockput 0 301 2', 'blockput 1 303 5', *self.load(), 'blockslot 0', 'blockslot 1',
                              'vget isle held/melon', 'vget reef held/kelp', 'box', *self.save())
        logs = '\n'.join(out)
        self.assertIn('collect box: isle\'s collectible "melon": 2 moved from the save\'s own list to the mod state '
                      '(2 held)', logs)
        self.assertIn('collect box: reef\'s collectible "kelp": 5 moved from the save\'s own list to the mod state '
                      '(6 held)', logs)
        self.assertEqual(self.answers(out, 'slot'), [['0', '0:0'], ['1', '0:0']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '2'], ['1', '6']])
        self.assertEqual(self.box(out)[0], ('box', ['304', '301:2', '303:6']))
        self.assertEqual(self.state()['mods']['reef']['values']['held/kelp'], 6)

    def test_a_sum_of_two_counts_ends_at_255(self):
        # an entry has 8 bits for the count; the "junk" mark above it (256 here) is no part of it and stays
        for a, b, want in ((200, 200, 255), (255, 255, 255), (100, 100, 200), (256 + 200, 200, 256 + 255)):
            with self.subTest(a=a, b=b):
                self.box_mod()
                self.run_script(*self.load(), f'boxput 303 {a}', 'present 1', *self.save())
                out = self.run_script(f'blockput 1 303 {b}', *self.load(), 'vget reef held/kelp', 'box')
                self.assertEqual(self.answers(out, 'vget'), [['1', str(want)]])
                self.assertEqual(self.box(out)[0], ('box', ['304', f'303:{want}']))

    def test_mods_switched_off_while_the_game_runs_keep_the_box_until_the_next_load(self):
        self.box_mod()
        game = [f'{i}:1' for i in range(1, 301)]
        out = self.run_switching(['boxfill', *self.load(), 'boxput 301 1', 'present 1', 'off isle', 'off reef',
                                  'present 30', 'boxput 5 2', 'boxput 301 2', 'present 1', 'box'])
        # the game's change still reaches the save's list; the off mod's melon stays in the box, its value as it was
        game2 = [('5:2' if g == '5:1' else g) for g in game]
        self.assertEqual(self.box(out), [('box', ['304', *game2, '301:2']), ('block', game2)])

    def test_a_sale_while_the_mod_is_off_holds_after_it_is_on_again(self):
        # two melons; isle off, one sold, isle on again: the box's one is what the mod state keeps
        self.box_mod()
        self.run_script(*self.load(), 'boxput 301 2', 'present 1', *self.save())
        out = self.run_switching([*self.load(), 'present 1', 'off isle', 'present 30', 'boxput 301 1', 'present 1',
                                  'on isle', 'present 30', *self.save(time=1100)])
        self.assertIn('collect box: isle held/melon: 1 held (row 301)', '\n'.join(out))
        self.assertEqual(self.state()['mods']['isle']['values']['held/melon'], 1)

    def test_another_save_loaded_writes_nothing_until_the_game_resets_its_list(self):
        # save 1 holds two melons, save 2 one fig; save 2 is loaded while the list is still save 1's array: nothing of
        # save 1's box reaches save 2's mod state, and the game's list reset makes save 2's box
        self.box_mod()
        self.run_script(*self.load(), 'boxput 301 2', 'present 1', *self.save('gamedata01', 1000))
        self.run_script(*self.load(), 'boxdrop 301', 'boxput 302 1', 'present 1', *self.save('gamedata02', 2000))
        out = self.run_script(*self.load('gamedata01', 1000), 'present 1', *self.load('gamedata02', 2000), 'present 5',
                              'vget isle held/melon', 'vget isle held/fig', 'boxreset', 'present 1', 'box')
        self.assertEqual(self.answers(out, 'vget'), [['1', '0'], ['1', '1']])
        self.assertEqual(self.box(out)[-2], ('box', ['304', '302:1']))
        # the same with the mods switched while the game has not put its list back yet
        out = self.run_switching([*self.load('gamedata01', 1000), 'present 1', *self.load('gamedata02', 2000),
                                  'present 5', 'off reef', 'present 40', 'on reef', 'present 40', 'vget isle held/melon',
                                  'vget isle held/fig'])
        self.assertEqual(self.answers(out, 'vget'), [['1', '0'], ['1', '1']])

    def test_rows_past_the_limits_are_logged(self):
        # one row, past the 8191 an entry's id holds: no room for it, said once
        self.mod('isle', {'id': 'isle', 'version': '2', 'regions': [24],
                          'rows': [{'table': 'ITM_CollectList', 'name': 'far', 'id': 9000}]})
        self.run_script(*self.save())
        out = self.run_script(*self.load(), 'box')
        self.assertIn('collect box: isle\'s collectible "far" is row 9000, past the 8191 an item entry holds',
                      '\n'.join(out))
        self.assertEqual(self.box(out)[0], ('box', ['301']))

    def test_a_load_puts_the_list_back_and_it_is_made_again(self):
        self.box_mod()
        out = self.run_script(*self.load(), 'boxput 302 4', 'present 1', 'boxreset', 'present 2', 'box')
        # the game's list was reset to its block (a load of the same save); the array is made again from the mod state
        self.assertEqual(self.box(out)[0], ('box', ['304', '302:4']))

    def test_the_item_box_stays_the_games_with_the_mod_state_off(self):
        self.box_mod()
        out = self.run_script('boxfill', *self.load(), 'box', env={'XCX_MOD_STATE': '0'})
        self.assertEqual(self.box(out)[0][1][0], '300')

    # ---- files

    def test_save_writes_the_slots_written_and_load_reads_them_back(self):
        self.run_script(f'set 1 {FLAG} 7', f'set 1 {FLAG + 10} 2', f'reward {REWARD} 0', *self.save('gamedata02', 1000),
                        f'set 1 {FLAG} 8', *self.save('gamedataa', 2000))
        self.assertEqual(sorted(p.name for p in (self.committed / 'mods').iterdir()),
                         ['state-gamedata02.json', 'state-gamedataa.json'])
        s = self.state('gamedata02')
        self.assertEqual((s['save_time'], s['slot'], s['format']), (1000, 'gamedata02', 1))
        self.assertEqual(s['mods']['isle']['flags'], {'seen': 7})
        out = self.run_script(*self.load('gamedata02', 1000), f'get 1 {FLAG}', f'get 1 {FLAG + 10}', f'reward {REWARD} 0')
        self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '2']])
        self.assertEqual(self.answers(out, 'reward'), [['4']])
        out = self.run_script(*self.load('gamedataa', 2000), f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '8']])

    def test_a_load_says_which_version_of_each_mod_wrote_the_save(self):
        # save.loaded's saved_version: the mod's version in the save's section; nothing for a mod the save lacks or a
        # New Game
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        self.assertEqual(self.state()['mods']['isle']['version'], '2')
        out = self.run_script(*self.load(), 'saved isle', 'saved reef', 'saved nobody')
        self.assertEqual(self.answers(out, 'saved'), [['1', '2'], ['1' if 'reef' in self.state()['mods'] else '0',
                                                                    self.state()['mods'].get('reef', {}).get('version', '-')], ['0', '-']])
        out = self.run_script(*self.load(), 'title', 'time 0', 'present 10', 'world', 'present 200', 'saved isle')
        self.assertEqual(self.answers(out, 'saved'), [['0', '-']])

    def test_a_big_file_reads_back(self):
        # big enough that growing the read buffer by one byte moves it (a pointer taken before that went stale once)
        sets = [f'set 1 {FLAG + 100 + i} {i + 1}' for i in range(3000)]
        self.run_script(*sets, *self.save())
        self.assertGreater((self.working / 'mods' / 'state-gamedata01.json').stat().st_size, 50000)
        out = self.run_script(*self.load(), f'get 1 {FLAG + 100}', f'get 1 {FLAG + 3099}')
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '3000']])
        self.assertFalse(any('checksum does not match' in line for line in out))

    def test_a_commit_without_a_slot_writes_nothing(self):
        self.run_script(f'set 1 {FLAG} 7', 'time 1000', 'commit')
        self.assertFalse((self.committed / 'mods').exists())

    def test_nothing_of_any_mod_writes_no_file(self):
        self.enable()
        self.run_script('get 1 100', *self.save())
        self.assertFalse((self.committed / 'mods').exists())

    def test_the_file_is_stable(self):
        self.run_script(f'set 1 {FLAG + 1} 1', f'set 1 {FLAG} 2', *self.save())
        first = (self.committed / 'mods' / 'state-gamedata01.json').read_text()
        self.run_script(*self.load(), *self.save())
        self.assertEqual((self.committed / 'mods' / 'state-gamedata01.json').read_text(), first)
        self.assertEqual(list(self.state()['mods']['isle']['flags']), ['boss', 'seen'])   # sorted

    def test_a_file_from_an_older_save_in_the_slot_is_not_used(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        # the slot now holds a save made without this runtime (time 3000): its old state file must not apply
        out = self.run_script(*self.load('gamedata01', 3000), 'present 200', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])

    def test_a_damaged_file_is_not_used(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        p = self.working / 'mods' / 'state-gamedata01.json'   # where the game reads its save
        p.write_bytes(p.read_bytes().replace(b'"seen": 7', b'"seen": 8'))
        out = self.run_script(*self.load(), 'present 200', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        self.assertTrue(any('checksum does not match' in line for line in out))

    # ---- a mod's store and what its parts share (runtime/mod_store.c)

    def test_a_mods_store_is_kept_with_the_save(self):
        """Two mods with the same key, two saves loaded in turn: each reads back its own, and 0 is not the same as none."""
        out = self.run_script('publish', 'time 1000', 'present 5', 'world', 'present 200', 'sget isle n 77', 'sset isle n 0', 'sget isle n 77', 'sset reef n 5',
                              'sset isle zone/1501 4294967295', *self.save(), 'sset isle n 3', *self.save('gamedata02', 2000), 'sset isle n 4', 'sget isle n 77')
        self.assertEqual(self.answers(out, 'sget'), [['77'], ['0'], ['4']])   # a set is there for the next get
        self.assertEqual(self.answers(out, 'sset'), [['1']] * 5)
        self.assertEqual(self.state()['mods']['isle']['values'], {'store/n': 0, 'store/zone/1501': 4294967295})
        ask = ['sget isle n 77', 'sget reef n 77', 'sget isle zone/1501 77']
        out = self.run_script('publish', *self.load(), 'present 200', *ask, *self.load('gamedata02', 2000), 'present 200', *ask, *self.load(), 'present 200', *ask)
        self.assertEqual([x[0] for x in self.answers(out, 'sget')], ['0', '5', '4294967295', '3', '5', '4294967295', '0', '5', '4294967295'])

    def test_a_store_before_a_save_is_in_play(self):
        ask = ['sget isle n 77', 'sset isle n 1']
        out = self.run_script(*ask, 'publish', *ask, 'time 1000', 'present 5', 'world', 'present 200', *ask, 'title', 'nogame', 'present 200', *ask)
        self.assertEqual(self.answers(out, 'sset'), [['0'], ['0'], ['1'], ['0']])
        self.assertEqual(self.answers(out, 'sget'), [['77']] * 4)
        self.assertEqual(sum('while no save is in play' in x for x in out), 1)   # said once a mod

    def test_a_set_at_the_title_reaches_no_save(self):
        """The title already holds a save's state while the player picks another one from the list, whose file the game does not read again."""
        self.run_script('publish', *self.start(), 'world', 'present 200', 'sset isle n 7', *self.save(), 'sset isle n 8', *self.save('gamedata02', 2000))
        out = self.run_script('publish', *self.start('gamedata02', 2000), 'play', 'sget isle n 77', 'sset isle n 1', *self.load(), 'present 200', 'sget isle n 77', 'sset isle n 9')
        self.assertEqual((self.answers(out, 'play'), self.answers(out, 'sget'), self.answers(out, 'sset')), ([['1', '1']], [['77'], ['7']], [['0'], ['1']]))

    def test_the_store_of_a_mod_that_is_off_or_gone_stays(self):
        self.run_script('publish', *self.start(), 'world', 'present 200', 'sset isle n 7', 'sset reef n 8', *self.save())
        self.enable('reef')
        shutil.rmtree(self.mods / 'isle')
        out = self.run_script('publish', *self.load(), 'present 200', 'sget isle n 77', 'sset isle n 1', 'sget reef n 77', 'sset reef n 9', *self.save(time=1001))
        self.assertEqual((self.answers(out, 'sget'), self.answers(out, 'sset')), ([['77'], ['8']], [['0'], ['1']]))
        self.assertEqual({m: s['values'] for m, s in self.state()['mods'].items()}, {'isle': {'store/n': 7}, 'reef': {'store/n': 9}})
        self.mod('isle', {'id': 'isle', 'version': '3'})
        self.enable('isle', 'reef')
        out = self.run_script('publish', *self.load(time=1001), 'present 200', 'sget isle n 77', 'sget reef n 77')
        self.assertEqual(self.answers(out, 'sget'), [['7'], ['9']])

    def test_a_store_in_a_damaged_file(self):
        """A file whose checksum fails is set aside and the mods start with none; one with a number that is none is not read either."""
        self.run_script('publish', *self.start(), 'world', 'present 200', 'sset isle n 7', 'sset reef n 8', *self.save())
        p = self.working / 'mods' / 'state-gamedata01.json'
        good = p.read_bytes()
        for bad in (good.replace(b'"store/n": 7', b'"store/n": 6'), good[:len(good) // 2], b'', bytes(range(256)) * 20):
            with self.subTest(len(bad)):
                p.write_bytes(bad)
                out = self.run_script('publish', *self.load(), 'present 200', 'sget isle n 77', 'sget reef n 77', 'sset isle n 5', 'sget isle n 77')
                self.assertEqual(self.answers(out, 'sget'), [['77'], ['77'], ['5']])
        for new in ('"store/n": -7', '"store/n": 99999999999', '"store/n": "x"', '"store/n": {}', '"store/n"'):   # the checksum is right
            with self.subTest(new):
                p.write_bytes(good)
                self.edit_state('"store/n": 7', new)
                out = self.run_script('publish', *self.load(), 'present 200', 'sget isle n 77', 'sset isle n 5', 'sget isle n 77')
                self.assertEqual(self.answers(out, 'sget'), [['77'], ['5']])

    def test_what_a_store_refuses(self):
        long = 'a' * 48
        out = self.run_script('publish', *self.start(), 'world', 'present 200', *(f'sset isle {k} 1' for k in (long, long + 'a', 'A', 'a:b', 'z\u00e9', 'a.b_c-d/e')))
        self.assertEqual([x[0] for x in self.answers(out, 'sset')], ['1', '0', '0', '0', '0', '1'])
        self.assertEqual(sum('a key or a block' in x for x in out), 1)
        # 2,048 keys; one that is there can still change, and the next mod has its own room
        out = self.run_script('publish', *self.start(), 'world', 'present 200', 'sfill isle 2100', 'sset isle k/2047 9', 'sset isle new 1', 'sget isle k/2047 0', 'sget isle new 77', 'sfill reef 3', 'sget reef k/2 77',
                              *self.save())
        self.assertEqual(self.answers(out, 'sfill'), [['2048'], ['3']])
        self.assertEqual([x[0] for x in self.answers(out, 'sset')], ['1', '0'])
        self.assertEqual([x[0] for x in self.answers(out, 'sget')], ['9', '77', '2'])
        self.assertEqual(len(self.state()['mods']['isle']['values']), 2048)
        out = self.run_script('publish', *self.load(), 'present 200', 'sget isle k/2046 0', 'sset isle new 1', 'sset isle k/3 1')
        self.assertEqual((self.answers(out, 'sget'), self.answers(out, 'sset')), ([['2046']], [['0'], ['1']]))

    def test_a_mod_turned_off_can_not_set(self):
        out = self.run_script('publish', *self.start(), 'world', 'present 200', 'sset isle n 7', *self.save())
        self.enable('reef')   # its folder is still there
        out = self.run_script('publish', *self.load(), 'present 200', 'sget isle n 77', 'sset isle n 1', 'sset isle n 2', *self.save(time=1001))
        self.assertEqual((self.answers(out, 'sget'), self.answers(out, 'sset')), ([['77']], [['0'], ['0']]))
        self.assertEqual(sum('its store does nothing: the mod is off' in x for x in out), 1)
        self.assertEqual(self.state()['mods']['isle']['values'], {'store/n': 7})

    def test_the_blocks_a_mod_shares(self):
        out = self.run_script('publish', *self.start(), 'world', 'present 200', 'shared isle a 9', 'share isle a 4 65', 'shared isle a 9', 'shared isle a 2', 'share isle a 4 65', 'share isle a 3 65', 'shared reef a 9',
                              'share isle big 4096 66', 'shared isle big 4096', 'share isle big 4097 67', 'shared isle big 4096', 'share isle Bad 1 1',
                              *(f'share isle b{i} 1 1' for i in range(7)), 'share isle b1 0 0', 'shared isle b1 9', 'share isle b6 1 1', 'share isle none 0 0',
                              'sclose isle', 'shared isle a 9')
        self.assertEqual(self.answers(out, 'shared'), [['0', '0', '238'], ['4', '65', '238'], ['2', '65', '238'], ['0', '0', '238'], ['4096', '66', '238'], ['4096', '66', '238'],
                                                       ['0', '0', '238'], ['0', '0', '238']])
        # (done, whether the drawing is woken): not for the same bytes again
        self.assertEqual([' '.join(x) for x in self.answers(out, 'share')],
                         ['1 1', '1 0', '1 1', '1 1', '0 0', '0 0', *['1 1'] * 6, '0 0', '1 1', '1 1', '1 0'])
        self.assertEqual([sum(why in x for x in out) for why in ('more than 4,096 bytes', 'a ninth is refused')], [1, 1])
        # a load of another save, and of the same one: gone; a fast travel moves the save time and nothing goes
        out = self.run_script('publish', *self.start(), 'world', 'present 200', *self.save(), 'share isle a 4 65', 'time 1001', 'shared isle a 9', 'sget isle n 77', 'sset isle n 1', 'present 300', 'shared isle a 9',
                              'sget isle n 77', *self.save(time=1001), *self.load(time=1001), 'present 200', 'shared isle a 9')
        self.assertEqual([x[0] for x in self.answers(out, 'shared')], ['4', '4', '0'])
        self.assertEqual((self.answers(out, 'sget'), self.answers(out, 'sset')), ([['77'], ['1']], [['1']]))
        self.assertFalse(any('share' in x or '"a"' in x for x in self.state()['mods']['isle'].get('values', {})))

    def test_two_parts_of_a_mod_at_once(self):
        out = self.run_script('publish', *self.start(), 'world', 'present 200', 'race')
        self.assertEqual(self.answers(out, 'race'), [['2048', '0']])   # no more than there is room for, and no block half of one share and half of another

    def test_reading_a_slot_without_loading_it_changes_nothing(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        self.run_script(f'set 1 {FLAG} 5', *self.save('gamedata02', 2000))
        # in the game of slot 2, the game reads slot 1's file (a load menu) but stays in slot 2's game
        out = self.run_script(*self.load('gamedata02', 2000), 'read gamedata01', 'present 1000', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '5']])

    def test_the_save_screen_reading_the_held_slot_changes_nothing(self):
        # in play after a load, a flag changes; the save screen then reads the same slot whole: the newer value stays
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), f'set 1 {FLAG} 9', 'read gamedata01', 'present 200', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '9']])
        self.assertEqual(sum('loaded: its mod state read' in line for line in out), 1)

    def test_loading_the_held_save_again_from_the_title_drops_unsaved_values(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), f'set 1 {FLAG} 9', *self.load(), f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '7']])

    def test_the_safe_start_hears_of_a_save_that_loads_and_not_of_a_new_game(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        # at the title the newest save is in the game data, its state applied: nobody has loaded it yet. Then a New Game, then the save
        out = self.run_script(*self.load()[:-2], 'begun', 'time 0', 'present 10', 'world', 'present 200', 'begun')
        self.assertEqual(self.answers(out, 'begun'), [['0'], ['0']])
        out = self.run_script(*self.load()[:-2], 'begun', 'world', 'present 10', 'begun', 'present 200', 'begun')
        self.assertEqual(self.answers(out, 'begun'), [['0'], ['1'], ['1']])
        # one without a state file, as after a start without mods, and one picked in the game's own menu
        out = self.run_script('title', 'time 500', 'present 10', 'begun', 'world', 'present 10', 'begun', 'menuload', 'begun')
        self.assertEqual(self.answers(out, 'begun'), [['0'], ['1'], ['2']])
        out = self.run_script('title', 'time 500', 'present 10', 'begun', 'world', 'present 10', 'begun', env={'XCX_MOD_STATE': '0'})
        self.assertEqual(self.answers(out, 'begun'), [['0'], ['1']])

    def test_a_new_game_starts_empty_and_keeps_what_it_set(self):
        # a New Game starts from the title screen: the game data takes its save time there, then the world loads
        self.run_script(f'set 1 {FLAG} 7', f'set 1 {FLAG + 1} 1', *self.save())
        out = self.run_script(*self.load(), f'get 1 {FLAG}', 'title', 'time 0', 'present 10', 'world',
                              f'set 1 {FLAG + 1} 4', 'present 200', f'get 1 {FLAG}', f'get 1 {FLAG + 1}')
        self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '0'], ['1', '4']])

    def test_a_new_game_whose_time_comes_in_the_world_starts_empty(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), 'title', 'present 10', 'world', 'time 0', 'present 200', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])

    def test_a_first_new_game_counts_as_one_save_load(self):
        # in a profile without saves nothing was held before it; the mods hear of a new save all the same (save.loaded)
        out = self.run_switching(['fresh', 'present 30', 'saveloads', 'title', 'present 30', 'time 0', 'present 30', 'world', 'present 600',
                                  'saveloads', 'time 5000', 'present 600', 'saveloads', 'off reef', 'present 60', 'saveloads',
                                  'on reef', 'present 60', 'saveloads'])
        loads, switches = zip(*[map(int, a) for a in self.answers(out, 'saveloads')])
        self.assertEqual([n - loads[0] for n in loads], [0, 1, 1, 1, 1])
        self.assertEqual([n - switches[2] for n in switches[2:]], [0, 1, 2])   # the switches were seen, and are no new save

    def test_the_new_game_wait_is_time_not_frames(self):
        # at 240 fps, 400 presents are 1.7 s: still the old save's state; 600 more make it 4.2 s: another save
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), 'fps 240', 'title', 'time 0', 'present 400', f'get 1 {FLAG}', 'present 600',
                              f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '0']])

    def test_a_fast_travel_keeps_the_state(self):
        # a fast travel re-stamps the game data's save time with no save behind it; right after a load (its state
        # applied at the title) and again after a save in the world, the same play goes on and keeps what it set
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), f'set 1 {FLAG + 1} 3', 'time 1500', 'present 600', f'get 1 {FLAG}',
                              f'get 1 {FLAG + 1}', *self.save(time=1600), f'set 1 {FLAG} 9', 'time 1700', 'present 600',
                              f'get 1 {FLAG}', 'loads', *self.save(time=1800))
        self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '3'], ['1', '9']])
        self.assertEqual(self.answers(out, 'loads'), [['1', '1']])
        self.assertEqual(self.state()['save_time'], 1800)
        self.assertEqual(sum('the mod state follows' in line for line in out), 2)

    def test_a_fast_travel_is_the_same_play_and_a_load_is_not(self):
        # the rules of mods run on while the state waits to follow a save time the game moved itself, not over a title
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), 'play', 'time 1500', 'play', 'present 5', 'play', 'present 600', 'play',
                              'title', 'time 2000', 'present 5', 'play', 'world', 'play', 'present 5', 'play',
                              'present 600', 'play')
        self.assertEqual(self.answers(out, 'play'), [['1', '1'], ['0', '1'], ['0', '1'], ['1', '1'], ['0', '0'],
                                                     ['0', '0'], ['0', '0'], ['1', '1']])

    def test_another_save_picked_at_the_title_is_not_the_same_play(self):
        # after a fresh start the newest save's state is held for the world about to load; the save picked instead has no
        # state file. Its time comes with title updates after it, or right before the world.
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        for wait in (['present 5'], []):
            out = self.run_script(*self.start(), 'time 500', *wait, 'world', 'play', 'present 5', 'play', 'present 600',
                                  'play')
            self.assertEqual(self.answers(out, 'play'), [['0', '0'], ['0', '0'], ['1', '1']], wait)

    def test_a_save_time_moved_by_a_save_is_the_same_play(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), 'time 1500', 'busy 1', 'present 5', 'play', 'busy 0', 'written gamedata01',
                              'commit', 'present 5', 'play')
        self.assertEqual(self.answers(out, 'play'), [['0', '1'], ['1', '1']])

    def test_a_menu_load_is_not_the_same_play_before_its_state_is_applied(self):
        # The game data can hold the loaded save while the last world is still up. The game watch looks at it before the
        # mod state does that present, and the other save's play statistics are no fast travel.
        self.run_script(f'set 1 {FLAG} 5', *self.save('gamedata02', 2000))
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        # A save with a state file is ready one present later, the screen still up: save.loaded fires then. One with none
        # is once the request has ended.
        for slot, time, applied in (('gamedata02', 2000, '1'), ('gamedata03', 5000, '0')):
            out = self.run_script(*self.load(), 'loadscreen 1', *self.reads(slot), f'time {time}', 'play', 'present 1',
                                  'play', 'menuload', 'loadscreen 0', 'present 10', 'world', 'present 300', 'play',
                                  'time 5500', 'play')
            self.assertEqual([same for _, same in self.answers(out, 'play')], ['0', applied, '1', '1'], slot)

    def test_a_menu_load_whose_save_time_comes_after_the_world_is_not_the_same_play(self):
        self.run_script(f'set 1 {FLAG} 5', *self.save('gamedata02', 2000))
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        out = self.run_script(*self.load(), 'loadscreen 1', *self.reads('gamedata02'), 'menuload', 'loadscreen 0',
                              'present 10', 'world', 'present 10', 'time 2000', 'play', 'present 1', 'play')
        self.assertEqual(self.answers(out, 'play'), [['0', '0'], ['1', '1']])

    def test_a_fast_travel_after_a_cancelled_menu_load_is_the_same_play(self):
        self.run_script(f'set 1 {FLAG} 5', *self.save('gamedata02', 2000))
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        out = self.run_script(*self.load(), 'loadscreen 1', *self.reads('gamedata02'), 'loadscreen 0', 'present 5',
                              'time 1500', 'play')
        self.assertEqual(self.answers(out, 'play'), [['0', '1']])

    @staticmethod
    def reads(slot):
        # the in-game Load screen reads every slot to list them, then the chosen one again
        return [f'read {s}' for s in ('gamedataa', 'gamedata01', 'gamedata02', 'gamedata03')] + \
            ['present 30', f'read {slot}', 'present 5']

    def start(self, slot='gamedata01', time=1000):
        # at start-up the game puts the newest save's data in place by itself, before it reads the title's files
        return ['fresh', 'present 5', f'read {slot}', 'present 5', f'time {time}', 'present 5', 'title', 'present 30',
                f'read {slot}', 'present 60']

    def test_a_fast_travel_after_a_fresh_start_keeps_the_state(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.start(), 'world', 'present 600', f'get 1 {FLAG}', 'time 1500', 'present 600',
                              f'get 1 {FLAG}', 'time 1600', 'present 600', f'get 1 {FLAG}', *self.save(time=1700))
        self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '7'], ['1', '7']])
        self.assertEqual(self.state()['save_time'], 1700)
        self.assertEqual(sum('the mod state follows' in line for line in out), 2)

    def test_another_save_picked_after_a_fresh_start_does_not_get_the_newest_ones_state(self):
        # an older save without a state file, one whose file is from an older save, and a New Game
        self.run_script(f'set 1 {FLAG} 4', *self.save('gamedata03', 400))
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        for picked in (['read gamedata02', 'time 500'], ['read gamedata03', 'time 600'], ['time 0']):
            for gap in (0, 1, 300):   # the world loads before the next frame, right away, or after a while
                out = self.run_script(*self.start(), *picked, f'present {gap}', 'world', 'present 8000',
                                      f'get 1 {FLAG}', f'set 1 {FLAG} 3', 'time 2500', 'present 600', f'get 1 {FLAG}')
                self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '3']], (picked, gap))

    def back_to_title(self, slot='gamedata01', time=1000):
        # Return to Title: the slots are read and the newest save's data put in place before the title's first file
        return [f'read {slot}', f'time {time}', 'present 5', 'title', 'present 5', f'read {slot}', 'present 60']

    def test_a_fast_travel_after_a_return_to_the_title_keeps_the_state(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        # unsaved changes go with the return; with and without a fast travel before it, twice over
        for travel in (['time 1500', 'present 600'], []):
            back = [f'set 1 {FLAG} 5', *travel, *self.back_to_title(), 'world', 'present 600', f'get 1 {FLAG}',
                    'time 1800', 'present 600', f'get 1 {FLAG}']
            out = self.run_script(*self.start(), 'world', 'present 600', *back, *back, *back)
            self.assertEqual(self.answers(out, 'get'), [['1', '7']] * 6, travel)

    def test_a_return_to_the_title_that_reads_the_slots_only_before_its_first_file(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        for travel in (['time 1500', 'present 600'], []):
            out = self.run_script(*self.start(), 'world', 'present 600', f'set 1 {FLAG} 5', *travel, 'read gamedata02',
                                  'read gamedata01', 'time 1000', 'present 5', 'title', 'present 60', 'world',
                                  'present 600', f'get 1 {FLAG}', 'time 1800', 'present 600', f'get 1 {FLAG}')
            self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '7']], travel)

    def test_a_newest_save_without_a_state_file_beside_one_that_has_it(self):
        # the state is the loaded save's a few seconds into the world, and what is set from its load on stays
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata03', 400))
        out = self.run_script('owner core-feature', 'fresh', 'read gamedata03', 'read gamedata02', 'time 1000', 'present 5',
                              'title', 'present 1', 'read gamedata02', 'read gamedata03', 'present 60', 'world',
                              'present 30', f'set 1 {FLAG} 6', 'present 200', 'loads', 'present 8000', f'get 1 {FLAG}',
                              'time 1800', 'present 600', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '6'], ['1', '6']])
        self.assertEqual(self.answers(out, 'loads')[0][1], '1')

    def test_a_return_to_the_title_after_a_menu_load_that_ended_late(self):
        # the Load's file applies after the world's first file; what wasn't saved still goes at the title
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.start(), 'world', 'present 600', 'time 1500', 'present 600', 'read gamedata01',
                              'menuload', 'world', 'time 1000', 'present 600', f'set 1 {FLAG} 5',
                              *self.back_to_title(), 'world', 'present 600', f'get 1 {FLAG}', 'time 1800', 'present 600',
                              f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '7']])

    def test_a_return_to_the_title_with_a_save_that_has_no_state_file(self):
        # (made before the first mod): unsaved values go, and the ones set after Continue stay through a fast travel
        out = self.run_script(*self.start(), 'world', 'present 600', f'set 1 {FLAG} 5', *self.back_to_title(), 'world',
                              'present 600', f'get 1 {FLAG}', f'set 1 {FLAG} 6', 'time 1800', 'present 600',
                              f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '6']])

    def menu_load(self, slot, time, time_first=True, gap=5):
        # the in-game menu's Load: the Load screen reads every slot to list them and the chosen one again, the game
        # data takes the save's time (before or after the request ends), the request ends, then the world files load
        listing = [f'read {s}' for s in ('gamedataa', 'gamedata01', 'gamedata02', 'gamedata03')] + ['present 30']
        took = [f'time {time}', f'present {gap}']
        return [*listing, f'read {slot}', 'present 5', *(took if time_first else []), 'menuload',
                *([] if time_first else ['present 5', *took]), 'present 10', 'world', 'present 10']

    def test_a_save_loaded_from_the_menu_without_a_state_file_starts_empty(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        for time_first, gap in ((True, 5), (True, 200), (False, 5)):
            # what the loaded save sets is then kept across a fast travel
            out = self.run_script(*self.load(), *self.menu_load('gamedata03', 5000, time_first, gap), 'present 200',
                                  f'get 1 {FLAG}', f'set 1 {FLAG} 3', 'time 5500', 'present 600', f'get 1 {FLAG}')
            self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '3']], (time_first, gap))

    def test_a_stale_state_file_loaded_from_the_menu_starts_empty(self):
        # the slot's state file is from an older save in that slot: its save time never matches the loaded save's
        self.run_script(f'set 1 {FLAG} 4', *self.save('gamedata03', 4000))
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        for time_first, gap in ((True, 5), (True, 200), (False, 5)):
            out = self.run_script(*self.load(), *self.menu_load('gamedata03', 5000, time_first, gap), 'present 200',
                                  f'get 1 {FLAG}')
            self.assertEqual(self.answers(out, 'get'), [['1', '0']], (time_first, gap))

    def test_a_save_loaded_from_the_menu_keeps_its_state_across_a_fast_travel(self):
        self.run_script(f'set 1 {FLAG} 5', *self.save('gamedata02', 2000))
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        for time_first, gap in ((True, 5), (True, 200), (False, 5)):
            out = self.run_script(*self.load(), *self.menu_load('gamedata02', 2000, time_first, gap), f'get 1 {FLAG}',
                                  'time 2500', 'present 600', f'get 1 {FLAG}')
            self.assertEqual(self.answers(out, 'get'), [['1', '5'], ['1', '5']], (time_first, gap))

    def test_loading_the_held_save_again_from_the_menu_drops_unsaved_values(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        for time_first in (True, False):
            out = self.run_script(*self.load(), f'set 1 {FLAG} 9', *self.menu_load('gamedata01', 1000, time_first),
                                  'present 10', f'get 1 {FLAG}', 'time 1500', 'present 600', f'get 1 {FLAG}')
            self.assertEqual(self.answers(out, 'get'), [['1', '7'], ['1', '7']], time_first)
            # the same after a fast travel since the save (the game data then holds a newer time than the file)
            out = self.run_script(*self.load(), f'set 1 {FLAG} 9', 'time 1500', 'present 600',
                                  *self.menu_load('gamedata01', 1000, time_first), 'present 10', f'get 1 {FLAG}')
            self.assertEqual(self.answers(out, 'get'), [['1', '7']], time_first)

    def test_loading_the_held_save_without_a_state_file_from_the_menu_starts_empty(self):
        self.run_script(*self.save())   # nothing of any mod: no state file
        out = self.run_script(*self.load(), f'set 1 {FLAG} 9', *self.menu_load('gamedata01', 1000), f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])

    def test_a_cancelled_menu_load_then_a_fast_travel_keeps_the_state(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        listing = [f'read {s}' for s in ('gamedataa', 'gamedata01', 'gamedata02', 'gamedata03')]
        out = self.run_script(*self.load(), f'set 1 {FLAG} 9', *listing, 'present 300', 'time 1500', 'present 600',
                              f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '9']])

    def test_a_fast_travel_after_the_save_screen_keeps_the_state(self):
        # the save screen reads every slot whole; a fast travel after it is still the same play
        self.run_script(f'set 1 {FLAG} 5', *self.save('gamedata02', 2000))
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        out = self.run_script(*self.load(), f'set 1 {FLAG} 9', 'read gamedata01', 'read gamedata02', 'present 1000',
                              'time 1500', 'present 600', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '9']])

    def test_a_save_in_progress_is_not_a_new_game(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        # the game sets the new save time, then writes the file for longer than the new-game wait, then commits
        out = self.run_script(*self.load(), 'time 1500', 'busy 1', 'present 300', 'written gamedata01', 'busy 0',
                              'present 300', 'commit', 'present 300', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '7']])
        self.assertEqual(self.state()['save_time'], 1500)

    def test_a_save_loaded_without_a_state_file_starts_empty(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save('gamedata01', 1000))
        out = self.run_script(*self.load('gamedata01', 1000), *self.load('gamedata03', 5000), 'present 200', f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])

    # ---- mods that are off, and mods switched while the game runs

    def test_a_mod_that_is_off_keeps_its_section_as_it_was(self):
        self.run_script(f'set 1 {FLAG + 10} 2', f'set 1 {FLAG} 7', *self.save())
        section = self.state()['mods']['reef']
        self.enable('isle')
        out = self.run_script(*self.load(), f'get 1 {FLAG + 10}', f'set 1 {FLAG} 8', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])   # nobody declares it now: kept apart, not answered
        s = self.state()
        self.assertEqual(s['mods']['reef'], section)
        self.assertEqual(s['mods']['isle']['flags'], {'seen': 8})
        self.enable('isle', 'reef')
        out = self.run_script(*self.load(), f'get 1 {FLAG + 10}')
        self.assertEqual(self.answers(out, 'get'), [['1', '2']])

    def test_switching_mods_while_the_game_runs(self):
        self.run_script(f'set 1 {FLAG + 10} 2', f'set 1 {FLAG} 7', *self.save())
        out = self.run_script(*self.load(), 'present 30',
                              f'get 1 {FLAG + 10}')
        self.assertEqual(self.answers(out, 'get'), [['1', '2']])
        # reef off, a save, reef on again, a save: its value survives both, and is answered again once it is on
        lines = [*self.load(), 'present 30', 'off reef', 'present 30', f'set 1 {FLAG} 8', *self.save(time=1100),
                 'on reef', 'present 30', f'get 1 {FLAG + 10}', *self.save(time=1200)]
        out = self.run_switching(lines)
        self.assertEqual(self.answers(out, 'get'), [['1', '2']])
        s = self.state()
        self.assertEqual((s['mods']['reef']['flags'], s['mods']['isle']['flags']), ({'found': 2}, {'seen': 8}))

    # ---- mods that need a capability (mod.json "requires")

    def reef_requires(self, *names):
        self.mod('reef', {'id': 'reef', 'version': '1', 'regions': [25], 'requires': list(names),
                          'flags': [{'name': 'found', 'type': 1, 'id': FLAG + 10}]})

    def test_a_requirement_is_met_only_while_its_capability_is_on(self):
        self.reef_requires('globe')
        out = self.run_script('needs reef', 'cap globe 1', 'needs reef', 'cap globe 0', 'needs reef', 'needs isle')
        self.assertEqual(self.answers(out, 'needs'), [['1', 'globe'], ['0', '-'], ['1', 'globe'], ['0', '-']])
        self.assertEqual(self.answers(out, 'cap'), [['globe', '1'], ['globe', '0']])

    def test_an_unknown_requirement_leaves_the_mod_out_and_is_named(self):
        self.reef_requires('globe', 'moonlight')
        out = self.run_script('cap globe 1', 'needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['1', 'moonlight']])
        self.reef_requires('Not-A-Name')   # no build registers a name outside the id rule: never met, not echoed
        out = self.run_script('cap globe 1', 'needs reef')
        self.assertEqual(out[-1], 'needs 2 -')

    def test_a_requires_that_is_not_a_list_of_names_leaves_the_mod_out(self):
        # an author's mistake must not load the mod on a build that lacks what it needs
        for requires in ('"globe"', '["globe", 1]', '{"globe": 1}', '[1]'):
            self.mod('reef', '{"id": "reef", "version": "1", "requires": %s}' % requires)
            out = self.run_script('cap globe 1', 'needs reef')
            self.assertEqual(out[-1], 'needs 2 -', requires)
        self.mod('reef', '{"id": "reef", "requires": []}')   # an empty list needs nothing
        out = self.run_script('needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['0', '-']])
        # not JSON before it: a requires anywhere in the text counts as not a list; with none, loaded (the mod state
        # reports the file)
        self.mod('reef', '{"id": "reef" "requires": ["globe"]}')
        out = self.run_script('needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['2', '-']])
        self.mod('reef', '{"id" "reef", "requires": ["globe"]}')   # a missing colon as well
        out = self.run_script('needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['2', '-']])
        self.mod('reef', '{"id": "reef" "version": "1"}')
        out = self.run_script('needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['0', '-']])
        # a mistake after a requires that was read whole: that requires decides
        self.mod('reef', '{"id": "reef", "requires": ["globe"], "version": "1",}')
        out = self.run_script('needs reef', 'cap globe 1', 'needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['1', 'globe'], ['0', '-']])

    def test_a_byte_order_mark_is_skipped(self):
        (self.mods / 'reef').mkdir(exist_ok=True)
        (self.mods / 'reef' / 'mod.json').write_bytes(b'\xef\xbb\xbf{"id": "reef", "requires": ["globe"]}')
        out = self.run_script('needs reef', 'cap globe 1', 'needs reef')
        self.assertEqual(self.answers(out, 'needs'), [['1', 'globe'], ['0', '-']])

    def test_a_byte_order_mark_changes_nothing_of_the_manifest(self):
        manifest = json.dumps({
            'id': 'marked', 'version': '3', 'features': ['example.extra-rules'], 'options': {'example.extra-rules': {'rate': 40}},
            'regions': [{'name': 'cove', 'id': 26}], 'flags': [{'name': 'seen', 'type': 1, 'id': FLAG + 20, 'answer': 'always'}],
            'rewards': [{'name': 'chest', 'index': REWARD + 1}]}).encode()
        self.mod('folder', {})
        self.enable('folder')
        seen = []
        for mark in (b'', b'\xef\xbb\xbf', b'\xef\xbb\xbf\xef\xbb\xbf'):
            for d in (self.committed, self.working):   # every session starts without a save
                shutil.rmtree(d)
                d.mkdir()
            (self.mods / 'folder' / 'mod.json').write_bytes(mark + manifest)
            out = self.run_script(*self.load(), 'feature example.extra-rules', 'option example.extra-rules rate',
                                  'answers folder', 'idof marked:seen', 'places', 'sets', f'set 1 {FLAG + 20} 6',
                                  f'reward {REWARD + 1} 0', *self.save())
            seen.append((out, self.state()['mods']))
        self.assertEqual(self.answers(seen[0][0], 'feature')[0][0], '1')
        self.assertIn('marked', seen[0][1])
        self.assertEqual(seen[1], seen[0])
        self.assertNotIn('marked', seen[2][1])   # one mark is stepped over, not two

    def test_every_missing_name_of_a_longer_list_is_named(self):
        self.reef_requires('globe', 'far-chart', 'moonlight', 'tides')
        out = self.run_script('cap far-chart 1', 'needs reef', 'cap globe 1', 'cap tides 1', 'needs reef')
        self.assertEqual([l for l in out if l.startswith('needs ')],
                         ['needs 1 globe, moonlight, tides', 'needs 1 moonlight'])

    def test_what_a_player_can_do_about_a_capability(self):
        OFF, ON, LACKS, UNKNOWN = 0, 1, 2, 3
        out = self.run_script('capstate globe', 'cap globe 0', 'capstate globe', 'cap globe 1', 'capstate globe', 'cap mod-rules 0', 'cap mod-screens 0',
                              'capstate mod-rules', 'capstate wasm-mods', 'capstate answer-later', 'capstate mod-screens')
        self.assertEqual([int(a[1]) for a in self.answers(out, 'capstate')], [UNKNOWN, OFF, ON, LACKS, LACKS, LACKS, LACKS])

    def test_a_capability_with_an_invalid_name_is_refused(self):
        out = self.run_script('cap Globe 1', 'cap globe! 1', 'cap 9lives 1')
        self.assertEqual(self.answers(out, 'cap'), [['Globe', '0'], ['globe!', '0'], ['9lives', '0']])
        self.assertEqual(len([l for l in out if 'not registered: not a valid name' in l]), 3)

    def test_capabilities_past_32_are_logged_and_not_registered(self):
        out = self.run_script(*[f'cap c{i:02d} 1' for i in range(34)])
        caps = self.answers(out, 'cap')
        self.assertEqual(caps[:32], [[f'c{i:02d}', '1'] for i in range(32)])
        self.assertEqual(caps[32:], [['c32', '0'], ['c33', '0']])
        self.assertEqual(len([l for l in out if 'not registered: 32 at most' in l]), 2)

    def test_a_capability_registered_off_changes_nothing(self):
        out = self.run_script('cap globe 0', 'cap globe 0', 'cap globe 1', 'cap globe 1')
        self.assertEqual([l for l in out if l.startswith('log mods: capability')],
                         ['log mods: capability globe off', 'log mods: capability globe on'])

    def test_a_mod_whose_requirement_goes_off_keeps_its_state_and_gets_it_back(self):
        self.reef_requires('globe')
        self.run_script('cap globe 1', f'set 1 {FLAG + 10} 2', f'set 1 {FLAG} 7', *self.save())
        self.assertEqual(self.state()['mods']['reef']['flags'], {'found': 2})
        section = self.state()['mods']['reef']
        # the capability off: reef is left out as if turned off; its section stays as it was through a save
        out = self.run_script('cap globe 0', *self.load(), f'get 1 {FLAG + 10}', f'set 1 {FLAG} 8', *self.save(time=1100))
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        self.assertEqual(self.state()['mods']['reef'], section)
        # switched off and on again while the game runs: the value is answered again once it is back
        out = self.run_script('cap globe 1', *self.load(time=1100), f'get 1 {FLAG + 10}', 'cap globe 0', 'present 30',
                              f'get 1 {FLAG + 10}', 'cap globe 1', 'present 30', f'get 1 {FLAG + 10}')
        self.assertEqual(self.answers(out, 'get'), [['1', '2'], ['1', '0'], ['1', '2']])

    # ---- what XCX Setup's Mods tab reads (installer/mods.py)

    def test_ready_once_published(self):
        out = self.run_script('ready', 'cap wasm-mods 1', 'ready', 'publish', 'ready')
        self.assertEqual(self.answers(out, 'ready'), [['0'], ['0'], ['1']])

    def test_the_capabilities_are_written_for_setup_once_published(self):
        caps = self.mods / 'capabilities.txt'
        self.run_script('cap globe 1', 'cap tides 0')
        self.assertFalse(caps.exists())   # nothing before the boot's registrations are done
        self.run_script('publish')
        self.assertEqual(mods.read_capabilities(self.mods), {})   # a build that registers none says so
        self.run_script('cap globe 1', 'cap tides 0', 'cap moon 1', 'publish')
        self.assertEqual(mods.read_capabilities(self.mods), {'globe': True, 'tides': False, 'moon': True})
        # all 32 at their longest, and a 33rd refused: the file holds the 32, each whole
        names = [f'c{i:02d}' + 'x' * 60 for i in range(33)]
        self.run_script(*[f'cap {n} {i % 2}' for i, n in enumerate(names)], 'publish')
        self.assertEqual(mods.read_capabilities(self.mods), {n: bool(i % 2) for i, n in enumerate(names[:32])})
        # registered or switched after boot: written again
        self.run_script('cap globe 1', 'publish', 'cap globe 0', 'cap moon 1')
        self.assertEqual(mods.read_capabilities(self.mods), {'globe': False, 'moon': True})
        self.assertTrue(caps.read_text().startswith('#'))

    def test_the_capabilities_are_written_into_a_linked_mods_folder_but_make_none(self):
        # mods moved to another drive: a symbolic link, or on Windows a junction (which needs no rights)
        link = Path(self.tmp.name) / 'linked'
        if os.name == 'nt':
            import _winapi
            _winapi.CreateJunction(str(self.mods), str(link))
        else:
            link.symlink_to(self.mods, target_is_directory=True)
        self.run_script('cap globe 1', 'publish', env={'XCX_MOD_DIR': str(link)})
        self.assertEqual(mods.read_capabilities(self.mods), {'globe': True})
        os.rmdir(link) if os.name == 'nt' else link.unlink()   # the link alone, not what it leads to
        missing = Path(self.tmp.name) / 'no-mods'
        out = self.run_script('cap globe 1', 'publish', env={'XCX_MOD_DIR': str(missing)})
        self.assertFalse(missing.exists())
        self.assertFalse([line for line in out if 'NOT written' in line])   # not tried, rather than tried and failed

    def test_setup_reads_requires_as_the_game_does(self):
        # installer/mods.py's requires_unmet is a port of mod_requires_unmet: every verdict and name the same
        base = ['{"requires": ["globe"]}', '{"requires": ["globe", "tides", "moon"]}', '{"requires": []}', '{}',
                 '{"requires": "globe"}', '{"requires": ["globe", 1]}', '{"requires": {"globe": 1}}',
                 '{"requires": ["Globe"]}', '{"requires": ["glob\\u0065"]}', '{"requires": ["%s"]}' % ('a' * 64),
                 '{"id": "reef" "requires": ["globe"]}', '{"id" "reef", "requires": ["globe"]}',
                 '{"id": "reef" "version": "1"}', '{"requires": ["globe"], "version": "1",}',
                 '{"requires": ["moon"], "requires": ["globe"]}', '{"requires": ["globe"], "requires": 5}',
                 '{"requires": ["globe",]}', '{"a": [[[[1]]]], "requires": ["tides"]}', 'not json',
                 '{"note": "the \\"requires\\" key", "requires": ["globe"]}', '\ufeff{"requires": ["tides"]}',
                 '{"x": tru\u0000e, "requires": ["moon"]}', '[]', '',
                 # as raw bytes: nesting at and past the reader's 32 levels, unterminated text, bytes no name has
                 b'{"a": ' + b'[' * 32 + b']' * 32 + b', "requires": ["globe"]}',   # 32 levels: read
                 b'{"a": ' + b'[' * 33 + b']' * 33 + b', "requires": ["globe"]}',   # 33: not JSON, so requires is bad
                 b'{"requires": ["glo', b'{"requires": ["globe"', b'{"requires": ["globe\\', b'{"requires": ["gl\xffbe"]}',
                 b'{"requires": ["glob\xc3\xa9"]}', b'{\x0c"requires": ["globe"]}', b'{\x00"requires": ["globe"]}',
                 b'{"requires":\x0b["tides"]}']
        # and seeded mutations of them (a byte changed, inserted or dropped, the text cut short), so a change to one
        # reader alone shows up even where no file above exercises it
        rng = random.Random(449)
        fuzz = []
        for _ in range(300):
            raw = bytearray(rng.choice(base[:20]).encode('utf-8'))
            at = rng.randrange(len(raw) + 1)
            what = rng.randrange(4)
            if what == 0 and at < len(raw):
                raw[at] = rng.choice(b'{}[],:" \\aeglors0\x00\xff')
            elif what == 1:
                raw.insert(at, rng.choice(b'{}[],:" \\aeglors0\x00\xff'))
            elif what == 2 and at < len(raw):
                del raw[at]
            else:
                del raw[at:]
            fuzz.append(bytes(raw))
        for caps in ({}, {'globe': True}, {'globe': True, 'tides': True, 'moon': False}):
            script = [f'cap {name} {int(on)}' for name, on in caps.items()]
            texts = base + fuzz
            for i, text in enumerate(texts):
                (self.mods / f'm{i}').mkdir(exist_ok=True)
                (self.mods / f'm{i}' / 'mod.json').write_bytes(text if isinstance(text, bytes) else text.encode('utf-8'))
                script.append(f'needs m{i}')
            game = [line.split(' ', 2)[1:] for line in self.run_script(*script) if line.startswith('needs ')]
            setup = []
            for i in range(len(texts)):
                unmet, lacks = mods.requires_unmet(self.mods / f'm{i}', caps)
                setup.append([str(unmet), ', '.join(lacks) or '-'])
            self.assertEqual(len(game), len(texts))
            for text, g, s in zip(texts, game, setup):
                self.assertEqual(s, g, (text, caps))

    def run_switching(self, lines):
        """run_script with 'off <id>' / 'on <id>' lines that change romfs-enabled.txt between presents, and
        'update <mod.json>' lines that put a mod's next version in its folder ('reload' follows, as the game's own does)."""
        out = []
        on = {'isle', 'reef'}
        env = dict(os.environ, XCX_MOD_DIR=str(self.mods))
        env.pop('XCX_MOD_STATE', None)
        for _ in range(MAP_TRIES):   # as in run_script; no file has changed yet when it starts again
            proc = subprocess.Popen([str(self.exe), str(self.committed), str(self.working)], stdin=subprocess.PIPE,
                                    stdout=subprocess.PIPE, text=True, env=env)
            try:
                proc.stdin.write('sync\n')
                proc.stdin.flush()
            except OSError:   # it has ended already; its line says why
                pass
            started = proc.stdout.readline().rstrip('\n')
            if started == 'sync' or not started.startswith('fatal cannot map the guest addresses'):
                break
            proc.communicate(timeout=60)
        self.assertEqual(started, 'sync')
        for line in lines:
            if line.startswith(('off ', 'on ', 'update ')):
                proc.stdin.write('sync\n')   # every line before has run: now the list changes
                proc.stdin.flush()
                while (got := proc.stdout.readline().rstrip('\n')) != 'sync':
                    self.assertTrue(got, 'the check program ended early')
                    out.append(got)
                verb, mid = line.split(maxsplit=1)
                if verb == 'update':   # a new mod.json in the mod's folder, the list as it was
                    self.mod(json.loads(mid)['id'], mid)
                    continue
                (on.discard if verb == 'off' else on.add)(mid)
                self.enable(*sorted(on))
                continue
            proc.stdin.write(line + '\n')
        stdout, _ = proc.communicate(timeout=60)
        self.assertEqual(proc.returncode, 0, stdout)
        return out + stdout.splitlines()

    # ---- a mod's update keeps what the player has

    SHOAL = {'flags': [{'name': 'found', 'type': 1, 'id': FLAG + 40}, {'name': 'visits', 'type': 8, 'id': FLAG + 41}],
             'rewards': [{'name': 'cache', 'index': REWARD + 9}]}

    def shoal(self, version='1.0.0', **parts):
        """The mod.json of a mod with two flags and a reward, or of a later version of it."""
        manifest = {'id': 'shoal', 'version': version, **self.SHOAL, **parts}
        self.mod('shoal', manifest)
        self.enable('isle', 'shoal')
        return json.dumps(manifest)

    def shoal_save(self):
        """A save made with version 1.0.0: found 1, visits 200, the reward claimed, a runtime value of 12."""
        self.shoal()
        self.run_script(f'set 1 {FLAG + 40} 1', f'set 8 {FLAG + 41} 200', f'reward {REWARD + 9} 1', 'vset shoal logic/kills 12',
                        *self.save())
        section = self.state()['mods']['shoal']
        self.assertEqual(section, {'flags': {'found': 1, 'visits': 200}, 'rewards': {'cache': 1}, 'values': {'logic/kills': 12},
                                   'version': '1.0.0'})
        return section

    def test_an_update_that_adds_values_keeps_the_old_ones(self):
        self.shoal_save()
        self.shoal('1.1.0', flags=[{'name': 'new', 'type': 1, 'id': FLAG + 39}, *self.SHOAL['flags']],
                   rewards=[*self.SHOAL['rewards'], {'name': 'second', 'index': REWARD + 10}])
        out = self.run_script(*self.load(), 'present 10', f'get 1 {FLAG + 39}', f'get 1 {FLAG + 40}', f'get 8 {FLAG + 41}',
                              'vget shoal logic/kills', 'vget shoal logic/new', 'saved shoal',
                              f'set 1 {FLAG + 39} 1', 'vset shoal logic/new 3', *self.save(time=1100),
                              f'reward {REWARD + 9} 0', f'reward {REWARD + 10} 0')
        self.assertEqual(self.answers(out, 'reward'), [['4'], ['0']])   # the old one claimed, the new one not
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '1'], ['1', '200']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '12'], ['0', '0']])
        self.assertEqual(self.answers(out, 'saved'), [['1', '1.0.0']])
        self.assertEqual(self.state()['mods']['shoal'],
                         {'flags': {'found': 1, 'new': 1, 'visits': 200}, 'rewards': {'cache': 1},
                          'values': {'logic/kills': 12, 'logic/new': 3}, 'version': '1.1.0'})

    def test_new_numbers_in_an_update_keep_what_the_names_hold(self):
        self.shoal_save()
        self.shoal('1.1.0', flags=[{'name': 'visits', 'type': 8, 'id': FLAG + 40}, {'name': 'found', 'type': 1, 'id': FLAG + 41}],
                   rewards=[{'name': 'cache', 'index': REWARD + 12}])
        out = self.run_script(*self.load(), 'present 10', f'get 8 {FLAG + 40}', f'get 1 {FLAG + 41}', *self.save(time=1100),
                              f'reward {REWARD + 12} 0')
        self.assertEqual(self.answers(out, 'get'), [['1', '200'], ['1', '1']])
        self.assertEqual(self.answers(out, 'reward'), [['4']])   # claimed, at its new number too
        self.assertEqual(self.state()['mods']['shoal']['rewards'], {'cache': 1})

    def test_what_an_update_drops_stays_in_the_save_for_the_version_before(self):
        section = self.shoal_save()
        self.shoal('2.0.0', flags=[self.SHOAL['flags'][0]], rewards=[])
        out = self.run_script(*self.load(), 'present 10', f'get 1 {FLAG + 40}', *self.save(time=1100))
        self.assertEqual(self.answers(out, 'get'), [['1', '1']])
        self.run_script(*self.load(time=1100), 'present 10', *self.save(time=1200))         # and through a second save
        self.shoal()                                                                        # back to 1.0.0
        out = self.run_script(*self.load(time=1200), 'present 10', f'get 8 {FLAG + 41}', 'vget shoal logic/kills', 'saved shoal',
                              *self.save(time=1300))
        self.assertEqual(self.answers(out, 'get'), [['1', '200']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '12']])
        self.assertEqual(self.answers(out, 'saved'), [['1', '2.0.0']])
        self.assertEqual(self.state()['mods']['shoal'], section)

    def test_a_value_renamed_by_an_update_starts_new_and_the_old_one_stays(self):
        # a saved value goes by its name: a new name is a new value, and the old one is there for the version before
        self.shoal_save()
        self.shoal('1.1.0', flags=[{'name': 'discovered', 'type': 1, 'id': FLAG + 40}, self.SHOAL['flags'][1]])
        out = self.run_script(*self.load(), 'present 10', f'get 1 {FLAG + 40}', f'set 1 {FLAG + 40} 1', *self.save(time=1100))
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        self.assertEqual(self.state()['mods']['shoal']['flags'], {'discovered': 1, 'found': 1, 'visits': 200})

    def test_a_flag_whose_type_an_update_changes_keeps_its_value(self):
        self.shoal_save()
        self.shoal('1.1.0', flags=[{'name': 'found', 'type': 16, 'id': FLAG + 40}, {'name': 'visits', 'type': 1, 'id': FLAG + 41}])
        out = self.run_script(*self.load(), 'present 10', f'get 16 {FLAG + 40}', f'get 1 {FLAG + 41}', *self.save(time=1100))
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '200']])
        self.assertEqual(self.state()['mods']['shoal']['flags'], {'found': 1, 'visits': 200})

    def test_an_update_while_the_mod_is_off_and_a_save_in_between(self):
        section = self.shoal_save()
        self.enable('isle')
        self.run_script(*self.load(), 'present 10', *self.save(time=1100))
        self.assertEqual(self.state()['mods']['shoal'], section)
        self.shoal('1.1.0', flags=[*self.SHOAL['flags'], {'name': 'new', 'type': 1, 'id': FLAG + 42}])
        out = self.run_script(*self.load(time=1100), 'present 10', f'get 8 {FLAG + 41}', 'vget shoal logic/kills', 'saved shoal')
        self.assertEqual((self.answers(out, 'get'), self.answers(out, 'vget'), self.answers(out, 'saved')),
                         ([['1', '200']], [['1', '12']], [['1', '1.0.0']]))

    def test_every_slot_keeps_its_own_values_through_an_update(self):
        self.shoal()
        for n, slot in enumerate(('gamedata01', 'gamedata02', 'gamedata03'), 1):
            self.run_script(f'set 8 {FLAG + 41} {n}', f'vset shoal logic/kills {10 * n}', *self.save(slot, 1000 * n))
        self.shoal('1.1.0', flags=[*self.SHOAL['flags'], {'name': 'new', 'type': 1, 'id': FLAG + 42}])
        # slot 1 is played and saved with the new version; the others were never loaded since
        self.run_script(*self.load('gamedata01', 1000), 'present 10', f'set 1 {FLAG + 42} 1', *self.save('gamedata01', 5000))
        self.assertEqual(self.state('gamedata01')['mods']['shoal'],
                         {'flags': {'new': 1, 'visits': 1}, 'rewards': {}, 'values': {'logic/kills': 10}, 'version': '1.1.0'})
        for n, slot in ((2, 'gamedata02'), (3, 'gamedata03')):
            self.assertEqual(self.state(slot)['mods']['shoal']['version'], '1.0.0')
            out = self.run_script(*self.load(slot, 1000 * n), 'present 10', f'get 8 {FLAG + 41}', 'vget shoal logic/kills', f'get 1 {FLAG + 42}')
            self.assertEqual((self.answers(out, 'get'), self.answers(out, 'vget')), ([['1', str(n)], ['1', '0']], [['1', str(10 * n)]]))

    def test_a_mod_json_an_update_broke_loses_nothing(self):
        section = self.shoal_save()
        self.mod('shoal', '{"id": "shoal", "version": "1.1.0", "flags": [')   # cut short
        self.run_script(*self.load(), 'present 10', *self.save(time=1100))
        self.shoal()
        out = self.run_script(*self.load(time=1100), 'present 10', f'get 8 {FLAG + 41}', 'vget shoal logic/kills', *self.save(time=1200))
        self.assertEqual((self.answers(out, 'get'), self.answers(out, 'vget')), ([['1', '200']], [['1', '12']]))
        self.assertEqual(self.state()['mods']['shoal'], section)

    def test_a_mod_updated_while_the_game_runs(self):
        # the list of enabled mods stays as it was: the new mod.json is read all the same, and what was set since the
        # last save stays too
        self.shoal_save()
        v2 = json.dumps({'id': 'shoal', 'version': '1.1.0', 'rewards': [],
                         'flags': [self.SHOAL['flags'][0], {'name': 'new', 'type': 1, 'id': FLAG + 42}]})
        out = self.run_switching([*self.load(), 'present 30', f'set 8 {FLAG + 41} 201', f'update {v2}', 'reload', 'present 60',
                                  f'get 1 {FLAG + 40}', f'set 1 {FLAG + 42} 1', 'vget shoal logic/kills', *self.save(time=1100)])
        self.assertEqual((self.answers(out, 'get'), self.answers(out, 'vget')), ([['1', '1']], [['1', '12']]))
        self.assertEqual(self.state()['mods']['shoal'],
                         {'flags': {'cache': 1, 'found': 1, 'new': 1, 'visits': 201}, 'rewards': {}, 'values': {'logic/kills': 12},
                          'version': '1.1.0'})   # (a name no longer declared is written with the flags and read from either)
        self.assertNotIn('_undeclared', self.state()['mods'])

    # ---- leaving a mod's land

    def test_a_save_on_land_of_a_mod_that_is_off_moves_the_party_out(self):
        # outside: sampled while walking; then on the island (region 24) the game saves
        self.run_script(*self.PLAYED, 'region 24', 'leader 900 1 900',
                        'present 60', *self.save())
        s = self.state()
        self.assertEqual((s['player']['region'], s['player']['owner']), (24, 'isle'))
        self.assertEqual(s['player']['last_outside'], [100.0, 5.0, 200.0])
        self.enable('reef')
        out = self.run_script('leader 900 1 900', *self.load(), 'pos')
        self.assertEqual(self.answers(out, 'pos'), [['100.0', '5.0', '200.0']])
        self.enable('isle', 'reef')   # with the mod on, the party stays where it saved
        out = self.run_script('leader 900 1 900', *self.load(), 'pos')
        self.assertEqual(self.answers(out, 'pos'), [['900.0', '1.0', '900.0']])

    HOME = ['-3866.5', '127.6', '5675.5']   # the landmark, when no spot outside mod land is known
    FAR = 'leader 40940 98 -3605'
    # play at one spot of the game's own land, past the 10 s after a load
    PLAYED = ['title', 'present 5', 'world', 'time 1', 'region 2', 'leader 100 5 200', 'present 720']

    def test_the_step_onto_mod_land_is_not_taken_for_outside(self):
        # walking in, the region may change a moment after the position: at 2 fps each present is one sample, and one
        # sees the island's position with the old region
        self.run_script(*self.PLAYED, 'fps 2', 'leader 200 1 200', 'present 1', 'region 24', 'present 3', *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [100.0, 5.0, 200.0])

    def test_a_fast_travel_onto_mod_land_is_not_taken_for_outside(self):
        # the region follows seconds after the position: none of those samples is a spot to go back to
        self.run_script(*self.PLAYED, 'leader 900 1 900', 'present 300',
                        'region 24', 'present 120', *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [100.0, 5.0, 200.0])

    def test_samples_count_again_after_a_jump_settles(self):
        self.run_script(*self.PLAYED, 'leader 900 1 900', 'present 720',
                        'region 24', 'present 60', *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [900.0, 1.0, 900.0])

    def test_far_land_is_never_a_spot_to_go_back_to(self):
        # land with no region of a mod: sampled and saved there, long after the jump
        self.run_script(*self.PLAYED, self.FAR, 'present 1200', *self.save())
        s = self.state()['player']
        self.assertEqual((s['owner'], s['last_outside']), ('', [100.0, 5.0, 200.0]))

    def far_load(self, *places):
        # the places come into the game data with the save's time
        return ['title', 'present 5', 'read gamedata01', 'present 10', 'time 1000', *(places or [self.FAR]), 'present 5',
                'world', 'present 5']

    def test_a_save_on_far_land_that_is_gone_moves_the_party(self):
        self.run_script(*self.PLAYED, self.FAR, 'present 1200', *self.save())
        for on in (('isle', 'reef'), ()):   # its ground gone with the mods on, and with every mod off
            self.enable(*on)
            out = self.run_script('land 0', *self.far_load(), 'pos')
            self.assertEqual(self.answers(out, 'pos'), [['100.0', '5.0', '200.0']], on)
            self.assertEqual(sum('the map has no land now' in line for line in out), 1)
            out = self.run_script('land 1', *self.far_load(), 'pos', 'asked')   # the map has it: left alone
            self.assertEqual(self.answers(out, 'pos'), [['40940.0', '98.0', '-3605.0']], on)
            self.assertEqual(self.answers(out, 'asked'), [['4']])   # once for each of the four on foot

    def test_far_ground_still_there_keeps_the_party_with_its_region_s_mod_off(self):
        self.run_script(*self.PLAYED, self.FAR, 'region 24', 'present 120', *self.save())
        self.assertEqual(self.state()['player']['owner'], 'isle')
        self.enable('reef')
        for land, want in ((1, ['40940.0', '98.0', '-3605.0']), (0, ['100.0', '5.0', '200.0'])):
            out = self.run_script('land %d' % land, *self.far_load(), 'pos')
            self.assertEqual(self.answers(out, 'pos'), [want])

    def test_far_save_without_a_state_file_goes_to_the_landmark(self):
        # no file, and a spot of this session's that belongs to another save: neither is used
        out = self.run_script('title', 'present 5', 'world', 'time 5', 'region 2', 'leader 100 5 200',
                              'present 720', self.FAR, 'land 0', 'title', 'present 5', 'read gamedata01', 'time 1000', 'present 5', 'pos')
        self.assertEqual([['%.1f' % float(v) for v in p] for p in self.answers(out, 'pos')], [self.HOME])

    def test_a_menu_load_moves_the_party_before_the_load_starts(self):
        self.run_script(*self.PLAYED, self.FAR, 'present 60', *self.save())
        out = self.run_script('title', 'present 5', 'world', 'leader 50 5 50', 'time 7', 'present 60', 'land 0',
                              'read gamedata01', 'time 1000', self.FAR, 'menuload', 'pos', 'present 5', 'pos')
        self.assertEqual(self.answers(out, 'pos')[-1], ['100.0', '5.0', '200.0'])
        self.assertNotEqual(self.answers(out, 'pos')[0], ['40940.0', '98.0', '-3605.0'])

    def test_the_old_world_s_leader_is_not_taken_for_the_loaded_save_s(self):
        # Data > Load: the state is applied while the Load screen is up, then seconds pass in the old world
        self.run_script(*self.PLAYED, self.FAR,
                        'present 60', *self.save())
        out = self.run_script('title', 'present 5', 'world', 'leader 50 5 50', 'time 7', 'present 720', 'land 0',
                              'read gamedata01', 'time 1000', 'present 300', self.FAR, 'walk 50 5 50', 'menuload',
                              'present 300', 'pos')
        self.assertEqual(self.answers(out, 'pos'), [['100.0', '5.0', '200.0']])

    def test_the_map_is_not_asked_before_the_game_asks_for_it(self):
        # it is put together once per run, with the mods on at that time: this must not make it earlier
        out = self.run_script('time 5', self.FAR, 'mapasked 0', 'land 0', 'title', 'present 300', 'pos', 'asked',
                              'mapasked 1', 'present 5', 'pos')
        self.assertEqual(self.answers(out, 'pos')[0], ['40940.0', '98.0', '-3605.0'])
        self.assertEqual(['%.1f' % float(v) for v in self.answers(out, 'pos')[1]], self.HOME)
        self.assertEqual(self.answers(out, 'asked'), [['0']])

    def test_the_first_load_of_a_run_settles_too(self):
        # the region comes seconds after the position there as well; with no spot known there is none
        self.run_script('title', 'present 5', 'world', 'time 1', 'region 2', 'leader 900 1 900', 'present 300',
                        'region 24', 'present 120', *self.save())
        self.assertNotIn('last_outside', self.state()['player'])

    def test_a_slow_load_does_not_keep_the_old_world_s_spot(self):
        # the world's first files come long before the leader is there: the old one stands still in memory meanwhile
        self.run_script(*self.PLAYED, *self.save())
        self.run_script('title', 'present 5', 'world', 'time 5', 'region 2', 'leader 3000 5 3000', 'present 720', 'title',
                        'present 5', 'read gamedata01', 'time 1000', 'present 5', 'world', 'present 1500',
                        'leader 900 1 900', 'region 24', 'present 120', *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [100.0, 5.0, 200.0])

    def test_a_fast_travel_home_has_a_spot_without_a_step(self):
        # the position moves before the world's files load, and the player then stands still past the 10 s
        self.run_script(*self.PLAYED, 'leader 3000 5 3000', 'title', 'world', 'present 720', self.FAR, 'present 60',
                        *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [3000.0, 5.0, 3000.0])

    def test_the_place_a_skell_was_boarded_is_not_taken_with_another_region(self):
        # got in on the island, flew home and saved at once: the place on foot is the island, the region is home's
        self.run_script(*self.PLAYED, 'region 24', 'leader 900 1 900', 'present 120', 'walk 100 5 200', 'region 2',
                        'present 720', 'walk 110 5 200', 'present 60', *self.save())
        self.assertNotEqual(self.state()['player']['last_outside'], [900.0, 1.0, 900.0])

    def test_an_interior_world_has_no_spot_to_go_back_to(self):
        self.run_script(*self.PLAYED, 'interior 4', 'leader 10 0 -49', 'present 1200', *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [100.0, 5.0, 200.0])

    def test_a_save_in_a_skell_flown_out_is_the_map_s_to_judge(self):
        # the place on foot is at home, the region is the far mod's, which is off: with the ground there nothing moves
        self.run_script(*self.PLAYED, 'region 24', 'skell 0 40942 98 -3598', 'present 120', *self.save())
        self.assertEqual(self.state()['player']['owner'], 'isle')
        self.enable('reef')
        for land, want in ((1, '40942,98,-3598'), (0, '120,5,220')):
            out = self.run_script('land %d' % land, *self.far_load('leader 120 5 220', 'skell 0 40942 98 -3598'), 'pos',
                                  'skells')
            self.assertEqual(self.answers(out, 'pos'), [['120.0', '5.0', '220.0']])
            self.assertEqual(self.answers(out, 'skells')[0][0], want)

    def test_the_save_s_bytes_put_back_are_moved_again(self):
        out = self.run_script('time 5', self.FAR, 'land 0', 'title', 'present 5', self.FAR, 'present 1', 'pos')
        self.assertEqual([['%.1f' % float(v) for v in p] for p in self.answers(out, 'pos')], [self.HOME])

    def test_no_notice_for_another_save_beside_the_spot(self):
        # the newest save was moved at the title; the slot picked there stands where that one would have
        out = self.run_script('time 5', self.FAR, 'land 0', 'title', 'present 5', 'leader -3860 127 5670', 'time 7',
                              'present 5', 'world', 'present 120', 'moved')
        self.assertEqual(self.answers(out, 'moved'), [['0']])

    def test_mod_state_off_never_moves_the_party(self):
        out = self.run_script('time 5', self.FAR, 'land 0', 'title', 'present 60', 'world', 'present 60', self.FAR,
                              'menuload', 'present 60', 'pos', 'asked', env={'XCX_MOD_STATE': '0'})
        self.assertEqual((self.answers(out, 'pos'), self.answers(out, 'asked')),
                         ([['40940.0', '98.0', '-3605.0']], [['0']]))

    def test_saves_on_the_game_s_land_never_ask_the_map(self):
        for on in (('isle', 'reef'), ()):
            self.enable(*on)
            self.run_script('title', 'present 5', 'world', 'time 1', 'region 2', 'leader 9900 5 -9900', 'present 120',
                            *self.save())
            out = self.run_script('leader 9900 5 -9900', 'land 0', *self.load(), 'present 120', 'pos', 'asked', 'moved')
            self.assertEqual(self.answers(out, 'pos'), [['9900.0', '5.0', '-9900.0']])
            self.assertEqual((self.answers(out, 'asked'), self.answers(out, 'moved')), ([['0']], [['0']]))

    def test_the_skells_go_with_the_party(self):
        out = self.run_script(self.FAR, 'skell 0 40942 98 -3598', 'skell 1 40950 98 -3590', 'land 0', 'title',
                              'present 5', 'pos', 'skells')
        self.assertEqual(self.answers(out, 'skells'), [['-3866,128,5676', '-3866,128,5676', '0,0,0', '0,0,0']])
        # one whose place is fine stays: the player may be in it, and the place on foot where they got in
        out = self.run_script(self.FAR, 'skell 0 500 98 600', 'land 0', 'title', 'present 5', 'skells')
        self.assertEqual(self.answers(out, 'skells'), [['500,98,600', '0,0,0', '0,0,0', '0,0,0']])

    def test_a_skell_flown_to_lost_land_comes_to_where_the_player_got_in(self):
        for land, want in ((0, '100,5,200'), (1, '40942,98,-3598')):
            out = self.run_script('leader 100 5 200', 'skell 0 40942 98 -3598', 'skell 1 120 5 220', 'land %d' % land,
                                  'title', 'present 5', 'pos', 'skells')
            self.assertEqual(self.answers(out, 'pos'), [['100.0', '5.0', '200.0']])
            self.assertEqual(self.answers(out, 'skells'), [[want, '120,5,220', '0,0,0', '0,0,0']])

    def test_the_skells_leave_a_mod_s_island_on_the_game_s_map_too(self):
        self.run_script(*self.PLAYED, 'region 24', 'leader 900 1 900',
                        'present 120', *self.save())
        self.enable('reef')
        out = self.run_script('leader 900 1 900', 'skell 0 905 1 905', *self.load(), 'pos', 'skells')
        self.assertEqual(self.answers(out, 'pos'), [['100.0', '5.0', '200.0']])
        self.assertEqual(self.answers(out, 'skells')[0][0], '100,5,200')

    def test_the_notice_gives_up_when_the_party_stands_elsewhere(self):
        out = self.run_script(self.FAR, 'skell 0 500 98 600', 'land 0', 'title', 'present 5', 'world',
                              'walk 500 98 600', 'present 4200', 'walk -3866.49 127.62 5675.54', 'present 60', 'moved')
        self.assertEqual(self.answers(out, 'moved'), [['0']])

    def test_between_the_measured_edges_nothing_moves(self):
        # 10.4 km loads and 10.6 km does not: a save between them is left alone, and is no spot to go back to
        for x, asked in ((10500, '0'), (-10500, '0'), (10700, '4')):
            out = self.run_script('time 1', 'region 2', 'leader %d 5 0' % x, 'land 1', 'title', 'present 5', 'asked',
                                  'pos')
            self.assertEqual(self.answers(out, 'asked'), [[asked]], x)
            self.assertEqual(self.answers(out, 'pos'), [['%.1f' % x, '5.0', '0.0']])
        self.run_script('title', 'present 5', 'world', 'time 1', 'region 2', 'leader 100 5 200', 'present 720',
                        'leader 10500 5 0', 'present 1200', *self.save())
        self.assertEqual(self.state()['player']['last_outside'], [100.0, 5.0, 200.0])

    def test_the_far_spot_is_only_judged_while_a_load_is_under_way(self):
        out = self.run_script('title', 'present 5', 'world', 'land 0', self.FAR, 'present 120', 'pos', 'asked')
        self.assertEqual((self.answers(out, 'pos'), self.answers(out, 'asked')),
                         ([['40940.0', '98.0', '-3605.0']], [['0']]))

    def test_the_notice_comes_once_the_party_stands_there(self):
        out = self.run_script('time 5', self.FAR, 'land 0', 'title', 'present 5', 'moved', 'world', 'present 60',
                              'moved', 'walk -3866.49 127.62 5675.54', 'present 60', 'moved', 'moved')
        self.assertEqual(self.answers(out, 'moved'), [['0'], ['0'], ['1'], ['0']])

    def test_no_notice_when_another_slot_is_picked_after_the_newest_was_moved(self):
        out = self.run_script('time 5', self.FAR, 'land 0', 'title', 'present 5', 'leader 100 5 200', 'time 7',
                              'present 5', 'world', 'present 60', 'walk -3866.49 127.62 5675.54', 'present 60', 'moved')
        self.assertEqual(self.answers(out, 'moved'), [['0']])

    def test_a_load_that_reads_its_slot_twice_applies_it_once(self):
        self.enable('isle')
        self.run_script('time 1', 'region 2', 'leader 100 5 200', 'present 90', 'region 24', 'leader 900 1 900',
                        'present 90', *self.save())
        self.enable('reef')
        out = self.run_script('leader 900 1 900', *self.load())
        self.assertEqual(sum('loaded: its mod state read' in line for line in out), 1)
        self.assertEqual(sum('the party goes to' in line for line in out), 1)

    # ---- FrontierNav sites of mods: their saved state follows their names
    # Both mods want site 110 and no records file is kept, so each session hands the numbers out in priority order.

    def site_mods(self, *on):
        for i in ('shoal', 'cove', 'atoll'):
            self.mod(i, {'id': i, 'sites': [{'name': f'fn/{i}', 'id': 110}]})
        self.enable(*on)

    def sites(self, out):
        return [line[6:] for line in out if line.split(' ')[0] == 'sites']

    def recorded(self):
        return self.state()['sites']['mods']

    def test_a_sites_saved_state_follows_its_name(self):
        self.site_mods('shoal', 'cove', 'atoll')
        self.run_script('newgame', 'site 110 1 0 0', 'site 111 26 2 3', *self.save())
        self.assertEqual(self.recorded(), {'shoal': {'fn/shoal': [110, 1, 0, 0]}, 'cove': {'fn/cove': [111, 26, 2, 3]},
                                           'atoll': {'fn/atoll': [112, 254, 0, 0]}})
        self.enable('atoll', 'shoal', 'cove')   # every site at another's old number
        out = self.run_script('newgame', 'site 110 1 0 0', 'site 111 26 2 3', *self.load(), 'sites',
                              *self.save(time=1001))
        self.assertEqual(self.sites(out), ['111:1.0.0 112:26.2.3'])
        self.assertIn('FrontierNav site shoal/fn/shoal was number 110 in this save and is 111 now', '\n'.join(out))
        self.assertEqual(self.recorded(), {'shoal': {'fn/shoal': [111, 1, 0, 0]}, 'cove': {'fn/cove': [112, 26, 2, 3]},
                                           'atoll': {'fn/atoll': [110, 254, 0, 0]}})

    def test_a_site_of_a_mod_that_is_off_keeps_its_state_for_later(self):
        self.site_mods('shoal')
        self.run_script('newgame', 'site 110 26 0 0', *self.save())
        self.enable('cove')   # a site new to the save, at the number of shoal's
        out = self.run_script('newgame', 'site 110 26 0 0', *self.load(), 'sites', *self.save(time=1001))
        self.assertEqual(self.sites(out), [''])
        self.assertEqual(self.recorded(), {'shoal': {'fn/shoal': [110, 26, 0, 0]},
                                           'cove': {'fn/cove': [110, 254, 0, 0]}})
        self.assertIn('1 FrontierNav site number(s) go back to not found', '\n'.join(out))
        self.enable()   # no mod at all: the records stay
        self.run_script('newgame', *self.load(time=1001), *self.save(time=1002))
        self.enable('cove', 'shoal')
        out = self.run_script('newgame', *self.load(time=1002), 'sites')
        self.assertEqual(self.sites(out), ['111:26.0.0'])

    def test_a_save_without_site_records_keeps_its_sites(self):
        self.run_script(f'set 1 {FLAG} 1', *self.save())
        self.assertNotIn('sites', self.state())
        self.site_mods('isle', 'shoal')
        out = self.run_script('newgame', 'site 110 1 0 0', 'site 120 2 0 0', *self.load(), 'sites')
        self.assertEqual(self.sites(out), ['110:1.0.0 120:2.0.0'])

    def test_mods_switched_while_the_game_runs_leave_the_sites_of_the_start(self):
        # the game read its site table at the start: shoal's site stays in play, cove's comes with the next start
        self.site_mods('isle', 'reef', 'cove')
        self.run_script('newgame', 'site 110 5 0 0', *self.save())
        self.enable('isle', 'reef', 'shoal')
        self.run_switching(['newgame', 'site 110 5 0 0', *self.load(), 'site 110 1 0 0', 'present 40', 'on cove',
                            'present 40', 'site 110 3 0 0', *self.save(time=1001)])   # (run_switching drops shoal)
        self.assertEqual(self.recorded(), {'shoal': {'fn/shoal': [110, 3, 0, 0]}, 'cove': {'fn/cove': [110, 5, 0, 0]}})

    def test_the_same_save_loaded_again_at_the_title_is_moved_again(self):
        self.site_mods('shoal')
        raw = ['newgame', 'site 5 1 0 0', 'site 110 1 0 0']
        self.run_script(*raw, *self.save())
        self.enable('cove', 'shoal')
        boot = [*raw, 'title', 'read gamedata01', 'time 1000', 'present 5']   # the newest save, loaded by itself
        out = self.run_script(*boot, 'sites', 'read gamedata01', *raw, 'present 5', 'sites', 'world', 'present 5',
                              *raw, 'present 5', 'sites')
        self.assertEqual(self.sites(out), ['111:1.0.0', '111:1.0.0', '110:1.0.0'])   # (in the world: hands off)
        # after Return to Title the game data still holds the save as it was played, until the game loads it again
        for played in ([], ['site 111 5 0 0']):
            out = self.run_script(*boot, 'world', 'present 5', *played, 'title', 'read gamedata01', 'present 5', *raw,
                                  'present 5', 'sites')
            self.assertEqual(self.sites(out), ['111:1.0.0'])
        out = self.run_script(*boot, 'newgame', 'present 5', 'sites')   # a New Game instead
        self.assertEqual(self.sites(out), [''])
        # a site found in play that the save doesn't have: undone by the load, said and done once each time
        self.enable('shoal')
        raw = ['newgame', 'site 5 1 0 0']
        self.run_script(*raw, *self.save())
        self.enable('cove', 'shoal')
        out = self.run_script(*raw, *self.load(), 'site 111 0 0 0', 'title', 'read gamedata01', 'present 5', *raw,
                              'present 60', 'sites')
        self.assertEqual(self.sites(out), [''])
        self.assertLessEqual(sum('was number 110' in x for x in out), 3)
        self.assertNotIn('go back to not found', '\n'.join(out))

    def test_sites_after_a_return_to_the_title_that_reads_the_slots_only_before_its_first_file(self):
        # the save's own bytes come back with the return: moved at the title, before the world loads, and not in the world
        self.site_mods('shoal')
        raw = ['newgame', 'site 5 1 0 0', 'site 110 1 0 0']
        self.run_script(*raw, *self.save())
        self.enable('cove', 'shoal')
        boot = [*raw, 'title', 'read gamedata01', 'time 1000', 'present 5', 'world', 'present 5']
        for travel in (['time 1500', 'present 600'], []):
            for played in ([], ['site 111 5 0 0']):
                out = self.run_script(*boot, *played, *travel, 'read gamedata02', 'read gamedata01', *raw, 'time 1000',
                                      'present 5', 'title', 'present 5', 'sites', *raw, 'present 5', 'sites', 'world',
                                      'present 600', 'sites', *raw, 'present 5', 'sites')
                self.assertEqual(self.sites(out), ['111:1.0.0', '111:1.0.0', '111:1.0.0', '110:1.0.0'], (travel, played))

    def test_sites_of_a_menu_load_are_moved_again_until_its_world_loads(self):
        # the save's own bytes back after the Load's file applied, whether the time came before or after the request ended
        self.site_mods('shoal')
        raw = ['newgame', 'site 5 1 0 0', 'site 110 1 0 0']
        self.run_script(*raw, *self.save('gamedata02', 2000))
        self.enable('cove', 'shoal')
        for time_first in (True, False):
            load = self.menu_load('gamedata02', 2000, time_first)[:-2]   # (up to the world's files)
            out = self.run_script('newgame', *self.start(), 'world', 'present 600', *raw, *load, 'sites', *raw,
                                  'present 5', 'sites', 'world', 'present 10', *raw, 'present 5', 'sites')
            self.assertEqual(self.sites(out), ['111:1.0.0', '111:1.0.0', '110:1.0.0'], time_first)

    def edit_state(self, old, new):
        p = self.working / 'mods' / 'state-gamedata01.json'   # where the game reads its save
        text = p.read_bytes().decode()
        self.assertIn(old, text)
        text = text.replace(old, new)
        body = text[:text.index('  "checksum"')]
        h = 0xcbf29ce484222325
        for b in body.encode():
            h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
        p.write_bytes((body + f'  "checksum": "{h:016x}"\n}}\n').encode())

    def test_site_records_that_do_not_hold_are_not_used(self):
        for old, new in (('[110, 1, 0, 0]', '[110, 300, 0, 0]'), ('[110, 1, 0, 0]', '[110, 1, 0]'),
                         ('    "save_time": 1000', '    "save_time": 999')):   # (another save's, copied along)
            self.site_mods('shoal')
            self.run_script('newgame', 'site 110 1 0 0', *self.save())
            self.edit_state(old, new)
            self.enable('cove', 'shoal')
            out = self.run_script('newgame', 'site 110 1 0 0', *self.load(), 'sites')
            self.assertEqual(self.sites(out), ['110:1.0.0'], new)   # as the save has it
        self.site_mods('shoal')
        self.run_script('newgame', 'site 110 1 0 0', *self.save())
        self.edit_state('[110, 1, 0, 0]', '[4000000000, 1, 0, 0]')   # no such number: the site still has its state
        out = self.run_script('newgame', *self.load(), 'sites')
        self.assertEqual(self.sites(out), ['110:1.0.0'])

    # ---- mod.json

    def test_manifest_problems_are_reported_and_left_out(self):
        self.mod('bad', '{"id": "bad", "flags": [ {"name": "x", "type": 1, "id": 49153 ')
        self.mod('dup', {'id': 'dup', 'flags': [{'name': 'mine', 'type': 1, 'id': FLAG},
                                                {'name': 'low', 'type': 1, 'id': 100}]})
        self.mod('long', {'id': 'long', 'flags': [{'name': 'n' * 200, 'type': 1, 'id': FLAG + 50}]})
        self.mod('twin', {'id': 'isle'})
        self.enable('isle', 'reef', 'bad', 'dup', 'long', 'twin')
        out = self.run_script(f'set 1 {FLAG} 3', *self.save())
        logs = '\n'.join(out)
        self.assertIn('bad/mod.json: not readable as JSON', logs)
        # a number another mod has (isle declared it first) or outside the mods' range: the hand-out gives another
        self.assertIn(f'dup: flag "mine" moves from {FLAG} to', logs)
        self.assertIn('flag "low" (100) left out', logs)
        self.assertIn('long/mod.json: a name or id is longer', logs)
        self.assertIn("id isle is another enabled mod's", logs)
        self.assertEqual(self.state()['mods']['isle']['flags'], {'seen': 3})

    # ---- the discovery flag of a region whose row names none: 0xFE00 + its id (runtime/regions.c region_flag)

    def test_an_answer_on_a_flag_named_like_a_discovery_flag_is_the_regions_too(self):
        found = 0xFE00
        self.mod('isle', {'id': 'isle', 'regions': [{'name': 'isle', 'id': 24}],
                          'flags': [{'name': 'discovered/isle', 'type': 1, 'answer': 'always'}]})
        self.enable('isle')
        out, _ = self.handed(f'get 1 {found + 24}', f'set 1 {found + 24} 0', f'get 1 {found + 24}', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '1']])
        self.assertEqual(self.state()['mods']['isle']['flags'], {})

    def test_a_regions_own_discovery_flag_follows_its_name(self):
        found = 0xFE00
        for m in ('isle', 'reef', 'cove'):   # each wants 24
            self.mod(m, {'id': m, 'regions': [{'name': m, 'id': 24}]})
        self.enable('isle')
        out, rec = self.handed(f'set 1 {found + 24} 1', f'get 1 {found + 24}', *self.save())
        self.assertEqual(rec, ['region - 24 isle isle'])
        self.assertEqual(self.answers(out, 'get'), [['1', '1']])
        mods = self.state()['mods']
        self.assertEqual(mods['isle']['flags'], {'discovered/isle': 1})
        self.assertNotIn('_undeclared', mods)
        # isle is off: reef takes its own number 24, and starts out not found
        self.enable('reef')
        out, _ = self.handed(*self.load(), f'get 1 {found + 24}', *self.save(time=2000))
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        # isle is back, at another number, and still found; the other two are not
        self.enable('reef', 'isle', 'cove')
        out, rec = self.handed(*self.load(time=2000), *(f'get 1 {found + n}' for n in (24, 25, 26)))
        at = {r.split()[3]: int(r.split()[2]) for r in rec if r.startswith('region ')}
        self.assertEqual(sorted(at.values()), [24, 25, 26])
        self.assertNotEqual(at['isle'], 24)
        self.assertEqual([a[1] for a in self.answers(out, 'get')], ['1' if at['isle'] == n else '0' for n in (24, 25, 26)])

    def test_a_reward_named_like_a_discovery_flag_is_not_kept_by_that_name(self):
        # entering the region would set the reward's value: claimed before the player gets it
        self.mod('isle', {'id': 'isle', 'regions': [{'name': 'isle', 'id': 24}],
                          'rewards': [{'name': 'discovered/isle', 'index': REWARD}]})
        out = self.run_script(f'set 1 {0xFE18} 1', f'reward {REWARD} 0')
        self.assertIn('isle\'s reward "discovered/isle" is not kept by its name', '\n'.join(out))
        self.assertEqual(self.answers(out, 'reward'), [['0']])

    def test_a_region_name_too_long_for_its_discovery_flag(self):
        self.mod('isle', {'id': 'isle', 'regions': [{'name': 'i' * 90, 'id': 24}]})
        out = self.run_script(f'set 1 {0xFE18} 1', f'get 1 {0xFE18}', *self.save())
        self.assertIn('its name is too long for its discovery flag', '\n'.join(out))
        self.assertEqual(self.answers(out, 'get'), [['1', '1']])
        self.assertEqual(self.state()['mods']['_undeclared']['flags'], {f'flag/1/{0xFE18}': 1})

    # ---- the numbers handed out (runtime/mod_ids.c, docs/mod-ids.md)

    def handed(self, *lines):
        """One session with a profile folder (the records file): its output and the records file's lines."""
        prof = Path(self.tmp.name) / 'profile'
        prof.mkdir(exist_ok=True)
        out = self.run_script(*lines, env={'XCX_PROFILE_DIR': str(prof)})
        rec = prof / 'mod-ids.txt'
        return out, [x for x in rec.read_text().splitlines() if not x.startswith('#')] if rec.exists() else []

    def test_a_lower_mod_with_the_same_numbers_moves_and_keeps_its_new_ones(self):
        self.mod('copy', {'id': 'copy', 'regions': [24], 'flags': [{'name': 'seen', 'type': 1, 'id': FLAG}],
                          'rewards': [{'name': 'cache', 'index': REWARD}]})
        self.enable('isle', 'copy')
        out, rec = self.handed(f'set 1 {FLAG} 3', f'set 1 {0xC000} 4', *self.save())
        logs = '\n'.join(out)
        self.assertIn(f'mod ids: copy: flag "seen" moves from {FLAG} to {0xC000}', logs)   # the first free one
        self.assertIn('mod ids: copy: region "#24" moves from 24 to 25', logs)
        self.assertIn(f'flag - {0xC000} copy seen', rec)
        self.assertEqual(self.state()['mods']['isle']['flags'], {'seen': 3})
        self.assertEqual(self.state()['mods']['copy']['flags'], {'seen': 4})
        # the next start, the other way round in priority: the numbers stay where they are
        self.enable('copy', 'isle')
        out, rec2 = self.handed(f'set 1 {0xC000} 5', *self.save(time=1001))
        self.assertNotIn('moves from', '\n'.join(out))
        self.assertEqual(sorted(rec2), sorted(rec))
        self.assertEqual(self.state()['mods']['copy']['flags'], {'seen': 5})

    def test_a_mod_that_is_off_keeps_its_numbers(self):
        self.mod('copy', {'id': 'copy', 'flags': [{'name': 'seen', 'type': 1, 'id': FLAG}]})
        self.enable('isle')
        self.handed(f'get 1 {FLAG}')
        self.enable('copy')   # isle off: its FLAG stays its own
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertIn(f'mod ids: copy: flag "seen" moves from {FLAG} to', '\n'.join(out))
        self.assertIn(f'flag - {FLAG} isle seen', rec)

    def test_names_without_numbers_get_the_first_free_ones(self):
        self.mod('named', {'id': 'named', 'regions': [{'name': 'cove', 'id': 24}], 'flags': [{'name': 'a', 'type': 1}],
                           'rewards': [{'name': 'r'}]})
        self.enable('isle', 'named')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertIn('region - 25 named cove', rec)          # isle has 24
        self.assertIn(f'flag - {0xC000} named a', rec)        # isle's flags are FLAG and FLAG + 1 (0xC001, 0xC002)
        self.assertIn(f'reward - {0x8000} named r', rec)

    def test_names_without_ids_get_numbers_and_rows_wait_for_where_their_table_ends(self):
        # a region and a site get the first free numbers at once; a row waits until a merge says where its table ends
        # (the game's rows and other mods' added rows), then the mods' rows follow it in priority order
        cond = '7A058ADA'   # FLD_NameCondition
        self.mod('named', {'id': 'named', 'regions': [{'name': 'cove'}], 'sites': [{'name': 'fn/cove'}],
                           'rows': [{'table': 'FLD_NameCondition', 'name': 'cond'}]})
        self.mod('other', {'id': 'other', 'rows': [{'table': 'FLD_NameCondition', 'name': 'cond'}]})
        self.enable('isle', 'named', 'other')
        out, rec = self.handed('waiting named', f'declares named {cond}', f'declares isle {cond}', f'rowend {cond} 22',
                               'waiting named', 'waiting other')
        self.assertEqual([x for x in out if x.startswith(('waiting', 'declares'))],
                         [f'waiting named {cond}', 'declares named 1', 'declares isle 0', 'waiting named',
                          'waiting other'])
        self.assertIn('region - 25 named cove', rec)          # isle has 24
        self.assertIn('site - 110 named fn/cove', rec)
        self.assertIn(f'row {cond} 22 named cond', rec)
        self.assertIn(f'row {cond} 23 other cond', rec)
        self.assertNotIn('moves from', '\n'.join(out))
        # the next start: recorded, so nothing waits, and a larger end found later moves nothing
        self.mod('late', {'id': 'late', 'rows': [{'table': 'FLD_NameCondition', 'name': 'cond'}]})
        self.enable('isle', 'named', 'other', 'late')
        out, rec2 = self.handed('waiting named', 'waiting late', f'rowend {cond} 22')
        self.assertEqual([x for x in out if x.startswith('waiting')], ['waiting named', f'waiting late {cond}'])
        self.assertEqual(sorted(x for x in rec2 if 'late' not in x), sorted(rec))
        self.assertIn(f'row {cond} 24 late cond', rec2)        # past the two taken
        out, rec3 = self.handed(f'rowend {cond} 40')
        self.assertEqual(sorted(rec3), sorted(rec2))

    def test_a_row_whose_table_end_is_not_known_gets_no_number_with_a_line(self):
        # no file said where the table ends (MOD_IDS_END_UNKNOWN): the row stops waiting and gets none, said once;
        # an end found later still numbers it, and an unknown end never replaces a known one
        cond = '7A058ADA'
        self.mod('named', {'id': 'named', 'rows': [{'table': 'FLD_NameCondition', 'name': 'cond'}]})
        self.enable('named')
        out, rec = self.handed(f'rowend {cond} 4294967295', 'waiting named')
        text = '\n'.join(out)
        self.assertIn(f'mod ids: named: row "cond" gets no number (where table {cond} ends is not known', text)
        self.assertIn('waiting named', out)
        self.assertFalse([x for x in rec if x.startswith('row ')], rec)
        out, rec = self.handed(f'rowend {cond} 4294967295', f'rowend {cond} 22', f'rowend {cond} 4294967295')
        self.assertIn(f'row {cond} 22 named cond', rec)

    def test_region_ids_the_zone_table_keys_story_zones_by_are_not_handed_out(self):
        # 80, 90 and 100 key story versions of the game's zones in gimmick/world_info.bin: a region that names one
        # moves, and a record of one is dropped
        prof = Path(self.tmp.name) / 'profile'
        prof.mkdir(exist_ok=True)
        (prof / 'mod-ids.txt').write_text('region - 90 story old\n')
        self.mod('story', {'id': 'story', 'regions': [{'name': 'old', 'id': 90}, {'name': 'new', 'id': 80},
                                                      {'name': 'far', 'id': 100}, {'name': 'next', 'id': 81}]})
        self.enable('story')
        out, rec = self.handed(f'get 1 {FLAG}')
        got = {line.split()[4]: int(line.split()[2]) for line in rec if line.startswith('region ')}
        self.assertEqual(got['next'], 81)                                    # its own number, free
        for name in ('old', 'new', 'far'):
            self.assertNotIn(got[name], (80, 90, 100), (name, rec))
            self.assertIn(f'mod ids: story: region "{name}" moves from', '\n'.join(out))
        self.assertIn('mod ids: story\'s region "old" gives up 90', '\n'.join(out))
        self.assertNotIn('region - 90 story old', rec)                   # the old record is gone, not just outranked
        out, rec2 = self.handed(f'get 1 {FLAG}')                         # the next start keeps the new numbers
        self.assertNotIn('moves from', '\n'.join(out))
        self.assertEqual(sorted(rec2), sorted(rec))

    def test_region_sets_by_name(self):
        # two mods with a set of one name get a number each, two regions of a mod that name one set share its number,
        # and a game region a mod takes over may have one too
        self.mod('north', {'id': 'north', 'regions': [{'name': 'isle', 'set': 'ashen'}, {'name': 'water', 'set': 'ashen'},
                                                      {'name': 'bare'}, {'name': 'taken', 'id': 20, 'set': 'old'}]})
        self.mod('south', {'id': 'south', 'regions': [{'name': 'isle', 'set': 'ashen'}]})
        self.enable('north', 'south')
        out, rec = self.handed('sets')
        self.assertEqual([x for x in out if x.startswith('set ')],
                         ['set north/isle ashen 20000 north/ashen', 'set north/water ashen 20000 north/ashen',
                          'set north/bare - 0 -/-', 'set north/taken old 20001 north/old',
                          'set south/isle ashen 20002 south/ashen'])
        self.assertEqual(sorted(x for x in rec if x.startswith('set ')),
                         ['set - 20000 north ashen', 'set - 20001 north old', 'set - 20002 south ashen'])
        self.enable('south')                       # alone it keeps its number
        out, _ = self.handed('sets')
        self.assertIn('set south/isle ashen 20002 south/ashen', out)

    def test_a_set_never_gets_a_number_a_mods_files_use(self):
        # a mod whose files are in gimmick/20000/ (a set it numbered itself): no name gets 20000, and one recorded
        # with it, from before that mod was on, gets another
        self.mod('north', {'id': 'north', 'regions': [{'name': 'isle', 'set': 'ashen'}]})
        self.enable('north')
        out, rec = self.handed('sets')
        self.assertIn('set - 20000 north ashen', rec)
        out, rec = self.handed('setfolder 20000', 'setfolder 20001', 'sets')
        self.assertIn('mod ids: north\'s set "ashen" gives up 20000', '\n'.join(out))
        self.assertIn('set north/isle ashen 20002 north/ashen', out)
        self.assertEqual([x for x in rec if x.startswith('set ')], ['set - 20002 north ashen'])

    def test_a_set_keeps_its_number_and_owner_while_the_game_runs(self):
        # mods turned on and off after the game read its tables: the sets it started with stay, whoever gets their
        # numbers in the new hand-out, and a set that came later is the next start's
        self.mod('north', {'id': 'north', 'regions': [{'name': 'isle', 'set': 'ashen'}, {'name': 'bare'}]})
        self.mod('south', {'id': 'south', 'regions': [{'name': 'cove', 'set': 'ashen'}]})
        self.enable('north')
        out, rec = self.handed('start', 'setfolder 20000', 'enable south north', 'sets', 'keptsets', 'enable south',
                               'keptsets')
        self.assertIn('set south/cove ashen 20001 -/-', out)
        self.assertIn('set north/isle ashen 20002 -/-', out)
        kept = [x for x in out if x.startswith('kept ')]
        self.assertEqual(kept, ['kept 24 ashen 20000 north/ashen'] * 2)
        self.assertFalse([x for x in rec if ' 20000 ' in x and x.startswith('set ')])

    def test_a_bad_set_name_is_left_out_and_the_region_kept(self):
        for bad in ('Ashen', 'a/b', '', '@ashen', 'ashen.', 'ashen\0x', 20240, None, 'a' * 64):
            self.mod('north', {'id': 'north', 'regions': [{'name': 'isle', 'set': bad}]})
            self.enable('north')
            out, rec = self.handed('sets')
            self.assertIn('set north/isle - 0 -/-', out, bad)
            self.assertIn('a region\'s "set" left out: not a set\'s name', '\n'.join(out), bad)
            self.assertFalse([x for x in rec if x.startswith('set ')], bad)

    def test_a_damaged_records_file_is_kept_and_its_bad_lines_ignored(self):
        prof = Path(self.tmp.name) / 'profile'
        prof.mkdir(exist_ok=True)
        (prof / 'mod-ids.txt').write_text(f'flag - 5 isle seen\nflag - {FLAG + 40} isle boss\ngarbage\n'
                                          f'region - 300 isle #24\n')
        self.enable('isle')
        out, rec = self.handed(f'get 1 {FLAG}')
        logs = '\n'.join(out)
        self.assertIn('3 line(s) not read as records', logs)          # flag 5 and region 300: outside their ranges
        self.assertTrue((prof / 'mod-ids.txt.bad').exists())
        self.assertIn(f'flag - {FLAG} isle seen', rec)                 # its own number, not the game's flag 5
        self.assertIn(f'flag - {FLAG + 40} isle boss', rec)            # a good record kept: boss keeps FLAG + 40
        self.assertIn('region - 24 isle #24', rec)

    def test_a_row_moves_up_from_its_own_number_whatever_another_mod_declares(self):
        # wrong declares a row among the game's (5); a and b both use 616: b moves to 617, not to wrong's 6
        rows = lambda n: [{'table': 'FLD_NameCondition', 'name': 'cond', 'id': n}]
        self.mod('wrong', {'id': 'wrong', 'rows': rows(5)})
        self.mod('a', {'id': 'a', 'rows': rows(616), 'flags': [{'name': 'f', 'type': 1}]})   # a flag: asked for
        self.mod('b', {'id': 'b', 'rows': rows(616)})
        self.enable('wrong', 'a', 'b')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertIn('mod ids: b: row "cond" moves from 616 to 617', '\n'.join(out))

    def test_an_empty_records_file_is_written(self):
        prof = Path(self.tmp.name) / 'profile'
        prof.mkdir(exist_ok=True)
        (prof / 'mod-ids.txt').write_text('')
        self.enable('isle')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertNotIn("can't be read", '\n'.join(out))
        self.assertIn(f'flag - {FLAG} isle seen', rec)

    def test_a_region_under_24_is_the_mods_as_it_is(self):
        self.mod('low', {'id': 'low', 'regions': [23, {'name': 'cove', 'id': 20}, 24]})
        self.enable('low')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertIn('mods: low (low, version -): 0 flag(s) and reward(s) in the mod state, 3 region(s)',
                      '\n'.join(out))
        self.assertEqual([x for x in rec if x.startswith('region')], ['region - 24 low #24'])

    def test_region_places_in_priority_and_mod_json_order(self):
        # after/before ride with every region the mod keeps, a region under 24 included, in mod.json order; a region
        # that moved keeps its place under its new number
        self.mod('low', {'id': 'low', 'regions': [{'name': 'cove', 'id': 20, 'before': 'primordia'},
                                                  {'name': 'isle', 'id': 24, 'after': 'cove'}, 25,
                                                  {'name': 'cape', 'id': 30, 'after': 'isle/isle'}]})
        self.enable('isle', 'low')
        out, _ = self.handed('places')
        self.assertEqual([x for x in out if x.startswith('place ')],
                         ['place 24 isle #24 - -', 'place 20 low cove before primordia', 'place 26 low isle after cove',
                          'place 25 low #25 - -', 'place 30 low cape after isle/isle'])

    def test_the_id_a_mods_row_keys_are_made_of(self):
        # mod.json's, not the folder's; also for a mod that names nothing and for the second of two with one id
        self.mod('moda', {'id': 'real-id', 'rows': [{'table': 'FLD_Location', 'name': 'x'}]})
        self.mod('modb', {'id': 'real-id'})
        self.mod('modc', {})
        self.enable('moda', 'modb', 'modc')
        out, _ = self.handed('idof moda', 'idof modb', 'idof modc', 'idof isle')
        self.assertEqual([x for x in out if x.startswith('idof ')],
                         ['idof moda 1 "real-id"', 'idof modb 1 "real-id"', 'idof modc 1 "modc"', 'idof isle 0 ""'])

    def test_the_labels_of_locations_and_two_with_one_key(self):
        # "modb/loc/6931" and "moda/loc/101481" are two labels with one 32-bit key (found by search), which is all the
        # game finds a location by: the lower mod's is refused, whichever it is, and nothing else is
        rows = lambda *names: [{'table': 'FLD_Location', 'name': x, 'id': 467 + i} for i, x in enumerate(names)]
        self.mod('moda', {'id': 'moda', 'rows': rows('loc/101481', 'loc/shore')})
        self.mod('modb', {'id': 'modb', 'rows': rows('loc/6931', 'loc/shore')})
        for order, left in ((('moda', 'modb'), 'modb'), (('modb', 'moda'), 'moda')):
            self.enable('isle', *order)
            out, _ = self.handed(f'get 1 {FLAG}', 'labels moda', 'labels modb')
            text = '\n'.join(out)
            self.assertEqual(text.count("can't be used: its key is that of"), 1)
            self.assertIn('mod ids: %s: "@label:loc/%s" can\'t be used: its key is that of %s\'s'
                          % (left, {'moda': 101481, 'modb': 6931}[left], order[0]), text)
            got = [x.split() for x in out if x.startswith('label ')]
            self.assertEqual(sorted(got), sorted([
                ['label', 'loc/101481', 'L_FBN74TC3W6MPX', '1' if left == 'moda' else '0'],
                ['label', 'loc/6931', 'L_GE2KZDJYN4LPC', '1' if left == 'modb' else '0'],
                ['label', 'loc/shore', label_of('moda', 'loc/shore'), '0'],
                ['label', 'loc/shore', label_of('modb', 'loc/shore'), '0']]))
            self.assertIn('mod ids: moda: "@label:loc/shore" is ' + label_of('moda', 'loc/shore'), text)
        self.enable('isle', 'modb')   # alone, each keeps its location
        out, _ = self.handed(f'get 1 {FLAG}')
        self.assertNotIn("can't be used", '\n'.join(out))

    def test_a_mods_folder_by_its_mod_json_id(self):
        # an id mod.json renames is found under its folder; the folder's own name, an unknown id and a mod that is off
        # are not
        self.mod('reef-v2', {'id': 'coral', 'flags': [{'name': 'seen', 'type': 1}]})
        self.mod('off', {'id': 'off'})
        self.enable('isle', 'reef-v2', 'reef')
        out, _ = self.handed('folder isle', 'folder coral', 'folder reef-v2', 'folder off', 'folder nobody')
        self.assertEqual(self.answers(out, 'folder'), [['1', 'isle'], ['1', 'reef-v2'], ['0', '-'], ['0', '-'], ['0', '-']])

    def test_a_bad_place_is_left_out_and_the_mod_kept(self):
        # after/before is a hint for the lists: a value that can't be a name is logged and left out, never the file
        self.mod('odd', {'id': 'odd', 'regions': [{'name': 'a', 'id': 30, 'after': None},
                                                  {'name': 'b', 'id': 31, 'before': 'x' * 160},
                                                  {'name': 'c', 'id': 32, 'after': 'say "hi"'},
                                                  {'name': 'd', 'id': 33, 'after': ' cauldros'},
                                                  {'name': 'e', 'id': 34, 'after': ''},
                                                  {'name': 'f', 'id': 35, 'after': 'oblivia', 'before': 5}],
                         'flags': [{'name': 'seen', 'type': 1}]})
        self.enable('odd')
        out, rec = self.handed('places')
        text = '\n'.join(out)
        self.assertNotIn('odd/mod.json: not readable', text)
        self.assertEqual(len([x for x in rec if x.startswith('region ')]), 6)   # every name got its number
        self.assertEqual(len([x for x in rec if x.startswith('flag ')]), 1)
        self.assertEqual(text.count('odd/mod.json: a region\'s "'), 5)
        self.assertEqual([x for x in out if x.startswith('place ')],
                         ['place 30 odd a - -', 'place 31 odd b - -', 'place 32 odd c - -', 'place 33 odd d - -',
                          'place 34 odd e - -', 'place 35 odd f after oblivia'])

    def test_a_renamed_name_takes_its_number_back(self):
        self.mod('ren', {'id': 'ren', 'regions': [30]})
        self.enable('ren')
        self.handed(f'get 1 {FLAG}')
        self.mod('ren', {'id': 'ren', 'regions': [{'name': 'isle', 'id': 30}]})
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertNotIn('moves from', '\n'.join(out))
        self.assertEqual([x for x in rec if x.startswith('region')], ['region - 30 ren isle'])

    def test_a_regions_own_number_held_by_a_mod_that_is_off_goes_to_the_one_on(self):
        self.mod('old', {'id': 'old', 'regions': [40]})
        self.mod('new', {'id': 'new', 'regions': [40], 'flags': [{'name': 'f', 'type': 1, 'id': FLAG + 80}]})
        self.mod('flagold', {'id': 'flagold', 'flags': [{'name': 'f', 'type': 1, 'id': FLAG + 80}]})
        self.enable('old', 'flagold')
        self.handed(f'get 1 {FLAG}')
        self.enable('new')   # old and flagold off
        out, rec = self.handed(f'get 1 {FLAG}')
        logs = '\n'.join(out)
        self.assertIn('region "#40" gives 40 to new (its mod is off)', logs)
        self.assertIn('region - 40 new #40', rec)
        self.assertIn(f'new: flag "f" moves from {FLAG + 80}', logs)   # a flag still keeps its record
        self.enable('old', 'new')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertIn('mod ids: old: region "#40" moves from 40 to', '\n'.join(out))

    def test_records_of_a_kind_this_build_does_not_know_are_kept(self):
        prof = Path(self.tmp.name) / 'profile'
        prof.mkdir(exist_ok=True)
        (prof / 'mod-ids.txt').write_text('paint 0000ABCD 7 isle shore\n')
        self.enable('isle')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertNotIn('not read as records', '\n'.join(out))
        self.assertIn('paint 0000ABCD 7 isle shore', rec)
        self.assertIn(f'flag - {FLAG} isle seen', rec)

    def test_one_number_for_two_names_leaves_the_second_out(self):
        self.mod('twice', {'id': 'twice', 'flags': [{'name': 'a', 'type': 1, 'id': FLAG + 60},
                                                    {'name': 'b', 'type': 1, 'id': FLAG + 60}]})
        self.enable('twice')
        out, rec = self.handed(f'get 1 {FLAG}')
        self.assertIn(f'flag "b" left out: its number {FLAG + 60} is "a"\'s too', '\n'.join(out))
        self.assertEqual([x for x in rec if 'twice' in x], [f'flag - {FLAG + 60} twice a'])

    def test_hostile_manifests_are_refused(self):
        self.mod('deep', '{"id": "deep", "x": ' + '[' * 200000 + ']' * 200000 + '}')
        self.mod('quote', {'id': 'quote', 'flags': [{'name': 'a"b', 'type': 1, 'id': FLAG + 70}]})
        self.mod('upper', {'id': 'Upper', 'flags': [{'name': 'a', 'type': 1, 'id': FLAG + 71}]})
        self.mod('ctrl', {'id': 'ctrl', 'flags': [{'name': 'a\nb', 'type': 1, 'id': FLAG + 72}]})
        self.enable('isle', 'deep', 'quote', 'upper', 'ctrl')
        out = self.run_script(f'set 1 {FLAG} 3', f'set 1 {FLAG + 70} 1', *self.save())
        logs = '\n'.join(out)
        self.assertIn('deep/mod.json: not readable as JSON', logs)
        for folder in ('quote', 'upper', 'ctrl'):
            self.assertIn(f'{folder}/mod.json: an id that is not lower case', logs)
        s = self.state()   # the file reads back: every name in it is plain
        self.assertEqual(s['mods']['isle']['flags'], {'seen': 3})
        self.assertEqual(s['mods']['_undeclared']['flags'], {f'flag/1/{FLAG + 70}': 1})

    def test_a_file_from_a_newer_format_is_set_aside_not_overwritten(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        p = self.working / 'mods' / 'state-gamedata01.json'
        body = p.read_bytes().decode().replace('"format": 1', '"format": 2')
        body = body[:body.index('  "checksum"')]
        h = 0xcbf29ce484222325
        for b in body.encode():
            h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
        p.write_bytes((body + f'  "checksum": "{h:016x}"\n}}\n').encode())
        out = self.run_script(*self.load(), f'get 1 {FLAG}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        self.assertTrue(any('newer version of the mod state' in line for line in out))
        # it stays where it is until a save replaces it, also while other slots are played
        kept = p.read_bytes()
        self.run_script('title', 'read gamedata02', 'read gamedata01', 'read gamedata03', 'time 500', 'present 600',
                        'world', f'set 1 {FLAG} 3', *self.save('gamedata02', 600))
        self.assertEqual(p.read_bytes(), kept)
        self.run_script(f'set 1 {FLAG} 4', *self.save())
        self.assertEqual((self.working / 'mods' / 'state-gamedata01.json.bad').read_bytes(), kept)
        self.assertNotEqual(p.read_bytes(), kept)

    def test_unknown_parts_are_kept(self):
        self.run_script(f'set 1 {FLAG} 7', *self.save())
        p = self.working / 'mods' / 'state-gamedata01.json'   # where the game reads its save
        text = p.read_bytes().decode().replace('  "player"', '  "future": {"a": [1, 2]},\n  "player"')
        body = text[:text.index('  "checksum"')]
        h = 0xcbf29ce484222325
        for b in body.encode():   # the checksum covers everything before its own line
            h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
        p.write_bytes((body + f'  "checksum": "{h:016x}"\n}}\n').encode())   # bytes: no newline translation
        self.run_script(*self.load(), *self.save())
        self.assertEqual(self.state()['future'], {'a': [1, 2]})
        self.assertEqual(self.state()['mods']['isle']['flags'], {'seen': 7})


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
class RuntimeValues(ModState):
    """Runtime values and features (mod_state.h): a built-in feature shipped as an opt-in mod."""

    def setUp(self):
        super().setUp()
        self.mod('extras', {'id': 'extras', 'version': '1', 'features': ['example.extra-rules']})
        self.enable('isle', 'extras')

    def test_options_of_the_top_mod_naming_the_feature(self):
        self.mod('extras', {'id': 'extras', 'version': '1', 'features': ['example.extra-rules'],
                            'options': {'example.extra-rules': {'pace': 0.5, 'caps': [600, 800, 9999], 'seed': None,
                                                                'none': []},
                                        'other': {'pace': 2}}})
        self.mod('tuned', {'id': 'tuned', 'version': '1', 'features': ['example.extra-rules'],
                           'options': {'example.extra-rules': {'caps': [1]}}})
        out = self.run_script(*[f'option example.extra-rules {k}' for k in ('pace', 'caps', 'seed', 'none', 'gone')],
                              'option other pace')
        # pace, three caps, null, an empty list (none either), not given; a feature the mod doesn't name: none
        self.assertEqual(self.answers(out, 'option'),
                         [['1', '0.5'], ['3', '600', '800', '9999'], ['0'], ['0'], ['-1'], ['-1']])
        self.assertIn('option other.pace left out', '\n'.join(out))
        self.enable('isle', 'tuned', 'extras')   # the top mod's options alone, even for keys only the lower one has
        out = self.run_script('option example.extra-rules caps', 'option example.extra-rules pace')
        self.assertEqual(self.answers(out, 'option'), [['1', '1'], ['-1']])
        self.enable('isle')   # no mod names it: none
        out = self.run_script('option example.extra-rules pace')
        self.assertEqual(self.answers(out, 'option'), [['-1']])

    def test_an_option_past_the_limits_is_left_out(self):
        many = {f'k{i}': i for i in range(40)}
        self.mod('extras', {'id': 'extras', 'version': '1', 'features': ['example.extra-rules'],
                            'options': {'example.extra-rules': {'long': list(range(17)), **many}}})
        out = self.run_script('option example.extra-rules long', 'option example.extra-rules k0',
                              'option example.extra-rules k31', 'option example.extra-rules k32')
        self.assertEqual(self.answers(out, 'option'), [['-1'], ['1', '0'], ['1', '31'], ['-1']])
        text = '\n'.join(out)
        self.assertIn('option example.extra-rules.long left out (16 numbers at most)', text)
        self.assertIn('option example.extra-rules.k32 left out (32 options at most)', text)

    def test_options_this_build_cant_read_are_left_out(self):
        # the rest of the file counts: the feature, the other options, its flags
        cases = [{'example.extra-rules': {'pace': bad, 'seed': 7}} for bad in
                 ('fast', '@setting:Pace', '@setting:', '@setting:pace=', {'a': 1}, [1, 'x'], [[1]], True, float('nan'), float('inf'),
                  'LIT:1e400', 'LIT:-1e400', 'LIT:' + '1' * 80)]
        cases += [{'example.extra-rules': 3, 'Bad Id': {'pace': 1}}, {'example.extra-rules': {'k' * 32: 1, 'seed': 7}},
                  None, [], 5]
        for options in cases:
            text = json.dumps({'id': 'extras', 'version': '1', 'features': ['example.extra-rules'], 'options': options,
                               'flags': [{'name': 'gate', 'type': 1, 'id': FLAG + 30}]})
            # numbers too large or too long for this build, written as JSON numbers
            self.mod('extras', re.sub(r'"LIT:([^"]*)"', r'\1', text))
            out = self.run_script('feature example.extra-rules', 'option example.extra-rules pace',
                                  'option example.extra-rules seed', f'set 1 {FLAG + 30} 1', *self.save())
            self.assertEqual(self.answers(out, 'feature'), [['1', 'extras']], options)
            self.assertEqual(self.answers(out, 'option')[0], ['-1'], options)
            seed = self.answers(out, 'option')[1]
            self.assertEqual(seed, ['1', '7'] if isinstance(options, dict) and 'seed' in str(options) else ['-1'],
                             options)
            self.assertIn('left out', '\n'.join(out), options)
            self.assertEqual(self.state()['mods']['extras']['flags'], {'gate': 1}, options)

    def test_options_from_the_mods_settings_page(self):
        settings = Path(self.tmp.name) / 'mod-settings'
        page = {'version': 2, 'id': 'options', 'title': 'Extras', 'fields': [
            {'id': 'pace', 'type': 'enum', 'default': 'calm', 'label': 'Pace',
             'options': [{'id': 'calm', 'label': 'Calm'}, {'id': 'brisk', 'label': 'Brisk'}, {'id': 'wild', 'label': 'Wild'}]},
            {'id': 'caps', 'type': 'bool', 'default': True, 'label': 'Caps', 'applies': 'next-start'},
            {'id': 'level', 'type': 'integer', 'min': 0, 'max': 99, 'default': 40, 'label': 'Level'},
            {'id': 'l' * 63 + '2', 'type': 'integer', 'min': 0, 'max': 9, 'default': 5, 'label': 'Long id'}]}
        opts = {'pace': '@setting:pace', 'brisk': '@setting:pace=brisk', 'caps': '@setting:caps',
                'nocaps': '@setting:caps=false', 'level': '@setting:level', 'gone': '@setting:gone',
                'bad': '@setting:level=x', 'badbool': '@setting:caps=yes', 'plain': 7,
                'long': '@setting:' + 'l' * 63 + '2'}   # a field id at its longest (64 bytes), ending in a digit
        self.mod('extras', {'id': 'extras', 'version': '1', 'features': ['example.extra-rules'],
                            'options': {'example.extra-rules': opts}, 'settings': page})
        keys = list(opts)
        script = [f'option example.extra-rules {k}' for k in keys]
        env = {'XCX_TEST_MOD_SETTINGS': str(settings)}
        out = self.run_script(*script, env=env)
        self.assertEqual(self.answers(out, 'option'), [['1', '0'], ['1', '0'], ['1', '1'], ['1', '0'], ['1', '40'],
                                                       ['-1'], ['-1'], ['-1'], ['1', '7'], ['1', '5']])
        text = '\n'.join(out)
        self.assertIn('option example.extra-rules.gone ("@setting:gone") left out: its settings page has no such field',
                      text)
        self.assertIn('an integer field takes no =<option>', text)
        self.assertIn('a bool field takes =true or =false', text)
        self.assertEqual(text.count('example.extra-rules.gone'), 1)   # said once
        # the values the Mods tab saved (mod-settings/<folder>.ini) are read at the next start
        settings.mkdir(exist_ok=True)
        (settings / 'extras.ini').write_text('version=1\npace=e:wild\ncaps=b:0\nlevel=i:7\n')
        out = self.run_script(*script[:5], env=env)
        self.assertEqual(self.answers(out, 'option'), [['1', '2'], ['1', '0'], ['1', '0'], ['1', '1'], ['1', '7']])
        # a mod renamed by its mod.json ("id") still reads its folder's page
        self.mod('extras', {'id': 'renamed', 'version': '1', 'features': ['example.extra-rules'],
                            'options': {'example.extra-rules': opts}, 'settings': page})
        out = self.run_script('option example.extra-rules level', env=env)
        self.assertEqual(self.answers(out, 'option'), [['1', '7']])

    def test_an_option_of_16_numbers_and_a_key_given_twice(self):
        self.mod('extras', '{"id": "extras", "version": "1", "features": ["example.extra-rules"], "options": '
                           '{"example.extra-rules": {"caps": %s, "pace": 1, "pace": 2}}}' % list(range(16)))
        out = self.run_script('option example.extra-rules caps', 'option example.extra-rules pace')
        self.assertEqual(self.answers(out, 'option'), [['16', *map(str, range(16))], ['1', '2']])

    def test_a_feature_is_on_with_its_mod(self):
        out = self.run_script('feature example.extra-rules', 'feature other')
        self.assertEqual(self.answers(out, 'feature'), [['1', 'extras'], ['0', '-']])
        self.enable('isle')
        out = self.run_script('feature example.extra-rules')
        self.assertEqual(self.answers(out, 'feature'), [['0', '-']])

    def test_values_are_kept_per_save_under_their_owner(self):
        self.run_script('owner core-feature', 'vset core-feature score/4 9500', 'vset extras tier/4 3',
                        'vset gone nope 1', *self.save())
        st = self.state()
        self.assertEqual(st['mods']['core-feature']['values'], {'score/4': 9500})
        self.assertEqual(st['mods']['extras']['values'], {'tier/4': 3})
        self.assertEqual(st['mods']['extras']['flags'], {})
        self.assertNotIn('values', st['mods']['isle'])   # a mod without values gets the section it always had
        self.assertNotIn('gone', st['mods'])             # an owner that is neither on nor registered keeps nothing
        out = self.run_script('owner core-feature', *self.load(), 'present 10', 'vget core-feature score/4',
                              'vget extras tier/4', 'vget core-feature none', 'loads')
        self.assertEqual(self.answers(out, 'vget'), [['1', '9500'], ['1', '3'], ['0', '0']])
        self.assertEqual(self.answers(out, 'loads'), [['1', '1']])

    def test_an_owner_registered_after_the_load_keeps_its_values(self):
        self.run_script('owner core-feature', 'vset core-feature round 7', *self.save())
        out = self.run_script(*self.load(), 'present 10', 'owner core-feature', 'vget core-feature round', *self.save(time=2000))
        self.assertEqual(self.answers(out, 'vget'), [['1', '7']])
        out = self.run_script('owner core-feature', *self.load(time=2000), 'present 10', 'vget core-feature round')
        self.assertEqual(self.answers(out, 'vget'), [['1', '7']])

    def test_forget_drops_an_owners_data_in_the_held_save(self):
        # the mod catalog's "Forget this save's data": nothing is held before a load; after it, one owner's values and
        # flags go, and the next save writes the file without them, the other owners' kept
        self.run_script('owner core-feature', 'vset core-feature score/4 9500', 'vset extras tier/4 3',
                        f'set 1 {FLAG} 7', *self.save())
        out = self.run_script('has extras', 'forget extras')
        self.assertEqual((self.answers(out, 'has'), self.answers(out, 'forget')), ([['0']], [['0']]))
        self.assertEqual(self.answers(out, 'forgets'), [['0']])   # nothing held: nobody has to read again
        out = self.run_script('owner core-feature', *self.load(), 'present 10', 'has extras', 'has isle', 'has nobody',
                              'forget extras', 'has extras', 'vget extras tier/4', 'vget core-feature score/4',
                              'forget isle', f'get 1 {FLAG}', *self.save())
        self.assertEqual(self.answers(out, 'has'), [['1'], ['1'], ['0'], ['0']])
        self.assertEqual(self.answers(out, 'forget'), [['1'], ['1']])
        self.assertEqual(self.answers(out, 'forgets'), [['1'], ['1']])
        self.assertEqual(self.answers(out, 'vget'), [['0', '0'], ['1', '9500']])
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        st = self.state()['mods']
        self.assertNotIn('values', st['extras'])
        self.assertEqual(st['isle']['flags'], {})
        self.assertEqual(st['core-feature']['values'], {'score/4': 9500})

    def test_forget_takes_the_sites_a_mod_that_is_on_found(self):
        self.site_mods('shoal', 'cove')
        self.run_script('newgame', 'site 110 1 0 0', 'site 111 26 2 3', *self.save())
        out = self.run_script('newgame', 'site 110 1 0 0', 'site 111 26 2 3', *self.load(), 'has shoal', 'forget shoal',
                              'has shoal', 'has cove', *self.save(time=1001))
        self.assertEqual(self.answers(out, 'has'), [['1'], ['0'], ['1']])
        self.assertEqual(self.answers(out, 'forget'), [['1']])
        self.assertEqual(self.recorded(), {'shoal': {'fn/shoal': [110, 254, 0, 0]}, 'cove': {'fn/cove': [111, 26, 2, 3]}})
        # that save again, the game's own bytes as they were: not found; and what is found after a forget counts
        out = self.run_script('newgame', 'site 110 1 0 0', 'site 111 26 2 3', *self.load(time=1001), 'sites', 'has shoal',
                              'forget cove', 'site 111 1 0 0', 'has cove', *self.save(time=1002))
        self.assertEqual(self.sites(out), ['111:26.2.3'])
        self.assertEqual(self.answers(out, 'has'), [['0'], ['1']])
        self.assertEqual(self.recorded()['cove'], {'fn/cove': [111, 1, 0, 0]})

    def test_a_value_named_like_a_flag_stays_apart_from_it(self):
        out = self.run_script(f'set 1 {FLAG} 7', 'vset isle seen 3', f'get 1 {FLAG}', 'vget isle seen', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '7']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '3']])
        st = self.state()['mods']['isle']
        self.assertEqual((st['flags']['seen'], st['values']), (7, {'seen': 3}))
        out = self.run_script(*self.load(), 'present 10', f'get 1 {FLAG}', 'vget isle seen')
        self.assertEqual((self.answers(out, 'get'), self.answers(out, 'vget')), ([['1', '7']], [['1', '3']]))

    def test_a_runtime_owner_not_registered_is_kept_as_it_was(self):
        self.run_script('owner core-feature', 'vset core-feature round 2968', *self.save())
        self.run_script(*self.load(), 'present 10', *self.save())   # a build without the feature: section kept
        self.assertEqual(self.state()['mods']['core-feature']['values'], {'round': 2968})

    def test_values_of_a_mod_that_is_off_stay_dormant(self):
        self.run_script('vset extras tier/1 4', *self.save())
        self.enable('isle')
        out = self.run_script(*self.load(), 'present 10', 'vget extras tier/1', 'vset extras tier/1 9', *self.save())
        self.assertEqual(self.answers(out, 'vget'), [['0', '0']])
        self.assertEqual(self.state()['mods']['extras']['values'], {'tier/1': 4})
        self.enable('isle', 'extras')
        out = self.run_script(*self.load(), 'present 10', 'vget extras tier/1')
        self.assertEqual(self.answers(out, 'vget'), [['1', '4']])

    def test_another_save_brings_its_own_values(self):
        self.run_script('owner core-feature', 'vset core-feature round 1', *self.save('gamedata01', 1000))
        self.run_script('owner core-feature', 'vset core-feature round 2', *self.save('gamedata02', 2000))
        out = self.run_script('owner core-feature', *self.load('gamedata02', 2000), 'present 10', 'vget core-feature round',
                              *self.load('gamedata01', 1000), 'present 10', 'vget core-feature round', 'loads')
        self.assertEqual(self.answers(out, 'vget'), [['1', '2'], ['1', '1']])
        self.assertEqual(self.answers(out, 'loads'), [['2', '1']])

    def test_not_current_while_a_load_waits(self):
        out = self.run_script('owner core-feature', 'loads', *self.save(), 'loads', 'title', 'read gamedata01', 'loads')
        self.assertEqual(self.answers(out, 'loads'), [['0', '0'], ['0', '1'], ['0', '0']])

    def test_the_title_reads_every_slot_and_continue_loads_one_that_is_not_the_last(self):
        # the title lists the slots by reading them all; the newest save, which Continue loads, need not be the last
        self.run_script('owner core-feature', 'vset core-feature round 1', *self.save('gamedata03', 1000))
        self.run_script('owner core-feature', 'vset core-feature round 2', *self.save('gamedataa', 2000))
        title = ['owner core-feature', 'title', 'present 5', 'time 2000', 'read gamedataa',
                 'read gamedata03']
        out = self.run_script(*title, 'present 100', 'world', 'present 10', 'loads', 'vget core-feature round')
        self.assertEqual(self.answers(out, 'loads'), [['1', '1']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '2']])
        # the listed slot picked after all: its state comes when the game holds its time, also a little into the world
        for late in (['time 1000', 'world'], ['world', 'present 60', 'time 1000']):
            out = self.run_script(*title, 'present 600', *late, 'present 400', 'loads', 'vget core-feature round')
            self.assertEqual(self.answers(out, 'loads'), [['2', '1']], late)
            self.assertEqual(self.answers(out, 'vget'), [['1', '1']], late)
        # four slots, the newest in the middle; then an older one picked, its slot read again after a long stay
        self.run_script('owner core-feature', 'vset core-feature round 5', *self.save('gamedata01', 1500))
        self.run_script('owner core-feature', 'vset core-feature round 6', *self.save('gamedata02', 1200))
        four = ['owner core-feature', 'title', 'present 5', 'time 2000', 'read gamedata01', 'read gamedataa',
                'read gamedata02', 'read gamedata03']
        out = self.run_script(*four, 'present 100', 'world', 'present 10', 'vget core-feature round')
        self.assertEqual(self.answers(out, 'vget'), [['1', '2']])
        for slot, time, value in (('gamedata02', 1200, '6'), ('gamedata03', 1000, '1')):
            for again in ([f'read {slot}'], []):
                out = self.run_script(*four, 'present 8000', *again, f'time {time}', 'world', 'present 400',
                                      'time 2600', 'present 400', 'vget core-feature round')
                self.assertEqual(self.answers(out, 'vget'), [['1', value]], (slot, again))
        # more slots than are remembered: the ones read longest ago are forgotten
        for count in (15, 16, 17, 40):
            out = self.run_script('owner core-feature', 'title', 'time 2000',
                                  *(f'read gamedatax{i}' for i in range(count)), 'read gamedataa', 'read gamedata03',
                                  'present 100', 'world', 'present 10', 'vget core-feature round')
            self.assertEqual(self.answers(out, 'vget'), [['1', '2']], count)
        # a frame between two of the reads: the state is the current one right away all the same
        out = self.run_script('owner core-feature', 'title', 'time 2000', 'read gamedataa', 'present 1',
                              'read gamedata03', 'present 100', 'world', 'present 10', 'loads', 'vget core-feature round')
        self.assertEqual(self.answers(out, 'loads'), [['1', '1']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '2']])
        # back to the title from the world: what was not saved is dropped, whatever slot is read last
        out = self.run_script(*title, 'present 100', 'world', 'present 200', 'vset core-feature round 9', *title[1:],
                              'present 100', 'world', 'present 10', 'loads', 'vget core-feature round')
        self.assertEqual(self.answers(out, 'loads'), [['2', '1']])
        self.assertEqual(self.answers(out, 'vget'), [['1', '2']])


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
class AnsweredFlags(ModState):
    """Flags the runtime answers and hears (mod_state.h, "Answered and heard flags")."""
    HIDE, SHOW, ASKED, LOST = FLAG + 20, FLAG + 21, FLAG + 22, FLAG + 23

    def setUp(self):
        super().setUp()
        self.ending()
        self.enable('isle', 'ending')

    def ending(self, **answers):
        flags = [{'name': 'hide', 'type': 1, 'id': self.HIDE, 'answer': 'never'},
                 {'name': 'show', 'type': 1, 'id': self.SHOW, 'answer': 'always'},
                 {'name': 'asked', 'type': 1, 'id': self.ASKED, 'answer': 'ending.class'},
                 {'name': 'lost', 'type': 1, 'id': self.LOST, 'answer': 'ending.nobody'}]
        for f in flags:
            if f['name'] in answers:
                if answers[f['name']] is None:
                    del f['answer']
                else:
                    f['answer'] = answers[f['name']]
        self.mod('ending', {'id': 'ending', 'version': '1', 'features': ['ending'], 'flags': flags})

    def test_never_and_always_are_answered_and_never_stored(self):
        out = self.run_script(f'get 1 {self.HIDE}', f'get 1 {self.SHOW}', f'set 1 {self.HIDE} 1',
                              f'set 1 {self.SHOW} 0', f'get 1 {self.HIDE}', f'get 1 {self.SHOW}', f'get 2 {self.HIDE}',
                              f'set 1 {FLAG} 3', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '1'], ['1', '0'], ['1', '1'], ['1', '0']])
        self.assertEqual(self.answers(out, 'set'), [['1', '0'], ['1', '1'], ['1', '0']])   # x8: the answer
        mods = self.state()['mods']
        self.assertEqual(mods['ending']['flags'], {})   # nothing of it stored
        self.assertEqual(mods['isle']['flags'], {'seen': 3})
        self.assertIn('ending (ending, version 1): 0 flag(s) and reward(s) in the mod state, 0 region(s), 1 feature(s), '
                      '0 option(s), 4 answered flag(s)', '\n'.join(out))

    def test_a_stale_value_at_the_flags_name_or_number_is_never_read(self):
        # an older version of the mod kept it as a plain flag, and its number was another mod's that is gone now
        self.ending(hide=None)
        self.run_script(f'set 1 {self.HIDE} 1', *self.save())
        self.assertEqual(self.state()['mods']['ending']['flags'], {'hide': 1})
        self.enable('isle')
        self.run_script(*self.load(), f'set 1 {self.HIDE} 1', *self.save())
        self.assertEqual(self.state()['mods']['_undeclared']['flags'], {f'flag/1/{self.HIDE}': 1})
        self.ending()
        self.enable('isle', 'ending')
        out = self.run_script(*self.load(), f'get 1 {self.HIDE}', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])
        self.assertEqual(self.state()['mods']['ending']['flags'], {'hide': 1})   # kept as it was, never read

    def test_an_answered_flag_named_like_a_collectopedia_mark_is_answered(self):
        flags = [{'name': 'collect/gate', 'type': 1, 'id': FLAG + 24, 'answer': 'never'}]
        self.mod('marks', {'id': 'marks', 'version': '1', 'flags': flags})
        self.run_script(f'set 1 {FLAG + 24} 1', *self.save())   # another owner of the number left a 1
        self.assertEqual(self.state()['mods']['_undeclared']['flags'], {f'flag/1/{FLAG + 24}': 1})
        self.enable('isle', 'marks')
        out = self.run_script(*self.load(), f'get 1 {FLAG + 24}')
        self.assertEqual(self.answers(out, 'get')[-1], ['1', '0'])

    def test_answers_follow_the_mods_switched_while_the_game_runs(self):
        # a mod ahead of ending with answers of its own (one ending's too): every flag keeps its own answer, and the
        # line about an answer nobody registered comes once per read of the mods
        self.mod('aaa', {'id': 'aaa', 'version': '1', 'flags': [
            {'name': 'x', 'type': 1, 'id': FLAG + 40, 'answer': 'aaa.none'},
            {'name': 'y', 'type': 1, 'id': FLAG + 41, 'answer': 'ending.class'}]})
        flags = (self.HIDE, self.SHOW, self.ASKED, self.LOST)
        out = self.run_switching(['on ending', 'answer ending.class 1', *[f'get 1 {f}' for f in flags],
                                  f'get 1 {self.LOST}', 'on aaa', 'present 60', *[f'get 1 {f}' for f in flags],
                                  f'get 1 {FLAG + 40}', f'get 1 {FLAG + 41}', f'get 1 {FLAG + 40}'])
        self.assertEqual(self.answers(out, 'get'),
                         [['1', '0'], ['1', '1'], ['1', '1'], ['1', '0'], ['1', '0'],
                          ['1', '0'], ['1', '1'], ['1', '1'], ['1', '0'], ['1', '0'], ['1', '1'], ['1', '0']])
        text = '\n'.join(out)
        self.assertEqual(text.count('no feature of this build answers "ending.nobody"'), 2)
        self.assertEqual(text.count('no feature of this build answers "aaa.none"'), 1)

    def test_a_registered_answer_is_asked_and_hears_the_sets(self):
        out = self.run_script('answer ending.class 1', f'get 1 {self.ASKED}', f'set 1 {self.ASKED} 5',
                              f'get 1 {self.ASKED}', *self.save())
        self.assertEqual(self.answers(out, 'answer'), [['1']])
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '1']])
        self.assertEqual(self.answers(out, 'set'), [['1', '1']])
        self.assertEqual([line for line in out if line.startswith('heard')],
                         ['heard answer ending.class ending/asked 5'])
        self.assertEqual(self.state()['mods']['ending']['flags'], {})   # nothing stored

    def test_an_answer_that_declines_or_nobody_registered_reads_0(self):
        out = self.run_script('answer ending.class -', f'get 1 {self.ASKED}', f'get 1 {self.LOST}',
                              f'set 1 {self.LOST} 1', f'get 1 {self.LOST}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '0'], ['1', '0']])
        text = '\n'.join(out)
        self.assertIn('mods: ending/lost: no feature of this build answers "ending.nobody"; it reads 0', text)
        self.assertEqual(text.count('no feature of this build answers'), 1)   # once per answer

    def test_answer_names_are_checked(self):
        long_ok, too_long = 'ending.' + 'x' * 56, 'ending.' + 'x' * 57   # 63 and 64 bytes
        out = self.run_script('answer never 1', 'answer always 1', 'answer nodot 1', 'answer Ending.x 1',
                              'answer ending. 1', f'answer {too_long} 1', 'answer ending.class 1',
                              'answer ending.class 0', f'answer {long_ok} 1', f'get 1 {self.ASKED}')
        self.assertEqual(self.answers(out, 'answer'), [['0'], ['0'], ['0'], ['0'], ['0'], ['0'], ['1'], ['0'], ['1']])
        self.assertEqual(self.answers(out, 'get'), [['1', '1']])   # the first registration counts

    def test_answers_past_16_are_not_registered(self):
        out = self.run_script(*[f'answer ending.a{i} 1' for i in range(17)])
        self.assertEqual(self.answers(out, 'answer'), [['1']] * 16 + [['0']])
        self.assertIn('answer "ending.a16" not registered (16 at most)', '\n'.join(out))

    def test_an_answer_this_build_cant_read_reads_0_and_is_never_stored(self):
        for bad in ('Hide', 'nodot', 'ending.', 5, None, ['never'], {'a': 1}, '@setting:', '@setting:Al',
                    '@setting:al=', '@setting:' + 'a' * 55, 'x' * 64):
            self.ending(hide=bad if bad is not None else 'x')
            if bad is None:   # JSON null
                (self.mods / 'ending' / 'mod.json').write_text(
                    (self.mods / 'ending' / 'mod.json').read_text().replace('"answer": "x"', '"answer": null'))
            out = self.run_script('feature ending', f'set 1 {self.HIDE} 1', f'get 1 {self.HIDE}', f'get 1 {self.SHOW}',
                                  *self.save())
            self.assertEqual(self.answers(out, 'feature'), [['1', 'ending']], bad)   # the rest of the file counts
            self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '1']], bad)
            self.assertEqual(self.state()['mods']['ending']['flags'], {}, bad)
            self.assertIn('flag "hide": its answer is not', '\n'.join(out), bad)

    # ---- "@setting:" answers: a condition that follows the mod's settings page (docs/mod-settings.md)

    def page_mod(self, folder='ending', mod_id='ending'):
        page = {'version': 2, 'id': 'options', 'title': 'Ending', 'fields': [
            {'id': 'al', 'type': 'enum', 'default': 'meets', 'label': 'Al',
             'options': [{'id': 'meets', 'label': 'Meets you'}, {'id': 'absent', 'label': 'Not in the game'}]},
            {'id': 'extra', 'type': 'bool', 'default': False, 'label': 'Extra'},
            {'id': 'later', 'type': 'bool', 'default': False, 'label': 'Later', 'applies': 'next-start'},
            {'id': 'level', 'type': 'integer', 'min': 0, 'max': 9, 'default': 3, 'label': 'Level'}]}
        flags = [{'name': 'al-meets', 'type': 1, 'id': FLAG + 30, 'answer': '@setting:al=meets'},
                 {'name': 'al-absent', 'type': 1, 'id': FLAG + 31, 'answer': '@setting:al=absent'},
                 {'name': 'extra', 'type': 1, 'id': FLAG + 32, 'answer': '@setting:extra'},
                 {'name': 'no-extra', 'type': 1, 'id': FLAG + 33, 'answer': '@setting:extra=false'},
                 {'name': 'later', 'type': 1, 'id': FLAG + 34, 'answer': '@setting:later'},
                 {'name': 'level', 'type': 8, 'id': FLAG + 35, 'answer': '@setting:level'},
                 {'name': 'gone', 'type': 1, 'id': FLAG + 36, 'answer': '@setting:gone'},
                 {'name': 'typo', 'type': 1, 'id': FLAG + 37, 'answer': '@setting:level=x'}]
        self.mod(folder, {'id': mod_id, 'version': '1', 'features': ['ending'],
                          'flags': flags, 'settings': page})
        self.enable('isle', folder)
        return {'XCX_TEST_MOD_SETTINGS': str(Path(self.tmp.name) / 'mod-settings')}

    def test_a_setting_answer_follows_the_page_without_a_restart(self):
        env = self.page_mod()
        al, absent, extra, noextra, later, level = (f'get {t} {FLAG + i}' for t, i in
                                                     ((1, 30), (1, 31), (1, 32), (1, 33), (1, 34), (8, 35)))
        out = self.run_script(al, absent, extra, noextra, later, level,
                              'pageset ending al 1', 'pageset ending extra 1', 'pageset ending later 1',
                              'pageset ending level 7', al, absent, extra, noextra, later, level,
                              f'set 1 {FLAG + 30} 1', al, *self.save(), env=env)
        self.assertEqual(self.answers(out, 'pageset'), [['1']] * 4)
        self.assertEqual(self.answers(out, 'get'),
                         [['1', '1'], ['1', '0'], ['1', '0'], ['1', '1'], ['1', '0'], ['1', '3'],
                          # changed on the page: read at the next test; a next-start field keeps its start value
                          ['1', '0'], ['1', '1'], ['1', '1'], ['1', '0'], ['1', '0'], ['1', '7'],
                          ['1', '0']])   # a set changes nothing: the page answers
        self.assertEqual(self.state()['mods']['ending']['flags'], {})   # nothing stored
        self.assertIn('8 answered flag(s)', '\n'.join(out))
        # the next start takes the saved values, the next-start field too
        out = self.run_script(al, later, level, env=env)
        self.assertEqual(self.answers(out, 'get'), [['1', '0'], ['1', '1'], ['1', '7']])

    def test_a_setting_answer_the_page_cant_give_reads_0_said_once(self):
        env = self.page_mod()
        out = self.run_script(f'get 1 {FLAG + 36}', f'get 1 {FLAG + 36}', f'get 1 {FLAG + 37}',
                              f'set 1 {FLAG + 36} 1', f'get 1 {FLAG + 36}', env=env)
        self.assertEqual(self.answers(out, 'get'), [['1', '0']] * 4)
        text = '\n'.join(out)
        self.assertIn('mods: ending/gone: its answer "@setting:gone" names no field of the mod\'s settings page', text)
        self.assertIn('mods: ending/typo: its answer "@setting:level=x"', text)
        self.assertEqual(text.count('ending/gone: its answer'), 1)
        self.assertNotIn('its answer is not', text)   # both have the shape of a setting answer
        # without a settings source (a build or test without pages) it reads 0 too
        out = self.run_script(f'get 1 {FLAG + 30}')
        self.assertEqual(self.answers(out, 'get'), [['1', '0']])

    def test_the_merge_gets_each_flags_answer(self):
        # mod_ids_of: what a "@setting:" cell resolves against (bdat_merge.c resolve); 63 bytes is the longest answer
        longest = '@setting:' + 'a' * 54
        self.page_mod()
        manifest = json.loads((self.mods / 'ending' / 'mod.json').read_text())
        manifest['flags'][1:] = [{'name': 'plain', 'type': 1, 'id': FLAG + 38},
                                 {'name': 'longest', 'type': 1, 'id': FLAG + 39, 'answer': longest}]
        self.mod('ending', manifest)
        out = self.run_script('answers ending')
        self.assertEqual(self.answers(out, 'answers'),
                         [['al-meets', '@setting:al=meets'], ['plain', '-'], ['longest', longest]])
        self.assertNotIn('its answer is not', '\n'.join(out))

    def test_a_setting_answer_reads_the_page_of_the_mods_folder(self):
        env = self.page_mod(folder='ending-folder', mod_id='ending')
        (self.mods / 'ending').rename(self.mods / 'old')   # one mod.json with the id ending
        out = self.run_script(f'get 1 {FLAG + 30}', 'pageset ending-folder al 1', f'get 1 {FLAG + 30}',
                              f'get 1 {FLAG + 31}', env=env)
        self.assertEqual(self.answers(out, 'get'), [['1', '1'], ['1', '0'], ['1', '1']])

    def test_the_flag_hooks_answer_and_take_any_mod_flag(self):
        out = self.run_script('hook isle seen 4', f'get 1 {FLAG}', f'set 1 {FLAG} 9', f'get 1 {FLAG}',
                              f'set 1 {FLAG + 1} 2', f'get 1 {FLAG + 1}', *self.save())
        self.assertEqual(self.answers(out, 'get'), [['1', '4'], ['1', '4'], ['1', '2']])
        self.assertEqual(self.answers(out, 'set'), [['1', '4'], ['1', '0']])   # x8: what the test read
        self.assertEqual([line for line in out if line.startswith('heard')], ['heard hook isle/seen 9'])
        self.assertEqual(self.state()['mods']['isle']['flags'], {'boss': 2})   # the taken sets are not stored

    def test_the_first_flag_hook_counts_and_past_4_none_is_registered(self):
        out = self.run_script('hook isle seen 4', 'hook2 isle seen 5', 'hook2 isle boss 6', 'hookn 3',
                              f'get 1 {FLAG}', f'get 1 {FLAG + 1}', f'set 1 {FLAG} 1', f'set 1 {FLAG + 1} 1')
        self.assertEqual(self.answers(out, 'get'), [['1', '4'], ['1', '6']])
        self.assertEqual([line for line in out if line.startswith('heard')],
                         ['heard hook isle/seen 1', 'heard hook2 isle/boss 1'])
        self.assertEqual(self.answers(out, 'hookn'), [['1', '1', '0']])
        self.assertIn('a flag hook left out (4 at most)', '\n'.join(out))

    def test_a_hook_that_declines_leaves_the_flag_as_stored(self):
        out = self.run_script('hookn 1', f'set 1 {FLAG} 5', f'get 1 {FLAG}', f'set 1 {FLAG} 7')
        self.assertEqual(self.answers(out, 'get'), [['1', '5']])
        self.assertEqual(self.answers(out, 'set'), [['1', '0'], ['1', '5']])   # x8: the stored value

    def test_game_flags_are_answered_and_heard(self):
        for env in ({}, {'XCX_MOD_STATE': '0'}):
            out = self.run_script('gamehook 8 100 5', 'gamehook 8 101 -', 'gamehook 8 101 -', 'gamehook 1 102 5',
                                  f'gamehook 1 {FLAG} 1', 'gamehook 1 65535 1', 'gamehook 1 65536 1',
                                  'get 8 100', 'get 2 100', 'get 8 101', 'get 8 103', 'get 1 102', 'set 8 100 1',
                                  'set 8 101 7', 'set 2 101 1', env=env)
            self.assertEqual(self.answers(out, 'gamehook'), [['1'], ['1'], ['1'], ['1'], ['0'], ['0'], ['0']], env)
            # answered (cut to the flag's width: type 1 is 1 bit); another type, a listener and an id nobody hooks
            # are the game's (handled 0, x0 as it was)
            self.assertEqual(self.answers(out, 'get'), [['1', '5'], ['0', '2'], ['0', '8'], ['0', '8'], ['1', '1']],
                             env)
            self.assertEqual(self.answers(out, 'set'), [['0', '0'], ['0', '0'], ['0', '0']], env)   # the game stores
            # every hook on a flag hears it
            self.assertEqual([line for line in out if line.startswith('heard')],
                             ['heard game 8:100 1', 'heard game 8:101 7', 'heard game 8:101 7'], env)

    def test_game_flag_hooks_past_16_are_not_registered(self):
        out = self.run_script(*[f'gamehook 1 {200 + i} -' for i in range(17)])
        self.assertEqual(self.answers(out, 'gamehook'), [['1']] * 16 + [['0']])
        self.assertIn('game flag hook 1:216 left out (16 at most)', '\n'.join(out))


# RuntimeValues and AnsweredFlags reuse ModState's helpers, not its tests (their mods folders are others).
for _cls in (RuntimeValues, AnsweredFlags):
    for _name in [n for n in dir(ModState) if n.startswith('test_')]:
        if _name not in _cls.__dict__:
            setattr(_cls, _name, None)
del _cls, _name   # left at module level, unittest would find AnsweredFlags a second time under the name _cls


if __name__ == '__main__':
    sys.exit(unittest.main())
