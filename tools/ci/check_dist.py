#!/usr/bin/env python3
"""Install layout gate: what `cmake --install <build> --prefix dist` produced is what installer/QassimzDraft.iss
packs and what the program needs to start on a clean machine.

    check_dist.py <dist> [--windows] [--with-app]

Always: the engine beside the program at the install root, and Common\\ui\\tokens.
--windows: FFmpeg DLLs beside the engine, the isolated worker with its pinned codecs and pin list, a licence
           file per third-party component including FFmpeg's, and no test framework DLL shipped.
--with-app: FilmDraft Pro 2027 (FilmDraftPro2027.exe), its sealed interface ui.edpak (no loose fonts, boards, tokens, icons or menus), the
            file types' icons and, on Windows, the Visual C++ runtime installer the setup runs. The frozen Qt program
            (FilmDraftPro.exe) is not part of a release: shipping it fails the gate.
"""
import sys
from pathlib import Path


def main(argv: list) -> int:
    if not argv:
        print(__doc__, file=sys.stderr)
        return 2
    dist = Path(argv[0])
    windows, with_app = "--windows" in argv, "--with-app" in argv
    app = dist  # the install prefix is the program's own folder
    problems = []

    def need(path: Path, what: str):
        if not path.exists():
            problems.append(f"missing {what}: {path.relative_to(dist) if path.is_relative_to(dist) else path}")

    def need_glob(folder: Path, pattern: str, what: str):
        if not list(folder.glob(pattern)):
            problems.append(f"missing {what}: {folder.name}/{pattern}")

    need_glob(app, "EffectDraftCore.dll" if windows else "libEffectDraftCore.so*", "the engine")
    need(dist / "Common" / "ui" / "tokens", "the design tokens")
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
        # FilmDraft Pro 2027 (DraftUI): the program, what it draws with, and the file types' icons.
        if windows:
            need(app / "FilmDraftPro2027.exe", "FilmDraft Pro 2027")
            need(app / "vc_redist.x64.exe", "the Visual C++ runtime installer (the setup runs it)")
            # The interface is sealed in ui.edpak (fonts, boards, tokens, icons, menus, effect specs); none of it
            # may be shipped as loose files the user can open (owner, 20 Dec 2026). Font licences stay readable.
            need(app / "ui.edpak", "the sealed interface (ui.edpak)")
            for folder in ("fonts", "boards", "tokens", "icons", "menus", "fx"):
                if (app / folder).exists():
                    problems.append(f"loose interface folder shipped: {folder}/ (it belongs inside ui.edpak)")
            need_glob(app / "licenses" / "fonts", "OFL-*.txt", "the font licences")
            # Effects are folders beside the program: <effects>/<id>/effect.json. A build that loses the folder ships
            # a program with no effects and nothing says so, so the folder is part of the layout the gate checks.
            need_glob(app / "effects", "*/effect.json", "the installed effects")
            for ext in ("fdproj", "fdkeys", "fdpreset", "fdfx", "fdfxp", "fdlook", "fdgt"):
                need(app / "filetypes" / f"{ext}.ico", f"the .{ext} icon")
        # The frozen Qt program was replaced by FilmDraft Pro 2027 and is not shipped any more (tag qt-frozen-reference).
        if (app / "FilmDraftPro.exe").exists():
            problems.append("the frozen Qt program is shipped: FilmDraftPro.exe")

    for p in problems:
        print(f"install layout: {p}", file=sys.stderr)
    if not problems:
        files = sum(1 for p in dist.rglob("*") if p.is_file())
        print(f"install layout OK: {files} files under {dist}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
