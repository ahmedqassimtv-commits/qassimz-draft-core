#!/usr/bin/env python3
"""Count gate: every test suite must produce the number of checks pinned for it in .github/expected_counts.json.

    count_gate.py --platform linux --kind qd-tests --output qd-tests.txt [--changed FILE ...]
    count_gate.py --platform linux --kind junit --output qcore-junit.xml [--changed FILE ...]
    count_gate.py --platform linux --kind qd-tests --output qd-tests.txt --update

Why per suite and not one total per platform: a single total means every merge anywhere rewrites the number every
open pull request is measured against, so each merge costs every other branch a full re-run. Keyed by suite, a
merge in another lane changes other lines and cannot move this one, and the gate only checks the suites a pull
request's own diff touches (all of them on main).

The file, one suite per line so two lanes never edit the same line:

    {
      "suites": {
        "qd: tests/test_edit_ops.cpp": {"linux": 42, "tsan": 40, "asan": 40, "windows": 42},
        "gtest: RenderCache": {"linux": 12, "tsan": 12, "asan": 12, "windows": 12,
                               "reason": "two cases moved to RenderCacheQueue"}
      }
    }

A suite may lower its count only with a "reason" beside it, which the gate prints when it accepts the drop: that is
the half of the old total that was worth keeping, made explicit instead of accidental. An increase passes with a
notice naming the suite, both numbers and the command that records it, so a pull request that adds a test does not
need a second run to be green; the file is brought up to date by --update, on a schedule rather than in the way of
the merge.
"""
import argparse
import json
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[2]
EXPECTED = ROOT / ".github" / "expected_counts.json"

PLATFORMS = ("linux", "tsan", "asan", "windows")


def suite_key(kind, name):
    return ("qd: " if kind == "qd-tests" else "gtest: ") + name


def prefix(kind):
    return "qd: " if kind == "qd-tests" else "gtest: "


def read_qd_tests(path):
    """Per-suite checks from qd-tests output: 'SUITE tests/test_x.cpp 42' lines, written by tests/test_main.cpp."""
    text = pathlib.Path(path).read_text(errors="replace")
    suites = {}
    for name, count in re.findall(r"^SUITE (\S+) (\d+)$", text, re.M):
        suites[suite_key("qd-tests", name)] = int(count)
    failed = re.findall(r"(\d+) checks, (\d+) failed", text)
    if failed and int(failed[-1][1]):
        sys.exit(f"count gate: {failed[-1][1]} checks failed")
    if not suites:
        sys.exit(f"count gate: no SUITE lines in {path} (does this build print them?)")
    return suites


def read_junit(path):
    """Per-suite counts from a ctest JUnit file: the gtest suite is the part of the case name before the first dot."""
    root = ET.parse(path).getroot()
    suites = {}
    for case in root.iter("testcase"):
        name = case.get("name") or ""
        suite = name.split(".")[0] if "." in name else (case.get("classname") or name)
        suites[suite_key("junit", suite)] = suites.get(suite_key("junit", suite), 0) + 1
        if case.find("failure") is not None or case.find("error") is not None:
            sys.exit(f"count gate: failing test {name}")
        if case.find("skipped") is not None and case.get("status") != "run":
            sys.exit(f"count gate: skipped test {name}")
    if not suites:
        sys.exit(f"count gate: no test cases in {path}")
    return suites


def load_expected():
    data = json.loads(EXPECTED.read_text())
    return data.get("suites", {})


def suite_source(key):
    """The file a suite's checks live in, for deciding whether a pull request's diff covers it."""
    return key.split(": ", 1)[1] if key.startswith("qd: ") else ""


def in_scope(key, changed):
    """A suite is in scope when the diff touches the file it lives in.

    A qd-tests suite is one source file, matched by name. A gtest suite lives somewhere under qcore, and a change
    there is only a reason to check it when the change is code or a test: every engine change is required to add an
    entry to qcore/docs/ENGINE_CHANGE_REGISTER.md, and a docs edit must not drag all 303 gtest suites into a gate
    that never runs them (run 50512514602: 304 suites wrong, 303 of them gtest, from one docs line).
    """
    if not changed:
        return True
    if key.startswith("gtest: "):
        return any(c.startswith("qcore/") and not c.startswith("qcore/docs/") and not c.endswith(".md")
                   for c in changed)
    src = suite_source(key)
    return any(c == src or c.endswith("/" + src) for c in changed)


