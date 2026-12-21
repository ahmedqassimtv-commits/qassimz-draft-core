# Transcription Test Media

Short authored Arabic speech fixtures for `tests/test_transcribe.cpp` (16 kHz, 16-bit mono PCM WAV).

- `arabic_sample.wav` — short spoken Modern Standard Arabic sentence (*"أهلاً بكم في برنامج المونتاج الجديد"*), synthesized locally for deterministic, licence-free CI testing.
- Whisper model weights are **never** stored here or bundled in the installer; CI exercises the `whisper.cpp` pipeline using `whisper.cpp`'s own tiny test fixture model (`for-tests-ggml-tiny.bin`), while full Arabic accuracy is verified locally against official MIT Whisper GGML weights downloaded on demand with SHA-256 verification.
