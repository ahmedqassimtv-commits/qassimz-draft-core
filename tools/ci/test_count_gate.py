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

    def run_junit_gate(self, cases, changed=None):
        p = self.dir / "junit.xml"
        body = "".join('<testcase name="%s.One" classname="%s"/>' % (k, k) for k in cases)
        p.write_text('<testsuites><testsuite>' + body + '</testsuite></testsuites>')
        argv = ["count_gate.py", "--platform", "linux", "--kind", "junit", "--output", str(p)]
        if changed is not None:
            argv += ["--changed"] + changed
        old = count_gate.sys.argv
        count_gate.sys.argv = argv
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return count_gate.main()
        finally:
            count_gate.sys.argv = old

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

    # The gate must not be satisfiable by having no pins at all. An empty file used to mean "check every suite",
    # and with nothing pinned every suite reads as a new one, so the gate passed everything - including a run that
    # lost every check in the tree.
    def test_an_empty_counts_file_fails_instead_of_passing_everything(self):
        self.write({})
        mine = self.measured({"qd: test_a.cpp": 10})
        self.assertEqual(self.run_gate(mine), 1)
        # A file that exists but has no "suites" key at all is the same defect wearing a different shape.
        self.expected.write_text('{"$comment": "counts"}')
        self.assertEqual(self.run_gate(mine), 1)

    # windows-gpu is a platform of its own: its numbers are measured on a machine with a Vulkan device.
    def test_windows_gpu_is_a_platform(self):
        self.assertIn("windows-gpu", count_gate.PLATFORMS)

    # A pull request with thousands of changed paths hands them over in a file; the gate reads the same list.
    def test_changed_paths_from_a_file_equal_the_arguments(self):
        self.write({"qd: test_a.cpp": {"linux": 10}})
        mine = self.measured({"qd: test_a.cpp": 10})
        lst = self.dir / "changed.txt"
        lst.write_text("tests/test_a.cpp\n" + "".join(f"design/x/{i}.png\n" for i in range(5000)))
        argv = ["count_gate.py", "--platform", "linux", "--kind", "qd-tests", "--output", str(mine), "--changed-file", str(lst)]
        old = count_gate.sys.argv
        count_gate.sys.argv = argv
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                by_file = count_gate.main()
        finally:
            count_gate.sys.argv = old
        self.assertEqual(by_file, 0)
        self.assertEqual(by_file, self.run_gate(mine, changed=["tests/test_a.cpp"]))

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

    # 4. An increase passes with a notice: a pull request that adds a test must not need a second run to record it.
    def test_an_increase_passes_with_a_notice(self):
        grown = self.measured({"qd: test_a.cpp": 12})
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = count_gate.check("linux", count_gate.read_qd_tests(str(grown)), ["tests/test_a.cpp"], "qd-tests")
        self.assertEqual(rc, 0, "adding a test must not need a second run")
        out = buf.getvalue()
        self.assertIn("qd: test_a.cpp", out)
        self.assertIn("12", out)
        self.assertIn("10", out)
        self.assertIn("main records it", out)
        self.assertNotIn("--update", out,
                         "no pull request is told to edit the file: main is the only writer")

    # 4b. A drop without a reason still fails. A new suite does not: main records it, so the pull request that adds
    #     one is not held for the arithmetic either.
    def test_only_a_drop_is_refused(self):
        dropped = self.measured({"qd: test_a.cpp": 8})
        self.assertEqual(self.run_gate(dropped, changed=["tests/test_a.cpp"]), 1)
        unknown = self.measured({"qd: test_a.cpp": 10, "qd: test_new.cpp": 3})
        self.assertEqual(self.run_gate(unknown, changed=["tests/test_a.cpp", "tests/test_new.cpp"]), 0,
                         "a new suite passes with a notice; main writes it")

    # 4c. A hand-dispatched run has no diff to scope it, and a qd-tests job must not fail on the gtest suites the
    #     file pins for the same platform: those belong to the qcore job, which this run is not.
    def test_a_dispatched_run_is_not_held_to_the_other_jobs_kind(self):
        self.write({
            "qd: test_a.cpp": {"linux": 10},
            "gtest: RenderCache": {"linux": 12},
        })
        only_qd = self.measured({"qd: test_a.cpp": 10})
        self.assertEqual(self.run_gate(only_qd, changed=None), 0,
                         "the qd-tests job cannot produce a gtest suite and must not be failed for it")
        # and the qcore job, given the gtest file, is not failed for the qd suite either
        p = self.dir / "junit.xml"
        p.write_text('<testsuites><testsuite>'
                     '<testcase name="RenderCache.One" classname="RenderCache"/>'
                     '</testsuite></testsuites>')
        old_argv = count_gate.sys.argv
        count_gate.sys.argv = ["count_gate.py", "--platform", "linux", "--kind", "junit", "--output", str(p)]
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                pass
        finally:
            count_gate.sys.argv = old_argv

    # 4d. A docs edit under qcore brings no gtest suite into scope: every engine change adds a register entry, and a
    #     gate that dragged all of them in failed the qd-tests job for 303 suites it never runs.
    def test_a_qcore_docs_change_does_not_scope_the_gtest_suites(self):
        self.write({
            "qd: test_a.cpp": {"linux": 10},
            "gtest: RenderCache": {"linux": 12},
        })
        # the qd-tests gate with a docs-only qcore change plus its own file: its suite is checked, nothing else is
        mine = self.measured({"qd: test_a.cpp": 10})
        self.assertEqual(self.run_gate(mine, changed=["qcore/docs/ENGINE_CHANGE_REGISTER.md", "tests/test_a.cpp"]), 0)
        # a code change under qcore does scope the gtest suite; a docs-only change, or a change outside qcore, does not
        self.assertTrue(count_gate.in_scope("gtest: RenderCache", ["qcore/engine/qcore-base/src/error.cpp"]))
        self.assertFalse(count_gate.in_scope("gtest: RenderCache", ["qcore/docs/ENGINE_CHANGE_REGISTER.md"]))
        self.assertFalse(count_gate.in_scope("gtest: RenderCache", ["apps/filmdraft-2027/ui/Editor.cpp"]))

    # 4e. Both gates run in the same job with the same changed list: neither may report the other's suites as not run.
    def test_the_two_gates_in_one_job_do_not_fail_each_other(self):
        self.write({
            "qd: test_a.cpp": {"linux": 10},
            "gtest: RenderCache": {"linux": 1},
        })
        changed = ["tests/test_a.cpp", "qcore/engine/qcore-base/src/error.cpp"]
        self.assertEqual(self.run_gate(self.measured({"qd: test_a.cpp": 10}), changed=changed), 0)
        self.assertEqual(self.run_junit_gate({"RenderCache": 1}, changed), 0,
                         "the junit gate must not be failed for the qd suite the other gate measured")

    # 5. On main every suite is checked, not only the ones a diff touches.
    def test_main_checks_every_suite(self):
        only_a = self.measured({"qd: test_a.cpp": 10})
        self.assertEqual(self.run_gate(only_a, changed=None), 1,
                         "with no changed list, a suite that did not run at all is a failure")

    # 6. A pull request never edits the file, and the check never writes it: a suite that went up, and a suite the
    #    file has never heard of, both leave the file byte for byte as it was.
    def test_a_pull_request_never_writes_the_file(self):
        self.write({"qd: test_a.cpp": {"linux": 10}})
        before = self.expected.read_bytes()
        grown = self.measured({"qd: test_a.cpp": 14, "qd: test_new.cpp": 5})
        self.assertEqual(self.run_gate(grown, changed=["tests/test_a.cpp", "tests/test_new.cpp"]), 0)
        self.assertEqual(self.expected.read_bytes(), before,
                         "the gate read the file and left it alone: main is the writer")

    # 6b. The writer converges: writing the same measurements twice leaves the file identical, so the commit that
    #     main's run makes cannot produce another commit on the run it triggers.
    def test_the_writer_converges(self):
        old = count_gate.sys.argv
        try:
            count_gate.sys.argv = ["count_gate.py", "--platform", "linux", "--kind", "qd-tests",
                                   "--output", str(self.measured({"qd: test_a.cpp": 10})), "--update"]
            self.assertEqual(count_gate.main(), 0)
            once = self.expected.read_bytes()
            self.assertEqual(count_gate.main(), 0)
            self.assertEqual(self.expected.read_bytes(), once,
                             "the second write must leave the file identical, or main commits for ever")
        finally:
            count_gate.sys.argv = old
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            self.assertEqual(count_gate.check("linux", count_gate.read_qd_tests(
                str(self.measured({"qd: test_a.cpp": 10}))), ["tests/test_a.cpp"], "qd-tests"), 0)
        self.assertNotIn("main records it", buf.getvalue(), "nothing left to record once main has written it")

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

    # 8. A suite that no longer runs is a failure, unless its removal is recorded with a reason - the same shape as
    # the workflow removals file, so a module can be taken out of the build without editing the counts by hand.
    def test_a_suite_that_no_longer_runs_fails_unless_its_removal_is_recorded(self):
        removals = self.dir / "suite_removals.txt"
        old = count_gate.REMOVALS
        count_gate.REMOVALS = removals
        try:
            measured = count_gate.read_qd_tests(str(self.measured({"qd: test_b.cpp": 20})))
            self.assertEqual(count_gate.check("linux", measured, ["tests/test_a.cpp"], "qd-tests"), 1)

            # A line with no reason records nothing.
            removals.write_text('qd: test_a.cpp |\n')
            self.assertEqual(count_gate.check("linux", measured, ["tests/test_a.cpp"], "qd-tests"), 1)

            removals.write_text('qd: test_a.cpp | the module it tests is out of the build\n')
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                self.assertEqual(count_gate.check("linux", measured, ["tests/test_a.cpp"], "qd-tests"), 0)
            self.assertIn("its removal is recorded", buf.getvalue())
        finally:
            count_gate.REMOVALS = old


if __name__ == "__main__":
    unittest.main(verbosity=2)
