"""runtime/update_check.c: the in-game update check's data layer (JSON reader, version compare, release filtering,
skip, critical marker, digests, launcher refusal, due logic, state file, the last check's outcome and its reason, the
one-minute limit on Check now and its hour after the rate limit), and runtime/mod_fetch.c's reading of response headers
(tests/mod_fetch_check.c).

tests/update_check_check.c includes the runtime file, stubs the settings and the download, and reads the hand-written
release list in tests/update_check/feed.json. Needs clang (MSYS2 UCRT64, or XCX_CLANG=<path>, or Setup's llvm).
"""
import http.server
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
class UpdateCheck(unittest.TestCase):
    def test_update_check(self):
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        with tempfile.TemporaryDirectory() as td:
            t = Path(td)
            exe = t / ('update_check_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                            f'-I{rt / "platform"}', str(ROOT / 'tests/update_check_check.c'),
                            str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
            work = t / 'work'
            work.mkdir()
            shutil.copy(ROOT / 'tests/update_check/feed.json', work / 'feed.json')
            r = subprocess.run([str(exe), str(work), str(work)], capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok ', r.stdout)
            print(r.stdout.strip())

    def fetch_exe(self, t, plain=False):
        """tests/mod_fetch_check.c built in t; plain: with a mod_fetch.c that takes http too, as no test server has a certificate Windows trusts."""
        check = ROOT / 'tests/mod_fetch_check.c'
        if plain:
            code = (ROOT / 'runtime/mod_fetch.c').read_text(encoding='utf-8')
            for a, b in ((' || u.nScheme != INTERNET_SCHEME_HTTPS', ''), ('WINHTTP_FLAG_SECURE);', '0);'), ('strncmp(url, "https://", 8)', 'strncmp(url, "http", 4)')):
                self.assertEqual(code.count(a), 1, a)
                code = code.replace(a, b)
            (t / 'mod_fetch.c').write_text(code, encoding='utf-8')
            text = check.read_text(encoding='utf-8').replace('"../runtime/mod_fetch.c"', '"mod_fetch.c"')
            check = t / 'mod_fetch_check.c'
            check.write_text(text, encoding='utf-8')
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt', '-lwinhttp'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':
            sdl = t / 'sdl'
            (sdl / 'SDL3').mkdir(parents=True)
            (sdl / 'SDL3' / 'SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (sdl / 'sdl_stub.c').write_text('#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
        exe = t / ('mod_fetch_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                        f'-I{rt / "platform"}', *stub, str(check),
                        str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
        return exe

    def test_fetch_headers(self):
        # runtime/mod_fetch.c's reading of response headers (status, rate limit) for the status window's reasons
        with tempfile.TemporaryDirectory() as td:
            r = subprocess.run([str(self.fetch_exe(Path(td)))], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok ', r.stdout)
            print(r.stdout.strip())

    def fetch(self, curl, max_, url='https://x.test/a.zip'):
        """A download through curl, a shell script whose $out is the file to write and whose $@ are its arguments: what
        mod_fetch says, the file (None: gone) and the arguments."""
        with tempfile.TemporaryDirectory() as td:
            t = Path(td)
            exe = self.fetch_exe(t)
            (t / 'bin').mkdir()
            fake = t / 'bin' / 'curl'
            fake.write_text('#!/bin/sh\nprintf \'%s\\n\' "$@" > "' + str(t / 'args') + '"\nfor a; do [ "$last" = -o ] && out=$a; last=$a; done\n' + curl)
            fake.chmod(0o755)
            env = dict(os.environ, PATH=f'{t / "bin"}:{os.environ["PATH"]}')
            r = subprocess.run([str(exe), url, str(t / 'got'), str(max_)], capture_output=True, text=True, timeout=60, env=env)
            got = (t / 'got').read_bytes() if (t / 'got').exists() else None
            return r.stdout.strip(), got, (t / 'args').read_text().splitlines()

    @unittest.skipUnless(os.name == 'nt' or shutil.which('curl'), 'needs curl')
    def test_a_stop_ends_a_wait(self):
        """A server that takes the connection and never says a word: stopping the download doesn't wait for a time limit."""
        with tempfile.TemporaryDirectory() as td, socket.create_server(('127.0.0.1', 0)) as silent:
            t = Path(td)
            url = f'https://127.0.0.1:{silent.getsockname()[1]}/a.zip'
            r = subprocess.run([str(self.fetch_exe(t)), url, str(t / 'got'), '100', '1000'], capture_output=True, text=True, timeout=90)
            said, ms, unreachable = r.stdout.strip().split('|')
            self.assertEqual((said, unreachable, (t / 'got').exists()), ('the download was stopped', '0', False))
            self.assertLess(int(ms), 5000)

    @unittest.skipUnless(os.name == 'nt', 'Linux downloads with curl')
    def test_transfers_on_windows(self):
        big = os.urandom(3 << 20) + b'end'

        class Server(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                what = self.path.strip('/')
                if what in ('gone', 'moved'):
                    self.send_response(404 if what == 'gone' else 302)
                    self.send_header('Location', '/big')
                    self.send_header('Content-Length', '0')
                    return self.end_headers()
                data = b'' if what == 'empty' else big
                self.send_response(200)
                if what != 'unsaid':
                    self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                try:
                    self.wfile.write(data[:len(data) // 2] if what in ('cut', 'stalled') else data)
                    self.wfile.flush()
                    if what == 'stalled':
                        over.wait(60)
                except OSError:
                    pass

        over = threading.Event()
        with tempfile.TemporaryDirectory() as td, http.server.ThreadingHTTPServer(('127.0.0.1', 0), Server) as server:
            threading.Thread(target=server.serve_forever, daemon=True).start()
            t = Path(td)
            exe = self.fetch_exe(t, plain=True)

            def get(what, max_=len(big), *stop):
                got = t / 'got'
                got.unlink(missing_ok=True)
                r = subprocess.run([str(exe), f'http://127.0.0.1:{server.server_port}/{what}', str(got), str(max_), *stop], capture_output=True, text=True, timeout=90)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                return r.stdout.strip(), got.read_bytes() if got.exists() else None

            try:
                for what, max_, said, data in (('big', len(big), 'saved', big), ('unsaid', len(big), 'saved', big), ('moved', len(big), 'saved', big), ('empty', 9, 'saved', b''),
                                               ('big', len(big) - 1, 'the file is larger than the library says', None), ('unsaid', len(big) - 1, 'the file is larger than the library says', None),
                                               ('gone', 9, 'the file is no longer at its link', None), ('cut', len(big), 'the download broke off', None)):
                    with self.subTest(what=what, max=max_):
                        self.assertEqual(get(what, max_), (said, data))
                said, data = get('stalled', len(big), '1000')
                self.assertEqual((said.split('|')[0], data), ('the download was stopped', None))
                self.assertLess(int(said.split('|')[1]), 5000)
            finally:
                over.set()
                server.shutdown()

    @unittest.skipIf(os.name == 'nt', 'Windows downloads without curl')
    def test_a_link_is_one_address(self):
        """curl takes [1-3] and {a,b} in an address as a pattern, and one mod's link as several downloads."""
        said, got, args = self.fetch('printf abc > "$out"\n', 3, 'https://x.test/mod[1-3]{a,b}.zip')
        self.assertEqual((said, got), ('saved', b'abc'))
        self.assertEqual((args[0], args[-1]), ('-q', 'https://x.test/mod[1-3]{a,b}.zip'))
        self.assertIn('--globoff', args)

    @unittest.skipIf(os.name == 'nt', 'Windows counts the bytes itself')
    def test_no_more_than_the_library_says(self):
        """A curl that takes a server's word for the length lets a longer file through: what arrived counts, while it still
        comes in and at its end."""
        big = 'the file is larger than the library says'
        self.assertEqual(self.fetch('printf abc > "$out"\n', 3)[:2], ('saved', b'abc'))
        self.assertEqual(self.fetch('printf abcd > "$out"\n', 3)[:2], (big, None))
        endless = 'n=0; while [ $n -lt 300 ]; do printf %01000d 0 >> "$out"; n=$((n + 1)); sleep 0.1; done\n'   # 30 s of it
        start = time.monotonic()
        self.assertEqual(self.fetch(endless, 5000)[:2], (big, None))
        self.assertLess(time.monotonic() - start, 25)


if __name__ == '__main__':
    unittest.main()
