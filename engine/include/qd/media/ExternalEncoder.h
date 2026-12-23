#pragma once
// Draft Core (EffectDraft Suite) - the separate GPL encoder process.
//
// The engine never links libx264 or libx265 (docs/adr/ADR-001-codec-boundary.md). Where software H.264 or H.265
// with a real quality setting is wanted, the engine starts `draft-gpl-encoder` - a separate program whose source
// lives in encoder-gpl/ - and hands it frames over a pipe (encoder-gpl/PROTOCOL.md). This header is the engine's
// whole knowledge of that program: a path, a probe, and a writer.
//
// Licence: the process is GPL and the engine is LGPL. Nothing GPL enters the engine's link graph. The engine writes
// pixels into a pipe and gets a finished file back; where the export also has sound, the engine encodes the sound
// itself and writes the final container with its own LGPL FFmpeg, copying the video stream without decoding it and
// without linking anything GPL. tools/ci/check_encoder_boundary.py proves the build side of that from the build
// files, and the paragraph in its header says why the mux step is not a link.
#include <memory>
#include <string>

#include "qd/media/Media.h"

namespace qd {

struct ExternalEncoderProbe {
    bool found = false;   // an executable answered --probe
    std::string path;     // the executable that answered ("" when none did)
    int version = 0;      // the protocol version it speaks
    bool h264 = false;    // it can encode H.264 (libx264)
    bool hevc = false;    // it can encode H.265 (libx265)
    std::string error;    // why it cannot be used here, in one sentence ("" when found)

    // "h264" or "hevc"; anything else is false - the process speaks those two codings and no others.
    bool canEncode(const std::string& codec) const;
};

// Probed once and cached: QD_GPL_ENCODER names the executable, otherwise it is looked for beside the running
// program and then on PATH. Never throws; a missing process is `found == false` with the reason in `error`.
ExternalEncoderProbe probeExternalEncoder();

// Tests only. "" puts the normal search back and drops the cached answer.
void setExternalEncoderPathForTests(const std::string& path);

// True when the process can encode this coding here. The answer comes from the probe, not from a file's presence:
// a program that cannot open its encoder says so, and the row that offered it is greyed instead.
bool externalEncoderAvailableFor(const std::string& codec);

// Writes the picture through the process and the sound through the engine's own encoder, then writes the final
// container with both streams (the video stream copied, never decoded). `settings.container` names the muxer, as
// for every other writer.
Result<std::unique_ptr<MediaWriter>> createExternalEncoderWriter(const std::string& path, const EncodeSettings& settings,
                                                                Error& error);

} // namespace qd
