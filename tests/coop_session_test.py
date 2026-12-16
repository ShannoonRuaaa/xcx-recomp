"""runtime/coop_session.c through tests/coop_session_check.c: the co-op session and roster. Most of it runs on a
transport that exists only in the test (a room with seats and queues, no sockets, threads or clock): three and four
games join, one joins late, members leave, are lost and are kicked, the creator leaves, a join is refused, callbacks
that leave or start the next session, a second generation in the same sessions with another creator, a creator that
is not peer 1, and transport events that break the contract. Then three sessions on the real transport's loopback
backend, two generations on one port. No game files.

    python tests/coop_session_test.py     (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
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


class CoopSession(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'coop_session'
        (work / 'sdl' / 'SDL3').mkdir(parents=True, exist_ok=True)
        # linux.c's one SDL call gets a declaration of its own, as in tests/crash_watch_test.py: no SDL package needed
        (work / 'sdl' / 'SDL3' / 'SDL_clipboard.h').write_text(
            '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *text);\n')
        exe = work / ('coop_session_check.exe' if os.name == 'nt' else 'coop_session_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
            plat = 'win32.c'
            libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32']
        else:
            plat = 'linux.c'
            libs = ['-lpthread', '-ldl', '-lm']
        rt = ROOT / 'runtime'
        # the game is left out: the check stubs the one call the platform file makes into it
        # the check includes coop_session.c itself
        sources = [ROOT / 'tests' / 'coop_session_check.c', rt / 'coop_transport.c', rt / 'coop_hub.c',
                   rt / 'coop_wire.c', rt / 'platform' / 'udp.c', rt / 'platform' / plat, rt / 'platform' / 'common.c']
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wno-unused-function', '-I', str(rt),
                            '-I', str(work / 'sdl'), *map(str, sources), '-o', str(exe), *libs],
                           check=True, env=env, cwd=ROOT)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=600)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            print(opt, r.stdout.splitlines()[-1])


if __name__ == '__main__':
    unittest.main()
