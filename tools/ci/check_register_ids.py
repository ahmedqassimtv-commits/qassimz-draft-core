#!/usr/bin/env python3
"""Register id gate: every REG-nnn in qcore/docs/ENGINE_CHANGE_REGISTER.md names one change only.

An id is given out once and never again (CLAUDE.md, order section 10.10). Draft Core once reused REG-261..267
because qassimz-core's bodies had no index rows (REG-275 records the repair). Three rules:
  - an id appears in at most one index row, and in at most one entry heading;
  - every entry heading has its index row (an id with a body but no row looks free, which is how it happened);
  - a Draft Core row (index only: Draft Core entries have no bodies) never shares an id with a body, which would
    be a qassimz-core change.

    check_register_ids.py [register path]      exit 0 pass, 1 fail
    check_register_ids.py --self-test
"""
import re
import sys
from collections import Counter
from pathlib import Path

DEFAULT = Path(__file__).resolve().parents[2] / "qcore" / "docs" / "ENGINE_CHANGE_REGISTER.md"
ROW = re.compile(r"^\| REG-(\d+) \|", re.M)
BODY = re.compile(r"^### REG-(\d+)\b", re.M)


def problems(text: str) -> list:
    out = []
    for kind, pattern in (("index row", ROW), ("entry heading", BODY)):
        for rid, n in sorted(Counter(pattern.findall(text)).items(), key=lambda x: int(x[0])):
            if n > 1:
                out.append(f"REG-{rid}: {n} {kind}s with the same id")
    rows = set(ROW.findall(text))
    for rid in sorted(set(BODY.findall(text)) - rows, key=int):
        out.append(f"REG-{rid}: an entry heading with no index row (the id looks free in the index)")
    for m in re.finditer(r"^\| REG-(\d+) \|[^|]*\|[^|]*Draft Core[^|]*\|", text, re.M):
        if re.search(rf"^### REG-{m.group(1)}\b", text, re.M):
            out.append(f"REG-{m.group(1)}: a Draft Core row reuses the id of a qassimz-core entry")
    if not ROW.findall(text):
        out.append("no index rows found: wrong file, or the table format changed")
    return out


def self_test() -> int:
    ok_text = "| REG-1 | a |\n| REG-2 | b |\n### REG-1 · x\n"
    cases = [("clean register passes", ok_text, 0),
             ("two rows with one id fail", ok_text + "| REG-2 | c |\n", 1),
             ("two bodies with one id fail", ok_text + "### REG-1 · y\n", 1),
             ("no rows is not a pass", "### REG-1 · x\n", 1),
             ("a body without a row fails", ok_text + "### REG-3 · z\n", 1),
             ("a Draft Core row on a body's id fails",
              "| REG-1 | d | Draft Core PR (`x`) | y | z |\n### REG-1 · x\n", 1)]
    failures = 0
    for name, text, want in cases:
        ok = (1 if problems(text) else 0) == want
        failures += 0 if ok else 1
        print(f"self-test {'ok  ' if ok else 'FAIL'} {name}")
    print(f"self-test: {failures} failure(s)")
    return 1 if failures else 0


def main(argv: list) -> int:
    if argv == ["--self-test"]:
        return self_test()
    path = Path(argv[0]) if argv else DEFAULT
    found = problems(path.read_text(encoding="utf-8"))
    for p in found:
        print(f"register id gate: {p}", file=sys.stderr)
    if not found:
        print(f"register id gate OK: {len(ROW.findall(path.read_text(encoding='utf-8')))} index rows, ids unique")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
