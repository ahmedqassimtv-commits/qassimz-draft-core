# The acceptance run's clips

Three authored clips for `tests/acceptance-film`: the run that proves the owner's measure of "the program is done"
(a whole editing job that comes out the other end as files) needs clips long enough to cut, trim, dissolve between and
export, and the sandbox fixtures are two frames each with no sound.

Nothing here is third-party footage. Each clip is a generated test pattern and a sine tone, made with FFmpeg from its
own lavfi sources.

What each file contains, measured rather than assumed (`qdraft-cli probe` gives the same numbers):

| File | Picture | Video codec | Sound | Audio codec | Duration | Bytes |
|---|---|---|---|---|---|---|
| clip-a.mp4 | SMPTE bars, 1280x720, 25 fps | H.264 High, yuv420p | 440 Hz sine | AAC 96 kbit/s, 48 kHz | 3.000 s | 44595 |
| clip-b.mp4 | testsrc2 (moving), 1280x720, 25 fps | H.264 High, yuv420p | 660 Hz sine | AAC 96 kbit/s, 48 kHz | 3.000 s | 389180 |
| clip-c.mp4 | SMPTE bars, monochrome, 1280x720, 25 fps | H.264 High, yuv420p | 880 Hz sine | AAC 96 kbit/s, 48 kHz | 3.000 s | 44206 |

Three seconds each is the smallest length the job needs: a cut, a one-second Cross Dissolve and a ripple trim all
have to fit inside a clip, and every export row has to write something a probe can read back. Do not grow them for
convenience; a longer clip buys nothing the job measures.

Regenerate with:

    ffmpeg -f lavfi -i "smptebars=size=1280x720:rate=25:duration=3" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=3" \
           -c:v libx264 -preset veryfast -crf 30 -pix_fmt yuv420p -c:a aac -b:a 96k -shortest clip-a.mp4
    ffmpeg -f lavfi -i "testsrc2=size=1280x720:rate=25:duration=3" -f lavfi -i "sine=frequency=660:sample_rate=48000:duration=3" \
           -c:v libx264 -preset veryfast -crf 30 -pix_fmt yuv420p -c:a aac -b:a 96k -shortest clip-b.mp4
    ffmpeg -f lavfi -i "smptebars=size=1280x720:rate=25:duration=3" -f lavfi -i "sine=frequency=880:sample_rate=48000:duration=3" \
           -vf hue=s=0 -c:v libx264 -preset veryfast -crf 30 -pix_fmt yuv420p -c:a aac -b:a 96k -shortest clip-c.mp4
