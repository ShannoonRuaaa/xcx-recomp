"""runtime/coop_transport.c through tests/coop_transport_check.c: the co-op transport on its two backends, with real UDP
sockets on 127.0.0.1 and real threads. Four games in one process join a room, send each other messages of every size
class (split and joined), and leave; a message to all; the packet budget per pass; what the hub drops, seen from the
receiving game; a member that leaves, one that falls silent and a hub that never answers; a game that does not poll
while it loads; a queue that overflows; a second room on the same port. On dtls also another secret, a member that
lies about who it is, someone on the way who reads, repeats and makes up datagrams, networks that lose and reorder,
a cut between two members, and a creator that falls silent. No game files.

    python tests/coop_transport_test.py   (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                            one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import re
import shutil
import subprocess
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import mbedtls_units  # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def symbolized(cc, exe, out):
    """The check's output, with the function and line after each `exe+0x...` of a crash report when a symbolizer is
    found beside clang or on PATH (llvm-symbolizer, else addr2line); as it was without one."""
    offsets = re.findall(r'exe\+(0x[0-9a-f]+)', out)
    tool = next((t for t in (shutil.which('llvm-symbolizer', path=str(Path(cc).parent)), shutil.which('llvm-symbolizer'),
                             shutil.which('addr2line')) if t), None)
    if not offsets or not tool:
        return out
    if os.name == 'nt':
        # A PE file's offsets count from its image base, which the symbolizers want added
        base = 0x140000000
        with open(exe, 'rb') as f:
            head = f.read(1024)
        pe = int.from_bytes(head[0x3c:0x40], 'little')
        if head[pe:pe + 4] == b'PE\0\0' and head[pe + 24:pe + 26] == b'\x0b\x02':
            base = int.from_bytes(head[pe + 48:pe + 56], 'little')
    else:
        base = 0
    # A return address is the instruction after the call: one byte back names the call's own line
    addrs = [hex(int(o, 16) + base - (i > 0)) for i, o in enumerate(offsets)]
    args = [tool, '--obj', str(exe), '-f', '-C', '--output-style=GNU'] if 'llvm' in Path(tool).name else \
        [tool, '-e', str(exe), '-f', '-C']
    r = subprocess.run(args + addrs, capture_output=True, text=True, timeout=120)
    lines = r.stdout.split('\n')
    places = [f'{lines[2 * i]} {lines[2 * i + 1]}' for i in range(min(len(addrs), len(lines) // 2))]
    return out + '\n' + '\n'.join(f'  {o}: {p}' for o, p in zip(offsets, places))


class CoopTransport(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'coop_transport'
        work.mkdir(parents=True, exist_ok=True)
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
        sources = [ROOT / 'tests' / 'coop_transport_check.c', rt / 'coop_transport.c', rt / 'coop_hub.c',
                   rt / 'coop_wire.c', rt / 'platform' / 'udp.c', rt / 'platform' / plat, rt / 'platform' / 'common.c']
        sources.append(rt / 'coop_link.c')
        library = mbedtls_units.build(cc, work, env)
        include = [f'-I{d}' for d in mbedtls_units.INCLUDES]
        exes = {opt: work / f'coop_transport_check{opt}{".exe" if os.name == "nt" else ""}' for opt in ('-O0', '-O2')}
        for opt, exe in exes.items():
            # -g: a crash report names functions and lines (symbolized)
            subprocess.run([cc, opt, '-g', '-std=gnu11', '-Wall', '-Wno-unused-function', '-I', str(rt),
                            *include, *map(str, sources), *library, '-o', str(exe), *libs],
                           check=True, env=env, cwd=ROOT)
        # The four runs go side by side once both are built: each mostly waits for its own timers, on ports of its own.
        runs = [(opt, backend) for opt in exes for backend in ('loopback', 'dtls')]
        with ThreadPoolExecutor(len(runs)) as pool:
            done = [pool.submit(subprocess.run, [str(exes[opt]), backend], capture_output=True, text=True, env=env,
                                timeout=600) for opt, backend in runs]
        for (opt, backend), run in zip(runs, done):
            with self.subTest(opt=opt, backend=backend):
                r = run.result()    # raises here when this run timed out; the others still report
                self.assertEqual(r.returncode, 0, symbolized(cc, exes[opt], r.stdout) + r.stderr)
                print(opt, r.stdout.splitlines()[-1])


if __name__ == '__main__':
    unittest.main()
