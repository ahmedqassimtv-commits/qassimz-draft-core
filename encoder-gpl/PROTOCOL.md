# The pipe between the engine and `draft-gpl-encoder`

Version 1. Both sides refuse a version they do not know; a change to the frame layout or the header's meaning is a new
version, not a tweak.

## The engine writes

1. **One header line**: a flat JSON object of scalars, UTF-8, one `\n` at the end. No nesting, no arrays, no escapes
   beyond `\"` and `\\`. Keys:

   | key | meaning |
   |---|---|
   | `version` | `"1"` |
   | `path` | the file to write, as the engine wants it named |
   | `container` | the FFmpeg muxer name: `mp4`, `mov`, `matroska`, ... |
   | `codec` | `"h264"` or `"hevc"` |
   | `width`, `height` | the frame size in pixels |
   | `fpsNum`, `fpsDen` | the frame rate as a fraction, e.g. `25` and `1`, or `30000` and `1001` |
   | `crf` | the quality, on the x264/x265 scale (0-51, lower is better) |
   | `preset` | the x264/x265 preset name, e.g. `medium` |

2. **Frames**, back to back, until the pipe closes: each frame is `width * height * 4` bytes, RGBA8, rows top to bottom,
   no padding between rows or frames. This is exactly the engine's own 8-bit frame layout, so nothing is converted on
   the engine's side of the pipe.

## The process writes

One JSON line per event on stdout:

- `{"ready":true,"encoder":"libx264","version":1}` once the encoder and the file are open and it is ready for frames.
- `{"frames":N,"bytes":M}` at the end, after the trailer is written.
- `{"error":"..."}` on any failure, with a non-zero exit code and the detail also on stderr.

`--probe` is the exception: it takes no header, reads nothing, and answers
`{"version":1,"encoders":{"libx264":true,"libx265":true}}`, which is how the engine decides whether software H.264 and
H.265 can be offered at all.

## Rules

- A frame that arrives short is an error, never a padded frame: the two sides disagreeing about the size is a bug, and
  a silently padded frame is a corrupted file that looks fine.
- The process writes the whole file itself, muxer included. Nothing GPL crosses the pipe: bytes of pixels go in, a
  finished file comes out.
- The engine never reads the process's stdout as anything but these JSON lines, and never writes to its stderr.
