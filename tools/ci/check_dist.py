#!/usr/bin/env python3
"""Install layout gate: what `cmake --install <build> --prefix dist` produced is what installer/QassimzDraft.iss
packs and what the program needs to start on a clean machine.

    check_dist.py <dist> [--windows] [--with-app]

Always: the engine in the app folder, Common\\ui (splash, tokens), Common\\Panels.
--windows: FFmpeg DLLs beside the engine, the isolated worker with its pinned codecs and pin list, a licence
           file per third-party component including FFmpeg's, and no test framework DLL shipped.
--with-app: FilmDraftPro(.exe), Qt's licence and, on Windows, the Qt runtime windeployqt put beside it (without the
            QML debugging plugins) and the Visual C++ runtime installer the setup runs.
"""
import sys
from pathlib import Path


def main(argv: list) -> int:
    if not argv:
        print(__doc__, file=sys.stderr)
        return 2
    dist = Path(argv[0])
    windows, with_app = "--windows" in argv, "--with-app" in argv
    app = dist / "FilmDraft Pro"
    problems = []

    def need(path: Path, what: str):
        if not path.exists():
            problems.append(f"missing {what}: {path.relative_to(dist) if path.is_relative_to(dist) else path}")

    def need_glob(folder: Path, pattern: str, what: str):
        if not list(folder.glob(pattern)):
            problems.append(f"missing {what}: {folder.name}/{pattern}")

    need_glob(app, "QassimzDraftCore.dll" if windows else "libQassimzDraftCore.so*", "the engine")
    need(dist / "Common" / "ui" / "splash", "the start-up screen")
    need(dist / "Common" / "ui" / "tokens", "the design tokens")
    need(dist / "Common" / "Panels", "the built-in panels")
    if windows:
        for lib in ("avcodec", "avformat", "avutil", "swscale", "swresample"):
            need_glob(app, f"{lib}-*.dll", f"FFmpeg {lib}")
        need(app / "qassimz-ipc-worker.exe", "the isolated decode worker")
        need(app / "worker-codecs", "the worker's pinned codecs")
        need(app / "worker-codecs.sha256", "the worker's codec pin list")
        need(dist / "Common" / "licenses" / "ffmpeg.txt", "FFmpeg's licence")
        shipped_tests = [p.name for p in app.glob("*.dll") if p.name.lower().startswith(("gtest", "gmock"))]
        if shipped_tests:
            problems.append("test framework DLLs shipped: " + ", ".join(shipped_tests))
    if with_app:
        need(app / ("FilmDraftPro.exe" if windows else "FilmDraftPro"), "FilmDraft Pro")
        if windows:
            need(app / "Qt6Core.dll", "the Qt runtime (windeployqt)")
            need(app / "qml", "the Qt Quick modules (windeployqt)")
            need(app / "vc_redist.x64.exe", "the Visual C++ runtime installer (the setup runs it)")
            if (app / "qmltooling").exists():
                problems.append("Qt's QML debugging plugins shipped: qmltooling")
        need(dist / "Common" / "licenses" / "qt.txt", "Qt's licence (LGPL-3.0)")
        if windows:
            # FilmDraft Pro 2027 (DraftUI): the program, what it draws with, and the file types' icons.
            need(app / "FilmDraftPro2027.exe", "FilmDraft Pro 2027")
            for folder, what in (("fonts", "the interface fonts"), ("boards", "the design boards"), ("tokens", "the design tokens"),
                                 ("icons", "the icon set"), ("menus", "the menus")):
                need(app / folder, what)
            need(app / "menus" / "menus.json", "the menus made from the boards")
            need(app / "fx" / "fx_specs.json", "the effects read from the FX boards")
            for ext in ("fdproj", "fdkeys", "fdpreset", "fdfx", "fdfxp", "fdlook", "fdgt"):
                need(app / "filetypes" / f"{ext}.ico", f"the .{ext} icon")

    for p in problems:
        print(f"install layout: {p}", file=sys.stderr)
    if not problems:
        files = sum(1 for p in dist.rglob("*") if p.is_file())
        print(f"install layout OK: {files} files under {dist}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
