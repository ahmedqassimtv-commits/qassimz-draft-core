#include "first_frame_win32.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
#include <utility>

#include <windows.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/mem.h>
#include <libswscale/swscale.h>
}

#include "codec_runtime.hpp"
#include "qcore/error.hpp"
#include "qcore/image/decode.hpp"
#include "qcore/image/identify.hpp"
#include "qcore/image/png.hpp"
#include "qcore/ipc/first_frame.hpp"
#include "qcore/ipc/protocol.hpp"
#include "qcore/resource.hpp"
#include "qcore/win32_handle.hpp"

namespace qassimz::worker {
namespace {

using clock_type = std::chrono::steady_clock;

struct input_reader {
  HANDLE file;
  std::int64_t size;
  clock_type::time_point deadline;
};

int should_interrupt(void* context) noexcept {
  return clock_type::now() >= static_cast<input_reader*>(context)->deadline ? 1 : 0;
}

int read_source(void* context, std::uint8_t* buffer, int requested) noexcept {
  if (requested <= 0 || should_interrupt(context) != 0) {
    return AVERROR(EIO);
  }
  DWORD count = 0;
  if (::ReadFile(static_cast<input_reader*>(context)->file, buffer,
                 static_cast<DWORD>(requested), &count, nullptr) == FALSE) {
    return AVERROR(EIO);
  }
  return count == 0U ? AVERROR_EOF : static_cast<int>(count);
}

// avio_seek passes the origin as a bare int. A scoped enum keeps the offset
// and the origin from being interchangeable here; the FFmpeg callback type is
// restored once, at the ABI boundary where the pointer is installed. The
// fixed underlying type matters: it makes every int value avio_seek can pass
// - an origin, AVSEEK_SIZE, either of them with AVSEEK_FORCE - a valid value
// of the enum rather than an out-of-range conversion.
enum class seek_origin : std::uint32_t {
  set = 0,
  current = 1,
  end = 2,
  size = AVSEEK_SIZE,
  forced_size = AVSEEK_SIZE | AVSEEK_FORCE,
};

using avio_seek_callback = std::int64_t (*)(void*, std::int64_t, int);

std::int64_t seek_source(void* context, std::int64_t offset, seek_origin origin) noexcept {
  auto& input = *static_cast<input_reader*>(context);
  const int raw = static_cast<int>(origin) & ~AVSEEK_FORCE;
  if (raw == AVSEEK_SIZE) {
    return input.size;
  }
  if (should_interrupt(context) != 0) {
    return AVERROR(EIO);
  }
  DWORD where = FILE_BEGIN;
  switch (raw) {
    case SEEK_SET: break;
    case SEEK_CUR: where = FILE_CURRENT; break;
    case SEEK_END: where = FILE_END; break;
    default: return AVERROR(EINVAL);
  }
  LARGE_INTEGER distance{};
  LARGE_INTEGER result{};
  distance.QuadPart = offset;
  if (::SetFilePointerEx(input.file, distance, &result, where) == FALSE) {
    return AVERROR(EIO);
  }
  return result.QuadPart;
}

int refuse_secondary_input(AVFormatContext*, AVIOContext**, const char*, int,
                           AVDictionary**) noexcept {
  return AVERROR(EPERM);
}

// A grant carries handle values as integers so they can travel in the IPC
// payload; this is the one place they become HANDLEs again.
HANDLE handle_from_grant(std::uint64_t value) noexcept {
  HANDLE handle = INVALID_HANDLE_VALUE;
  static_assert(sizeof(handle) == sizeof(value), "handle and grant widths differ");
  std::memcpy(static_cast<void*>(&handle), static_cast<const void*>(&value),
              sizeof handle);
  return handle;
}

template <typename Function>
Function codec_export(void* module, const char* name) {
  return reinterpret_cast<Function>(::GetProcAddress(static_cast<HMODULE>(module), name));
}

// Sources up to 8K are decoded; the preview is scaled to kFirstFrameMaxDimension.
constexpr int kMaxSourceDimension = 8192;

constexpr const char* kContainerAllowlist = "mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,mxf,mpegts,mpeg";

// Video codecs of editing and delivery formats (REG-271). Everything else is refused as unsupported.
bool is_allowed_codec(AVCodecID id) noexcept {
  switch (id) {
    case AV_CODEC_ID_H264: case AV_CODEC_ID_HEVC: case AV_CODEC_ID_PRORES: case AV_CODEC_ID_DNXHD:
    case AV_CODEC_ID_VP8: case AV_CODEC_ID_VP9: case AV_CODEC_ID_AV1: case AV_CODEC_ID_MPEG2VIDEO:
    case AV_CODEC_ID_MPEG4: case AV_CODEC_ID_MJPEG:
      return true;
    default:
      return false;
  }
}

qcore::error frame_error(const char* reason) {
  return qcore::make_error(qcore::ipc::errors::kIpcHandlerFailed, reason, "first-frame");
}

struct decoded_png {
  qcore::ipc::first_frame_reply header;
  std::vector<std::uint8_t> bytes;
};

qcore::result<decoded_png> decode_png_frame(codec_modules modules, input_reader& input) {
  using result_type = qcore::result<decoded_png>;
  const auto allocate = codec_export<decltype(&av_malloc)>(modules.avutil, "av_malloc");
  const auto duplicate = codec_export<decltype(&av_strdup)>(modules.avutil, "av_strdup");
  const auto free = codec_export<decltype(&av_free)>(modules.avutil, "av_free");
  const auto new_frame = codec_export<decltype(&av_frame_alloc)>(modules.avutil, "av_frame_alloc");
  const auto free_frame = codec_export<decltype(&av_frame_free)>(modules.avutil, "av_frame_free");
  const auto new_io = codec_export<decltype(&avio_alloc_context)>(modules.avformat, "avio_alloc_context");
  const auto free_io = codec_export<decltype(&avio_context_free)>(modules.avformat, "avio_context_free");
  const auto new_format = codec_export<decltype(&avformat_alloc_context)>(modules.avformat, "avformat_alloc_context");
  const auto free_format = codec_export<decltype(&avformat_free_context)>(modules.avformat, "avformat_free_context");
  const auto open_format = codec_export<decltype(&avformat_open_input)>(modules.avformat, "avformat_open_input");
  const auto close_format = codec_export<decltype(&avformat_close_input)>(modules.avformat, "avformat_close_input");
  const auto find_format = codec_export<decltype(&av_find_input_format)>(modules.avformat, "av_find_input_format");
  const auto read_packet = codec_export<decltype(&av_read_frame)>(modules.avformat, "av_read_frame");
  const auto find_decoder = codec_export<decltype(&avcodec_find_decoder)>(modules.avcodec, "avcodec_find_decoder");
  const auto new_decoder = codec_export<decltype(&avcodec_alloc_context3)>(modules.avcodec, "avcodec_alloc_context3");
  const auto import_params = codec_export<decltype(&avcodec_parameters_to_context)>(modules.avcodec, "avcodec_parameters_to_context");
  const auto open_decoder = codec_export<decltype(&avcodec_open2)>(modules.avcodec, "avcodec_open2");
  const auto free_decoder = codec_export<decltype(&avcodec_free_context)>(modules.avcodec, "avcodec_free_context");
  const auto new_packet = codec_export<decltype(&av_packet_alloc)>(modules.avcodec, "av_packet_alloc");
  const auto free_packet = codec_export<decltype(&av_packet_free)>(modules.avcodec, "av_packet_free");
  const auto unref_packet = codec_export<decltype(&av_packet_unref)>(modules.avcodec, "av_packet_unref");
  const auto send_packet = codec_export<decltype(&avcodec_send_packet)>(modules.avcodec, "avcodec_send_packet");
  const auto take_frame = codec_export<decltype(&avcodec_receive_frame)>(modules.avcodec, "avcodec_receive_frame");
  const auto new_scaler = codec_export<decltype(&sws_getContext)>(modules.swscale, "sws_getContext");
  const auto free_scaler = codec_export<decltype(&sws_freeContext)>(modules.swscale, "sws_freeContext");
  const auto scale = codec_export<decltype(&sws_scale)>(modules.swscale, "sws_scale");
  const auto coefficients = codec_export<decltype(&sws_getCoefficients)>(modules.swscale, "sws_getCoefficients");
  const auto color = codec_export<decltype(&sws_setColorspaceDetails)>(modules.swscale, "sws_setColorspaceDetails");
  if (!allocate || !duplicate || !free || !new_frame || !free_frame || !new_io || !free_io ||
      !new_format || !free_format || !open_format || !close_format || !find_format || !read_packet ||
      !find_decoder || !new_decoder || !import_params || !open_decoder || !free_decoder ||
      !new_packet || !free_packet || !unref_packet || !send_packet || !take_frame ||
      !new_scaler || !free_scaler || !scale || !coefficients || !color) {
    return result_type::err(frame_error("missing first-frame codec export"));
  }
  constexpr int buffer_size = 32768;
  auto* buffer = static_cast<std::uint8_t*>(allocate(buffer_size));
  if (!buffer) {
    return result_type::err(frame_error("could not allocate file input buffer"));
  }
  auto* io = new_io(buffer, buffer_size, 0, &input, read_source, nullptr,
                    reinterpret_cast<avio_seek_callback>(&seek_source));
  if (!io) {
    free(buffer);
    return result_type::err(frame_error("could not create file input"));
  }
  const qcore::scope_exit close_io([&io, free_io, free]() noexcept {
    free(io->buffer);
    io->buffer = nullptr;
    free_io(&io);
  });
  auto* format = new_format();
  if (!format) {
    return result_type::err(frame_error("could not allocate container demuxer"));
  }
  bool opened = false;
  const qcore::scope_exit cleanup_format([&format, &opened, close_format, free_format]() noexcept {
    if (opened) {
      close_format(&format);
    } else {
      free_format(format);
    }
  });
  format->pb = io;
  format->flags |= AVFMT_FLAG_CUSTOM_IO;
  format->interrupt_callback = {should_interrupt, &input};
  format->io_open = refuse_secondary_input;
  format->max_streams = 16;
  format->probesize = 2LL * 1024LL * 1024LL;
  format->max_analyze_duration = 2LL * 1000LL * 1000LL;
  // Containers an editor imports, probed only among these (REG-271): MP4/MOV family, Matroska/WebM, AVI, MXF and
  // MPEG transport/program streams. Anything else (playlists, image sequences, network or device formats) is
  // refused before a demuxer runs. avformat frees the list with the context.
  format->format_whitelist = duplicate(kContainerAllowlist);
  if (!format->format_whitelist) {
    return result_type::err(frame_error("could not allocate container allowlist"));
  }
  (void)find_format;
  if (open_format(&format, nullptr, nullptr, nullptr) < 0) {
    return result_type::err(frame_error("selected file is not a supported video container"));
  }
  opened = true;
  unsigned int video = 0;
  const AVCodecParameters* params = nullptr;
  for (; video < format->nb_streams; ++video) {
    const auto* candidate = format->streams[video]->codecpar;
    if (candidate->codec_type == AVMEDIA_TYPE_VIDEO && is_allowed_codec(candidate->codec_id) &&
        (format->streams[video]->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
      params = candidate;
      break;
    }
  }
  constexpr auto max_dimension = static_cast<int>(qcore::ipc::kFirstFrameMaxDimension);
  // Some containers (MPEG-TS, the AVCHD/.m2ts family) carry no frame size before decoding: an unknown size (0)
  // is accepted here and the decoded frame is checked against the same bounds below.
  if (!params || params->width < 0 || params->height < 0 ||
      params->width > kMaxSourceDimension || params->height > kMaxSourceDimension) {
    return result_type::err(frame_error("no supported video stream within preview bounds"));
  }
  const auto* decoder_type = find_decoder(params->codec_id);
  auto* decoder = decoder_type ? new_decoder(decoder_type) : nullptr;
  if (!decoder) {
    return result_type::err(frame_error("could not allocate video decoder"));
  }
  const qcore::scope_exit cleanup_decoder([&decoder, free_decoder]() noexcept { free_decoder(&decoder); });
  if (import_params(decoder, params) < 0) {
    return result_type::err(frame_error("could not initialize video decoder parameters"));
  }
  decoder->max_pixels = static_cast<std::int64_t>(kMaxSourceDimension) * kMaxSourceDimension;
  decoder->thread_count = 1;
  if (open_decoder(decoder, decoder_type, nullptr) < 0) {
    return result_type::err(frame_error("could not open video decoder"));
  }
  auto* packet = new_packet();
  const qcore::scope_exit cleanup_packet([&packet, free_packet]() noexcept { free_packet(&packet); });
  auto* frame = new_frame();
  const qcore::scope_exit cleanup_frame([&frame, free_frame]() noexcept { free_frame(&frame); });
  if (!packet || !frame) {
    return result_type::err(frame_error("could not allocate decode buffers"));
  }
  bool received = false;
  constexpr int packet_limit = 4096;
  for (int step = 0; step < packet_limit && should_interrupt(&input) == 0; ++step) {
    const int read = read_packet(format, packet);
    if (read < 0 && read != AVERROR_EOF) {
      break;
    }
    const bool done = read == AVERROR_EOF;
    if (!done && packet->stream_index != static_cast<int>(video)) {
      unref_packet(packet);
      continue;
    }
    const int sent = send_packet(decoder, done ? nullptr : packet);
    unref_packet(packet);
    if (sent < 0 && sent != AVERROR(EAGAIN)) {
      break;
    }
    const int taken = take_frame(decoder, frame);
    if (taken >= 0) {
      received = true;
      break;
    }
    if (done || taken != AVERROR(EAGAIN)) {
      break;
    }
  }
  if (!received || frame->width <= 0 || frame->height <= 0 ||
      frame->width > kMaxSourceDimension || frame->height > kMaxSourceDimension || frame->format < 0) {
    return result_type::err(frame_error("no decodable first frame within preview bounds"));
  }
  // Any decoded layout (8/10/12-bit, 4:2:0/4:2:2/4:4:4, RGB) becomes 8-bit RGB, scaled down to fit the preview
  // bounds with its aspect ratio kept.
  const double fit = std::min({1.0, static_cast<double>(max_dimension) / frame->width,
                               static_cast<double>(max_dimension) / frame->height});
  const int out_width = std::max(1, static_cast<int>(frame->width * fit + 0.5));
  const int out_height = std::max(1, static_cast<int>(frame->height * fit + 0.5));
  auto* scaler = new_scaler(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                            out_width, out_height, AV_PIX_FMT_RGB24,
                            fit < 1.0 ? SWS_AREA : SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!scaler) {
    return result_type::err(frame_error("could not initialize preview color conversion"));
  }
  const qcore::scope_exit cleanup_scaler([scaler, free_scaler]() noexcept { free_scaler(scaler); });
  const int matrix = frame->colorspace == AVCOL_SPC_BT709                                  ? SWS_CS_ITU709
                     : frame->colorspace == AVCOL_SPC_BT2020_NCL || frame->colorspace == AVCOL_SPC_BT2020_CL ? SWS_CS_BT2020
                                                                                          : SWS_CS_ITU601;
  const int* table = coefficients(matrix);
  if (!table || color(scaler, table, frame->color_range == AVCOL_RANGE_JPEG ? 1 : 0,
                      table, 1, 0, 1 << 16, 1 << 16) < 0) {
    return result_type::err(frame_error("could not set preview color coefficients"));
  }
  qcore::image::image_document image;
  image.width = static_cast<std::uint32_t>(out_width);
  image.height = static_cast<std::uint32_t>(out_height);
  auto& layer = image.layers.emplace_back();
  layer.width = image.width;
  layer.height = image.height;
  layer.channel_count = 3;
  const int stride = out_width * 3;
  const auto pixel_bytes = static_cast<std::size_t>(stride) * image.height;
  // Space for swscale's vectorized tail writes.
  layer.pixels.resize(pixel_bytes + AV_INPUT_BUFFER_PADDING_SIZE);
  const std::array<std::uint8_t*, 4> rgb{layer.pixels.data(), nullptr, nullptr, nullptr};
  const std::array<int, 4> strides{stride, 0, 0, 0};
  if (scale(scaler, frame->data, frame->linesize, 0, frame->height,
            rgb.data(), strides.data()) != out_height) {
    return result_type::err(frame_error("preview color conversion failed"));
  }
  layer.pixels.resize(pixel_bytes);
  auto png = qcore::image::encode_png(image);
  if (!png.has_value()) {
    return result_type::err(png.error());
  }
  auto png_bytes = std::move(png).take_value();
  if (png_bytes.empty() || png_bytes.size() > qcore::ipc::kFirstFrameOutputCapacity) {
    return result_type::err(frame_error("preview PNG exceeds the output section"));
  }
  const auto png_size = static_cast<std::uint32_t>(png_bytes.size());
  return result_type::ok({{image.width, image.height, png_size}, std::move(png_bytes)});
}

// ---- still images (REG-273)
// Photos and design files are previewed by qcore's own image readers, not by FFmpeg: the format is sniffed
// from the bytes, declared sizes are checked before allocation and the decode has its own time budget. The
// whole file is read into memory, so inputs are held to 256 MiB here (the worker's job is capped at 1 GiB);
// a larger image is declined as unsupported, never as a danger.
constexpr std::size_t kImageSniffBytes = 64U * 1024U;
constexpr std::int64_t kMaxImageInput = 256LL * 1024LL * 1024LL;

bool read_exact(input_reader& input, std::uint8_t* destination, std::size_t count) noexcept {
  while (count > 0U) {
    if (should_interrupt(&input) != 0) {
      return false;
    }
    const auto chunk = static_cast<DWORD>(std::min<std::size_t>(count, 1U << 20U));
    DWORD got = 0;
    if (::ReadFile(input.file, destination, chunk, &got, nullptr) == FALSE || got == 0U) {
      return false;
    }
    destination += got;
    count -= got;
  }
  return true;
}

bool rewind_input(const input_reader& input) noexcept {
  const LARGE_INTEGER start{};
  return ::SetFilePointerEx(input.file, start, nullptr, FILE_BEGIN) != FALSE;
}

bool is_previewable_still(qcore::image::format_id id) noexcept {
  using qcore::image::format_id;
  switch (id) {
    case format_id::png: case format_id::jpeg: case format_id::tiff: case format_id::webp:
    case format_id::psd: case format_id::psb: case format_id::ora: case format_id::pdn:
    case format_id::kra: case format_id::xcf:
      return true;
    default:
      return false;  // video containers, unknown bytes, vector/page formats, preserve-only formats
  }
}

// True when the input is a still image the qcore readers preview. Leaves the file at its start either way.
qcore::result<bool> sniff_still(input_reader& input) {
  std::vector<std::uint8_t> head(static_cast<std::size_t>(
      std::min<std::int64_t>(input.size, static_cast<std::int64_t>(kImageSniffBytes))));
  const bool read = read_exact(input, head.data(), head.size());
  if (!rewind_input(input)) {
    return qcore::result<bool>::err(frame_error("first-frame input could not be rewound"));
  }
  if (!read) {
    return qcore::result<bool>::err(frame_error("first-frame input could not be read"));
  }
  return qcore::result<bool>::ok(is_previewable_still(qcore::image::identify_format(head)));
}

qcore::result<decoded_png> decode_image_preview(input_reader& input) {
  using result_type = qcore::result<decoded_png>;
  if (input.size > kMaxImageInput) {
    return result_type::err(frame_error("image larger than the preview input limit"));
  }
  std::vector<std::byte> bytes(static_cast<std::size_t>(input.size));
  if (!read_exact(input, reinterpret_cast<std::uint8_t*>(bytes.data()), bytes.size())) {
    return result_type::err(frame_error("image could not be read within the deadline"));
  }
  qcore::image::decode_options options;
  options.apply_orientation = true;
  auto decoded = qcore::image::decode_bytes(bytes, options);
  bytes = {};
  if (!decoded.has_value()) {
    return result_type::err(qcore::make_error(qcore::ipc::errors::kIpcHandlerFailed,
                                              "image: " + decoded.error().message, "first-frame"));
  }
  const auto& pixels = decoded.value().pixels();
  const auto width = static_cast<std::size_t>(pixels.width());
  const auto height = static_cast<std::size_t>(pixels.height());
  constexpr auto max_dimension = static_cast<double>(qcore::ipc::kFirstFrameMaxDimension);
  const double fit = std::min({1.0, max_dimension / static_cast<double>(width),
                               max_dimension / static_cast<double>(height)});
  const auto out_width = std::max<std::size_t>(1U, static_cast<std::size_t>(static_cast<double>(width) * fit + 0.5));
  const auto out_height = std::max<std::size_t>(1U, static_cast<std::size_t>(static_cast<double>(height) * fit + 0.5));
  qcore::image::image_document image;
  image.width = static_cast<std::uint32_t>(out_width);
  image.height = static_cast<std::uint32_t>(out_height);
  auto& layer = image.layers.emplace_back();
  layer.width = image.width;
  layer.height = image.height;
  layer.channel_count = 3;
  layer.pixels.resize(out_width * out_height * 3U);
  // Box filter over the premultiplied 16-bit sRGB pixels: a preview shown over black.
  const auto source = pixels.bytes();
  for (std::size_t oy = 0; oy < out_height; ++oy) {
    const std::size_t y0 = oy * height / out_height;
    const std::size_t y1 = std::max(y0 + 1U, (oy + 1U) * height / out_height);
    for (std::size_t ox = 0; ox < out_width; ++ox) {
      const std::size_t x0 = ox * width / out_width;
      const std::size_t x1 = std::max(x0 + 1U, (ox + 1U) * width / out_width);
      std::array<std::uint64_t, 3> sum{};
      for (std::size_t y = y0; y < y1; ++y) {
        const std::byte* row = source.data() + y * pixels.stride_bytes();
        for (std::size_t x = x0; x < x1; ++x) {
          for (std::size_t c = 0; c < 3U; ++c) {
            std::uint16_t v = 0;
            std::memcpy(&v, row + x * 8U + c * 2U, sizeof v);
            sum[c] += v;
          }
        }
      }
      const std::uint64_t n = static_cast<std::uint64_t>(y1 - y0) * (x1 - x0);
      for (std::size_t c = 0; c < 3U; ++c) {
        layer.pixels[(oy * out_width + ox) * 3U + c] =
            static_cast<std::uint8_t>((sum[c] / n + 128U) / 257U);
      }
    }
  }
  auto png = qcore::image::encode_png(image);
  if (!png.has_value()) {
    return result_type::err(png.error());
  }
  auto png_bytes = std::move(png).take_value();
  if (png_bytes.empty() || png_bytes.size() > qcore::ipc::kFirstFrameOutputCapacity) {
    return result_type::err(frame_error("preview PNG exceeds the output section"));
  }
  const auto png_size = static_cast<std::uint32_t>(png_bytes.size());
  return result_type::ok({{image.width, image.height, png_size}, std::move(png_bytes)});
}

}  // namespace

qcore::result<std::vector<std::uint8_t>> decode_first_frame_request_impl(
    const std::vector<std::uint8_t>& payload) {
  using result_type = qcore::result<std::vector<std::uint8_t>>;
  const auto grant = qcore::ipc::parse_first_frame_grant(payload);
  if (!grant) {
    return result_type::err(frame_error("invalid first-frame capability descriptor"));
  }
  const qcore::unique_handle file(handle_from_grant(grant->input_handle));
  const qcore::unique_handle section(handle_from_grant(grant->output_section));
  // REG-264: the worker cannot walk the path's ancestors inside the container,
  // so what it proves is what it was actually handed: a regular file, not a
  // directory and not a reparse point. The host proved the path; the worker
  // refuses a handle that is not what it was promised.
  FILE_ATTRIBUTE_TAG_INFO attributes{};
  if (::GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo,
                                     &attributes, sizeof(attributes)) == FALSE) {
    return result_type::err(frame_error("first-frame input handle is not inspectable"));
  }
  if ((attributes.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    return result_type::err(frame_error("first-frame input handle is a reparse point"));
  }
  if ((attributes.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    return result_type::err(frame_error("first-frame input handle is a directory"));
  }
  LARGE_INTEGER size{};
  if (::GetFileType(file.get()) != FILE_TYPE_DISK || ::GetFileSizeEx(file.get(), &size) == FALSE ||
      size.QuadPart <= 0 || static_cast<std::uint64_t>(size.QuadPart) > qcore::ipc::kFirstFrameMaxInput) {
    return result_type::err(frame_error("first-frame input is not a bounded local file"));
  }
  input_reader input{file.get(), size.QuadPart, clock_type::now() + std::chrono::seconds{3}};
  std::optional<decoded_png> decoded;
  const auto still = sniff_still(input);
  if (!still.has_value()) {
    return result_type::err(still.error());
  }
  if (still.value()) {
    auto image = decode_image_preview(input);
    if (!image.has_value()) {
      return result_type::err(image.error());
    }
    decoded = std::move(image).take_value();
  }
  const auto loaded = decoded ? qcore::result<void>::ok() : with_packaged_codec_runtime([&decoded, &input](codec_modules modules) {
    auto frame = decode_png_frame(modules, input);
    if (!frame.has_value()) {
      return qcore::result<void>::err(frame.error());
    }
    decoded = std::move(frame).take_value();
    return qcore::result<void>::ok();
  });
  if (!loaded.has_value()) {
    return result_type::err(loaded.error());
  }
  if (!decoded) {
    return result_type::err(frame_error("codec did not produce a result"));
  }
  void* view = ::MapViewOfFile(section.get(), FILE_MAP_WRITE, 0, 0, decoded->header.png_size);
  if (!view) {
    return result_type::err(frame_error("could not map the first-frame output section"));
  }
  const qcore::scope_exit unmap([view]() noexcept { ::UnmapViewOfFile(view); });
  std::memcpy(view, decoded->bytes.data(), decoded->bytes.size());
  const auto reply = qcore::ipc::encode_first_frame_reply(decoded->header);
  return result_type::ok(std::vector<std::uint8_t>(reply.begin(), reply.end()));
}

qcore::result<std::vector<std::uint8_t>> decode_first_frame_request(
    const std::vector<std::uint8_t>& payload) {
  // The router answers the host with the fixed string "handler_failed", by
  // design, so a handler's own reason never crosses the wire. This line is
  // therefore the only account of why a decode failed; the host captures the
  // worker's stderr to a file (REG-264) and the staged smoke prints it on
  // failure. Run 49273908444 showed the cost of not having it: the host logged
  // "peer_code=1008 peer_message=handler_failed" and nothing else, which names
  // no cause at all.
  auto outcome = decode_first_frame_request_impl(payload);
  if (!outcome.has_value()) {
    std::fprintf(stderr, "qassimz-ipc-worker: first frame: %s\n",
                 outcome.error().message.c_str());
    std::fflush(stderr);
  }
  return outcome;
}

}  // namespace qassimz::worker
