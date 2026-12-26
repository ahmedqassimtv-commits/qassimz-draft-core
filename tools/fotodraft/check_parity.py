#!/usr/bin/env python3
"""docs/plans/FOTODRAFT_PARITY.md says the same as apps/fotodraft-2027/interface.json.

Every tool and menu row of the interface needs a row in the inventory; one marked "later" there is missing here, and one
that works is not called missing. The totals at the top must be the ones the tables add up to.
"""
import collections
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
STATES = ("شغال", "جزئي", "ناقص", "مش عندنا")


def interface_rows(spec):
    """name -> whether it is marked "later"."""
    out = {}

    def walk(items, under):
        for row in items:
            if row == "-":
                continue
            name = under + row["en"]
            if "items" in row:
                walk(row["items"], name + " > ")
            else:
                out[name] = "later" in row

    for menu in spec["menus"]:
        walk(menu["items"], "")
    for group in spec["tools"]:
        if group != "-":
            for tool in group:
                out["tool:" + tool["id"]] = "later" in tool
    return out


def problems(spec, text):
    found, said, counted, totals = [], {}, collections.Counter(), None
    for line in text.splitlines():
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if len(cells) != 5 or not line.startswith("|"):
            continue
        if cells[0] == "**المجموع**":
            totals = [int(c.strip("*")) for c in cells[1:]]
        elif cells[2] in STATES and cells[1] not in STATES:  # not the heading of the summary
            counted[cells[2]] += 1
            for name in re.findall(r"`([^`]+)`", cells[1]):
                said.setdefault(name, []).append(cells[2])
            if cells[2] != "شغال" and cells[3] == "-" and cells[4] == "-":
                found.append(f"{cells[0]}: neither a reason nor a stage")
    rows = interface_rows(spec)
    for name, later in rows.items():
        if name not in said:
            found.append(f"{name}: in interface.json, not in the inventory")
        elif any((state == "ناقص") != later for state in said[name]):
            found.append(f"{name}: the inventory says {said[name]}, interface.json says {'later' if later else 'it works'}")
    found += [f"{name}: in the inventory, not in interface.json" for name in said if name not in rows]
    if totals != [counted[s] for s in STATES]:
        found.append(f"the totals say {totals}, the rows add up to {[counted[s] for s in STATES]}")
    return found


def self_test():
    spec = {"menus": [{"en": "File", "items": [{"en": "Open"}, "-", {"en": "More", "items": [{"en": "Print", "later": "x"}]}]}],
            "tools": [[{"id": "move"}], "-"]}
    good = ("| **المجموع** | **2** | **0** | **1** | **0** |\n| a | `Open` | شغال | - | - |\n"
            "| b | `More > Print` | ناقص | - | 9 |\n| c | `tool:move` | شغال | - | - |\n")
    assert problems(spec, good) == []
    assert problems(spec, good.replace("`Open`", "-"))
    assert problems(spec, good.replace("| ناقص |", "| شغال |"))
    assert problems(spec, good.replace("**2**", "**3**"))
    assert problems(spec, good.replace("`Open`", "`Opened`"))


if __name__ == "__main__":
    self_test()
    if "--self-test" not in sys.argv:
        bad = problems(json.loads((ROOT / "apps/fotodraft-2027/interface.json").read_text(encoding="utf-8")),
                       (ROOT / "docs/plans/FOTODRAFT_PARITY.md").read_text(encoding="utf-8"))
        print("\n".join(bad) if bad else "the FotoDraft inventory agrees with the interface")
        sys.exit(bool(bad))
