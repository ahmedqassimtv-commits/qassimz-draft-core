#!/usr/bin/env python3
"""Gate: the host's UI resource handler is registered for every host, not only a preview-enabled one.

The handler serves the UI's own files out of the app's folder (serve_ui_asset) and the /results/ route is one
branch inside it. Registering it inside `if (options_.lookup_frame_result)` meant a host with a UI and no preview
route - FontDraft - registered nothing: the page was never served, the fallback page is on the same origin and was
not served either, and the window showed nothing. This gate fails if the registration goes back inside that
condition, or if the condition that guards it is not the handler's own.

Run: check_ui_handler.py [--self-test] [FILE]
"""
import sys

DEFAULT = "qcore/engine/qcore-host/src/webview.cpp"
REGISTER = "add_WebResourceRequested("


def enclosing_conditions(text, needle):
    """The conditions of every block that encloses `needle` in `text`, outermost first."""
    found = []
    i, cond, braces = 0, None, []
    while i < len(text):
        if text.startswith(needle, i):
            found.append(list(braces))
            i += len(needle)
            continue
        if text.startswith("if", i) and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")) \
                and (i + 2 >= len(text) or not (text[i + 2].isalnum() or text[i + 2] == "_")):
            j = text.find("(", i)
            if j == -1:
                i += 2
                continue
            depth, k = 0, j
            while k < len(text):
                if text[k] == "(":
                    depth += 1
                elif text[k] == ")":
                    depth -= 1
                    if depth == 0:
                        break
                k += 1
            # A registration can sit inside the condition itself (checked(core_->add_WebResourceRequested(...))),
            # so the condition's own text is searched too, against the blocks that enclose the `if`.
            if needle in text[j + 1:k]:
                found.append(list(braces))
            cond = " ".join(text[j + 1:k].split())
            i = k + 1
            continue
        c = text[i]
        if c == "{":
            braces.append(cond)
            cond = None
        elif c == "}":
            if braces:
                braces.pop()
        elif c == ";":
            cond = None
        i += 1
    return found


def check(text):
    """(problems, note) for one file's text."""
    problems = []
    sites = enclosing_conditions(text, REGISTER)
    if not sites:
        return [f"no {REGISTER} registration found: the handler this gate is about is gone"], ""
    for conds in sites:
        for c in [x for x in conds if x]:
            if "lookup_frame_result" in c:
                problems.append(
                    "the UI resource handler is registered inside `if (" + c + ")`: a host with no frame-result "
                    "lookup registers nothing and its page is never served")
        if not any(c and "registers_ui_handler" in c for c in conds):
            problems.append(
                "the UI resource handler is registered outside `if (detail::registers_ui_handler(...))`: the guard "
                "this gate looks for is missing, so nothing pins the registration to the handler's own condition")
    note = f"{len(sites)} registration site(s), every one guarded by registers_ui_handler and none by the frame-result lookup"
    return problems, note


BAD = """
void start() {
  if (options_.lookup_frame_result) {
    result_origin_ = "https://" + options_.security.allowed_host;
    core_->add_WebResourceRequested(cb, &token_);
  }
}
"""
GOOD = """
void start() {
  if (detail::registers_ui_handler(options_.security.allowed_host)) {
    result_origin_ = "https://" + options_.security.allowed_host;
    core_->add_WebResourceRequested(cb, &token_);
  }
}
"""
NESTED = """
void start() {
  if (detail::registers_ui_handler(host)) {
    if (options_.lookup_frame_result) {
      core_->add_WebResourceRequested(cb, &token_);
    }
  }
}
"""


def self_test():
    cases = [(BAD, True, "the registration inside the frame-result branch is refused"),
             (NESTED, True, "a registration nested one level deeper is refused too"),
             (GOOD, False, "the registration under the handler's own guard passes"),
             ("void f() {}", True, "a file with no registration at all is refused")]
    for text, want_problem, why in cases:
        problems, _ = check(text)
        if bool(problems) != want_problem:
            print(f"self-test FAILED: {why}: problems={problems}")
            return 1
        print(f"self-test ok: {why}")
    return 0


def main():
    args = sys.argv[1:]
    if "--self-test" in args:
        return self_test()
    path = next((a for a in args if not a.startswith("-")), DEFAULT)
    problems, note = check(open(path, encoding="utf-8").read())
    if problems:
        print(f"check_ui_handler: {path}")
        for p in problems:
            print("  -", p)
        return 1
    print(f"check_ui_handler: {path}: {note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
