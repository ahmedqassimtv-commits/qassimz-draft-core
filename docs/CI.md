# CI: the count gate

Every test suite must produce the number of checks pinned for it in `.github/expected_counts.json`. The gate is
`tools/ci/count_gate.py`; its own tests are `tools/ci/test_count_gate.py` and run in the `gates` job, so a change to
the gate is checked before it can fail anyone else.

## Per suite, not one total per platform

A single total per platform means every merge anywhere rewrites the number every open pull request is measured
against, so each merge costs every other branch a full re-run. Keyed by suite, a merge in another lane changes other
lines and cannot move this one. The file is one suite per line for the same reason: two lanes never edit the same
line.

A pull request checks only the suites its own diff touches: a `qd:` suite for the source file it lives in, a `gtest:`
suite for a change under `qcore/` that is not under `qcore/docs/` and not a `.md`. On main every suite is checked.

## Main is the only writer

A pull request never edits `.github/expected_counts.json`.

- An increase passes with a notice naming the suite and both numbers.
- A suite the file has never heard of passes with a notice.
- A drop fails unless the file carries a `reason` beside that suite saying where the checks went.

Main writes the numbers. Each job that measures counts keeps its output on a main run
(`counts-linux`, `counts-tsan`, `counts-asan`, `counts-qcore-tsan`, `counts-windows`), and the `record-counts` job
needs those five, writes every platform's numbers from what that run measured, and commits only when a number
actually moved.

The guard is the first line of its commit step: `git diff --quiet` on the file. If the file already equals what was
measured, nothing is committed and the job says `counts unchanged: nothing to record, so nothing is committed`. That
is what stops a run chasing the commit it made: the next run finds nothing to write.

One limit, recorded in `docs/mistakes.md`: a push made with the workflow's own token does not start a workflow run, so
the record commit is the one commit on main with no run of its own. Its content is only the numbers the run that just
passed measured, and any later push to main re-checks every suite against them.
