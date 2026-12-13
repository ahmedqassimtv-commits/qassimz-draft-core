#pragma once
// Draft Core engine (Qassimz Draft) - FFmpeg hardware acceleration helpers (decode devices, encoder choice).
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
// Quality / rate-control options for this encoder from the x264-style crf.
void configureEncoder(AVCodecContext* enc, const AVCodec* codec, const EncodeSettings& s, bool hardware);

} // namespace qd::ffhw
