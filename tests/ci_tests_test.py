"""tools/ci_tests.py: every test runs exactly once, only those in TOGETHER run at the same time, their names exist, the
shares of --shard hold every test once, and an error in the runner itself ends the run. No game files.

    python tests/ci_tests_test.py -v
"""
import argparse
import re
import sys
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import ci_tests  # noqa: E402


class CiTests(unittest.TestCase):
    def test_names_exist(self):
        self.assertEqual(set(ci_tests.TOGETHER) - {t[0][0] for t in ci_tests.TESTS}, set())

    def test_run_all(self):
        lock, active, beside, ran = threading.Lock(), [], set(), []

        def run(cmd, timeout):
            with lock:
                active.append(cmd[0])
                ran.append(cmd)
                if len(active) > 1:
                    beside.update(active)
            time.sleep(0.005)
            with lock:
                active.remove(cmd[0])
            return 0, '', 0.0

        every = sorted(t[0] for t in ci_tests.TESTS)
        with mock.patch.object(ci_tests, 'run', run):
            for jobs in (1, 4):
                ran.clear()
                self.assertEqual(sorted(t[0] for t, _ in ci_tests.run_all(ci_tests.TESTS, jobs, 1)), every)
                self.assertEqual(sorted(ran), every)
                self.assertLessEqual(beside, set(ci_tests.TOGETHER) if jobs > 1 else set())

    def test_shards(self):
        self.assertEqual(set(ci_tests.SECONDS) - {t[0][0] for t in ci_tests.TESTS}, set())
        self.assertEqual(set(ci_tests.SECONDS) & set(ci_tests.TOGETHER), set())
        for plat in ('linux', 'win32'):
            tests = [t for t in ci_tests.TESTS if plat in t[1] and t[0][0] not in ci_tests.TOGETHER]
            every = [t for t in tests if t[0][0] in ci_tests.EVERY_SHARD]
            self.assertTrue(every)
            for count in (1, 2, 3, 7):
                shares = [ci_tests.shard(tests, n, count, plat) for n in range(1, count + 1)]
                once = [t for s in shares for t in s if t not in every]
                self.assertEqual(sorted(t[0] for t in once), sorted(t[0] for t in tests if t not in every))
                for s in shares:
                    self.assertEqual([t for t in s if t in every], every)
                    self.assertEqual(s, [t for t in tests if t in s])     # in the order of TESTS

    def test_shard_arg(self):
        self.assertEqual(ci_tests.shard_arg('2/3'), (2, 3))
        for bad in ('0/3', '4/3', '3', '1/', 'a/b', '1/0', '-1/3'):
            with self.assertRaises(argparse.ArgumentTypeError):
                ci_tests.shard_arg(bad)

    def test_workflow_runs_every_share(self):
        text = (ROOT / '.github' / 'workflows' / 'pr-checks.yml').read_text(encoding='utf-8')
        jobs = re.findall(r'- \{runner: (\S+), part: (\w+)(?:, shard: (\d+)/(\d+))?\}', text)
        for runner in ('ubuntu-24.04', 'windows-2025'):
            mine = [j[1:] for j in jobs if j[0] == runner]
            self.assertIn(('together', '', ''), mine)
            alone = [(int(n), int(count)) for part, n, count in mine if part == 'alone']
            self.assertEqual(sorted(alone), [(n, len(alone)) for n in range(1, len(alone) + 1)])
            self.assertTrue(alone)

    def test_runner_error(self):
        with mock.patch.object(ci_tests, 'run', side_effect=OSError('no process')):
            for names in ci_tests.TOGETHER[:1], ['tests/installer_test.py']:
                with self.assertRaises(OSError):
                    list(ci_tests.run_all([t for t in ci_tests.TESTS if t[0][0] in names], 2, 1))


if __name__ == '__main__':
    unittest.main()
