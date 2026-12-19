#!/usr/bin/env python3
"""Tests for tools/ci/count_gate.py - the properties that stop the gate thrashing.

Run: python3 tools/ci/test_count_gate.py
"""
import contextlib
import importlib.util
import io
import json
import pathlib
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("count_gate", HERE / "count_gate.py")
count_gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(count_gate)


class GateTest(unittest.TestCase):
    def setUp(self):
        self.dir = pathlib.Path(tempfile.mkdtemp())
        self.expected = self.dir / "expected_counts.json"
        self.write({
            "qd: test_a.cpp": {"linux": 10},
            "qd: test_b.cpp": {"linux": 20},
        })
        count_gate.EXPECTED = self.expected

    def write(self, suites, comment="counts"):
        lines = ['{', '  "$comment": ' + json.dumps(comment) + ',', '  "suites": {']
        items = sorted(suites.items())
        for i, (k, v) in enumerate(items):
            lines.append(f'    {json.dumps(k)}: {json.dumps(v)}' + ("," if i + 1 < len(items) else ""))
        lines += ["  }", "}"]
        self.expected.write_text("\n".join(lines) + "\n")

    def measured(self, suites):
        p = self.dir / "qd-tests.txt"
        p.write_text("\n".join(f"SUITE {k.split(': ')[1]} {v}" for k, v in suites.items()) + "\n10 checks, 0 failed\n")
        return p

    def run_gate(self, path, changed=None):
        argv = ["count_gate.py", "--platform", "linux", "--kind", "qd-tests", "--output", str(path)]
        if changed is not None:
            argv += ["--changed"] + changed
        old = count_gate.sys.argv
        count_gate.sys.argv = argv
        try:
            # Quiet: a test's synthetic block must never look like a real run's block in a CI log.
            with contextlib.redirect_stdout(io.StringIO()):
                return count_gate.main()
        finally:
            count_gate.sys.argv = old

    # 1. The thrash itself: a merge in another lane moves another suite's line, and this branch's suite is untouched.
    def test_a_merge_elsewhere_does_not_invalidate_this_branch(self):
        mine = self.measured({"qd: test_a.cpp": 10})
        self.assertEqual(self.run_gate(mine, changed=["tests/test_a.cpp"]), 0)
        # Another lane merges: its suite grows, the file changes, but not the line this branch is measured on.
        self.write({
            "qd: test_a.cpp": {"linux": 10},
            "qd: test_b.cpp": {"linux": 34},
        })
        self.assertEqual(self.run_gate(mine, changed=["tests/test_a.cpp"]), 0,
                         "a merge in another suite must not force this branch to re-measure")

    # 2. A suite added by a second, unmerged PR does not move the first PR's line at all.
    def test_a_suite_from_another_branch_does_not_touch_this_one(self):
        mine = self.measured({"qd: test_a.cpp": 10})
        before = self.expected.read_text()
        self.assertEqual(self.run_gate(mine, changed=["tests/test_a.cpp"]), 0)
        self.write({
            "qd: test_a.cpp": {"linux": 10},
            "qd: test_b.cpp": {"linux": 20},
            "qd: test_new.cpp": {"linux": 7},
        })
        self.assertEqual(self.run_gate(mine, changed=["tests/test_a.cpp"]), 0)
        # And the first PR's own line is byte-for-byte what it was: nothing about it moved.
        self.assertIn('"qd: test_a.cpp": {"linux": 10}', self.expected.read_text())
        self.assertNotEqual(before, self.expected.read_text())  # the other lane's line did change

    # 3. The property worth keeping from the old total: a suite may not lose checks silently.
    def test_a_touched_suite_cannot_lose_checks_without_a_reason(self):
        shrunk = self.measured({"qd: test_a.cpp": 8})
        self.assertEqual(self.run_gate(shrunk, changed=["tests/test_a.cpp"]), 1)
        self.write({
            "qd: test_a.cpp": {"linux": 10, "reason": "two checks moved to test_b.cpp"},
            "qd: test_b.cpp": {"linux": 22},
        })
        self.assertEqual(self.run_gate(shrunk, changed=["tests/test_a.cpp"]), 0,
                         "a written reason is what makes a drop acceptable")

    # 4. A failure tells the next person what to do.
    def test_the_failure_names_the_suite_the_numbers_and_the_command(self):
        grown = self.measured({"qd: test_a.cpp": 12})
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = count_gate.check("linux", count_gate.read_qd_tests(str(grown)), ["tests/test_a.cpp"])
        self.assertEqual(rc, 1)
        out = buf.getvalue()
        self.assertIn("qd: test_a.cpp", out)
        self.assertIn("12", out)
        self.assertIn("10", out)
        self.assertIn("--update", out)

    # 5. On main every suite is checked, not only the ones a diff touches.
    def test_main_checks_every_suite(self):
        only_a = self.measured({"qd: test_a.cpp": 10})
        self.assertEqual(self.run_gate(only_a, changed=None), 1,
                         "with no changed list, a suite that did not run at all is a failure")

    # 6. An empty or partial file can never merge: a suite this change touches that is not pinned is a failure,
    #    on a pull request exactly as on main.
    def test_a_touched_suite_that_is_not_pinned_fails_on_a_pull_request(self):
        self.write({"qd: test_a.cpp": {"linux": 10}})
        mine = self.measured({"qd: test_a.cpp": 10, "qd: test_new.cpp": 5})
        self.assertEqual(self.run_gate(mine, changed=["tests/test_a.cpp", "tests/test_new.cpp"]), 1,
                         "a new suite must be pinned in the same pull request that adds it")
        self.assertEqual(self.run_gate(self.measured({"qd: test_a.cpp": 10}), changed=["tests/test_a.cpp"]), 0)

    # 7. The generator writes one suite per line, so two lanes never edit the same line.
    def test_update_writes_one_suite_per_line(self):
        old = count_gate.sys.argv
        count_gate.sys.argv = ["count_gate.py", "--platform", "linux", "--kind", "qd-tests",
                               "--output", str(self.measured({"qd: test_a.cpp": 10})), "--update"]
        try:
            self.assertEqual(count_gate.main(), 0)
        finally:
            count_gate.sys.argv = old
        lines = [l for l in self.expected.read_text().splitlines() if l.strip().startswith('"qd: ')]
        # One line per suite: the one this run measured, and the other lane's, which is left exactly as it was.
        self.assertEqual(len(lines), 2)
        self.assertIn('"qd: test_b.cpp": {"linux": 20}', self.expected.read_text())
        self.assertEqual(json.loads(self.expected.read_text())["suites"]["qd: test_a.cpp"]["linux"], 10)


if __name__ == "__main__":
    unittest.main(verbosity=2)
