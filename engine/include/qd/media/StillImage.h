#pragma once
// Draft Core engine - still images through the qcore image readers (stage 4 of the qassimz-core merge).
//
// Photos and design files are opened by qcore::image::decode, the hardened readers merged from qassimz-core:
//   * the format is sniffed from the bytes, never from the file name;
//   * declared sizes are checked against limits before anything is allocated, a file over its size cap is
//     refused before it is read, and a decode has a time budget; truncated and lying files get their own errors;
//   * the embedded ICC profile is applied (untagged files are taken as sRGB) and the EXIF orientation is applied,
//     so a phone photo shot in portrait comes in upright;
//   * 16-bit sources keep 16-bit precision on the way into the float working space.
// Formats: PNG, JPEG, TIFF, WebP, PSD/PSB (the flattened composite), OpenRaster, Paint.NET, Krita, GIMP XCF,
// SVG and PDF (first page). OpenEXR and anything the readers decline go to the FFmpeg reader as before; a file the
// readers found broken (truncated, lying about its size, corrupt) is refused, not handed to another decoder.
//
// The file's XMP packet becomes MediaInfo::metadataJson through qcore::metadata (rating, colour label,
// keywords, and the common Dublin Core / XMP properties).
#include <memory>
#include <string>
#include <string_view>

#include "qd/core/Result.h"
#include "qd/media/Media.h"

namespace qd {

enum class StillRoute {
    Qcore,   // a format the qcore readers open
    Other,   // not one of theirs (video, audio, OpenEXR, unknown): the FFmpeg reader handles it
};

// Which reader a file goes to, from its first bytes (at most 64 KiB are read). Unreadable files are Other.
StillRoute stillRouteFor(const std::string& path);

// Opens a still image with the qcore readers. Errors carry the reader's own words.
// `declined` is set when the readers do not handle this particular file (an unsupported variant, or larger than
// the in-memory limit) and another reader may try; it stays false for broken files.
Result<std::unique_ptr<MediaReader>> openQcoreStill(const std::string& path, bool* declined = nullptr);

// An XMP packet (RDF/XML, as stored in JPEG APP1, PNG iTXt, TIFF tag 700, PSD resource 1060) as a
// qcore::metadata packet in JSON: {"rating":..,"label":..,"keywords":[..],"properties":{"dc:title":..}}.
Result<std::string> xmpToMetadataJson(std::string_view xmp);

} // namespace qd
