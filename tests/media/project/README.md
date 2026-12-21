# Project files for the tests

## `two-sequences.fdproj`

A real project file, saved by the build of 2026-12-20 - before the sequence a person was working in was recorded in
the file. Two sequences: `Sequence 01`, which is empty, and `Acceptance 1080p25`, which holds the work (five clips on
V1, four on A1, a title and a transition).

It comes from the acceptance run's own report: run 50679371171 on `tests/acceptance-film`, artifact 17388322288
(`Acceptance.fdproj`). It is here unchanged, so a test can open a file this program really wrote rather than one the
test writes for itself - the point of the file is the shape of the projects people already have.

Nothing in it points at a file that is not in the repository in a way that matters to these tests: the tests open it
to read its sequences, and never render from it.