def update(platform, measured):
    data = json.loads(EXPECTED.read_text())
    suites = data.setdefault("suites", {})
    for key in sorted(measured):
        entry = suites.get(key, {})
        entry[platform] = measured[key]
        suites[key] = entry
    # One suite per line: two lanes editing different suites never touch the same line.
    lines = ['{', '  "$comment": ' + json.dumps(data.get("$comment", "")), ',', '  "suites": {']
    items = sorted(suites.items())
    for i, (key, entry) in enumerate(items):
        body = ", ".join(f'"{k}": {json.dumps(v)}' for k, v in entry.items())
        lines.append(f'    {json.dumps(key)}: {{{body}}}' + ("," if i + 1 < len(items) else ""))
    lines += ["  }", "}"]
    EXPECTED.write_text("\n".join(lines) + "\n")
    shown = EXPECTED.relative_to(ROOT) if EXPECTED.is_relative_to(ROOT) else EXPECTED
    print(f"count gate: wrote {len(measured)} suites for {platform} into {shown}")


def merged_for(platform, measured):
    data = json.loads(EXPECTED.read_text())
    suites = dict(data.get("suites", {}))
    for key in measured:
        entry = dict(suites.get(key, {}))
        entry[platform] = measured[key]
        suites[key] = entry
    return suites


def render(suites):
    lines = ["{", '  "suites": {']
    items = sorted(suites.items())
    for i, (key, entry) in enumerate(items):
        body = ", ".join(f'"{k}": {json.dumps(v)}' for k, v in entry.items())
        lines.append(f'    {json.dumps(key)}: {{{body}}}' + ("," if i + 1 < len(items) else ""))
    lines += ["  }", "}"]
    return "\n".join(lines)


def check(platform, measured, changed, kind):
    expected = load_expected()
    if not expected:
        # Bootstrap guard: an empty file is checked against every suite, so it cannot be merged in that state.
        print("count gate: .github/expected_counts.json has no suites yet - checking every suite")
        changed = []
    failures = []
    checked = 0
    for key in sorted(measured):
        if not in_scope(key, changed):
            continue
        checked += 1
        entry = expected.get(key)
        if entry is None:
            failures.append(f"{key}: not pinned (measured {measured[key]}); "
                            f"run: python3 tools/ci/count_gate.py --platform {platform} --kind "
                            f"{'qd-tests' if key.startswith('qd: ') else 'junit'} --output <file> --update")
            continue
        want = entry.get(platform)
        if want is None:
            failures.append(f"{key}: no {platform} count pinned (measured {measured[key]}); "
                            f"run: python3 tools/ci/count_gate.py --platform {platform} --kind "
                            f"{'qd-tests' if key.startswith('qd: ') else 'junit'} --output <file> --update")
            continue
        if measured[key] == want:
            continue
        if measured[key] < want:
            reason = entry.get("reason")
            if reason:
                print(f"count gate {key}: lowered {want} -> {measured[key]}, accepted: {reason}")
                continue
            failures.append(f"{key}: {measured[key]} checks, {want} pinned: tests disappeared. "
                            f"Put them back, or add a \"reason\" beside this suite in "
                            f".github/expected_counts.json that says where they went.")
        else:
            # An increase passes with a notice. Requiring a second run to record it meant every pull request that
            # adds a test paid forty minutes for the arithmetic, and the file fell behind whenever nobody did.
            print(f"count gate {key}: {measured[key]} checks, {want} pinned: tests were added. Record it with: "
                  f"python3 tools/ci/count_gate.py --platform {platform} --kind "
                  f"{'qd-tests' if key.startswith('qd: ') else 'junit'} --output <file> --update")
    # Suites the file expects that this run did not produce at all: only a failure when they are in scope.
    for key, entry in sorted(expected.items()):
        if key in measured or not in_scope(key, changed):
            continue
        if not key.startswith(prefix(kind)):
            continue  # another job's kind: this run cannot produce it, and is not the one that should
        if platform in entry:
            failures.append(f"{key}: {entry[platform]} checks pinned, none measured: the suite did not run.")
    if failures:
        print(f"count gate: {len(failures)} suite(s) wrong on {platform}:")
        for f in failures:
            print("  -", f)
        if any("not pinned" in f or "new tests" in f for f in failures):
            print(f"count gate: the {platform} counts this run measured, to paste into .github/expected_counts.json:")
            print(render(merged_for(platform, measured)))
        return 1
    print(f"count gate {platform}: {checked} suite(s) match their pinned counts"
          f"{' (all of them)' if not changed else ' (the ones this change touches)'}")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--platform", required=True, choices=PLATFORMS)
    ap.add_argument("--kind", required=True, choices=("qd-tests", "junit"))
    ap.add_argument("--output", required=True)
    ap.add_argument("--changed", nargs="*", default=[])
    ap.add_argument("--update", action="store_true")
    a = ap.parse_args()
    measured = read_qd_tests(a.output) if a.kind == "qd-tests" else read_junit(a.output)
    if a.update:
        update(a.platform, measured)
        return 0
    return check(a.platform, measured, a.changed, a.kind)


if __name__ == "__main__":
    sys.exit(main())
