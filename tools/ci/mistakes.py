#!/usr/bin/env python3
"""The mistakes log: one fragment per entry, one assembled file for the reader.

Every entry is one file in docs/mistakes.d/, named <date>-<nn>-<lane>.md and holding one table row. docs/mistakes.md
is assembled from them by main's own run, exactly like .github/expected_counts.json, so two lanes fixing two
different things never touch the same path. That matters beyond tidiness: GitHub cannot build a merge commit for a
conflicted pull request, so a one-line conflict in an append-only file costs a whole CI run - no run starts at all.

    mistakes.py --assemble            write docs/mistakes.md from the fragments (main only)
    mistakes.py --check-fragments     every fragment is one valid row, names are unique, dates sort
    mistakes.py --add ROWFILE --lane LANE   add one fragment for today (a pull request's own entry)
    mistakes.py --self-test
"""
import argparse
import datetime
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
FRAGMENTS = ROOT / "docs" / "mistakes.d"
HEADER = FRAGMENTS / "_header.md"
OUT = ROOT / "docs" / "mistakes.md"
NAME = re.compile(r"^(\d{4}-\d{2}-\d{2})-(\d{2})-([a-z0-9-]+)\.md$")
COLUMNS = 5


def fragments():
    return sorted(p for p in FRAGMENTS.glob("*.md") if p.name != "_header.md")


def problems():
    bad, seen = [], set()
    for p in fragments():
        m = NAME.match(p.name)
        if not m:
            bad.append(f"{p.name}: the name must be <date>-<nn>-<lane>.md")
            continue
        try:
            datetime.date.fromisoformat(m.group(1))
        except ValueError:
            bad.append(f"{p.name}: {m.group(1)} is not a date")
        body = p.read_text(encoding="utf-8").strip()
        if "\n" in body:
            bad.append(f"{p.name}: one entry is one line, this has {body.count(chr(10)) + 1}")
        if not body.startswith("|") or not body.endswith("|"):
            bad.append(f"{p.name}: an entry is one table row, starting and ending with |")
            continue
        # A cell may contain an escaped pipe (a shell command with one in it); an unescaped one splits the row.
        cells = re.split(r"(?<!\\)\|", body.strip("|"))
        if len(cells) != COLUMNS:
            bad.append(f"{p.name}: {len(cells)} columns, the table has {COLUMNS}")
        if not cells[0].strip()[:4].isdigit():
            bad.append(f"{p.name}: the first cell must be the date")
        if body in seen:
            bad.append(f"{p.name}: an identical row is already in the log")
        seen.add(body)
    return bad


def assemble():
    head = HEADER.read_text(encoding="utf-8").rstrip("\n")
    rows = [p.read_text(encoding="utf-8").strip() for p in fragments()]
    return head + "\n" + "\n".join(rows) + "\n"


def write():
    OUT.write_text(assemble(), encoding="utf-8")
    print(f"mistakes: assembled {len(fragments())} entries into {OUT.relative_to(ROOT)}")


def add(rowfile, lane):
    body = pathlib.Path(rowfile).read_text(encoding="utf-8").strip()
    today = datetime.date.today().isoformat()
    slug = re.sub(r"[^a-z0-9]+", "-", lane.lower()).strip("-")[:40] or "lane"
    n = 1 + max([int(NAME.match(p.name).group(2)) for p in fragments()
                 if NAME.match(p.name) and NAME.match(p.name).group(1) == today] or [0])
    path = FRAGMENTS / f"{today}-{n:02d}-{slug}.md"
    path.write_text(body + "\n", encoding="utf-8")
    print(f"mistakes: wrote {path.relative_to(ROOT)}")


def self_test():
    import tempfile
    global FRAGMENTS, HEADER
    keep = (FRAGMENTS, HEADER)
    checks = []
    with tempfile.TemporaryDirectory() as d:
        FRAGMENTS = pathlib.Path(d)
        HEADER = FRAGMENTS / "_header.md"
        HEADER.write_text("| date | lane | what | cost | change |\n|---|---|---|---|---|\n", encoding="utf-8")
        row = "| 2026-12-21 | lane | what | cost | change |"
        (FRAGMENTS / "2026-12-21-01-lane.md").write_text(row + "\n", encoding="utf-8")
        checks.append((problems(), [], "a good fragment passes"))
        checks.append((assemble().count("| 2026-12-21 | lane"), 1, "the row reaches the assembled file"))
        (FRAGMENTS / "2026-12-21-01-lane.md").write_text(row + "\nextra line\n", encoding="utf-8")
        checks.append((bool(problems()), True, "a two-line fragment is refused"))
        (FRAGMENTS / "2026-12-21-01-lane.md").write_text(row + "\n", encoding="utf-8")
        (FRAGMENTS / "2026-12-21-01-other.md").write_text(row + "\n", encoding="utf-8")
        checks.append((bool(problems()), True, "an identical row in two fragments is refused"))
        (FRAGMENTS / "2026-12-21-01-other.md").unlink()
        (FRAGMENTS / "notadate-01-lane.md").write_text(row + "\n", encoding="utf-8")
        checks.append((bool(problems()), True, "a name that is not a date is refused"))
    FRAGMENTS, HEADER = keep
    failed = 0
    for got, want, why in checks:
        ok = got == want
        failed += 0 if ok else 1
        print(f"self-test {'ok' if ok else 'FAILED'}: {why}")
    return 1 if failed else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assemble", action="store_true")
    ap.add_argument("--check-fragments", action="store_true")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--add")
    ap.add_argument("--lane", default="draft-core")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    if a.add:
        add(a.add, a.lane)
        return 0
    bad = problems()
    if bad:
        for b in bad:
            print(f"mistakes: {b}")
        return 1
    if a.check_fragments:
        print(f"mistakes: {len(fragments())} fragments, every one a single row in date order")
        return 0
    if a.assemble:
        write()
        return 0
    if a.check:
        if OUT.read_text(encoding="utf-8") != assemble():
            print("mistakes: docs/mistakes.md is not what the fragments assemble to. A pull request adds a fragment "
                  "(python3 tools/ci/mistakes.py --add <row-file> --lane <lane>) and never edits the file; only the "
                  "assembler writes it, and main's own run does that.")
            return 1
        print(f"mistakes: docs/mistakes.md is exactly the {len(fragments())} fragments")
        return 0
    ap.error("one of --assemble, --check-fragments, --check, --add, --self-test")


if __name__ == "__main__":
    sys.exit(main())
