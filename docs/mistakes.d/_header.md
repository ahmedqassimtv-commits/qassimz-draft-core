# Mistakes

What went wrong, what it cost, and what keeps it from happening again. One entry per mistake, newest last.

**This file is assembled from `docs/mistakes.d/`; do not edit it by hand.** Each entry is one file there, named
`<date>-<nn>-<lane>.md`, and `tools/ci/mistakes.py --assemble` writes this file from them on main. A pull request
adds a fragment and never touches this file, so two lanes fixing two different things cannot conflict on one line -
which used to cost a whole CI run each time, because GitHub cannot build a merge commit for a conflicted pull
request and no run starts at all. Entries are never rewritten or deleted: a mistake that is later understood
differently gets a new entry that says so.

| date | lane | what happened | what it cost | what changed |
|---|---|---|---|---|
