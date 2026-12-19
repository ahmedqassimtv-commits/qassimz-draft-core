# Mistakes

Append only. Newest last. Never rewrite an old entry: a mistake log that is edited afterwards stops being evidence.

Every entry says what went wrong, how it showed up (run id, PR, screenshot), the root cause, and the rule or check that stops it happening again. Where a check exists, it names the file that carries it.

## 2026-12-19 - CI built the program and never started it

**What went wrong.** The Windows job linked `FilmDraftPro2027.exe` on every run and no job ever launched it. The tests link `filmdraft2027_ui`, the interface library, and never the program, so a crash in `main.cpp`, a DLL that was not deployed, or a render path that draws nothing all reached a green run.

**How it showed up.** Run 50482991706 (PR #86): the log shows `Linking CXX executable FilmDraftPro2027.exe` at 11:59:14 and no step runs the binary. The owner's own machine was the only place the program was ever started.

**Root cause.** The workflow proved compilation and called it proof of the app. Nothing in CI started the program, and no test could, because the tests do not link it.

**Rule that stops it.** The Windows job starts the program with `FILMDRAFT_SHOT` (its own hook: draw, save the window as PNG, close, exit 0 only when the picture was saved), then opens the PNG and fails unless it is at least 320x200 with eight or more distinct colours in a sampled grid. A blank window fails even though the process exited 0. Landed as #92 (merge 3bfc32f); run 50489028664 reports "window picture: 1040x736, 119 distinct colours". The step lives in `.github/workflows/ci.yml`.

## 2026-12-19 - Windows builds shipped without a PDB

**What went wrong.** Windows release builds did not keep the program's `.pdb`, so a crash dump from the owner's machine could not be symbolised: the addresses in it named nothing.

**How it showed up.** The build's own output: the linker wrote the `.pdb` and nothing kept or shipped it, so the artifact for a release build had no symbols beside the binary.

**Root cause.** The build configuration treated symbols as a by-product of the compile rather than part of what ships with the program.

**Rule that stops it.** The Windows build keeps the program's `.pdb` beside the binary, so a crash report can be named. Landed as e7d52b1 ("build(windows): keep the program's .pdb, so a user's crash report can be named").

## 2026-12-19 - A vcpkg lock was misread as a second build

**What went wrong.** A vcpkg lock line in a Windows job log was read as evidence that a second build was running at the same time against the same directory, and that conclusion was carried into a status report before it was checked.

**How it showed up.** The Windows job log: vcpkg prints that it is waiting on a lock as ordinary progress, and the same job was the only build in the run.

**Root cause.** One line of a log was read as a state of the world, without looking at the run's job list, which shows what is actually running.

**Rule that stops it.** What is running is read from the run's job list, not inferred from a log line. A log line says what one process printed, never how many processes there are.

## 2026-12-19 - A red run nearly dismissed as superseded

**What went wrong.** Run 311 on `ci/windows-app` was reported as "history, not a live failure" because the PR had been closed minutes earlier. Underneath it were two real defects: a guard whose log capture never saw the line it looked for, and Qt 6.5.3 headers that do not compile with the runner's MSVC (`qvarlengtharray.h: 'stdext': identifier not found`).

**How it showed up.** Run 311 (PR #91, job 155782634254): the guard step failed at 12:32:31 while the configure output at 12:32:27 did contain "building the FilmDraft Pro interface", and the build then failed on Qt's own headers at 12:33:52.

**Root cause.** "The PR is closed" was treated as a diagnosis. Age and status are facts about a run, not explanations of why it failed.

**Rule that stops it.** Every red run is opened and diagnosed, whatever its age and whatever happened to its branch afterwards. If a later commit already covers the fix, the entry names that commit and the green run that proves it. "Superseded" is never a conclusion on its own.

## 2026-12-19 - A config was read instead of the build log

**What went wrong.** Two statements went to the owner that no CI job builds the app, based on the workflow's flags: the Windows job sets `QD_BUILD_FILMDRAFT=OFF` and the Linux image has no Qt. Both statements were wrong for the program that matters, `FilmDraftPro2027.exe`, which the same Windows job links on every run.

**How it showed up.** Run 50482991706, the job log: `[568/570] Linking CXX executable FilmDraftPro2027.exe`. The flags said nothing about `QD_BUILD_APPS`, which defaults ON, and the 2027 program is built whenever `WIN32` and `MSVC` and `QD_BUILD_APPS` hold.

**Root cause.** A workflow's configuration says what was asked for. Only the log says what happened, and the two were treated as the same thing.

**Rule that stops it.** A statement about what a job does is taken from its log, with the run id. Configuration is used only to explain why a log looks the way it does.
