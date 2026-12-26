#!/usr/bin/env python3
"""The reference of how Adobe's programs work, for whoever builds ours: fetched once, read from here, never committed.

    python3 tools/reference/adobe.py get                     # fetch it (or: get --zip AI-SKILL-adobe-products.zip)
    python3 tools/reference/adobe.py find lens blur --in photoshop
    python3 tools/reference/adobe.py read photoshop/desktop/effects-and-filters/blur-and-sharpen-filters/create-depth-of-field-with-lens-blur.md

It is one file, .reference/adobe.zip, which git ignores: this repository is public, the pages retell Adobe's own help,
and 80 thousand small files would slow every checkout. Its source is LevyBytes/AI-SKILL-adobe-products, at one commit.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

SOURCE = "https://github.com/LevyBytes/AI-SKILL-adobe-products"
COMMIT = "ec81bc56edaecaecdd24b8bbb7a49e37cc931b9c"
ROOT = Path(__file__).resolve().parents[2]
KEPT = ROOT / ".reference" / "adobe.zip"
MARK = "references/"


def pages_of(source: zipfile.ZipFile) -> dict[str, str]:
    """Every page by its short name (after `references/`): the text only, none of the examples that are programs."""
    out = {}
    for info in source.infolist():
        name = info.filename
        if MARK in name and name.endswith(".md") and not name.endswith("reference-index.md") and ".." not in name.split("/") and info.file_size < 2_000_000:
            out[name.split(MARK, 1)[1]] = name
    return out


def keep(source: Path, to: Path = KEPT) -> int:
    with zipfile.ZipFile(source) as z:
        pages = pages_of(z)
        if len(pages) < 1:
            raise SystemExit(f"{source}: there are no reference pages in it")
        to.parent.mkdir(parents=True, exist_ok=True)
        half = to.with_suffix(".new")
        with zipfile.ZipFile(half, "w", zipfile.ZIP_DEFLATED) as out:
            for short, name in sorted(pages.items()):
                out.writestr(short, z.read(name))
        half.replace(to)
    return len(pages)


def fetch() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        got = Path(tmp) / "source.zip"
        try:
            with urllib.request.urlopen(f"{SOURCE}/archive/{COMMIT}.zip", timeout=120) as r, got.open("wb") as f:
                shutil.copyfileobj(r, f)
            return keep(got)
        except (OSError, zipfile.BadZipFile):  # where only git may go out
            repo = Path(tmp) / "repo"
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            subprocess.run(["git", "-C", str(repo), "fetch", "-q", "--depth", "1", SOURCE, COMMIT], check=True)
            subprocess.run(["git", "-C", str(repo), "archive", "--format=zip", "-o", str(got), "FETCH_HEAD", "references"], check=True)
            return keep(got)


def find(words: list[str], product: str, most: int, kept: Path = KEPT) -> list[tuple[int, str, str]]:
    """The pages with all of the words, those with them in their name and title first."""
    asked = [re.compile(re.escape(w), re.IGNORECASE) for w in words]
    hits = []
    with zipfile.ZipFile(kept) as z:
        for name in z.namelist():
            if product and not name.startswith(product.rstrip("/") + "/"):
                continue
            text = z.read(name).decode("utf-8", "replace")
            path = name.rsplit("/", 1)[-1].replace("-", " ")
            if not all(a.search(text) or a.search(path) for a in asked):
                continue
            title = text.split("\n", 1)[0].lstrip("# ").strip()
            score = sum(20 * bool(a.search(path)) + 20 * bool(a.search(title)) + min(10, len(a.findall(text))) for a in asked)
            hits.append((score, name, title))
    return sorted(hits, key=lambda h: (-h[0], h[1]))[:most]


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    sub = p.add_subparsers(dest="what", required=True)
    g = sub.add_parser("get", help="fetch it, once")
    g.add_argument("--zip", type=Path, help="take it from this file and not from the network")
    f = sub.add_parser("find", help="pages with all of these words")
    f.add_argument("words", nargs="+")
    f.add_argument("--in", dest="product", default="", help="photoshop, premiere-pro, after-effects, illustrator, indesign, audition, media-encoder, acrobat, incopy, firefly, common-platform, or a folder in one of them")
    f.add_argument("--most", type=int, default=15)
    r = sub.add_parser("read", help="print one page")
    r.add_argument("page")
    a = p.parse_args(argv)
    if a.what == "get":
        print(f"{keep(a.zip) if a.zip else fetch()} pages in {KEPT.relative_to(ROOT)}")
        return 0
    if not KEPT.exists():
        print("It is not here yet: python3 tools/reference/adobe.py get", file=sys.stderr)
        return 2
    if a.what == "find":
        for _, name, title in (hits := find(a.words, a.product, a.most)):
            print(f"{name}\n    {title}")
        return 0 if hits else 1
    with zipfile.ZipFile(KEPT) as z:
        try:
            sys.stdout.write(z.read(a.page).decode("utf-8", "replace"))
        except KeyError:
            print(f"There is no page {a.page}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
