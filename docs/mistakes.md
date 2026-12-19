# Mistakes

What went wrong, what it cost, and what keeps it from happening again. One entry per mistake, newest last. An entry is
appended by the pull request that fixes the mistake, and it is the last thing that PR touches so a rebase resolves it
cleanly. Entries are never rewritten or deleted: a mistake that is later understood differently gets a new entry that
says so.

| date | lane | what happened | what it cost | what changed |
| --- | --- | --- | --- | --- |
| 2026-12-19 | interface (Preferences > Graphics) | A dropdown's selected index was passed to `choiceField` as a ternary, which is an rvalue, and that function takes `int&`. MSVC accepted it; GCC rejected it, so the Linux, ASan and TSan builds of the branch failed to compile while the Windows one passed. | One branch's run red on three jobs for a one-line mistake, found only by reading the run's log. | The index is a named `int` now. Before pushing a page that calls a function taking a reference, build it with GCC as well as MSVC: `g++ -fsyntax-only -std=c++20 -I apps/filmdraft-2027/ui -I sdk/include -I engine/include -I draftui/include -I engine/src <file>.cpp`. |
