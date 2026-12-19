# Mistakes

What went wrong, what it cost, and what keeps it from happening again. One entry per mistake, newest last. An entry is
appended by the pull request that fixes the mistake, and it is the last thing that PR touches so a rebase resolves it
cleanly. Entries are never rewritten or deleted: a mistake that is later understood differently gets a new entry that
says so.

| date | lane | what happened | what it cost | what changed |
| --- | --- | --- | --- | --- |
| 2026-12-19 | interface (Preferences > Graphics) | A dropdown's selected index was passed to `choiceField` as a ternary, which is an rvalue, and that function takes `int&`. MSVC accepted it; GCC rejected it, so the Linux, ASan and TSan builds of the branch failed to compile while the Windows one passed. | One branch's run red on three jobs for a one-line mistake, found only by reading the run's log. | The index is a named `int` now. Before pushing a page that calls a function taking a reference, build it with GCC as well as MSVC: `g++ -fsyntax-only -std=c++20 -I apps/filmdraft-2027/ui -I sdk/include -I engine/include -I draftui/include -I engine/src <file>.cpp`. |
| 2026-12-19 | interface (Preferences) | Rows whose settings nothing reads were *hidden* from their page, and pages were going to be pruned the same way. The product owner's rule is the opposite: nothing is deleted, a page or a row that cannot act is greyed and says why, and it opens by itself when it starts working. | The Audio Hardware page lost five rows, and the audit's shape was wrong before it shipped. Both were redone before merge: every page stays, greyed with a reason, and the rows are back with theirs. | Ask what happens to a control that does not work yet before choosing between hiding it and disabling it. Hiding was never the user's rule; "visible, disabled, with its reason" was, and it is the rule the tests now enforce. |
