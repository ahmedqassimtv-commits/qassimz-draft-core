#!/usr/bin/env python3
"""The functions in a crash of qd-tests on Windows.

tests/test_main.cpp prints every frame as module+offset; the linker's maps say which function an offset is in.
Usage: where_it_crashed.py LOG MAP...   |   where_it_crashed.py --self-test
"""
import bisect
import pathlib
import re
import sys

FRAME = re.compile(r"  at ([^+\s]+)\+0x([0-9a-f]+)")
SYMBOL = re.compile(r"^ [0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s")
BASE = re.compile(r"Preferred load address is ([0-9a-f]{16})")


def read_map(text):
    """The functions of one map as sorted (offset, name)."""
    base = BASE.search(text)
    if not base:
        return []
    start = int(base.group(1), 16)
    found = (SYMBOL.match(line) for line in text.splitlines())
    return sorted((int(m.group(2), 16) - start, m.group(1)) for m in found if m and int(m.group(2), 16) >= start)


def frames(log, maps):
    for module, offset in FRAME.findall(log):
        at = int(offset, 16)
        symbols = maps.get(pathlib.PurePath(module).stem.lower(), [])
        i = bisect.bisect_right(symbols, (at, "\uffff")) - 1
        yield f"{module}+0x{offset}" + (f"  {symbols[i][1]}+0x{at - symbols[i][0]:x}" if i >= 0 else "")


def self_test():
    text = (" app\n\n Preferred load address is 0000000140000000\n\n"
            " 0001:00000010       ?paint@@YAXXZ              0000000140001010 f   a.obj\n"
            " 0001:00000200       ?end@@YAXXZ                0000000140001200 f   a.obj\n")
    got = list(frames("CRASH\n  at d2d1.dll+0x10\n  at qd-tests.exe+0x1234\n  at qd-tests.exe+0x1011\n", {"qd-tests": read_map(text)}))
    want = ["d2d1.dll+0x10", "qd-tests.exe+0x1234  ?end@@YAXXZ+0x34", "qd-tests.exe+0x1011  ?paint@@YAXXZ+0x1"]
    if got != want:
        print("where_it_crashed self-test failed:", got)
        return 1
    print("where_it_crashed self-test OK")
    return 0


def main(args):
    if args == ["--self-test"]:
        return self_test()
    if not args:
        print(__doc__)
        return 2
    maps = {pathlib.Path(p).stem.lower(): read_map(pathlib.Path(p).read_text(errors="replace")) for p in args[1:]}
    log = pathlib.Path(args[0])
    lines = list(frames(log.read_text(errors="replace"), maps)) if log.exists() else []
    print("\n".join(lines) if lines else "no crash in the log")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
