#!/usr/bin/env python3
"""tools/ci/check_encoder_boundary.py - the engine never links the GPL encoder process.

The owner's decision of 2026-12-12 (docs/adr/ADR-001-codec-boundary.md) keeps every GPL component out of the engine's
link graph. The GPL encoders (x264, x265) live in `encoder-gpl/`, a separate program the engine starts and talks to
over a pipe (encoder-gpl/PROTOCOL.md). This gate proves the separation from the build files instead of trusting it:

  1. nothing outside `encoder-gpl/` adds that folder to its build (`add_subdirectory`, `add_executable`, `add_library`
     on its sources, or a path into it in a target's sources);
  2. no target outside `encoder-gpl/` links it (`target_link_libraries(... draft-gpl-encoder)`) or names it as a
     dependency;
  3. no source outside `encoder-gpl/` includes a header from inside it, and no glob outside the folder reaches the
     whole tree, which would sweep the folder's sources into the engine's build without naming it;
  4. no build file outside `encoder-gpl/` asks to *link* the GPL encoders (`find_library`, `pkg_check_modules`,
     `target_link_libraries` or `-lx264` / `-lx265` on them), and no build file asks FFmpeg for GPL features
     (`--enable-gpl`, `--enable-nonfree`). The vcpkg side of that is checked by .github/scripts/check_ffmpeg_licence.py;
     this one covers the hand-written build files. A comment that names x264, or a test fixture encoded with
     `-c:v libx264` by the system ffmpeg, is not the engine linking anything and is left alone.

The engine is allowed to *name* the executable as a string, because starting a process is the whole point. What it may
never do is build it, link it, or include it.

## Why the mux step is not a link

An export that carries sound takes two steps: the process writes the picture (it writes no sound, PROTOCOL.md
version 1), and the engine encodes the sound with its own LGPL encoder and writes the final container, copying the
video stream without decoding it. That step is what this gate would catch if it were a link, so it is worth being
exact about why it is not one. The engine's process never loads the GPL program or any GPL library: no x264 or x265
code runs inside it, no symbol from either is resolved, and the only thing that crosses the boundary is a finished
file of bytes. Copying a stream out of a file is the same act as a person opening that file in a player - the GPL
program's output is data, and GPL-2.0 section 2 obliges the distributor of *that program* to publish *its* source,
which encoder-gpl/README.md records. What would be a link is: compiling its sources into the engine, linking its
object files or a library built from them, or loading it as a shared object; none of those happen, and rules 1-3
below fail the build if any of them starts to.

    python3 tools/ci/check_encoder_boundary.py [repo root]     exit 0 pass, 1 fail
    python3 tools/ci/check_encoder_boundary.py --self-test     plant one violation per rule and prove each fires
"""

from __future__ import annotations

import re
import sys
import tempfile
from pathlib import Path

GPL_DIR = "encoder-gpl"
CMAKE_FILES = ("CMakeLists.txt", "*.cmake")
SOURCE_SUFFIXES = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".m", ".mm")
BUILD_FILE_SUFFIXES = (".cmake", ".txt", ".yml", ".yaml", ".sh", ".py", ".ps1", ".bat", ".json", ".toml")


# Vendored trees are not our build: third_party/ holds the vcpkg ports (which legitimately build x264 and glob over
# their own sources) and a build directory holds generated files. Scanning them made this gate fail on code nobody
# here wrote - the Gates job clones the vcpkg ports tree before it runs - which is how a gate gets ignored.
SKIP_DIRS = {".git", "third_party", "build", "build-tsan", "build-asan", "build-qtsan", "node_modules", "vcpkg_installed"}


def skipped(path: Path, root: Path) -> bool:
    return any(part in SKIP_DIRS for part in path.relative_to(root).parts)


def build_files(root: Path):
    for pattern in CMAKE_FILES:
        for path in root.rglob(pattern):
            if not skipped(path, root):
                yield path


def is_inside_gpl(path: Path, root: Path) -> bool:
    try:
        path.resolve().relative_to((root / GPL_DIR).resolve())
        return True
    except ValueError:
        return False


