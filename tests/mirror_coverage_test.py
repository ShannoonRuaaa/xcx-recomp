"""Run with python tests/mirror_coverage_test.py. No GPU or game files required."""
import os
import shutil
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class MirrorCoverage(unittest.TestCase):
    def test_ranges(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        env = dict(os.environ)
        env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        work = ROOT / "build" / "test" / "mirror_coverage"
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ("check.exe" if os.name == "nt" else "check")
        subprocess.run([cc, "-Wall", "-I", "runtime",
                        "tests/mirror_coverage_check.c", "-o", exe], cwd=ROOT, check=True, env=env)
        subprocess.run([exe], check=True, env=env)


if __name__ == "__main__":
    unittest.main()
