# Isolated-worker format fixtures

Authored test clips (no third-party footage): the first frame is four colour quadrants, the second is uniformly
dark. Generated with FFmpeg from a raw RGB source; the encoders are only used to make the files.

| File | Codec / layout | Size |
|---|---|---|
| prores-422-10bit.mov | ProRes 422 HQ, yuv422p10 | 128x72 |
| hevc-10bit.mp4 | HEVC Main 10, yuv420p10 | 128x72 |
| vp9.webm | VP9, yuv420p | 128x72 |
| av1.mkv | AV1, yuv420p | 128x72 |
| mpeg2.ts | MPEG-2 in MPEG-TS | 128x72 |
| mpeg2-422.mxf | MPEG-2 4:2:2 in MXF | 256x144 |
| mpeg4.avi | MPEG-4 Part 2 in AVI | 128x72 |
| mjpeg.avi | Motion JPEG, full range 4:2:2 | 128x72 |
| dnxhr.mov | DNxHR LB, yuv422p | 256x144 |
| h264-444.mkv | H.264 High 4:4:4 | 128x72 |
| h264-4k.mp4 | H.264, one frame | 3840x2160 (preview 1920x1080) |
| ffv1-unsupported.mkv | FFV1 (outside the worker's codec allowlist) | 128x72 |
