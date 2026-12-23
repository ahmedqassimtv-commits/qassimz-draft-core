# Sound and picture that do not start together

Made here with `ffmpeg` from its own test sources (no third-party material). A black picture and a 1 kHz tone:

- `sound-late`: the sound track starts 0.5 s after the picture, and the tone 0.2 s into it.
- `sound-early`: the sound track starts 0.5 s before the picture, and the tone 0.8 s into it.

Where the tone is, counted from the first picture, is what `tests/test_sound_in_step.cpp` checks: about 0.7 s and 0.3 s, give or take the shift each file
declares in its own time stamps.
