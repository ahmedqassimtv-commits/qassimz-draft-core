# Files made by Adobe Premiere Pro

Made with Premiere Pro 2025 (25.x) on Windows on 2026-12-17, from the two test clips qd-tests makes
(`qd_panel_a.mp4`, 1 s, and `qd_panel_b.mp4`, 2 s: 64x36, 25 fps, stereo 48 kHz). The Windows user name in the
peak-file paths was replaced with `user`; the .prproj files were re-compressed after that (gzip, mtime 0).

| File | How Premiere made it |
|---|---|
| `premiere-2025-from-xml.prproj` | File > Open of the FCP7 XML Draft Core exported for a timeline of the two clips (V1 and A1), then Save As. The XML then described the audio as one channel, so the clips are mono here. |
| `premiere-2025-stereo.prproj` | The same project after File > Import of `qd_panel_a.mp4` and New Sequence From Clip (a stereo clip on a stereo track), then Save As. |
| `premiere-2025-marker.prproj` | A Draft Core export of the stereo shot opened in Premiere, then Markers > Add Marker at frame 10, named `Logo`, 5 frames long, comment `end of intro`, and Save As: Premiere's own form of a sequence marker (a `Marker` object holding its `DVAMarker` JSON). |
| `premiere-2025-transitions.prproj` | A Draft Core export of clips A (0-1 s) and B (1-3 s) opened in Premiere, then Sequence > Apply Video Transition with both clips selected (Cross Dissolve at A's head, centred on the cut, and at B's tail), Gaussian Blur dropped on the clips (Blurriness 0 on A, set to 12 on B), and Save As: Premiere's own form of transitions and of an effect with its parameters. |
| `premiere-2025-cases.xml` | File > Export > Final Cut Pro XML of a sequence with a stereo clip (V1/A1, linked), a still PNG (V1) and a mono WAV (A2) and a marker: Premiere's own form of a track of mono clips (a stereo track with `totalExplodedTrackCount="1"`). |
| `premiere-2025-stereo.xml` | File > Export > Final Cut Pro XML of that stereo sequence: Premiere's own form of a stereo track (two xmeml tracks, `premiereTrackType="Stereo"`). |

They are used by `tests/test_interchange.cpp` and as fuzz seeds (`fuzz/corpus/prproj`, `fuzz/corpus/fcp7`).
