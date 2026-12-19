#!/usr/bin/env python3
"""Menus of FilmDraft Pro 2027 from the design boards MenuBarAll and ContextMenus (draftui/boards).

    extract_menus.py <boards folder> <out.json>

Every menu box (fill #2C2C2C) on a board becomes a menu: its title is the caption above it (FILE, EDIT ... or
CLIP IN TIMELINE · RIGHT-CLICK), its rows are the texts inside it in order, a row's shortcut is the 10.5 px text on
its right, a chevron picture on the right marks a submenu, a check picture on the left a checked item, and a
1 px line a separator. A small menu that starts beside a row of another menu is that row's submenu.
"""
import json
import sys
from pathlib import Path

MENU_FILL = "#2c2c2cff"


def menus_of(board):
    items = board["items"]
    boxes = [b for b in items if b["t"] == "box" and b.get("fill") == MENU_FILL and b["w"] >= 140 and b["h"] >= 60]
    out = []
    for box in boxes:
        x0, y0, x1, y1 = box["x"], box["y"], box["x"] + box["w"], box["y"] + box["h"]
        inside = [it for it in items if it is not box and x0 <= it["x"] < x1 and y0 <= it["y"] < y1 and it["y"] + it["h"] <= y1 + 1]
        # the caption: nearest 11 px semibold text above the box, starting at its left
        caps = [it for it in items if it["t"] == "text" and it.get("weight") == 600 and it.get("size") == 11
                and abs(it["x"] - x0) < 8 and 0 < y0 - it["y"] < 40]
        title = caps[0]["s"] if caps else ""
        rows = []
        texts = sorted([it for it in inside if it["t"] == "text"], key=lambda t: (round(t["y"]), t["x"]))
        labels = [t for t in texts if t.get("size") == 12]
        for lab in labels:
            row = {"label": lab["s"]}
            cy = lab["y"] + lab["h"] / 2
            same = [it for it in inside if abs(it["y"] + it["h"] / 2 - cy) < 6 and it is not lab]
            sc = [t for t in same if t["t"] == "text" and t.get("size") == 10.5 and t["x"] > lab["x"]]
            if sc:
                row["shortcut"] = sc[0]["s"]
            if any(it["t"] == "img" and it["x"] > x1 - 30 for it in same):
                row["submenu"] = True
            if any(it["t"] == "img" and it["x"] < lab["x"] - 4 for it in same):
                row["checked"] = True
            sw = [it for it in same if it["t"] == "box" and it["w"] == 10 and it["h"] == 10]
            if sw:
                row["swatch"] = sw[0]["fill"][:7]
            row["_y"] = lab["y"]
            rows.append(row)
        seps = [it["y"] for it in inside if it["t"] == "box" and it["h"] <= 1.5 and it["w"] > box["w"] - 20]
        merged = []
        for r in rows:
            if any(merged and merged[-1].get("_y", -1) < s < r["_y"] for s in seps):
                merged.append({"separator": True})
            merged.append(r)
        out.append({"title": title, "x": x0, "y": y0, "w": box["w"], "h": box["h"], "items": merged})
    # submenus: a menu whose top sits on a row of another menu, just right of it
    for sub in out:
        for parent in out:
            if parent is sub or not (abs(sub["x"] - (parent["x"] + parent["w"])) < 16):
                continue
            rows = [r for r in parent["items"] if r.get("submenu") and "items" not in r and abs(r["_y"] - sub["y"]) < 40]
            if rows:
                row = min(rows, key=lambda r: abs(r["_y"] - sub["y"]))
                row["items"] = sub["items"]
                sub["child"] = True
    for m in out:
        for r in m["items"]:
            r.pop("_y", None)
            for s in r.get("items", []):
                s.pop("_y", None)
    return [ {"title": m["title"], "width": m["w"], "items": m["items"]} for m in out if not m.get("child")]


def main(argv):
    boards = Path(argv[0])
    bar = menus_of(json.loads((boards / "MenuBarAll.json").read_text()))
    ctx = menus_of(json.loads((boards / "ContextMenus.json").read_text()))
    Path(argv[1]).write_text(json.dumps({"menuBar": bar, "context": ctx}, indent=1, ensure_ascii=False) + "\n")
    for m in bar + ctx:
        print(f"{m['title']!r}: {len([i for i in m['items'] if not i.get('separator')])} items")


if __name__ == "__main__":
    main(sys.argv[1:])
