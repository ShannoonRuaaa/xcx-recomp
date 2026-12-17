"""runtime/coop_link.c through tests/coop_link_check.c: the encrypted link between two co-op members, both ends in one
process. Messages of every size; another secret, generation or pair is refused; altered, repeated and forged
datagrams; no answer; a lost last flight; networks that lose, repeat, alter and reorder; noise. No game files.

    python tests/coop_link_test.py      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                            one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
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


class CoopLink(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'coop_link'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('coop_link_check.exe' if os.name == 'nt' else 'coop_link_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        include = [f'-I{d}' for d in mbedtls_units.INCLUDES]
        warn = ['-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions']
        ours = [ROOT / 'runtime' / 'coop_link.c', ROOT / 'tests' / 'coop_link_check.c']
        for opt in ('-O0', '-O2'):
            # ours with every warning an error; the library's files are as they came, warnings included
            runs = [(src, warn + [f'-I{ROOT / "runtime"}']) for src in ours] + \
                   [(src, ['-w']) for src in mbedtls_units.units()]
            compile_one = lambda run: subprocess.run([cc, opt, '-std=gnu11', *run[1], *include, '-c', str(run[0]),
                                                      '-o', str(work / (run[0].stem + '.o'))], check=True, env=env)
            with ThreadPoolExecutor(max_workers=os.cpu_count() or 1) as pool:
                list(pool.map(compile_one, runs))
            subprocess.run([cc, *(str(work / (src.stem + '.o')) for src, _ in runs), '-o', str(exe)], check=True,
                           env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            print(opt, r.stdout.splitlines()[-1])


if __name__ == '__main__':
    unittest.main()
