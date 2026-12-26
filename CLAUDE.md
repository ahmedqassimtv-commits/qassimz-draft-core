# Draft Core — notes for Claude

All working rules for this repo live in AGENTS.md (names, layout, build, engine rules, licences, workflow, CI).
Read it first; it is imported here so it loads with this file:

@AGENTS.md

Short version, for when you need it at a glance:
- EffectDraft is the company and brand; FilmDraft Pro 2027 is the one app built; effectdraft.com is the only website.
- Reply to the owner in Egyptian Arabic.
- Build: `cmake -S . -B build -G Ninja && cmake --build build`, then `./build/qd-tests` and `ctest --test-dir build/qcore`.
- Branch per task, push as soon as work exists, never touch files in someone else's open PR.
- Never edit `.github/expected_counts.json` in a PR; take the next free REG number from main.
- One merge at a time on main, on a green run of that exact head. The owner tests on Windows after the merges, a batch at a time (his decision, 26 December 2026), so a merge does not wait for him.
- Skills for this repo live in `.claude/skills/` (see its README).