def check(root: Path) -> list[str]:
    problems: list[str] = []
    gpl = root / GPL_DIR
    if not gpl.is_dir():
        return []  # the process is not here at all: nothing can be linked

    # 1 and 2: build files outside the folder must not add, build, link or depend on it.
    add = re.compile(r"add_(subdirectory|executable|library)\s*\([^)]*" + re.escape(GPL_DIR), re.I | re.S)
    link = re.compile(r"target_link_libraries\s*\(([^)]*)\)", re.I | re.S)
    depend = re.compile(r"add_dependencies\s*\(([^)]*)\)", re.I | re.S)
    for cmake in build_files(root):
        if is_inside_gpl(cmake, root):
            continue
        text = cmake.read_text(encoding="utf-8", errors="replace")
        rel = cmake.relative_to(root)
        if add.search(text):
            problems.append(f"{rel}: builds or adds the GPL encoder folder")
        for match in link.finditer(text):
            if "draft-gpl-encoder" in match.group(1):
                problems.append(f"{rel}: links the GPL encoder process")
        for match in depend.finditer(text):
            if "draft-gpl-encoder" in match.group(1):
                problems.append(f"{rel}: depends on the GPL encoder process")

    # 3: no source outside the folder includes a header from inside it.
    include = re.compile(r'#\s*include\s*[<"]([^>"]*' + re.escape(GPL_DIR) + r'/[^>"]*)[>"]')
    for path in root.rglob("*"):
        if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES or skipped(path, root):
            continue
        if is_inside_gpl(path, root):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in include.finditer(text):
            problems.append(f"{path.relative_to(root)}: includes {match.group(1)}")

    # 3b: a glob that reaches the whole tree would sweep the folder into the engine's sources without ever naming it.
    wide_glob = re.compile(r"file\s*\(\s*GLOB(?:_RECURSE)?[^)]*(\$\{CMAKE_SOURCE_DIR\}|\$\{PROJECT_SOURCE_DIR\}"
                           r"|\*encoder-gpl\*)", re.I | re.S)
    for cmake in build_files(root):
        if is_inside_gpl(cmake, root):
            continue
        if wide_glob.search(cmake.read_text(encoding="utf-8", errors="replace")):
            problems.append(f"{cmake.relative_to(root)}: a glob over the source tree would pick up {GPL_DIR}/")

    # 4: no build file outside the folder asks to link the GPL encoders, or asks FFmpeg for GPL features.
    link_x264 = re.compile(
        r"(find_library\s*\([^)]*x26[45][^)]*\)"
        r"|pkg_check_modules\s*\([^)]*x26[45][^)]*\)"
        r"|target_link_libraries\s*\([^)]*x26[45][^)]*\)"
        r"|-lx26[45]\b)",
        re.I | re.S,
    )
    gpl_configure = re.compile(r"--enable-(gpl|nonfree)")
    for path in root.rglob("*"):
        if not path.is_file() or path.suffix.lower() not in BUILD_FILE_SUFFIXES or skipped(path, root):
            continue
        if is_inside_gpl(path, root):
            continue
        rel = path.relative_to(root)
        # This gate and the licence gate talk about these names on purpose.
        if rel.parts[:2] == ("tools", "ci") or rel.name == "check_ffmpeg_licence.py":
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        if link_x264.search(text):
            problems.append(f"{rel}: links a GPL encoder (x264/x265)")
        for match in gpl_configure.finditer(text):
            problems.append(f"{rel}: asks FFmpeg for --enable-{match.group(1)}")

    return problems


def self_test() -> int:
    failures = 0
    cases = [
        ("add_subdirectory(encoder-gpl)", "CMakeLists.txt", "builds or adds"),
        ("target_link_libraries(filmdraft-2027 PRIVATE draft-gpl-encoder)", "apps/CMakeLists.txt", "links the GPL encoder process"),
        ("add_dependencies(filmdraft-2027 draft-gpl-encoder)", "apps/CMakeLists.txt", "depends on the GPL encoder process"),
        ("#include \"encoder-gpl/src/main.cpp\"", "engine/src/render/Renderer.cpp", "includes encoder-gpl"),
        ('file(GLOB_RECURSE ENGINE_SOURCES ${CMAKE_SOURCE_DIR}/engine/src/*.cpp)', "engine/CMakeLists.txt",
         "a glob over the source tree"),
        ("target_link_libraries(filmdraft-2027 PRIVATE x264 x265)", "apps/CMakeLists.txt", "links a GPL encoder"),
        ("add_compile_options(--enable-gpl)", "cmake/Options.cmake", "asks FFmpeg for --enable-gpl"),
    ]
    for content, rel, expect in cases:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / GPL_DIR / "src").mkdir(parents=True)
            (root / GPL_DIR / "CMakeLists.txt").write_text("project(draft_gpl_encoder)\n", encoding="utf-8")
            target = root / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content + "\n", encoding="utf-8")
            found = check(root)
            if not any(expect in p for p in found):
                print(f"self-test FAILED: {rel} with {content!r} was not caught (got {found})")
                failures += 1
    # And a clean tree must pass.
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / GPL_DIR).mkdir()
        (root / GPL_DIR / "CMakeLists.txt").write_text("project(draft_gpl_encoder)\n", encoding="utf-8")
        (root / "CMakeLists.txt").write_text("add_subdirectory(engine)\n", encoding="utf-8")
        (root / "engine").mkdir()
        (root / "engine" / "main.cpp").write_text("int main() { return 0; }\n", encoding="utf-8")
        found = check(root)
        if found:
            print(f"self-test FAILED: a clean tree reported {found}")
            failures += 1
    print("encoder boundary gate self-test: " + ("FAILED" if failures else "ok"))
    return 1 if failures else 0


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if "--self-test" in sys.argv[1:]:
        return self_test()
    root = Path(args[0]).resolve() if args else Path(__file__).resolve().parents[2]
    problems = check(root)
    if problems:
        print("encoder boundary gate: FAILED")
        for p in problems:
            print("  " + p)
        return 1
    print("encoder boundary gate OK: the engine neither builds, links nor includes the GPL encoder process")
    return 0


if __name__ == "__main__":
    sys.exit(main())
