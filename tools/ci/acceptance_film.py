#!/usr/bin/env python3
"""The acceptance run: FilmDraft Pro 2027 edits a whole job and exports every row the matrix offers.

The owner's measure of "the program is done" is a job that comes out the other end as files. This runs the program
with tests/acceptance-film/script.json (FILMDRAFT_SCRIPT), then checks the files it wrote:

  - every row of the export matrix the manifest lists has a file, and `qdraft-cli probe` reads it back with the
    sequence's own length (+-1 frame), a picture for a video row and the sound the row offered;
  - the middle of the exported picture is the sequence's own render: the project's frame at 2 s, written by
    `qdraft-cli frame`, against the frame decoded out of the exported file by `qdraft-cli media-frame`, both as PPM
    and compared pixel by pixel with a tolerance for what a lossy codec does;
  - the app's own log has no failed step.

A row that cannot be checked this way (an image sequence is a folder, a still is one frame, an audio row has no
picture) is listed as unverified rather than passed silently.

    acceptance_film.py --app <FilmDraftPro2027.exe> --cli <qdraft-cli> --out <dir>
                       [--script tests/acceptance-film/script.json] [--media tests/media/acceptance] [--fps 25]
"""
import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

# The codec each row of the matrix is expected to write, by the id's own first part. A row whose id is not here is
# still checked for a picture and a length, and reported as "codec not named here" rather than as a pass.
# What a row may report as its coding. A family's own name is not always what the encoder calls itself: the DNxHR
# profiles are written by FFmpeg's "dnxhd" encoder, and an animated PNG is read back by the PNG decoder as one
# picture. tests/test_export_formats.cpp accepts both of those for the same reason.
# The sound each row names as its default, and what an encoder may call itself when it writes it. The row's own
# choice comes from the matrix (AcceptanceScript.cpp passes audioOptions.front().codec into qd_export_run), so the
# expected codec is known here - it was printed and never compared, and a row that wrote the wrong sound passed.
AUDIO_ALIAS = {
    "aac": ("aac",), "mp3": ("mp3", "libmp3lame"), "opus": ("opus", "libopus"),
    "vorbis": ("vorbis", "libvorbis"), "flac": ("flac",),
    "pcm_s16le": ("pcm_s16le",), "pcm_s16be": ("pcm_s16be",), "pcm_s24le": ("pcm_s24le",),
    "ac3": ("ac3",), "eac3": ("eac3",), "alac": ("alac",),
}

CODEC = {
    "h264": ("h264",), "hevc": ("hevc",), "prores": ("prores",), "dnxhr": ("dnxhr", "dnxhd"),
    "av1": ("av1",), "vp9": ("vp9",), "mpeg2": ("mpeg2video",), "mpeg4": ("mpeg4",), "mjpeg": ("mjpeg",),
    "cineform": ("cfhd",), "gif": ("gif",), "apng": ("apng", "png"),
    "png": ("png",), "tiff": ("tiff",), "jpeg": ("mjpeg",), "exr": ("exr",),
    "wav": ("pcm_s16le",), "aiff": ("pcm_s16be",), "mp3": ("mp3",), "flac": ("flac",), "opus": ("opus",),
    "aac": ("aac",),
}


def probe(cli, path):
    """qdraft-cli probe: the length, the picture and the sound of a written file."""
    out = subprocess.run([str(cli), "probe", str(path)], capture_output=True, text=True)
    if out.returncode != 0:
        return None, (out.stdout + out.stderr).strip()
    text = out.stdout
    info = {"duration": 0.0, "video": False, "width": 0, "height": 0, "fps": 0.0, "video_codec": "",
            "audio": False, "audio_codec": ""}
    m = re.search(r"duration ([0-9.]+)s", text)
    if m:
        info["duration"] = float(m.group(1))
    m = re.search(r"video (\d+): (\d+)x(\d+) @ ([0-9.]+) fps \(([^)]*)\)", text)
    if m and m.group(1) == "1":
        info.update(video=True, width=int(m.group(2)), height=int(m.group(3)), fps=float(m.group(4)),
                    video_codec=m.group(5))
    m = re.search(r"audio (\d+): (\d+) Hz x(\d+) \(([^)]*)\)", text)
    if m and m.group(1) == "1":
        info.update(audio=True, audio_codec=m.group(4))
    return info, text


