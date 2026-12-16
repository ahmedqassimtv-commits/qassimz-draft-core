#!/usr/bin/env python3
"""Linked FFmpeg licence gate (Draft Core order 5.3).

check_ffmpeg_licence.py reads what the build asks vcpkg for. This one asks the libraries the build really links:
it runs `qdraft-cli licence`, which reports what avcodec, avformat, avutil, swscale and swresample say about
themselves at run time (their licence string and whether their configure line had --enable-gpl or
--enable-nonfree). That is the only check that sees a system FFmpeg, as on Linux where no vcpkg is involved.

    check_linked_ffmpeg.py <path to qdraft-cli> [--development-gpl]
    check_linked_ffmpeg.py --json <file> [--development-gpl]     (a saved report, for the self-test)
    check_linked_ffmpeg.py --self-test

Fails on any GPL or nonfree library. --development-gpl accepts GPL (never nonfree) and says so in the log: it is
for the Linux test builds, which link Ubuntu's FFmpeg (GPL, built with x264/x265) and are never shipped.
"""
import json
import subprocess
import sys


def verdict(report: dict, development_gpl: bool) -> list:
    if report.get("backend") != "ffmpeg":
        return ["no FFmpeg backend in this build: nothing was checked, which is not a pass"]
    problems = []
    libs = report.get("libraries", {})
    if not libs:
        return ["the report lists no FFmpeg libraries"]
    for name, info in sorted(libs.items()):
        if info.get("nonfree"):
            problems.append(f"{name}: built with --enable-nonfree ({info.get('licence')}): never redistributable")
        elif info.get("gpl") and not development_gpl:
            problems.append(f"{name}: {info.get('licence')} - a GPL FFmpeg makes the whole program GPL "
                            "(docs/adr/ADR-001-codec-boundary.md: LGPL only, dynamic linking)")
    return problems


def run(report: dict, development_gpl: bool) -> int:
    for name, info in sorted(report.get("libraries", {}).items()):
        print(f"linked {name}: {info.get('licence')} (gpl={info.get('gpl')}, nonfree={info.get('nonfree')})")
    problems = verdict(report, development_gpl)
    if problems:
        for p in problems:
            print(f"linked FFmpeg licence gate: {p}", file=sys.stderr)
        return 1
    if development_gpl and any(i.get("gpl") for i in report.get("libraries", {}).values()):
        print("linked FFmpeg licence gate: GPL accepted for this DEVELOPMENT build only (--development-gpl). "
              "A build that ships must pass without that flag.")
    else:
        print("linked FFmpeg licence gate OK: every linked library is LGPL")
    return 0


def self_test() -> int:
    lgpl = {"licence": "LGPL version 2.1 or later", "gpl": False, "nonfree": False}
    gpl = {"licence": "GPL version 2 or later", "gpl": True, "nonfree": False}
    nonfree = {"licence": "nonfree and unredistributable", "gpl": True, "nonfree": True}
    cases = [
        ("LGPL passes", {"backend": "ffmpeg", "libraries": {"avcodec": lgpl}}, False, 0),
        ("GPL fails", {"backend": "ffmpeg", "libraries": {"avcodec": lgpl, "avutil": gpl}}, False, 1),
        ("GPL passes only as development", {"backend": "ffmpeg", "libraries": {"avcodec": gpl}}, True, 0),
        ("nonfree fails even as development", {"backend": "ffmpeg", "libraries": {"avcodec": nonfree}}, True, 1),
        ("no backend is not a pass", {"backend": "none"}, False, 1),
        ("empty report is not a pass", {"backend": "ffmpeg", "libraries": {}}, False, 1),
    ]
    failures = 0
    for name, report, dev, want in cases:
        got = 1 if verdict(report, dev) else 0
        ok = got == want
        failures += 0 if ok else 1
        print(f"self-test {'ok  ' if ok else 'FAIL'} {name}")
    print(f"self-test: {failures} failure(s)")
    return 1 if failures else 0


def main(argv: list) -> int:
    dev = "--development-gpl" in argv
    args = [a for a in argv if a != "--development-gpl"]
    if args == ["--self-test"]:
        return self_test()
    if len(args) == 2 and args[0] == "--json":
        with open(args[1], encoding="utf-8") as f:
            return run(json.load(f), dev)
    if len(args) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    out = subprocess.run([args[0], "licence"], capture_output=True, text=True, check=False)
    line = next((l for l in out.stdout.splitlines() if l.startswith("{")), None)
    if out.returncode != 0 or not line:
        print(f"linked FFmpeg licence gate: '{args[0]} licence' gave no report (exit {out.returncode})", file=sys.stderr)
        return 1
    return run(json.loads(line), dev)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
