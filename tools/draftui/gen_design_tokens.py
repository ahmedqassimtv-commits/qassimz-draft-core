#!/usr/bin/env python3
"""Writes draftui/include/draftui/DesignTokens.h from design/spectrum-design-data (Apache-2.0, see its README).

Desktop values only: lengths in pixels at 100 %, multipliers as they are, durations in milliseconds. Colours are not
written: DraftUI's palette is its own (Tokens.h). --check says whether the header is what the files give.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = ROOT / "design" / "spectrum-design-data"
HEADER = ROOT / "draftui" / "include" / "draftui" / "DesignTokens.h"
GROUPS = [("layout", "Spaces, corners, heights, shadows"), ("typography", "Type"), ("icons", "Icons"),
          ("menu", "Menus"), ("tooltip", "Tooltips"), ("popover", "Popovers"), ("tabs", "Tabs"), ("slider", "Sliders"),
          ("switch", "Switches"), ("checkbox", "Check boxes"), ("field", "Fields"), ("field-label", "Field labels"),
          ("picker", "Drop-downs"), ("standard-dialog", "Dialogs"), ("alert-dialog", "Alerts"), ("tree-view", "Trees"),
          ("table", "Tables"), ("progress-bar", "Progress bars"), ("scroll-zoom-bar", "Scroll bars")]


def desktop(token):
    sets = token.get("sets")
    if sets is None:
        return token.get("value")
    return desktop(sets["desktop"]) if "desktop" in sets else None


def main():
    tokens = {}
    for path in sorted((SOURCE / "tokens").glob("*.json")):
        tokens.update(json.loads(path.read_text(encoding="utf-8")))

    def number(name, seen=()):
        if name in seen or name not in tokens:
            return None
        value = desktop(tokens[name])
        if isinstance(value, (int, float)):
            return float(value)
        if not isinstance(value, str):
            return None
        if link := re.fullmatch(r"\{([a-z0-9-]+)\}", value):
            return number(link[1], (*seen, name))
        if plain := re.fullmatch(r"(-?\d+(?:\.\d+)?)(px|)", value):
            return float(plain[1])
        return None

    def camel(name):
        first, *rest = name.split("-")
        return first + "".join(w[:1].upper() + w[1:] for w in rest)

    out = ["#pragma once",
           "// Written by tools/draftui/gen_design_tokens.py; do not edit.",
           "// A modified work of Adobe's Spectrum Design Data and Spectrum CSS tokens, Copyright Adobe, Apache License 2.0:",
           "// design/spectrum-design-data (LICENSE, COPYRIGHT, README.md).",
           "// Sizes are design pixels at 100 % scale, as everything DraftUI draws.",
           "", "namespace draftui::design {"]
    for group, title in GROUPS:
        path = SOURCE / "tokens" / f"{group}.json"
        if not path.exists():
            continue
        rows = [(camel(n), number(n)) for n in json.loads(path.read_text(encoding="utf-8"))]
        rows = [(n, v) for n, v in rows if v is not None]
        if rows:
            out += ["", f"// {title}"]
            out += [f"inline constexpr float {n} = {v:.6g}{'' if '.' in f'{v:.6g}' or 'e' in f'{v:.6g}' else '.0'}f;" for n, v in rows]
    css = (SOURCE / "global-vars.css").read_text(encoding="utf-8")
    out += ["", "// Motion: milliseconds, and the two handles of each curve"]
    times = dict(re.findall(r"--spectrum-animation-duration-(\d+): *(\d+)ms", css))
    out += [f"inline constexpr float duration{n} = {ms}.0f;" for n, ms in sorted(times.items(), key=lambda x: int(x[0]))]
    out += ["struct Curve { float x1, y1, x2, y2; };"]
    curves = dict(re.findall(r"--spectrum-animation-(ease-in-out|ease-in|ease-out): *cubic-bezier\(([^)]+)\)", css))
    for name, handles in sorted(curves.items()):
        points = ", ".join(f"{float(h):.2f}f" for h in handles.split(","))
        out.append(f"inline constexpr Curve {camel(name)}{{{points}}};")
    out += ["", "}  // namespace draftui::design", ""]
    text = "\n".join(out)
    if "--check" in sys.argv:
        if HEADER.read_text(encoding="utf-8") != text:
            sys.exit(f"{HEADER.relative_to(ROOT)} is not what the source files give: run {pathlib.Path(__file__).name}")
        return
    HEADER.write_text(text, encoding="utf-8")
    print(f"{HEADER.relative_to(ROOT)}: {text.count('inline constexpr')} values")


main()
