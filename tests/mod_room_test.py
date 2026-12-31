"""A mod that says "coop": "never" doesn't start inside a co-op room (runtime/mod_room.h): its switch is refused with the reason, whoever
asks, also when the room opens while the switch is under way, and an update that brings the word waits for the next start. The switches and
the installs are the game's own (runtime/mod_library.c, through tests/mod_library_scan.c). What starts is held back where it starts, in
tests/romfs_mods_check.c and tests/mod_game_check.c.

    python tests/mod_room_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import unittest

import mod_journal_test as journal
from mod_library_keep_test import base, hosted, put, tree

ROOM = 17   # MODLIB_WHY_COOP_ROOM


def said(version, never, **more):
    """A mod's files, whose version is in its README too."""
    doc = dict({'logic': {}, 'version': version}, **({'coop': 'never'} if never else {}), **more)
    return {'mod.json': json.dumps(doc).encode(), 'README.md': b'read me ' + version.encode()}


@unittest.skipUnless(base.clang(), 'clang is not installed')
class Room(journal.Journal):
    """The journal's own tests are not run again: only what is below."""

    def switched(self, steps, **env):
        """(mod, switched, why not) of each switch in the steps."""
        self.out = self.run_game(steps, **env)
        on = [line.split()[1:] for line in self.out if line.startswith('switched ')]
        why = [int(line.split()[1]) for line in self.out if line.startswith('refusal ')]
        return [(mid, int(ok), w) for (mid, ok), w in zip(on, why)]

    def on(self):
        return {mid for ids in (self.lists().get('enabled', []), self.lists().get('romfs-enabled', [])) for mid in ids}

    def test_a_switch_in_a_room(self):
        for form in ({}, {'script': 'main.lua'}):   # rules alone: one list; a script too: both
            with self.subTest(form):
                put(self.root / 'alone', dict(said('1', True, **form), **{'main.lua': b'return {}'}))
                put(self.root / 'shared', dict(said('1', False, **form), **{'main.lua': b'return {}'}))
                self.assertEqual(self.switched('room on;switch-on alone;switch-on shared;switch-off shared'),
                                 [('alone', 0, ROOM), ('shared', 1, 0), ('shared', 1, 0)])
                self.assertEqual(self.on(), set())
                self.assertIn('after alone romfs 1 0' if not form else 'after alone lua 1 0', self.out)
                self.assertTrue(any('leave the co-op room' in line for line in self.out if line.startswith('message 1 ')), self.out)
                # out of the room it goes on, and off again in one
                self.assertEqual(self.switched('switch-on alone;room on;switch-on alone;switch-off alone'),
                                 [('alone', 1, 0), ('alone', 1, 0), ('alone', 1, 0)])
                self.assertEqual(self.on(), set())

    def test_a_room_that_opens_while_the_switch_is_under_way(self):
        for form in ({}, {'script': 'main.lua'}):
            with self.subTest(form):
                put(self.root / 'alone', dict(said('1', True, **form), **{'main.lua': b'return {}'}))
                put(self.root / 'shared', dict(said('1', False, **form), **{'main.lua': b'return {}'}))
                self.assertEqual(self.switched('room late;switch-on alone;room late;switch-on shared;switch-off shared'),
                                 [('alone', 0, ROOM), ('shared', 1, 0), ('shared', 1, 0)])
                self.assertEqual(self.on(), set())

    def test_an_update_in_a_room(self):
        def have(room, on=True, new=True):
            """1.0 is on in this run, which didn't start with it; 1.1 comes in a room or in none."""
            for p in list(self.root.iterdir()):
                base.shutil.rmtree(p) if p.is_dir() else p.unlink()
            self.library(hosted('core', '1.0', said('1.0', False)))
            self.run_game('install core' + (';switch-on core' if on else ''))
            self.library(hosted('core', '1.1', said('1.1', new)))
            self.run_game(f'room {room};install core')
            return self.version('core')
        self.assertEqual(have('off'), '1.1')
        self.assertEqual(have('on', new=False), '1.1')
        self.assertEqual(have('on', on=False), '1.1')   # off: nothing starts, and its switch is refused
        self.assertEqual(have('on'), '1.0')
        self.assertEqual(self.on(), {'core'})
        self.assertEqual(self.start_with(), ['waits core 1.1 0 11.0 0 on 1'])
        self.assertEqual((self.version('core'), self.leftovers()), ('1.1', []))

    def test_the_way_back_in_a_room(self):
        for v, never in (('1.0', True), ('1.1', False)):
            self.library(hosted('core', v, said(v, never)))
            self.run_game('install core')
        self.run_game('switch-on core;room on;back core')
        self.assertEqual(self.version('core'), '1.1')
        self.run_game('unwait core;back core')
        self.assertEqual(self.version('core'), '1.0')


def load_tests(loader, tests, pattern):
    """Not the library's and the journal's own, which Room has from them."""
    return unittest.TestSuite(Room(name) for name in vars(Room) if name.startswith('test_'))


if __name__ == '__main__':
    unittest.main()
