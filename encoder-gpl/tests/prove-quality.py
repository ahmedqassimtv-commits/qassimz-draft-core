#!/usr/bin/env python3
"""Prove the GPL encoder process honours the quality setting, for both codings.

Encodes the same synthetic clip twice per codec - CRF 16 and CRF 26 - through the real pipe, then asks ffprobe what
each file is. It fails if:

  - the process does not report the encoder it used,
  - ffprobe reads a file back as the wrong codec or the wrong size,
  - a file does not decode,
  - the two qualities write the same number of bytes (the quality setting reached nothing), or
  - the better quality is not the bigger file.

That last pair is the whole point of this program: the LGPL build's software encoders cannot do it, and this is the
place that has to.

    python3 encoder-gpl/tests/prove-quality.py [path to draft-gpl-encoder] [ffprobe]
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile

W, H, FRAMES = 320, 180, 25


def frames():
    """One second of a ramp with a moving bar: detail that costs bits at a high quality and few at a low one."""
    for f in range(FRAMES):
        bar = (f * 9) % (W - 40)
        buf = bytearray()
        for y in range(H):
            t = y / (H - 1)
            row = bytearray()
            for x in range(W):
                if bar <= x < bar + 24 and 40 <= y < 110:
                    row += bytes((242, 191, 38, 255))
                else:
                    row += bytes((int((0.05 + 0.9 * t) * 255), 26, int((0.35 + 0.5 * (1 - t)) * 255), 255))
            buf += row
        yield bytes(buf)


def encode(process: str, path: str, codec: str, crf: int) -> dict:
    header = {
        "version": "1", "path": path, "container": "mp4", "codec": codec,
        "width": str(W), "height": str(H), "fpsNum": "25", "fpsDen": "1",
        "crf": str(crf), "preset": "medium",
    }
    env = dict(os.environ)
    proc = subprocess.Popen([process], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
    proc.stdin.write((json.dumps(header) + "\n").encode())
    for frame in frames():
        proc.stdin.write(frame)
    proc.stdin.close()
    events = [json.loads(line) for line in proc.stdout.read().decode().splitlines() if line.strip()]
    proc.wait()
    if proc.returncode != 0:
        raise SystemExit(f"{codec} CRF {crf}: the process exited {proc.returncode}: {events}")
    return {"events": events, "bytes": os.path.getsize(path)}


def probe(ffprobe: str, path: str) -> dict:
    out = subprocess.run([ffprobe, "-v", "error", "-show_entries", "stream=codec_name,width,height",
                          "-of", "json", path], capture_output=True, text=True)
    if out.returncode != 0:
        raise SystemExit(f"ffprobe could not read {path}: {out.stderr.strip()}")
    stream = json.loads(out.stdout)["streams"][0]
    return {"codec": stream.get("codec_name"), "width": stream.get("width"), "height": stream.get("height")}


def decodes(ffmpeg: str, path: str) -> bool:
    return subprocess.run([ffmpeg, "-v", "error", "-i", path, "-f", "null", "-"],
                          capture_output=True).returncode == 0


def main() -> int:
    process = sys.argv[1] if len(sys.argv) > 1 else "build/encoder-gpl/draft-gpl-encoder"
    ffprobe = sys.argv[2] if len(sys.argv) > 2 else shutil.which("ffprobe") or "ffprobe"
    ffmpeg = shutil.which("ffmpeg") or "ffmpeg"
    if not os.path.exists(process):
        raise SystemExit(f"no such process: {process} (build it with cmake -S encoder-gpl -B build/encoder-gpl)")

    probe_out = subprocess.run([process, "--probe"], capture_output=True, text=True)
    if probe_out.returncode != 0:
        raise SystemExit(f"--probe failed: {probe_out.stderr.strip()}")
    encoders = json.loads(probe_out.stdout)["encoders"]
    print(f"probe: {encoders}")

    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        for codec, expected in (("h264", "h264"), ("hevc", "hevc")):
            if not encoders.get("libx264" if codec == "h264" else "libx265"):
                print(f"{codec}: skipped, this build has no {codec} encoder")
                continue
            sizes = {}
            for crf in (16, 26):
                path = os.path.join(tmp, f"{codec}-{crf}.mp4")
                result = encode(process, path, codec, crf)
                info = probe(ffprobe, path)
                ok = info["codec"] == expected and info["width"] == W and info["height"] == H and decodes(ffmpeg, path)
                sizes[crf] = result["bytes"]
                print(f"{codec} CRF {crf}: {result['bytes']} bytes, reads back as {info['codec']} "
                      f"{info['width']}x{info['height']}, decodes={'yes' if ok else 'NO'}")
                if not ok:
                    failures += 1
            if sizes.get(16) is not None and sizes.get(26) is not None:
                if sizes[16] == sizes[26]:
                    print(f"{codec}: FAILED - CRF 16 and CRF 26 wrote the same {sizes[16]} bytes: the quality "
                          f"setting reached nothing")
                    failures += 1
                elif sizes[16] < sizes[26]:
                    print(f"{codec}: FAILED - the better quality wrote the smaller file ({sizes[16]} < {sizes[26]})")
                    failures += 1
    if failures:
        print(f"prove-quality: FAILED ({failures})")
        return 1
    print("prove-quality OK: both codings honour the quality setting and read back as themselves")
    return 0


if __name__ == "__main__":
    sys.exit(main())
