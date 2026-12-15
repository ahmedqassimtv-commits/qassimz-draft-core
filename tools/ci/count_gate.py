#!/usr/bin/env python3
"""Count gate: a CI job's test count must equal the pinned number in .github/expected_counts.json.

    count_gate.py <key> qd-tests <file with qd-tests output>
    count_gate.py <key> junit <ctest JUnit XML>

Fails when the count differs either way: fewer means tests vanished; more means the PR forgot to pin its new
tests. Either way, the PR updates expected_counts.json on purpose, and the reviewer sees it.
"""
import json, re, sys, pathlib
import xml.etree.ElementTree as ET

root = pathlib.Path(__file__).resolve().parents[2]
expected = json.loads((root / ".github" / "expected_counts.json").read_text())
key, kind, path = sys.argv[1], sys.argv[2], sys.argv[3]
text = pathlib.Path(path).read_text(errors="replace")

if kind == "qd-tests":
    m = re.findall(r"(\d+) checks, (\d+) failed", text)
    if not m:
        sys.exit(f"count gate: no qd-tests summary in {path}")
    count, failed = map(int, m[-1])
    if failed:
        sys.exit(f"count gate: {failed} qd-tests checks failed")
elif kind == "junit":
    tree = ET.parse(path)
    cases = tree.getroot().iter("testcase")
    count = 0
    bad = []
    for c in cases:
        count += 1
        if c.find("failure") is not None or c.find("error") is not None:
            bad.append(c.get("name"))
        if c.find("skipped") is not None and c.get("status") != "run":
            bad.append(c.get("name") + " (skipped)")
    if bad:
        sys.exit("count gate: failing or skipped tests: " + ", ".join(bad[:20]))
else:
    sys.exit(f"count gate: unknown kind {kind}")

want = expected.get(key)
if want is None:
    sys.exit(f"count gate: {key} is not pinned in .github/expected_counts.json")
print(f"count gate {key}: measured {count}, pinned {want}")
if count != want:
    sys.exit(f"count gate {key}: measured {count} != pinned {want}. "
             f"{'Tests disappeared.' if count < want else 'New tests: pin the new count in the same PR.'}")
