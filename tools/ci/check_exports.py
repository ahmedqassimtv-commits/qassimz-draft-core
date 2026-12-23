#!/usr/bin/env python3
"""Export gate: every function the public header declares must be exported by the built DLL, and nothing else.

    check_exports.py --header sdk/include/qassimz/draft.h --dumpbin exports.txt
    check_exports.py --self-test

The failure this catches: a function declared QD_API in the header but never defined, or defined without the
QD_API/dllimport switch in force, so the DLL links but the app cannot find the symbol at startup
("qd_account_device_id could not be located"). The header is the promise; dumpbin is what the binary delivers.

Declared-but-missing is an error. Exported-but-undeclared is an error too: the header is then lying about the
surface, and the next person to build against it gets a link error instead of a compile error.

A header the given one includes from its own folder ("draft_photo.h") is part of the same promise and is read with it.
"""
import os
import re
import subprocess
import sys
import tempfile

DECL = re.compile(r"^QD_API\s+(?P<ret>.+?)\b(?P<name>[A-Za-z_]\w*)\s*\(")
# dumpbin /exports row: "          1    0 000012345 qd_version" (x64 names are undecorated; 32-bit ones carry
# a leading underscore, and forwarders carry "= MODULE.name").
ROW = re.compile(r"^\s*\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(?P<name>[A-Za-z_@$?][\w@$?]*)")


INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def read_header(path, seen=None):
    """The header's text with the headers it includes from its own folder, each once."""
    seen = set() if seen is None else seen
    path = os.path.normpath(path)
    if path in seen:
        return ""
    seen.add(path)
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    parts = [text]
    for name in INCLUDE.findall(text):
        beside = os.path.join(os.path.dirname(path), name)
        if os.path.isfile(beside):
            parts.append(read_header(beside, seen))
    return "\n".join(parts)


def declared(header_text):
    """Function names the header exports, in declaration order, deduplicated."""
    names = []
    seen = set()
    for line in header_text.splitlines():
        if line.lstrip().startswith("#"):
            continue
        m = DECL.match(line.strip())
        if not m:
            continue
        name = m.group("name")
        if name not in seen:
            seen.add(name)
            names.append(name)
    return names


def exported(dumpbin_text):
    """Function names the DLL exports, from `dumpbin /exports` output."""
    names = set()
    started = False
    for line in dumpbin_text.splitlines():
        if "ordinal" in line and "name" in line:
            started = True
            continue
        if not started:
            continue
        m = ROW.match(line)
        if not m:
            continue
        name = m.group("name")
        # 32-bit builds prefix an underscore; strip it so the comparison is about the C name.
        if name.startswith("_") and not name.startswith("__"):
            name = name[1:]
        # Drop stdcall decoration, if a 32-bit build ever appears: qd_foo@8 -> qd_foo
        name = name.split("@", 1)[0]
        names.add(name)
    return names


def compare(header_text, dumpbin_text):
    want = declared(header_text)
    have = exported(dumpbin_text)
    if not want:
        raise SystemExit("export gate: no QD_API declarations found in the header (the parser is broken)")
    if not have:
        raise SystemExit("export gate: no exports found in the dumpbin output (the parser is broken)")
    missing = [n for n in want if n not in have]
    extra = sorted(have - set(want))
    return want, have, missing, extra


def run(header_path, dumpbin_path):
    header_text = read_header(header_path)
    dumpbin_text = open(dumpbin_path, encoding="utf-8", errors="replace").read()
    want, have, missing, extra = compare(header_text, dumpbin_text)
    ok = True
    if missing:
        ok = False
        print(f"export gate: {len(missing)} declared in the header, not exported by the DLL:")
        for n in missing:
            print(f"  - {n}")
    if extra:
        ok = False
        print(f"export gate: {len(extra)} exported by the DLL, not declared QD_API in the header:")
        for n in extra:
            print(f"  + {n}")
    if ok:
        print(f"export gate: {len(want)} declared, {len(have)} exported, they match")
        return 0
    return 1


