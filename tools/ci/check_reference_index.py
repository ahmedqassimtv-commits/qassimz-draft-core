#!/usr/bin/env python3
"""Reference index gate: every page in docs/reference/ has exactly one row in its table, and no row is two rows.

    check_reference_index.py [--dir docs/reference] [--self-test]

docs/reference/README.md is the map of every page the owner sent us. Two docs branches merged twenty minutes apart
each added a row to the same table, and the second resolution left the new row glued to the end of the previous row's
last cell: one line holding two rows. The file still parsed, every other gate passed, and the row was invisible to
everyone who did not read that table - which is what a map is for.

So this gate reads the table as a table:

  * every `*.md` page beside the index has exactly one row, and no row names a page that is not there;
  * every row has the same number of cells as the header, so a row appended to another row is caught (it shows up as
    a row with too many cells), as is a row that lost one;
  * every row's first cell links to a page.

`--self-test` builds each of those faults in a temporary folder and requires the gate to name it.
"""
import sys
import tempfile
from pathlib import Path

INDEX = "README.md"


def split_cells(line: str) -> list:
    """The cells of one markdown table line, with `\\|` kept as a literal bar inside a cell."""
    cells, cell, i = [], "", 0
    text = line.rstrip("\n")
    if text.startswith("|"):
        text = text[1:]
    if text.endswith("|"):
        text = text[:-1]
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text) and text[i + 1] == "|":
            cell += "|"
            i += 2
            continue
        if c == "|":
            cells.append(cell)
            cell = ""
            i += 1
            continue
        cell += c
        i += 1
    cells.append(cell)
    return cells


def is_separator(cells: list) -> bool:
    return bool(cells) and all(set(c.strip()) <= set("-: ") and c.strip() for c in cells)


def link_target(cell: str) -> str:
    """The first markdown link target in a cell, or "" when the cell holds no link."""
    start = cell.find("](")
    if start < 0:
        return ""
    end = cell.find(")", start + 2)
    if end < 0:
        return ""
    return cell[start + 2 : end].strip()


def table_rows(lines: list) -> list:
    """(line number, cells) for every row of the first table in the file, header and separator left out."""
    for n, line in enumerate(lines):
        if not line.lstrip().startswith("|"):
            continue
        header = split_cells(line)
        if n + 1 < len(lines) and lines[n + 1].lstrip().startswith("|") and is_separator(split_cells(lines[n + 1])):
            rows = []
            for m in range(n + 2, len(lines)):
                if not lines[m].lstrip().startswith("|"):
                    break
                rows.append((m + 1, split_cells(lines[m])))
            return header, rows
    return [], []


def check(folder: Path) -> list:
    problems = []
    index = folder / INDEX
    if not index.exists():
        return [f"{index}: the index is not there"]
    header, rows = table_rows(index.read_text(encoding="utf-8").splitlines())
    if not header:
        return [f"{index}: no table found"]
    width = len(header)
    seen = {}
    for number, cells in rows:
        if len(cells) != width:
            if len(cells) > width:
                problems.append(f"{index}:{number}: this line holds two rows ({len(cells)} cells where the table has "
                                f"{width}): a row was appended to another instead of starting on its own line")
            else:
                problems.append(f"{index}:{number}: this row has {len(cells)} cells where the table has {width}")
            continue
        target = link_target(cells[0])
        if not target:
            problems.append(f"{index}:{number}: the first cell of this row links to no page: {cells[0].strip()[:60]}")
            continue
        if not target.endswith(".md"):
            problems.append(f"{index}:{number}: this row links to {target}, which is not a page in this folder")
            continue
        page = Path(target).name
        if not (folder / page).exists():
            problems.append(f"{index}:{number}: this row names {target}, and there is no such page in {folder}")
        seen.setdefault(page, []).append(number)
    for page, numbers in sorted(seen.items()):
        if len(numbers) > 1:
            problems.append(f"{index}: {page} has {len(numbers)} rows (lines {', '.join(map(str, numbers))})")
    for page in sorted(p.name for p in folder.glob("*.md") if p.name != INDEX):
        if page not in seen:
            problems.append(f"{index}: no row for {page}: a page in this folder that the map does not name")
    return problems


def self_test() -> int:
    failures = []
    good_row = "| [One](one.md) | what it is | MIT | what we took | what we did not | done |\n"

    def build(rows: str, pages: list) -> Path:
        folder = Path(tempfile.mkdtemp())
        (folder / INDEX).write_text(
            "# Reference\n\n| Item | What it is | Licence | What we took | What we did not | Status |\n"
            "|---|---|---|---|---|---|\n" + rows, encoding="utf-8")
        for page in pages:
            (folder / page).write_text("# page\n", encoding="utf-8")
        return folder

    cases = [
        ("a page with its row", good_row, ["one.md"], []),
        ("a page with no row", good_row, ["one.md", "two.md"], ["no row for two.md"]),
        ("a row with no page", good_row + "| [Two](two.md) | x | MIT | y | z | done |\n", ["one.md"],
         ["there is no such page"]),
        ("two rows on one line", good_row.rstrip("\n") + " | [Two](two.md) | x | MIT | y | z | done |\n",
         ["one.md", "two.md"], ["holds two rows"]),
        ("the same page twice", good_row + good_row, ["one.md"], ["has 2 rows"]),
        ("a row that lost a cell", "| [One](one.md) | what it is | MIT |\n", ["one.md"], ["cells where the table has"]),
        ("a row with no link", "| One | what it is | MIT | y | z | done |\n", ["one.md"],
         ["links to no page"]),
    ]
    for name, rows, pages, expected in cases:
        folder = build(rows, pages)
        problems = check(folder)
        if expected:
            if not any(all(e in p for e in expected) for p in problems):
                failures.append(f"{name}: expected a problem naming {expected!r}, got {problems!r}")
        elif problems:
            failures.append(f"{name}: expected no problem, got {problems!r}")
    for failure in failures:
        print(f"self-test: {failure}", file=sys.stderr)
    if failures:
        return 1
    print(f"self-test: {len(cases)} cases, each fault named")
    return 0


def main(argv: list) -> int:
    if "--self-test" in argv:
        return self_test()
    folder = Path("docs/reference")
    for i, a in enumerate(argv):
        if a == "--dir" and i + 1 < len(argv):
            folder = Path(argv[i + 1])
    problems = check(folder)
    for p in problems:
        print(f"reference index: {p}", file=sys.stderr)
    if not problems:
        pages = len([p for p in folder.glob("*.md") if p.name != INDEX])
        print(f"reference index OK: {pages} pages, one row each")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
