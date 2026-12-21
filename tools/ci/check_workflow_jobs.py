#!/usr/bin/env python3
"""Gate: a pull request's branch runs every job the base branch's workflow defines.

GitHub runs the workflow file from the pull request's own head. A branch whose last commit predates a job therefore
runs a workflow that does not contain that job and reports green without it - which is how a pull request merged
with no acceptance job at all, because its branch was cut before that job existed.

This check runs from the base branch's definition (on: pull_request_target), so the check itself is current even
when the branch is old. It compares job ids, not the whole file: a branch may change a job, it may not lose one.

Run: check_workflow_jobs.py --base <sha> [--head HEAD] [--self-test]
"""
import argparse
import subprocess
import sys

import yaml

WORKFLOWS = ".github/workflows"
# A workflow may be removed on purpose - one was: a guard that could not start. A removal is allowed only when
# it is written down here with its reason, so the record survives and the next reader is not left guessing.
REMOVALS = "tools/ci/workflow_removals.txt"


def jobs_of(text):
    try:
        data = yaml.safe_load(text)
    except yaml.YAMLError:
        return None
    if not isinstance(data, dict):
        return None
    jobs = data.get("jobs")
    return set(jobs) if isinstance(jobs, dict) else set()


def files_at(rev):
    out = subprocess.run(["git", "ls-tree", "--name-only", f"{rev}:{WORKFLOWS}"],
                         capture_output=True, text=True)
    if out.returncode != 0:
        return []
    return [f for f in out.stdout.split() if f.endswith((".yml", ".yaml"))]


def text_at(rev, name):
    out = subprocess.run(["git", "show", f"{rev}:{WORKFLOWS}/{name}"], capture_output=True, text=True)
    return out.stdout if out.returncode == 0 else None


def removals_at(rev):
    """{workflow file: reason} for the removals this branch records."""
    out = subprocess.run(["git", "show", f"{rev}:{REMOVALS}"], capture_output=True, text=True)
    if out.returncode != 0:
        return {}
    found = {}
    for line in out.stdout.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        name, _, reason = line.partition("|")
        name, reason = name.strip(), reason.strip()
        if name and reason:
            found[name] = reason
    return found


def compare(base, head):
    problems, notes = [], []
    removed = removals_at(head)
    for name in sorted(files_at(base)):
        base_jobs = jobs_of(text_at(base, name) or "")
        if not base_jobs:
            continue
        head_text = text_at(head, name)
        if head_text is None:
            if name in removed:
                notes.append(f"{name}: removed on purpose - {removed[name]}")
                continue
            problems.append(f"{name}: the branch does not have this workflow at all, so none of its "
                            f"{len(base_jobs)} job(s) run: {', '.join(sorted(base_jobs))}. If the removal is "
                            f"deliberate, record it in {REMOVALS} with its reason.")
            continue
        head_jobs = jobs_of(head_text)
        if head_jobs is None:
            problems.append(f"{name}: the branch's copy cannot be read as a workflow, so its jobs cannot be compared")
            continue
        missing = sorted(base_jobs - head_jobs)
        if missing:
            problems.append(f"{name}: the branch does not run {len(missing)} job(s) the base branch has: "
                            f"{', '.join(missing)}. The branch predates them: merge the base branch in and wait for "
                            f"a green run on the new head.")
        else:
            notes.append(f"{name}: all {len(base_jobs)} job(s) present")
    return problems, notes


BAD_OLD = "on: push\njobs:\n  linux:\n    runs-on: ubuntu-24.04\n"
BAD_NEW = "on: push\njobs:\n  linux:\n    runs-on: ubuntu-24.04\n  acceptance:\n    runs-on: windows-2025\n"


def self_test():
    cases = [(BAD_OLD, BAD_NEW, True, "a branch without the newer job is refused"),
             (BAD_NEW, BAD_NEW, False, "the same job list passes"),
             (BAD_NEW, BAD_OLD, False, "a branch that adds a job passes: only a lost job is refused")]
    for head_text, base_text, want_problem, why in cases:
        base, head = jobs_of(base_text), jobs_of(head_text)
        missing = sorted(base - head) if (base and head) else []
        if bool(missing) != want_problem:
            print(f"self-test FAILED: {why}: missing={missing}")
            return 1
        print(f"self-test ok: {why}")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base")
    ap.add_argument("--head", default="HEAD")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    if not a.base:
        ap.error("--base is required")
    problems, notes = compare(a.base, a.head)
    for n in notes:
        print(f"check_workflow_jobs: {n}")
    if problems:
        for p in problems:
            print(f"check_workflow_jobs: {p}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
