# Release notes

## 27.0.1 (in progress)

- **Export formats**: the export list now names every container and coding the build can really write, and every row
  in it is written and read back by a test. A row that cannot run here is greyed and says why instead of failing at
  the muxer. Audio-only (MP3, WAV, M4A, FLAC, Opus, AIFF), image sequences (PNG, TIFF, JPEG, OpenEXR), the video
  matrix (H.264, H.265, AV1, VP9, ProRes, DNxHR, MPEG-4 Part 2) and single stills (PNG, JPEG, TIFF, OpenEXR, WebP, PSD).
- **A separate encoder program for H.264 and H.265 with a real quality setting**: `draft-gpl-encoder.exe` ships beside
  the program. It is a separate program, not part of the engine, and it is the only reason H.264 and H.265 exports
  have a quality control that changes the file: the engine's own software H.264 encoder (OpenH264) has no quality
  setting at all, and there is no LGPL software H.265 encoder. The engine starts it and never links it. It is GPL, so
  its source ships with it in `licenses\encoder-gpl\` - that is the licence, not a courtesy. If the file is missing
  from a build, the export rows say so and nothing silently falls back.
