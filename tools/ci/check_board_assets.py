#!/usr/bin/env python3
"""Every board picture must be a format the program can decode on a bare Windows.

`Canvas::drawImageFile` (draftui/src/Canvas_win.cpp) decodes board pictures through Windows Imaging Component, and
WIC has no WebP decoder unless the "WebP Image Extensions" package is installed from the Store - which a Windows
Server runner does not have, and a fresh Windows does not have either. A .webp board asset therefore draws as an
empty box with no error and no placeholder: 231 of them did, until they were converted.

The formats WIC decodes with no extra package are PNG, JPEG, TIFF, BMP and GIF. This gate fails on anything else, and
on a board JSON that references a file which is not on disk, so the next asset someone drops in cannot repeat it.
"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BOARDS = ROOT / "draftui" / "boards"
DECODABLE = {".png", ".jpg", ".jpeg", ".tif", ".tiff", ".bmp", ".gif"}


def main() -> int:
    problems = []
    for path in sorted(BOARDS.rglob("*")):
        if not path.is_file() or path.suffix == "":
            continue
        if path.suffix.lower() not in DECODABLE and path.parent.name == "assets":
            problems.append(f"{path.relative_to(ROOT)}: {path.suffix} is not a format WIC decodes on a bare Windows "
                            f"(PNG, JPEG, TIFF, BMP, GIF are); it would draw as an empty box with no error")
    referenced = 0
    used = set()
    for board in sorted(BOARDS.glob("*.json")):
        for item in json.loads(board.read_text(encoding="utf-8")).get("items", []):
            src = item.get("src")
            if not src:
                continue
            referenced += 1
            used.add(Path(src).name)
            if not (BOARDS / src).is_file():
                problems.append(f"{board.name}: references {src}, which is not on disk")
    # An asset nothing points at is either a mistake or dead weight, and either way it should be a choice. Every
    # picture in the folder is referenced today, so this costs nothing until someone drops one in.
    for asset in sorted((BOARDS / "assets").glob("*")):
        if asset.is_file() and asset.name not in used:
            problems.append(f"{asset.relative_to(ROOT)}: no board references this picture")
    if problems:
        print("board assets gate: " + problems[0])
        for p in problems[1:]:
            print("  " + p)
        print(f"{len(problems)} problem(s)")
        return 1
    print(f"board assets gate OK: every picture is a format WIC decodes and is referenced, {referenced} references")
    return 0


if __name__ == "__main__":
    sys.exit(main())
