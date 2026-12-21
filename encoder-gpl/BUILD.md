# Building the process for a release

A release ships `draft-gpl-encoder` beside the program, because that is the only way the H.264 and H.265 rows reach a
person: the engine finds it there (`QD_GPL_ENCODER`, then beside the executable, then PATH) and uses it for those two
codings. Without it, the rows keep their reasons and nothing changes - which is the state every release was in before
this existed.

## What the release does

`tools/release/build-gpl-encoder.ps1` runs on the release machine, after the app has been installed into `dist`:

1. installs this folder's own vcpkg manifest (`encoder-gpl/vcpkg.json`), which asks for FFmpeg **with x264 and x265**
   - a GPL FFmpeg, in a folder of its own, never the engine's;
2. builds `encoder-gpl/` with it;
3. copies `draft-gpl-encoder.exe` into `dist\FilmDraft Pro\`, which is where the installed program will be;
4. writes `dist\Common\licenses\encoder-gpl\` with the notice, this file, and `encoder-gpl-source.zip` - the source of
   the exact build, which is what GPL-2.0 section 3 requires a distributor to provide.

`.github/workflows/release.yml` does the same on a Windows runner and uploads the staged folder as an artifact. It is
manual, and it is not a required check: it builds a GPL FFmpeg, which takes tens of minutes and has no business on
every pull request. What protects every pull request is the boundary gate in `ci.yml`.

## The licence, in one paragraph

The engine is LGPL and the process is GPL. Nothing GPL is linked into the engine: the engine starts the program,
writes pixels into a pipe, and reads a finished file back; where an export has sound, the engine encodes the sound
itself and muxes it with the picture, copying the video stream without decoding it. That reasoning, and the rules that
enforce it, live in the header of `tools/ci/check_encoder_boundary.py`. What this folder carries is the other half of
the obligation: **its source must be available to whoever receives the binary**. Today that is satisfied by this
repository being public. If the repository goes private, the release step above still writes the source archive
beside the binary, and that archive - or a public repository holding it - is what satisfies GPL-2.0 section 3.

## When it cannot be done

If a release cannot legally or practically carry the process - no GPL FFmpeg for the target, a store policy that
forbids a second GPL binary, a signing step that refuses it - then the release ships without it and the export list
says so, row by row, with the reason. A release must never ship a process that cannot encode, and must never let a row
claim a quality setting while the program behind it is absent.