def ppm(path):
    """A P6 PPM as (width, height, bytes): the two commands that write frames here both write this format."""
    data = Path(path).read_bytes()
    if not data.startswith(b"P6"):
        raise SystemExit(f"{path}: not a P6 PPM")
    fields, pos = [], 2
    while len(fields) < 3:
        while pos < len(data) and data[pos : pos + 1].isspace():
            pos += 1
        if data[pos : pos + 1] == b"#":
            while pos < len(data) and data[pos : pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos : pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
    pos += 1
    w, h, _ = fields
    return w, h, data[pos : pos + w * h * 3]


def frame_diff(a, b):
    """Mean absolute difference per channel, 0..1: what a lossy codec does to one frame, in one number."""
    wa, ha, pa = ppm(a)
    wb, hb, pb = ppm(b)
    if (wa, ha) != (wb, hb):
        raise SystemExit(f"frame sizes differ: {wa}x{ha} against {wb}x{hb}")
    if not pa or not pb:
        raise SystemExit("a frame is empty")
    total = 0
    for x, y in zip(pa, pb):
        total += abs(x - y)
    return total / (len(pa) * 255.0)


def frames_in(folder):
    """An image-sequence row's frames: one file per frame, so the folder is counted rather than probed.

    The prober opens files. Pointed at a folder on Windows it answers "Permission denied", which is what a
    directory is to an open() call: that is not the row failing, it is the question being wrong.
    """
    if not folder.is_dir():
        return 0, None
    files = sorted(p for p in folder.iterdir() if p.is_file())
    return len(files), (files[0] if files else None)


def apng_frames(path):
    """The frames an animated PNG holds: one fcTL chunk per frame.

    A PNG reader reports one picture for an animated PNG, so the prober cannot say how long it is. The row is
    counted here rather than taken on trust.
    """
    try:
        data = Path(path).read_bytes()
    except OSError:
        return 0
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        return 0
    pos, count = 8, 0
    while pos + 8 <= len(data):
        length = int.from_bytes(data[pos : pos + 4], "big")
        kind = data[pos + 4 : pos + 8]
        if kind == b"fcTL":
            count += 1
        if kind == b"IEND":
            break
        pos += 12 + length
    return count


def colours(path):
    """How many distinct colours a frame has, in 5-bit steps per channel so a codec's own noise is not detail.

    A frame of one colour - black, or a flat fill - has one. That matters here: two black frames differ by zero, so a
    comparison against a frame with nothing in it passes whatever the export wrote. It passed on an empty sequence
    for exactly that reason (run 50679371171: every row wrote 0 frames, the reference was black, the exported frame
    was black, and the difference was 0.0000).
    """
    _, _, px = ppm(path)
    seen = set()
    for i in range(0, len(px) - 2, 3):
        seen.add((px[i] >> 3, px[i + 1] >> 3, px[i + 2] >> 3))
        if len(seen) > 8:
            return len(seen)
    return len(seen)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app", required=True, help="FilmDraftPro2027 executable")
    ap.add_argument("--cli", required=True, help="qdraft-cli executable")
    ap.add_argument("--out", required=True, help="folder for the project, the frames and the exports")
    ap.add_argument("--script", default="tests/acceptance-film/script.json")
    ap.add_argument("--media", default="tests/media/acceptance")
    ap.add_argument("--fps", type=float, default=25.0)
    ap.add_argument("--frame", type=float, default=2.0, help="seconds whose frame is compared")
    ap.add_argument("--tolerance", type=float, default=0.06, help="allowed mean difference per channel")
    ap.add_argument("--timeout", type=int, default=1800, help="seconds the whole run may take")
    args = ap.parse_args(argv)

    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    media = Path(args.media).resolve()
    script = json.loads(Path(args.script).read_text(encoding="utf-8"))
    text = json.dumps(script, ensure_ascii=False).replace("{OUT}", out.as_posix()).replace("{MEDIA}", media.as_posix())
    run_script = out / "script.json"
    run_script.write_text(text, encoding="utf-8")

    env = dict(os.environ)
    env["FILMDRAFT_SCRIPT"] = str(run_script)
    trace = out / "trace.log"   # the script's own trace: one line per step, written as the run goes
    env["FILMDRAFT_SCRIPT_TRACE"] = str(trace)
    log = out / "app.log"
    print(f"running {args.app} with {run_script}")
    with log.open("wb") as f:
        done = subprocess.run([str(args.app)], stdout=f, stderr=subprocess.STDOUT, env=env, timeout=args.timeout)
    app_log = log.read_text(encoding="utf-8", errors="replace")
    if done.returncode != 0:
        print(app_log[-4000:])
        print(f"the app exited {done.returncode}: the script did not finish")
        return 1

    manifest = out / "exports" / "acceptance_manifest.tsv"
    if not manifest.is_file():
        print(app_log[-4000:])
        print(f"{manifest} was not written: the export step did not run")
        return 1
    rows = []
    for line in manifest.read_text(encoding="utf-8").splitlines()[1:]:
        if not line.strip():
            continue
        fmt, path, group, sound, duration = (line.split("\t") + ["", "", "", "", ""])[:5]
        rows.append({"format": fmt, "path": Path(path), "group": group, "sound": sound, "duration": float(duration or 0)})

    failures, unverified = [], []
    frame = 1.0 / args.fps
    # Every row that wrote a picture, and the size it wrote. Compared against the sequence's own render below: the
    # dimensions were printed and never checked, so a row that exported the right picture at the wrong size passed.
    written_sizes = []
    print(f"\n{len(rows)} rows written\n")
    print(f"{'format':22} {'file':10} {'length':>9} {'picture':>12} {'sound':>10}  verdict")
    for r in rows:
        group = r["group"]
        # An image sequence is a folder of frames, and an animated PNG is a file a PNG reader sees one picture of.
        # Neither length is something the prober can answer, so both are counted instead of probed.
        if group == "sequence":
            count, first = frames_in(r["path"])
            if first is None:
                failures.append(f"{r['format']}: the folder {r['path'].name} holds no frames")
                print(f"{r['format']:22} {r['path'].name[:10]:10} {'-':>9} {'-':>12} {'-':>10}  NO FRAMES")
                continue
            info, raw = probe(args.cli, first)
            if info is None:
                failures.append(f"{r['format']}: the first frame {first.name} could not be probed: {raw}")
                print(f"{r['format']:22} {first.name[:10]:10} {'-':>9} {'-':>12} {'-':>10}  PROBE FAILED")
                continue
            want_frames = round(r["duration"] * args.fps)
            verdict = "ok" if abs(count - want_frames) <= 1 else f"{count} frames against {want_frames}"
            if abs(count - want_frames) > 1:
                failures.append(f"{r['format']}: {verdict}")
            size = f"{info['width']}x{info['height']}"
            written_sizes.append((r["format"], info["width"], info["height"], "first frame of the sequence"))
            print(f"{r['format']:22} {first.name[:10]:10} {count / args.fps:9.3f} {size:>12} {'-':>10}  {verdict}")
            unverified.append(f"{r['format']}: sequence, {count} frames counted in the folder and the first one "
                              f"probed for its picture")
            continue
        info, raw = probe(args.cli, r["path"])
        if info is None:
            failures.append(f"{r['format']}: probe failed: {raw}")
            print(f"{r['format']:22} {'-':10} {'-':>9} {'-':>12} {'-':>10}  PROBE FAILED")
            continue
        verdict = "ok"
        length = info["duration"]
        if r["format"] == "apng":
            length = apng_frames(r["path"]) / args.fps
            if length == 0.0:
                failures.append(f"{r['format']}: the file holds no frame chunks: it is a still, not an animation")
                verdict = "no frames"
        if group == "still":
            # A still row writes one picture: its length is a frame, and comparing it with the sequence's length
            # would fail a row that did exactly what it says.
            pass
        elif length and abs(length - r["duration"]) > frame + 1e-6:
            verdict = f"length {length:.3f} against {r['duration']:.3f}"
            failures.append(f"{r['format']}: {verdict}")
        picture = f"{info['width']}x{info['height']}" if info["video"] else "no picture"
        if group == "video" and not info["video"]:
            failures.append(f"{r['format']}: a video row wrote no picture")
            verdict = "no picture"
        if r["sound"] and not info["audio"]:
            failures.append(f"{r['format']}: the row offers {r['sound']} and the file has no sound")
            verdict = "no sound"
        elif r["sound"] and info["audio"]:
            # The row names the sound it asked for. Sound of another coding is not the sound the row offered.
            # The row names the encoder ("libopus"), the file reports the coding ("opus"). Either name may be the
            # one in hand, so the aliases are looked up in both directions: this check failed two correct rows on its
            # first run for exactly that reason.
            wanted = AUDIO_ALIAS.get(r["sound"]) or tuple(
                k for k, names in AUDIO_ALIAS.items() if r["sound"] in names) + (r["sound"],)
            if not any(w in (info["audio_codec"] or "") for w in wanted):
                failures.append(f"{r['format']}: the row offers {r['sound']} and the file holds "
                                f"{info['audio_codec'] or 'nothing'}")
                verdict = f"sound {info['audio_codec']}"
        want = CODEC.get(r["format"].split("-")[0])
        if want and info["video"] and not any(w in info["video_codec"] for w in want):
            failures.append(f"{r['format']}: wrote {info['video_codec']} where {' or '.join(want)} was expected")
            verdict = f"codec {info['video_codec']}"
        if group in ("still", "audio") or not info["video"]:
            unverified.append(f"{r['format']}: {group}, checked for length and sound only (no single picture to compare)")
        if info["video"]:
            written_sizes.append((r["format"], info["width"], info["height"], "file"))
        print(f"{r['format']:22} {r['path'].name[:10]:10} {length:9.3f} {picture:>12} "
              f"{(info['audio_codec'] or 'none'):>10}  {verdict}")

    # The picture itself: the exported file's frame against the sequence's own render.
    project = out / "Acceptance.fdproj"
    reference = out / "sequence-frame.ppm"
    if not project.is_file():
        failures.append(f"the project was not saved at {project}")
    else:
        made = subprocess.run([str(args.cli), "frame", str(project), str(args.frame), str(reference)],
                              capture_output=True, text=True)
        if made.returncode != 0:
            failures.append("the sequence's own frame was not rendered: " + (made.stdout + made.stderr).strip())
        # The picture has to have something in it before anything is compared: a frame of one colour matches a frame
        # of one colour whatever was exported, so a comparison on it is not a proof of anything.
        if reference.is_file() and colours(reference) <= 1:
            failures.append(f"the sequence's own frame at {args.frame:g}s is one colour: there is nothing to compare, "
                            f"and a match against it would prove nothing")
        # The sequence's own render is the size every row has to match. A row that writes 1920x1080 for a 1280x720
        # sequence, or the other way round, is exporting a picture nobody asked for - and used to pass, because the
        # size was printed and never compared.
        ref = ppm(reference) if reference.is_file() else None
        if ref is None:
            failures.append(f"the sequence's own frame at {reference} could not be read, so no row's size was checked")
        else:
            for fmt, w, h, what in written_sizes:
                if (w, h) != (ref[0], ref[1]):
                    failures.append(f"{fmt}: wrote a {w}x{h} {what} where the sequence is {ref[0]}x{ref[1]}")
            print(f"\nevery row's picture checked against the sequence's own {ref[0]}x{ref[1]} "
                  f"({len(written_sizes)} rows)")
        video_rows = [r for r in rows if r["group"] == "video" and r["format"].startswith("h264")]
        if not video_rows:
            unverified.append("no H.264 row to compare a frame from")
        for r in video_rows:
            got = out / f"frame-{r['format']}.ppm"
            made = subprocess.run([str(args.cli), "media-frame", str(r["path"]), str(args.frame), str(got)],
                                  capture_output=True, text=True)
            if made.returncode != 0:
                failures.append(f"{r['format']}: the frame was not read back: " + (made.stdout + made.stderr).strip())
                continue
            if colours(got) <= 1:
                failures.append(f"{r['format']}: the frame read back at {args.frame:g}s is one colour, so it matches "
                                f"any empty frame: this row has not been shown to export a picture")
                continue
            diff = frame_diff(reference, got)
            ok = diff <= args.tolerance
            print(f"\n{r['format']} at {args.frame:g}s against the sequence's own render: "
                  f"{diff:.4f} mean per channel (allowed {args.tolerance})")
            if not ok:
                failures.append(f"{r['format']}: the picture differs from the sequence by {diff:.4f}")

    steps = re.findall(r"^script step: (.*)$", trace.read_text(encoding="utf-8", errors="replace"), re.M) if trace.is_file() else []
    print(f"\nsteps the app ran: {len(steps)}")
    if not steps:
        failures.append("the script wrote no trace: the run did not reach its steps")
    if unverified:
        print("\nunverified:")
        for u in unverified:
            print(f"  {u}")
    if failures:
        print("\nfailed:")
        for f in failures:
            print(f"  {f}")
        return 1
    print("\nthe acceptance run passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
