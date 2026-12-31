"""The co-op game adapter and the provider under the game's own play session (runtime/coop_game.c, coop_provider.c,
coop_topic.c, coop_start.c, coop_players.c, coop_guest.c) through tests/coop_game_check.c. The game's functions they call are stand-ins
of the check, and the other members are its messages, up to three beside this game: a session starts once another world
is up, or as a joiner once the host's session is; each member is shown as its station; packets keep their order and
wait for a station that is not shown yet; what the game sends goes to the station it names; the session messages'
value is repeated until it is answered; the session ends with the room, with a start that fails and when the game
closes it, and gives back what it allocated. The players' part: each other player gets a party entry of its own, highest
free one first; the member that stood there is away meanwhile, stays in the save's party list, and is back at the end;
a character is asked for once; an online mission's own records stay here. A partner's mustache and beard go on the
model of that member's character and on no other. A level gained in the session reaches the character that shows its
player or companion. No game files.

    python tests/coop_game_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                            one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class CoopGame(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'coop_game'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('coop_game_check.exe' if os.name == 'nt' else 'coop_game_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        rt = ROOT / 'runtime'
        # the check includes coop_game.c and coop_provider.c itself
        sources = [ROOT / 'tests' / 'coop_game_check.c', rt / 'coop_topic.c', rt / 'coop_start.c',
                   rt / 'coop_players.c', rt / 'coop_guest.c', rt / 'coop_world.c',
                   rt / 'coop_lift.c', rt / 'coop_enemies.c', rt / 'coop_bosses.c', rt / 'coop_facial.c']
        for opt in ('-O0', '-O2'):
            # the layout the release build of the runtime has: an address it doesn't know fails here too
            subprocess.run([cc, opt, '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wno-unused-function',
                            '-I', str(ROOT / 'tools' / 'runtime-layout'), '-I', str(rt), *map(str, sources),
                            *([] if os.name == 'nt' else ['-lm']), '-o', str(exe)], check=True, env=env, cwd=ROOT)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            print(opt, r.stdout.splitlines()[-1])


if __name__ == '__main__':
    unittest.main()