SELF_HEADER = """\
#if defined(_WIN32)
#  if defined(QD_BUILDING_DLL)
#    define QD_API __declspec(dllexport)
#  else
#    define QD_API __declspec(dllimport)
#  endif
#endif
QD_API const char* qd_version(void);
QD_API qd_project* qd_project_new(const char* name);
QD_API void qd_set_callback(void (*cb)(int));
QD_API int qd_account_device_id(char* out, size_t n);
"""

SELF_DUMPBIN = """\
Dump of file EffectDraftCore.dll

File Type: DLL

  Section contains the following exports for EffectDraftCore.dll

    00000000 characteristics
    6A000000 time date stamp
        0.00 version
           1 ordinal base
           4 number of functions
           4 number of names

    ordinal hint RVA      name

          1    0 00001234 qd_version
          2    1 00001500 qd_project_new
          3    2 00001700 qd_set_callback
          4    3 00001900 qd_account_device_id
"""


def self_test():
    def check(label, header, dumpbin, want_missing, want_extra):
        _, _, missing, extra = compare(header, dumpbin)
        if missing != want_missing or extra != want_extra:
            print(f"self-test FAILED ({label}): missing={missing} extra={extra}, "
                  f"expected missing={want_missing} extra={want_extra}")
            return False
        return True

    ok = True
    # The good case passes.
    ok &= check("matching", SELF_HEADER, SELF_DUMPBIN, [], [])
    # A declared function the DLL does not export is caught: this is the startup-crash bug.
    ok &= check("missing", SELF_HEADER,
                SELF_DUMPBIN.replace("          4    3 00001900 qd_account_device_id\n", ""),
                ["qd_account_device_id"], [])
    # An export nobody declared is caught: the header undercounts the surface.
    ok &= check("extra", SELF_HEADER,
                SELF_DUMPBIN + "          5    4 00001A00 qd_undocumented\n", [], ["qd_undocumented"])
    # The parser sees every declaration, including one whose return type is a pointer and one taking a
    # function pointer argument.
    names = declared(SELF_HEADER)
    if names != ["qd_version", "qd_project_new", "qd_set_callback", "qd_account_device_id"]:
        print(f"self-test FAILED (parse): {names}")
        ok = False
    # A dumpbin output with no export table is not silently "everything is missing": it is a broken read.
    try:
        compare(SELF_HEADER, "Dump of file x.dll\n\nFile Type: DLL\n")
    except SystemExit:
        pass
    else:
        print("self-test FAILED (empty): an empty dumpbin read was accepted")
        ok = False
    # A header beside the main one counts: without this every function in it would read as "exported, not declared".
    with tempfile.TemporaryDirectory() as folder:
        main_header, beside = os.path.join(folder, "main.h"), os.path.join(folder, "part.h")
        with open(main_header, "w", encoding="utf-8") as f:
            f.write('#include <stdint.h>\n#include "part.h"\n#include "not_here.h"\nQD_API int qd_one(void);\n')
        with open(beside, "w", encoding="utf-8") as f:
            f.write('#include "main.h"\nQD_API int qd_two(void);\n')
        if sorted(declared(read_header(main_header))) != ["qd_one", "qd_two"]:
            print("self-test FAILED (include): the header beside the main one was not read once")
            ok = False
    print("export gate self-test: " + ("ok" if ok else "FAILED"))
    return 0 if ok else 1


def main(argv):
    if "--self-test" in argv:
        return self_test()
    header = None
    dumpbin = None
    i = 0
    while i < len(argv):
        if argv[i] == "--header" and i + 1 < len(argv):
            header = argv[i + 1]
            i += 2
        elif argv[i] == "--dumpbin" and i + 1 < len(argv):
            dumpbin = argv[i + 1]
            i += 2
        else:
            i += 1
    if not header or not dumpbin:
        return int(bool(sys.stderr.write(__doc__)) or 2)
    return run(header, dumpbin)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
