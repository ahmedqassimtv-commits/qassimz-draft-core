#!/usr/bin/env python3
"""Convert every board picture stored as .webp to a PNG of the same pixels.

WIC, which is what `Canvas::drawImageFile` decodes with on Windows, has no WebP decoder unless the "WebP Image
Extensions" package is installed - so every .webp board asset draws as an empty box on a bare Windows, with no error
and no placeholder. PNG is decoded by WIC on every Windows since Vista.

The conversion is a re-encode at the same pixel dimensions with the alpha kept; nothing is resampled. The originals
are moved to `draftui/boards/assets/webp-original/` in the same commit, and every reference in the board JSON is
rewritten.
"""
import json
import shutil
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ROOT / "draftui" / "boards" / "assets"
ORIGINALS = ASSETS / "webp-original"
BOARDS = ROOT / "draftui" / "boards"


def main() -> int:
    sources = sorted(ASSETS.glob("*.webp"))
    if not sources:
        print("no .webp assets: nothing to do")
        return 0
    ORIGINALS.mkdir(exist_ok=True)
    before = after = 0
    for src in sources:
        before += src.stat().st_size
        with Image.open(src) as im:
            im.load()
            mode = "RGBA" if im.mode in ("RGBA", "LA", "P") else "RGB"
            out = ASSETS / (src.stem + ".png")
            im.convert(mode).save(out, "PNG", optimize=True)
        after += (ASSETS / (src.stem + ".png")).stat().st_size
        shutil.move(str(src), str(ORIGINALS / src.name))
    print(f"{len(sources)} pictures: {before / 1e6:.2f} MB of .webp -> {after / 1e6:.2f} MB of .png")

    changed = 0
    refs = 0
    for board in sorted(BOARDS.glob("*.json")):
        text = board.read_text(encoding="utf-8")
        if ".webp" not in text:
            continue
        refs += text.count(".webp")
        board.write_text(text.replace(".webp", ".png"), encoding="utf-8")
        changed += 1
    print(f"{refs} references rewritten across {changed} board files")

    missing = []
    for board in sorted(BOARDS.glob("*.json")):
        for ref in json.loads(board.read_text(encoding="utf-8")).get("items", []):
            src = ref.get("src")
            if src and not (BOARDS / src).is_file():
                missing.append(f"{board.name}: {src}")
    if missing:
        print("MISSING after conversion:", *missing[:10], sep="\n  ")
        return 1
    print("every referenced asset is on disk")
    return 0


if __name__ == "__main__":
    sys.exit(main())
