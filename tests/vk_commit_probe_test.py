"""Run with python tests/vk_commit_probe_test.py. Requires Clang and the Vulkan headers."""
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


class DeviceCommit(unittest.TestCase):
    def test_allocation_and_readings(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        env = dict(os.environ)
        env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        headers = subprocess.run([cc, '-E', '-x', 'c', '-'], input='#include <vulkan/vulkan.h>\n',
                                 text=True, capture_output=True, env=env)
        if headers.returncode and "'vulkan/vulkan.h' file not found" in headers.stderr:
            self.skipTest('Vulkan headers unavailable')
        headers.check_returncode()
        work = ROOT / "build" / "test" / "vk_commit_probe"
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ("check.exe" if os.name == "nt" else "check")
        subprocess.run([cc, "-Wall", "-I", "runtime",
                        "tests/vk_commit_probe_check.c", "-o", exe], cwd=ROOT, check=True, env=env)
        lines = subprocess.check_output([exe], text=True, env=env).splitlines()
        self.assertEqual(len(lines), 9)
        for line in lines[:6]:
            self.assertIn("commit unavailable", line)
        self.assertIn("-32.00 MiB", lines[6])
        for line in lines[6:8]:
            self.assertIn("no clear charge", line)
        self.assertIn("charge observed", lines[8])


if __name__ == "__main__":
    unittest.main()
