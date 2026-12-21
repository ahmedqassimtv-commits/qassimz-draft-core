#!/usr/bin/env python3
"""Count gate: every test suite must produce the number of checks pinned for it in .github/expected_counts.json.

    count_gate.py --platform linux --kind qd-tests --output qd-tests.txt [--changed FILE ...] [--changed-file LIST]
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
the half of the old total that was worth keeping, made explicit instead of accidental.

No pull request edits the file. An increase, and a suite the file does not know yet, pass with a notice; the numbers
are written by main's own run with --update, from what that run measured, and committed by it. Two lanes adding a
test used to conflict on this file for a number the rule already allowed, and each conflict cost a run. With one
writer there is nothing to conflict with: a pull request is one run, and the file on main always says what main
measured last.
"""
import argparse
import json
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[2]
EXPECTED = ROOT / ".github" / "expected_counts.json"
# Suites that were deliberately taken out of the build, one per line as `suite | reason`. A module removed from the
# build takes its suites with it, and a suite that no longer runs cannot be measured: without a record of the
# removal the gate could only fail for ever, or the counts file would have to be edited by hand, which is exactly
# what it exists to prevent. Same shape as tools/ci/workflow_removals.txt.
REMOVALS = ROOT / "tools" / "ci" / "suite_removals.txt"

# windows-gpu is its own platform: a runner with a Vulkan device runs checks a GPU-less runner skips, so its
# numbers cannot be pinned against the plain windows ones. It had no count gate at all until 2026-12-21.
PLATFORMS = ("linux", "tsan", "asan", "windows", "windows-gpu")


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


def load_removals():
    """The suites whose removal is recorded, with the reason. A line without a reason records nothing."""
    out = {}
    if not REMOVALS.exists():
        return out
    for line in REMOVALS.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        key, _, reason = line.partition("|")
        if key.strip() and reason.strip():
            out[key.strip()] = reason.strip()
    return out


def check(platform, measured, changed, kind):
    expected = load_expected()
    removals = load_removals()
    if not expected:
        # An empty file used to mean "check every suite", which meant checking nothing: with no pins, every suite
        # reads as a new one and passes. A gate that pins no number cannot fail, so it is refused outright.
        print("count gate: .github/expected_counts.json has no suites: a gate that pins nothing passes everything, "
              "so this run fails. Restore the file from main; it is written by main's own run and never by hand.")
        return 1
    failures = []
    checked = 0
    for key in sorted(measured):
        if not in_scope(key, changed):
            continue
        checked += 1
        entry = expected.get(key)
        if entry is None:
            print(f"count gate {key}: a new suite, measured {measured[key]}: main records it")
            continue
        want = entry.get(platform)
        if want is None:
            print(f"count gate {key}: no {platform} count yet, measured {measured[key]}: main records it")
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
            print(f"count gate {key}: {measured[key]} checks, {want} pinned: tests were added. "
                  f"main records it; no pull request edits .github/expected_counts.json")
    # Suites the file expects that this run did not produce at all: only a failure when they are in scope.
    for key, entry in sorted(expected.items()):
        if key in measured or not in_scope(key, changed):
            continue
        if not key.startswith(prefix(kind)):
            continue  # another job's kind: this run cannot produce it, and is not the one that should
        if platform in entry:
            if key in removals:
                print(f"count gate {key}: did not run, its removal is recorded: {removals[key]}")
                continue
            failures.append(f"{key}: {entry[platform]} checks pinned, none measured: the suite did not run.")
    if failures:
        print(f"count gate: {len(failures)} suite(s) wrong on {platform}:")
        for f in failures:
            print("  -", f)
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
    # The same list read from a file, one path per line: a pull request that adds thousands of files (a design
    # package) does not fit on a Windows command line, which stops at 32767 characters.
    ap.add_argument("--changed-file")
    ap.add_argument("--update", action="store_true")
    a = ap.parse_args()
    measured = read_qd_tests(a.output) if a.kind == "qd-tests" else read_junit(a.output)
    if a.update:
        update(a.platform, measured)
        return 0
    changed = list(a.changed)
    if a.changed_file:
        changed += [l.strip() for l in pathlib.Path(a.changed_file).read_text(encoding="utf-8-sig").splitlines() if l.strip()]
    return check(a.platform, measured, changed, a.kind)


if __name__ == "__main__":
    sys.exit(main())
