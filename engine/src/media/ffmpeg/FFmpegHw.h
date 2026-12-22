#pragma once
// Draft Core engine (EffectDraft Suite) - FFmpeg hardware acceleration helpers (decode devices, encoder choice).
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
}
#include <string>
#include <vector>

#include "qd/media/Media.h"

namespace qd::ffhw {

// Device types tried for decoding on this platform, best first.
std::vector<AVHWDeviceType> decodeDeviceTypes();
// Shared device of that type (created on first use; nullptr if it cannot be opened here).
AVBufferRef* device(AVHWDeviceType type);

// Sets up hardware decoding on `dec` (before avcodec_open2). Returns the hardware pixel format, or
// AV_PIX_FMT_NONE when no device fits this codec (the decoder then runs on the CPU as usual).
AVPixelFormat attachDecoder(AVCodecContext* dec, const AVCodec* codec, std::string* deviceName);

// Encoders to try for a codec family or exact name, in order.
struct EncoderChoice { std::string name; bool hardware; };
std::vector<EncoderChoice> encoderCandidates(const EncodeSettings& s);
// Pixel format to feed this encoder from RGBA (yuv420p where accepted, else nv12).
AVPixelFormat encoderInputFormat(const AVCodec* codec);
// The same, for the profile asked for (ProRes 4444 and DNxHR 444/HQX need 4:4:4 or 10-bit input).
AVPixelFormat encoderInputFormat(const AVCodec* codec, const EncodeSettings& s);
// Sample formats this audio encoder accepts, and the one to hand it (its own first choice, which is what the
// encoder's documentation asks for). AV_SAMPLE_FMT_NONE when it lists none.
std::vector<AVSampleFormat> supportedSampleFormats(const AVCodec* codec);
AVSampleFormat audioSampleFormat(const AVCodec* codec);
// Sample rates this audio encoder accepts (empty = any). Opus takes 8, 12, 16, 24 and 48 kHz only: a 44.1 kHz
// sequence is resampled to 48 kHz rather than refused.
std::vector<int> supportedSampleRates(const AVCodec* codec);
// True for an encoder whose output is the samples themselves (FLAC, PCM): a bit rate means nothing to it.
bool audioEncoderIsLossless(const AVCodec* codec);
// Quality / rate-control options for this encoder from the x264-style crf.
// Hardware the machine does not have reads as a wall of FFmpeg warnings ("Cannot load nvcuda.dll", "Error creating
// a MFX session: -9", "CreateComponent(AMFVideoEncoderHW_AV1) failed with error 11"). Installed once: each of those
// becomes one sentence saying this machine has no such encoder, and the raw line is dropped. Everything else still
// reaches FFmpeg's own handler untouched.
void installQuietHardwareLog();

void configureEncoder(AVCodecContext* enc, const AVCodec* codec, const EncodeSettings& s, bool hardware);

} // namespace qd::ffhw
