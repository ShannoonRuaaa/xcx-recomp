"""Where a run's log and crash.txt go (runtime/log_place.h, called by main.c log_open): the game's logs folder, also when
RecompLauncher starts the game with stderr in a file of its own, and beside that file for run_game.py and `2> file`.
Through tests/log_place_check.c, built with the real platform file of the system it runs on. No game files.

    python tests/log_place_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                            one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
from crash_watch_test import clang  # noqa: E402


class LogPlace(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                raise AssertionError('no clang (XCX_CLANG)')
            raise unittest.SkipTest('no clang')
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.dir = Path(tmp.name).resolve()
        cls.game, cls.away = cls.dir / 'game ü', cls.dir / 'launcher'   # the launcher keeps its logs elsewhere
        cls.game.mkdir()
        cls.away.mkdir()
        cls.env = {k: v for k, v in os.environ.items() if not k.startswith(('RECOMPLAUNCHER', 'XCX_'))}
        win = os.name == 'nt'
        if win:
            cls.env['PATH'] = str(Path(cc).parent) + os.pathsep + cls.env.get('PATH', '')
        cls.exe = cls.game / ('xcx.exe' if win else 'xcx')
        libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll'] if win else ['-lpthread', '-ldl', '-lm']
        built = cls.dir / cls.exe.name
        subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wno-unused-function', '-I', str(ROOT / 'runtime'),
                        str(ROOT / 'tests' / 'log_place_check.c'),
                        str(ROOT / 'runtime' / 'platform' / ('win32.c' if win else 'linux.c')), '-o', str(built), *libs],
                       check=True, env=cls.env, cwd=ROOT)
        built.rename(cls.exe)

    def place(self, stderr, mode=False, **env):
        """(what, folder) of a run whose stderr is a file (open for appending, as the launcher does it), a pipe or
        nothing."""
        out = self.dir / 'answer.txt'
        out.unlink(missing_ok=True)
        with open(self.away / 'output.log', 'ab') as f:
            to = {'file': f, 'pipe': subprocess.PIPE, 'nothing': subprocess.DEVNULL}[stderr]
            r = subprocess.run([str(self.exe), str(out), *(['mode'] if mode else [])], stdout=to, stderr=to,
                               env={**self.env, **env}, timeout=60)
        self.assertEqual(r.returncode, 0)
        what, _, folder = out.read_text(encoding='utf-8').partition(' ')
        return what, Path(folder) if folder else None

    def test_a_players_start_logs_in_the_game_folder(self):
        for stderr in ('pipe', 'nothing'):
            for env in ({}, {'RECOMPLAUNCHER': '1'}):
                with self.subTest(stderr=stderr, env=env):
                    self.assertEqual(self.place(stderr, **env), ('own', self.game / 'logs'))

    def test_the_launchers_own_file_does_not_take_the_log(self):
        self.assertEqual(self.place('file', RECOMPLAUNCHER='1'), ('own', self.game / 'logs'))

    def test_a_tools_file_is_the_log(self):
        self.assertEqual(self.place('file'), ('stderr', self.away))
        self.assertEqual(self.place('file', RECOMPLAUNCHER=''), ('stderr', self.away))

    def test_the_second_players_copy_keeps_its_folder(self):
        couch = self.dir / 'player2'
        for env in ({}, {'RECOMPLAUNCHER': '1'}):
            for stderr in ('file', 'pipe'):
                with self.subTest(stderr=stderr, env=env):
                    self.assertEqual(self.place(stderr, XCX_COUCH_DIR=str(couch), **env), ('own', couch / 'logs'))

    def test_a_run_that_is_no_game_writes_no_log(self):
        for env in ({}, {'RECOMPLAUNCHER': '1'}):
            with self.subTest(env=env):
                self.assertEqual(self.place('pipe', mode=True, **env), ('none', None))
                self.assertEqual(self.place('file', mode=True, **env), ('stderr', self.away))

    def test_the_game_asks_it(self):
        source = (ROOT / 'runtime' / 'main.c').read_text(encoding='utf-8')
        opened = re.search(r'\nstatic void log_open\(int game\) \{\n(.*?)\n\}\n', source, re.S).group(1)
        self.assertIn('log_place(game, dir, sizeof dir)', opened)
        self.assertNotIn('plat_stderr_path', opened)


if __name__ == '__main__':
    unittest.main()
