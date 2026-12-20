#!/usr/bin/env python3
"""Conflict-marker gate: no tracked source file carries a merge conflict into a build.

A merge that reports a conflict is not finished until every conflicted file is resolved by name. One that is not
resolved does not fail politely: the compiler reads `<<<<<<< HEAD` and stops the whole build with "version control
conflict marker in file", and every job in the run goes red for a reason that has nothing to do with the change.

    check_conflict_markers.py [--self-test]

The marker is the seven-character line the merge leaves: the start marker, the end marker, and the separator between
them. A file has to carry the start and the end marker to fail - a document about merges may quote one of them, and a
separator alone is a line of text.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

START = b"<" * 7 + b" "
END = b">" * 7 + b" "
SEP = b"=" * 7
DIRS = ("engine", "sdk", "apps", "tests", "tools", "qcore", "draftui", "cmake", "installer")


def tracked(paths=None):
    out = subprocess.run(["git", "ls-files", "-z"], capture_output=True, check=True)
    for name in out.stdout.split(b"\0"):
        if not name:
            continue
        text = name.decode("utf-8", "replace")
        if not text.startswith(tuple(d + "/" for d in DIRS)):
            continue
        yield text


def scan(path):
    """(line number, line) of every marker line in one file, as (start, end, separator) lists."""
    data = Path(path).read_bytes()
    starts, ends, seps = [], [], []
    for number, line in enumerate(data.splitlines(), 1):
        if line.startswith(START):
            starts.append(number)
        elif line.startswith(END):
            ends.append(number)
        elif line.strip() == SEP:
            seps.append(number)
    return starts, ends, seps


def problems():
    out = []
    for path in tracked():
        starts, ends, seps = scan(path)
        if starts and ends:
            out.append(f"{path}:{starts[0]}: a merge conflict was committed ({len(starts)} start, {len(ends)} end"
                       + (f", {len(seps)} separator" if seps else "") + " marker lines)")
    return out


def self_test():
    with tempfile.TemporaryDirectory() as tmp:
        clean = Path(tmp) / "clean.cpp"
        clean.write_bytes(b"int main() { return 0; }\n")
        dirty = Path(tmp) / "dirty.cpp"
        dirty.write_bytes(b"int a;\n" + START + b"HEAD\nint b;\n" + SEP + b"\nint c;\n" + END + b"main\n")
        quoted = Path(tmp) / "quoted.md"
        quoted.write_bytes(b"The merge left " + START + b"HEAD in the file.\n")
        ok = (not scan(clean)[0] and not scan(quoted)[1] and scan(dirty)[0] and scan(dirty)[1])
        if not ok:
            print("self-test FAIL: the marker rule does not tell a clean file from a conflicted one")
            return 1
        print("self-test ok: a clean file passes, a file quoting one marker passes, a conflicted file fails")
        return 0


def main(argv):
    if argv[:1] == ["--self-test"]:
        return self_test()
    found = problems()
    if found:
        for line in found:
            print(line)
        print("resolve each conflicted file by name (git status lists them), then commit")
        return 1
    print("conflict markers: none in any tracked source file")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
