// qcore::interchange::prproj — Premiere Pro .prproj reader, lossless
// round-trip editor, and fresh .prproj writer (ORDER 64 Stage 12 + edit).
//
// Security and integrity properties:
//   - Validates gzip header (magic, deflate method, flags) before inflating.
//   - Caps uncompressed output at kMaxPrprojUncompressedBytes (64 MiB).
//   - Verifies both the 8-byte gzip trailer CRC-32 and ISIZE BEFORE passing
//     bytes to the XML parser.
//   - Accepts any PremiereData Version from 1 upward: a version newer than
//     kMaxSupportedPrprojVersion is parsed for everything this reader knows and
//     recorded in report.dropped, never refused (the owner's decision 4).
//   - Resolves the flat ObjectID / ObjectUID graph, maps known Premiere
//     Lumetri Color parameters into clip.color_preset_json, and records
//     unknown classes and opaque binary/base64 payloads in report.dropped.
//   - Effect parameter values are the one place a value crosses a double:
//     effect_param_ref::value is a double by the model's design, so a
//     parameter stated above 2^53 would round if it were written. Two bounds
//     keep that harmless today: the writer never rewrites a value the user did
//     not change (text_states_number compares the parsed numbers, so an
//     unchanged value produces no edit and the file stays byte-identical), and
//     a parameter whose element states a keyframe list is refused outright
//     (prproj_keyframes_not_modelled). Ticks never take that path: they are
//     read with from_chars into std::int64_t and written with std::to_string.
//   - On write_prproj(): if project.preserved_prproj_xml is present, collects
//     an edit list against the preserved source and splices it in, so every
//     byte the model does not own is returned unchanged - including bytes this
//     reader does not understand. A save with no edits returns the original
//     gzip container unchanged. Otherwise constructs a clean
//     <PremiereData Version="3"> graph from scratch. Either way the container
//     is a verified RFC-1952 gzip with exact CRC-32 and ISIZE.
#include "qcore/interchange/formats.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <zlib.h>

#include "qcore/interchange/errors.hpp"
#include "qcore/interchange/prproj_model.hpp"
#include "qcore/interchange/xml_dom.hpp"
#include "qcore/json/json.hpp"

namespace qcore::interchange {
namespace {

using qcore::interchange::errors::make_error;

[[nodiscard]] std::uint32_t read_le32(std::span<const std::uint8_t> buf,
                                      std::size_t off) noexcept {
  return static_cast<std::uint32_t>(buf[off]) |
         (static_cast<std::uint32_t>(buf[off + 1]) << 8U) |
         (static_cast<std::uint32_t>(buf[off + 2]) << 16U) |
         (static_cast<std::uint32_t>(buf[off + 3]) << 24U);
}

[[nodiscard]] std::uint16_t read_le16(std::span<const std::uint8_t> buf,
                                      std::size_t off) noexcept {
  return static_cast<std::uint16_t>(
      static_cast<std::uint16_t>(buf[off]) |
      static_cast<std::uint16_t>(static_cast<std::uint16_t>(buf[off + 1]) << 8U));
}

void append_le32(std::vector<std::uint8_t>& out, std::uint32_t val) {
  out.push_back(static_cast<std::uint8_t>(val & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((val >> 8U) & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((val >> 16U) & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((val >> 24U) & 0xFFU));
}

[[nodiscard]] std::uint32_t compute_crc32(std::string_view data) noexcept {
  uLong crc = crc32(0L, Z_NULL, 0);
  std::size_t off = 0;
  while (off < data.size()) {
    const std::size_t step = std::min<std::size_t>(
        data.size() - off, static_cast<std::size_t>(0x40000000U));
    crc = crc32(crc,
                reinterpret_cast<const Bytef*>(data.data() + off),
                static_cast<uInt>(step));
    off += step;
  }
  return static_cast<std::uint32_t>(crc);
}

[[nodiscard]] qcore::result<std::string> gunzip_verified(
    std::span<const std::uint8_t> gz) {
  if (gz.size() < 20) {
    return qcore::result<std::string>::err(make_error(
        errors::kMalformedContainer,
        "prproj: input too small to be a valid gzip container (" +
            std::to_string(gz.size()) + " bytes)"));
  }
  if (gz[0] != 0x1FU || gz[1] != 0x8BU) {
    return qcore::result<std::string>::err(make_error(
        errors::kMalformedContainer,
        "prproj: missing gzip magic bytes (expected 0x1F 0x8B)"));
  }
  if (gz[2] != 8U) {
    return qcore::result<std::string>::err(make_error(
        errors::kMalformedContainer,
        "prproj: unsupported gzip compression method " +
            std::to_string(gz[2]) + " (expected 8 = deflate)"));
  }

  const std::uint8_t flg = gz[3];
  if ((flg & 0xE0U) != 0U) {
    return qcore::result<std::string>::err(make_error(
        errors::kMalformedContainer,
        "prproj: reserved gzip header flags set"));
  }

  std::size_t pos = 10;
  const std::size_t trailer_start = gz.size() - 8;

  if ((flg & 0x04U) != 0U) {
    if (pos + 2 > trailer_start) {
      return qcore::result<std::string>::err(make_error(
          errors::kMalformedContainer,
          "prproj: truncated gzip FEXTRA length"));
    }
    const std::uint16_t xlen = read_le16(gz, pos);
    pos += 2;
    if (pos + xlen > trailer_start) {
      return qcore::result<std::string>::err(make_error(
          errors::kMalformedContainer,
          "prproj: truncated gzip FEXTRA payload"));
    }
    pos += xlen;
  }

  if ((flg & 0x08U) != 0U) {
    while (pos < trailer_start && gz[pos] != 0U) {
      ++pos;
    }
    if (pos >= trailer_start) {
      return qcore::result<std::string>::err(make_error(
          errors::kMalformedContainer,
          "prproj: unterminated gzip FNAME field"));
    }
    ++pos;
  }

  if ((flg & 0x10U) != 0U) {
    while (pos < trailer_start && gz[pos] != 0U) {
      ++pos;
    }
    if (pos >= trailer_start) {
      return qcore::result<std::string>::err(make_error(
          errors::kMalformedContainer,
          "prproj: unterminated gzip FCOMMENT field"));
    }
    ++pos;
  }

  if ((flg & 0x02U) != 0U) {
    if (pos + 2 > trailer_start) {
      return qcore::result<std::string>::err(make_error(
          errors::kMalformedContainer,
          "prproj: truncated gzip FHCRC field"));
    }
    pos += 2;
  }

  if (pos >= trailer_start) {
    return qcore::result<std::string>::err(make_error(
        errors::kMalformedContainer,
        "prproj: empty deflate payload in gzip container"));
  }

  z_stream zs{};
  if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
    return qcore::result<std::string>::err(make_error(
        errors::kInternal, "prproj: zlib inflateInit2 failed"));
  }

  std::string out;
  out.reserve(std::min<std::size_t>(gz.size() * 4, 1024ULL * 1024ULL));

  const std::size_t compressed_len = trailer_start - pos;
  std::size_t input_offset = 0;
  // Heap-allocated scratch buffer keeps stack usage well below MSVC C6262.
  std::vector<std::uint8_t> chunk(16384);
  int zret = Z_OK;

  while (zret != Z_STREAM_END) {
    if (zs.avail_in == 0) {
      const std::size_t remaining = compressed_len - input_offset;
      if (remaining == 0) {
        inflateEnd(&zs);
        return qcore::result<std::string>::err(make_error(
            errors::kMalformedContainer,
            "prproj: truncated deflate stream before Z_STREAM_END"));
      }
      const std::size_t feed = std::min<std::size_t>(
          remaining, static_cast<std::size_t>(0x40000000U));
      zs.next_in = const_cast<Bytef*>(
          reinterpret_cast<const Bytef*>(gz.data() + pos + input_offset));
      zs.avail_in = static_cast<uInt>(feed);
      input_offset += feed;
    }

    zs.next_out = chunk.data();
    zs.avail_out = static_cast<uInt>(chunk.size());
    zret = inflate(&zs, Z_NO_FLUSH);
    if (zret != Z_OK && zret != Z_STREAM_END) {
      inflateEnd(&zs);
      return qcore::result<std::string>::err(make_error(
          errors::kMalformedContainer,
          "prproj: zlib inflate failed with code " + std::to_string(zret)));
    }
    const std::size_t produced = chunk.size() - zs.avail_out;
    if (out.size() + produced > kMaxPrprojUncompressedBytes) {
      inflateEnd(&zs);
      return qcore::result<std::string>::err(make_error(
          errors::kLimitExceeded,
          "prproj: uncompressed payload exceeds limit of " +
              std::to_string(kMaxPrprojUncompressedBytes) + " bytes"));
    }
    out.append(reinterpret_cast<const char*>(chunk.data()), produced);
  }

  inflateEnd(&zs);

  const std::uint32_t expected_crc = read_le32(gz, trailer_start);
  const std::uint32_t expected_isize = read_le32(gz, trailer_start + 4);
  const std::uint32_t computed_crc = compute_crc32(out);
  if (computed_crc != expected_crc) {
    return qcore::result<std::string>::err(make_error(
        errors::kCrcMismatch,
        "prproj: gzip CRC-32 mismatch (expected " +
            std::to_string(expected_crc) + ", computed " +
            std::to_string(computed_crc) + ")"));
  }

  const auto computed_isize =
      static_cast<std::uint32_t>(out.size() & 0xFFFFFFFFULL);
  if (computed_isize != expected_isize) {
    return qcore::result<std::string>::err(make_error(
        errors::kSizeMismatch,
        "prproj: gzip uncompressed ISIZE mismatch (expected " +
            std::to_string(expected_isize) + ", got " +
            std::to_string(computed_isize) + ")"));
  }

  return qcore::result<std::string>::ok(std::move(out));
}

[[nodiscard]] qcore::result<std::vector<std::uint8_t>> gzip_compress(
    std::string_view data) {
  if (data.size() > kMaxPrprojUncompressedBytes) {
    return qcore::result<std::vector<std::uint8_t>>::err(make_error(
        errors::kLimitExceeded,
        "prproj: payload to compress exceeds kMaxPrprojUncompressedBytes"));
  }

  z_stream zs{};
  if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8,
                   Z_DEFAULT_STRATEGY) != Z_OK) {
    return qcore::result<std::vector<std::uint8_t>>::err(make_error(
        errors::kInternal, "prproj: zlib deflateInit2 failed"));
  }

  std::vector<std::uint8_t> out;
  out.reserve(data.size() / 4 + 64);
  // RFC-1952 10-byte gzip header: magic, CM=8 (deflate), FLG=0, MTIME=0,
  // XFL=0, OS=255 (unknown).
  const std::uint8_t header[10] = {0x1FU, 0x8BU, 8U, 0U, 0U,
                                   0U,    0U,    0U, 0U, 255U};
  out.insert(out.end(), std::begin(header), std::end(header));

  std::vector<std::uint8_t> chunk(16384);
  std::size_t input_offset = 0;
  int zret = Z_OK;

  while (zret != Z_STREAM_END) {
    if (zs.avail_in == 0 && input_offset < data.size()) {
      const std::size_t feed = std::min<std::size_t>(
          data.size() - input_offset, static_cast<std::size_t>(0x40000000U));
      zs.next_in = const_cast<Bytef*>(
          reinterpret_cast<const Bytef*>(data.data() + input_offset));
      zs.avail_in = static_cast<uInt>(feed);
      input_offset += feed;
    }
    const int flush = (input_offset >= data.size()) ? Z_FINISH : Z_NO_FLUSH;
    zs.next_out = chunk.data();
    zs.avail_out = static_cast<uInt>(chunk.size());
    zret = deflate(&zs, flush);
    if (zret != Z_OK && zret != Z_STREAM_END && zret != Z_BUF_ERROR) {
      deflateEnd(&zs);
      return qcore::result<std::vector<std::uint8_t>>::err(make_error(
          errors::kInternal,
          "prproj: zlib deflate failed with code " + std::to_string(zret)));
    }
    const std::size_t produced = chunk.size() - zs.avail_out;
    out.insert(out.end(), chunk.data(), chunk.data() + produced);
  }

  deflateEnd(&zs);

  append_le32(out, compute_crc32(data));
  append_le32(out, static_cast<std::uint32_t>(data.size() & 0xFFFFFFFFULL));
  return qcore::result<std::vector<std::uint8_t>>::ok(std::move(out));
}

[[nodiscard]] bool parse_i64(std::string_view sv, std::int64_t& out) noexcept {
  while (!sv.empty() &&
         (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' ||
          sv.front() == '\n')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() &&
         (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' ||
          sv.back() == '\n')) {
    sv.remove_suffix(1);
  }
  if (sv.empty()) {
    return false;
  }
  const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
  return ec == std::errc{} && ptr == sv.data() + sv.size();
}

[[nodiscard]] rational_rate fps_from_frame_duration_ticks(
    std::int64_t ticks_per_frame) noexcept {
  if (ticks_per_frame <= 0) {
    return rational_rate{24, 1};
  }
  if (ticks_per_frame == 10594584000LL) {
    return rational_rate{24000, 1001};
  }
  if (ticks_per_frame == 8475667200LL) {
    return rational_rate{30000, 1001};
  }
  if (ticks_per_frame == 4237833600LL) {
    return rational_rate{60000, 1001};
  }
  if (kTicksPerSecond % ticks_per_frame == 0) {
    return rational_rate{kTicksPerSecond / ticks_per_frame, 1};
  }
  return rational_rate{kTicksPerSecond, ticks_per_frame};
}

[[nodiscard]] std::int64_t frame_duration_ticks_from_fps(
    rational_rate fps) noexcept {
  if (fps.num <= 0 || fps.den <= 0) {
    return 10584000000LL;  // 24 fps
  }
  return (kTicksPerSecond * fps.den) / fps.num;
}

struct object_index {
  std::unordered_map<std::string, const xml_node*> by_id;
  std::unordered_map<std::string, const xml_node*> by_uid;

  [[nodiscard]] const xml_node* resolve(const xml_node* ref_node) const {
    if (ref_node == nullptr) {
      return nullptr;
    }
    if (const std::string* id = ref_node->attr("ObjectRef"); id != nullptr) {
      const auto it = by_id.find(*id);
      return it != by_id.end() ? it->second : nullptr;
    }
    if (const std::string* uid = ref_node->attr("ObjectURef"); uid != nullptr) {
      const auto it = by_uid.find(*uid);
      return it != by_uid.end() ? it->second : nullptr;
    }
    return nullptr;
  }
};

struct mutable_object_index {
  std::unordered_map<std::string, xml_node*> by_id;
  std::unordered_map<std::string, xml_node*> by_uid;

  [[nodiscard]] xml_node* resolve(const xml_node* ref_node) const {
    if (ref_node == nullptr) {
      return nullptr;
    }
    if (const std::string* id = ref_node->attr("ObjectRef"); id != nullptr) {
      const auto it = by_id.find(*id);
      return it != by_id.end() ? it->second : nullptr;
    }
    if (const std::string* uid = ref_node->attr("ObjectURef"); uid != nullptr) {
      const auto it = by_uid.find(*uid);
      return it != by_uid.end() ? it->second : nullptr;
    }
    return nullptr;
  }
};

// A sequence's markers as Premiere 2025 keeps them, measured on a project it saved with one comment marker:
// <Sequence><MarkerOwner><Markers ObjectRef="A"/></MarkerOwner>; object A is a <Markers> list of
// <Marker><First>guid</First><Second ObjectRef="B"/></Marker>; object B is a <Marker> whose <DVAMarker> holds JSON:
// {"DVAMarker":{"mComment":..,"mDuration":{"ticks":N},"mMarkerID":guid,"mName":..,"mStartTime":{"ticks":N},
// "mType":"Comment"}}. Works on either object index. The objects it read go into `consumed` (the list and every
// marker it understood); a marker whose JSON does not parse or states no start is counted in `unreadable`.
template <class Index>
[[nodiscard]] std::vector<marker> read_sequence_markers(const xml_node& seq_node, const Index& index,
                                                        std::vector<const xml_node*>& consumed,
                                                        std::size_t& unreadable) {
  std::vector<marker> out;
  const xml_node* owner = seq_node.find_child("MarkerOwner");
  const xml_node* list_obj = owner != nullptr ? index.resolve(owner->find_child("Markers")) : nullptr;
  if (list_obj == nullptr) {
    return out;
  }
  consumed.push_back(list_obj);
  const xml_node* list = list_obj->find_child("Markers");
  if (list == nullptr) {
    return out;
  }
  auto ticks_of = [](const qcore::json::value* holder, std::int64_t& ticks) {
    const qcore::json::value* t = holder != nullptr && holder->is_object() ? holder->find("ticks") : nullptr;
    if (t == nullptr || !t->is_number()) {
      return false;
    }
    const auto exact = t->as_integer();
    if (!exact.has_value()) {
      return false;
    }
    ticks = exact.value();
    return true;
  };
  for (const xml_node& entry : list->children) {
    if (entry.tag != "Marker") {
      continue;
    }
    const xml_node* obj = index.resolve(entry.find_child("Second"));
    if (obj == nullptr) {
      ++unreadable;
      continue;
    }
    const auto doc = qcore::json::parse(obj->child_text("DVAMarker"));
    const qcore::json::value* dva =
        doc.has_value() && doc.value().is_object() ? doc.value().find("DVAMarker") : nullptr;
    marker mk;
    if (dva == nullptr || !dva->is_object() || !ticks_of(dva->find("mStartTime"), mk.position_ticks)) {
      ++unreadable;
      continue;
    }
    if (!ticks_of(dva->find("mDuration"), mk.duration_ticks)) {
      mk.duration_ticks = 0;
    }
    if (const qcore::json::value* v = dva->find("mName"); v != nullptr && v->is_string()) {
      mk.name = v->as_string();
    }
    if (const qcore::json::value* v = dva->find("mComment"); v != nullptr && v->is_string()) {
      mk.comment = v->as_string();
    }
    consumed.push_back(obj);
    out.push_back(std::move(mk));
  }
  std::ranges::stable_sort(out, {}, &marker::position_ticks);
  return out;
}

// A track's transitions as Premiere 2025 keeps them: ClipTrack/TransitionItems/TrackItems -> a
// Video/AudioTransitionTrackItem with its start and end on the sequence, the cut's offset as Alignment and the
// transition's display name. Works on either object index.
template <class Index>
[[nodiscard]] std::vector<transition_ref> read_track_transitions(const xml_node* clip_track, const Index& index) {
  std::vector<transition_ref> out;
  const xml_node* tr_items = clip_track != nullptr ? clip_track->find_child("TransitionItems") : nullptr;
  const xml_node* refs = tr_items != nullptr ? tr_items->find_child("TrackItems") : nullptr;
  if (refs == nullptr) {
    return out;
  }
  for (const xml_node& ref : refs->children) {
    const xml_node* tr_obj = index.resolve(&ref);
    const xml_node* tti = tr_obj != nullptr ? tr_obj->find_child("TransitionTrackItem") : nullptr;
    const xml_node* span = tti != nullptr ? tti->find_child("TrackItem") : nullptr;
    std::int64_t start = 0;
    std::int64_t end = 0;
    if (span == nullptr || !parse_i64(span->child_text("Start"), start) || !parse_i64(span->child_text("End"), end) ||
        end <= start) {
      continue;
    }
    transition_ref tr;
    tr.name = tti->child_text("DisplayName");
    if (tr.name.empty()) {
      tr.name = tti->child_text("MatchName");
    }
    tr.start_ticks = start;
    tr.duration_ticks = end - start;
    std::int64_t alignment = 0;
    if (parse_i64(tti->child_text("Alignment"), alignment)) {
      tr.cut_offset_ticks = std::clamp<std::int64_t>(alignment, 0, tr.duration_ticks);
    }
    out.push_back(std::move(tr));
  }
  return out;
}

// Every transition of a sequence, track by track in the file's track group order (the order the reader builds the
// model's tracks in), for telling whether a saved model changed them.
template <class Index>
[[nodiscard]] std::vector<transition_ref> read_sequence_transitions(const xml_node& seq_node, const Index& index) {
  std::vector<transition_ref> out;
  const xml_node* groups = seq_node.find_child("TrackGroups");
  if (groups == nullptr) {
    return out;
  }
  for (const xml_node& pair : groups->children) {
    const xml_node* group = pair.tag == "TrackGroup" ? index.resolve(pair.find_child("Second")) : nullptr;
    if (group == nullptr || (group->tag != "VideoTrackGroup" && group->tag != "AudioTrackGroup")) {
      continue;
    }
    const xml_node* inner = group->find_child("TrackGroup");
    const xml_node* tracks = inner != nullptr ? inner->find_child("Tracks") : nullptr;
    if (tracks == nullptr) {
      continue;
    }
    for (const xml_node& ref : tracks->children) {
      const xml_node* trk = index.resolve(&ref);
      if (trk == nullptr) {
        continue;
      }
      for (transition_ref& tr : read_track_transitions(trk->find_child("ClipTrack"), index)) {
        out.push_back(std::move(tr));
      }
    }
  }
  return out;
}

// A sequence's links (the video and audio of one shot moving together), as Premiere 2025 keeps them:
// Sequence/PersistentGroupContainer/LinkContainer/Links/Link -> a <Link> object listing its track items under
// TrackItemGroup/TrackItems. Returns each link's track item ObjectIDs, sorted; the Link objects go into `consumed`.
template <class Index>
[[nodiscard]] std::vector<std::vector<std::string>> read_sequence_links(const xml_node& seq_node, const Index& index,
                                                                        std::vector<const xml_node*>& consumed) {
  std::vector<std::vector<std::string>> out;
  const xml_node* pgc = seq_node.find_child("PersistentGroupContainer");
  const xml_node* container = pgc != nullptr ? pgc->find_child("LinkContainer") : nullptr;
  const xml_node* links = container != nullptr ? container->find_child("Links") : nullptr;
  if (links == nullptr) {
    return out;
  }
  for (const xml_node& ref : links->children) {
    const xml_node* link = index.resolve(&ref);
    if (link == nullptr || link->tag != "Link") {
      continue;
    }
    const xml_node* group = link->find_child("TrackItemGroup");
    const xml_node* items = group != nullptr ? group->find_child("TrackItems") : nullptr;
    std::vector<std::string> ids;
    if (items != nullptr) {
      for (const xml_node& item : items->children) {
        if (const std::string* id = item.attr("ObjectRef"); id != nullptr) {
          ids.push_back(*id);
        }
      }
    }
    std::ranges::sort(ids);
    consumed.push_back(link);
    out.push_back(std::move(ids));
  }
  return out;
}

// The model's link groups of one sequence in the same form: each group's clip ids, sorted, the groups sorted.
[[nodiscard]] std::vector<std::vector<std::string>> link_groups_of(const sequence& seq) {
  std::map<std::uint32_t, std::vector<std::string>> by_group;
  for (const track& trk : seq.tracks) {
    for (const clip_item& clip : trk.clips) {
      if (clip.link_group != 0) {
        by_group[clip.link_group].push_back(clip.id);
      }
    }
  }
  std::vector<std::vector<std::string>> out;
  for (auto& [group, ids] : by_group) {
    std::ranges::sort(ids);
    out.push_back(std::move(ids));
  }
  std::ranges::sort(out);
  return out;
}

// Objects that hold nothing a user made, only what Premiere derives from the files and the timeline: the streams a
// file has, the mapping of a clip's channels to its file, a sequence used as a source, and an empty data track
// group. Their absence from the model loses nothing, so they are not reported as "not carried over". Bins, the
// audio mixer and anything else that can hold a user's settings stay reported.
[[nodiscard]] bool prproj_object_holds_nothing_of_the_users(const xml_node& node) {
  if (node.tag == "VideoStream" || node.tag == "AudioStream" || node.tag == "SecondaryContent" ||
      node.tag == "VideoSequenceSource" || node.tag == "AudioSequenceSource") {
    return true;
  }
  if (node.tag == "DataTrackGroup") {
    const xml_node* group = node.find_child("TrackGroup");
    const xml_node* tracks = group != nullptr ? group->find_child("Tracks") : nullptr;
    return tracks == nullptr || tracks->children.empty();
  }
  if (node.tag == "Markers") {  // a list with no marker in it (Premiere gives every clip one)
    const xml_node* list = node.find_child("Markers");
    return list == nullptr || list->children.empty();
  }
  return false;
}

// Maps known Premiere Lumetri Color numeric parameters on a clip's effects
// into a valid qcore-color JSON preset attached to clip.color_preset_json.
void build_color_preset_from_clip_effects(clip_item& clip) {
  using qcore::json::value;
  if (!clip.color_preset_json.empty()) {
    return;
  }

  value::object_type exp_params;
  value::object_type con_params;
  value::object_type tr_params;
  value::object_type wb_params;
  value::object_type ci_params;
  value::object_type vig_params;
  value::object_type shp_params;

  auto clamp_d = [](double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
  };

  for (const effect_ref& eff : clip.effects) {
    if (!eff.enabled) {
      continue;
    }
    for (const effect_param_ref& ep : eff.numeric_params) {
      if (ep.name == "Exposure") {
        exp_params.emplace_back("stops",
                                value::number(clamp_d(ep.value, -5.0, 5.0)));
      } else if (ep.name == "Contrast") {
        con_params.emplace_back("amount",
                                value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Highlights") {
        tr_params.emplace_back("highlights",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Shadows") {
        tr_params.emplace_back("shadows",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Whites") {
        tr_params.emplace_back("whites",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Blacks") {
        tr_params.emplace_back("blacks",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Temperature") {
        wb_params.emplace_back("temperature",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Tint") {
        wb_params.emplace_back("tint",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Saturation") {
        ci_params.emplace_back("saturation",
                               value::number(clamp_d(ep.value, 0.0, 200.0)));
      } else if (ep.name == "Vibrance") {
        ci_params.emplace_back("vibrance",
                               value::number(clamp_d(ep.value, -100.0, 100.0)));
      } else if (ep.name == "Vignette Amount") {
        vig_params.emplace_back("amount",
                                value::number(clamp_d(ep.value, -5.0, 5.0)));
      } else if (ep.name == "Sharpen") {
        shp_params.emplace_back("amount",
                                value::number(clamp_d(ep.value, 0.0, 100.0)));
      }
    }
  }

  value::array_type effects_arr;
  auto push_fx = [&](const char* id, value::object_type& params) {
    if (params.empty()) {
      return;
    }
    value::object_type fx;
    fx.emplace_back("id", value::string(id));
    fx.emplace_back("enabled", value::boolean(true));
    fx.emplace_back("params", value::object(std::move(params)));
    effects_arr.push_back(value::object(std::move(fx)));
  };

  push_fx("exposure", exp_params);
  push_fx("contrast", con_params);
  push_fx("tone_range", tr_params);
  push_fx("white_balance", wb_params);
  push_fx("colour_intensity", ci_params);
  push_fx("vignette", vig_params);
  push_fx("sharpen", shp_params);

  if (effects_arr.empty()) {
    return;
  }

  value::object_type out_desc;
  out_desc.emplace_back("format", value::string("png16"));
  out_desc.emplace_back("working_space", value::string("rec709"));
  out_desc.emplace_back("jpeg_quality", value::unsigned_integer(95));

  value::object_type preset_obj;
  preset_obj.emplace_back("schema_version", value::unsigned_integer(1));
  preset_obj.emplace_back("id", value::string("prproj_" + clip.id));
  preset_obj.emplace_back("name", value::string("Premiere Lumetri (" + clip.name + ")"));
  preset_obj.emplace_back("family", value::string("imported_prproj"));
  preset_obj.emplace_back("rationale",
                          value::string("Mapped from Premiere Lumetri Color parameters"));
  preset_obj.emplace_back("working_space", value::string("rec709"));
  preset_obj.emplace_back("effects", value::array(std::move(effects_arr)));
  preset_obj.emplace_back("output", value::object(std::move(out_desc)));
  clip.color_preset_json = value::object(std::move(preset_obj)).to_string();
}

void collect_clip_effects(const xml_node& item_node,
                          const object_index& index,
                          clip_item& clip,
                          import_report& report) {
  const xml_node* cti = item_node.find_child("ClipTrackItem");
  if (cti == nullptr) {
    return;
  }
  const xml_node* owner = cti->find_child("ComponentOwner");
  if (owner == nullptr) {
    return;
  }
  const xml_node* comps_ref = owner->find_child("Components");
  const xml_node* comp_chain = index.resolve(comps_ref);
  if (comp_chain == nullptr) {
    return;
  }
  const xml_node* inner = comp_chain->find_child("ComponentChain");
  const xml_node* comps = (inner != nullptr) ? inner->find_child("Components")
                                             : comp_chain->find_child("Components");
  if (comps == nullptr) {
    return;
  }
  for (const xml_node& comp_entry : comps->children) {
    const xml_node* comp_obj = index.resolve(&comp_entry);
    if (comp_obj == nullptr) {
      continue;
    }
    const xml_node* comp_base = comp_obj->find_child("Component");
    if (comp_base == nullptr) {
      continue;
    }
    effect_ref eff;
    if (const std::string* oid = comp_obj->attr("ObjectID"); oid != nullptr) {
      eff.id = *oid;
    }
    eff.name = comp_base->child_text("DisplayName");
    if (eff.name.empty()) {
      eff.name = comp_obj->tag;
    }
    const std::string bypass = comp_base->child_text("Bypass");
    eff.enabled = (bypass != "true");

    if (const xml_node* params = comp_base->find_child("Params");
        params != nullptr) {
      for (const xml_node& p_entry : params->children) {
        const xml_node* p_obj = index.resolve(&p_entry);
        if (p_obj == nullptr) {
          continue;
        }
        if (p_obj->tag == "AudioComponentParam" ||
            p_obj->tag == "VideoComponentParam") {
          const std::string pname = p_obj->child_text("Name");
          const std::string cur = p_obj->child_text("CurrentValue");
          if (!pname.empty() && !cur.empty()) {
            char* endp = nullptr;
            const double val = std::strtod(cur.c_str(), &endp);
            if (endp != cur.c_str()) {
              // Premiere's own parameter id travels with the value. A writer
              // that matched on the display name alone would write one
              // parameter's value into a sibling that happens to share the
              // name; the id is what tells them apart.
              std::string parameter_id;
              if (const std::string* pid = p_obj->attr("ParameterID");
                  pid != nullptr) {
                parameter_id = *pid;
              } else {
                parameter_id = p_obj->child_text("ParameterID");
              }
              eff.numeric_params.push_back(effect_param_ref{
                  .name = pname, .value = val, .parameter_id = parameter_id});
              report.record_understood();
            }
          }
        }
      }
    }
    if (!eff.numeric_params.empty() || !eff.name.empty()) {
      clip.effects.push_back(std::move(eff));
      report.record_understood();
    }
  }
  build_color_preset_from_clip_effects(clip);
}

void resolve_subclip_media(const xml_node& cti,
                           const object_index& index,
                           clip_item& clip) {
  const xml_node* subclip_node = index.resolve(cti.find_child("SubClip"));
  if (subclip_node == nullptr) {
    return;
  }
  const std::string sc_name = subclip_node->child_text("Name");
  if (!sc_name.empty()) {
    clip.name = sc_name;
  }
  const xml_node* clip_node = index.resolve(subclip_node->find_child("Clip"));
  if (clip_node == nullptr) {
    return;
  }
  const xml_node* base_clip = clip_node->find_child("Clip");
  if (base_clip == nullptr) {
    return;
  }
  std::int64_t val = 0;
  if (parse_i64(base_clip->child_text("InPoint"), val)) {
    clip.in_ticks = val;
  }
  if (parse_i64(base_clip->child_text("OutPoint"), val)) {
    clip.out_ticks = val;
  }
  const xml_node* source_node = index.resolve(base_clip->find_child("Source"));
  if (source_node == nullptr) {
    return;
  }
  const xml_node* ms = source_node->find_child("MediaSource");
  if (ms == nullptr) {
    return;
  }
  const xml_node* media_ref_el = ms->find_child("Media");
  if (media_ref_el != nullptr) {
    if (const std::string* uid = media_ref_el->attr("ObjectURef");
        uid != nullptr) {
      clip.media_id = *uid;
    } else if (const std::string* id = media_ref_el->attr("ObjectRef");
               id != nullptr) {
      clip.media_id = *id;
    }
  }
}

[[nodiscard]] bool is_known_prproj_root_tag(std::string_view tag) noexcept {
  return tag == "Project" || tag == "Sequence" || tag == "VideoTrackGroup" ||
         tag == "AudioTrackGroup" || tag == "VideoClipTrack" ||
         tag == "AudioClipTrack" || tag == "VideoClipTrackItem" ||
         tag == "AudioClipTrackItem" || tag == "Media" || tag == "SubClip" ||
         tag == "VideoClip" || tag == "AudioClip" || tag == "MasterClip" ||
         tag == "VideoMediaSource" || tag == "AudioMediaSource" ||
         tag == "VideoComponentChain" || tag == "AudioComponentChain" ||
         tag == "VideoFilterComponent" || tag == "AudioFilterComponent" ||
         tag == "AudioComponentParam" || tag == "VideoComponentParam" ||
         tag == "VideoTransitionTrackItem" || tag == "AudioTransitionTrackItem";
}

// Splices model-owned values into the preserved source instead of
// re-serialising the document.
//
// Why not serialise the DOM: a DOM cannot reproduce the source's indentation,
// its choice of self-closing versus paired empty elements, or the spelling of
// its character entities. Any of those differences makes a save that changed
// nothing produce a different file, which the owner's decision 1 forbids. So
// the preserved source is the document, every element the model can change
// carries the byte span of its text, and a save is a list of replacements
// against those spans. Everything else - unknown classes, base64 payloads,
// UI state, keyframe lists, off-timeline clips - is returned untouched because
// nobody writes it.

[[nodiscard]] std::string trim_spaces(std::string_view sv) {
  std::size_t begin = 0;
  std::size_t end = sv.size();
  auto is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
  };
  while (begin < end && is_space(sv[begin])) {
    ++begin;
  }
  while (end > begin && is_space(sv[end - 1])) {
    --end;
  }
  return std::string(sv.substr(begin, end - begin));
}

[[nodiscard]] std::string format_real(double value) {
  char buffer[64];
  const auto res = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (res.ec != std::errc()) {
    return std::string{};
  }
  return std::string(buffer, res.ptr);
}

// True when the text already states exactly this number, in any spelling.
// "100." and "100" are the same value and a save must not rewrite either.
[[nodiscard]] bool text_states_number(std::string_view text, double value) {
  const std::string trimmed = trim_spaces(text);
  if (trimmed.empty()) {
    return false;
  }
  char* end = nullptr;
  const double stated = std::strtod(trimmed.c_str(), &end);
  if (end == trimmed.c_str()) {
    return false;
  }
  while (end != nullptr && *end != '\0') {
    if (*end != ' ' && *end != '\t' && *end != '\r' && *end != '\n') {
      return false;
    }
    ++end;
  }
  return stated == value;
}

[[nodiscard]] std::string parameter_id_of(const xml_node& param) {
  if (const std::string* id = param.attr("ParameterID"); id != nullptr) {
    return trim_spaces(*id);
  }
  return trim_spaces(param.child_text("ParameterID"));
}

[[nodiscard]] xml_node* find_element_by_object_id(xml_node& node,
                                                  std::string_view id) {
  if (const std::string* oid = node.attr("ObjectID");
      oid != nullptr && *oid == id) {
    return &node;
  }
  if (const std::string* uid = node.attr("ObjectUID");
      uid != nullptr && *uid == id) {
    return &node;
  }
  for (xml_node& child : node.children) {
    if (xml_node* hit = find_element_by_object_id(child, id);
        hit != nullptr) {
      return hit;
    }
  }
  return nullptr;
}

struct preserved_edit_context {
  std::vector<xml_edit>* edits = nullptr;
  import_report* report = nullptr;
  std::vector<std::pair<std::size_t, std::size_t>> removed;

  [[nodiscard]] bool inside_removed(std::size_t offset) const noexcept {
    for (const auto& [begin, end] : removed) {
      if (offset >= begin && offset < end) {
        return true;
      }
    }
    return false;
  }

  // One text replacement. A named-field request rather than a parameter list,
  // because the value and the location are both strings and a call site that
  // passed them in the wrong order would still compile. That is the same shape
  // as the defect this writer exists to remove - a parameter identified by its
  // position instead of by its name - so it does not get to live here.
  struct text_edit {
    const xml_node* node = nullptr;
    std::string_view value;
    std::string_view location;
  };

  // Replaces one element's text with the request's value, or records why it
  // could not.
  void set_text(const text_edit& edit) {
    const xml_node& node = *edit.node;
    if (!node.from_source) {
      report->record_dropped(import_finding{
          .kind = "prproj_writer_no_span",
          .location = std::string(edit.location),
          .detail = "element was not parsed from the preserved source, so its "
                    "text cannot be spliced",
      });
      return;
    }
    if (inside_removed(node.text_begin)) {
      return;
    }
    if (std::string_view{node.text} == edit.value) {
      return;
    }
    edits->push_back(xml_edit{.offset = node.text_begin,
                              .length = node.text_end - node.text_begin,
                              .text = escape_xml_text(edit.value)});
  }

  // One child-element text replacement, for the same reason set_text takes a
  // request: three strings in a row are three strings a caller can swap.
  struct child_edit {
    const xml_node* parent = nullptr;
    std::string_view tag;
    std::string_view value;
    std::string_view location;
  };

  void set_child(const child_edit& edit) {
    const xml_node& parent = *edit.parent;
    const xml_node* child = parent.find_child(edit.tag);
    const std::string location =
        std::string(edit.location) + "/" + std::string(edit.tag);
    if (child == nullptr) {
      report->record_dropped(import_finding{
          .kind = "prproj_writer_missing_element",
          .location = location,
          .detail = "the file states no <" + std::string(edit.tag) +
                    "> here; this writer changes stated values and does not "
                    "insert elements",
      });
      return;
    }
    set_text({.node = child, .value = edit.value, .location = location});
  }
};

void collect_preserved_prproj_edits(xml_node& root,
                                    const timeline_project& project,
                                    preserved_edit_context& ctx) {
  mutable_object_index index;
  index.by_id.reserve(root.children.size());
  index.by_uid.reserve(root.children.size());
  for (xml_node& child : root.children) {
    if (const std::string* oid = child.attr("ObjectID"); oid != nullptr) {
      index.by_id[*oid] = &child;
    }
    if (const std::string* ouid = child.attr("ObjectUID"); ouid != nullptr) {
      index.by_uid[*ouid] = &child;
    }
  }

  auto lookup = [&](const std::string& id) -> xml_node* {
    if (const auto it = index.by_uid.find(id); it != index.by_uid.end()) {
      return it->second;
    }
    if (const auto it = index.by_id.find(id); it != index.by_id.end()) {
      return it->second;
    }
    return nullptr;
  };

  // Deletion (owner decision 7). The element's whole span goes; references to
  // it are the caller's business, because only the document layer knows
  // whether a reference was meant to go too.
  for (const std::string& id : project.removed_object_ids) {
    xml_node* node = lookup(id);
    if (node == nullptr) {
      node = find_element_by_object_id(root, id);
    }
    if (node == nullptr) {
      ctx.report->record_dropped(import_finding{
          .kind = "prproj_remove_unknown_object",
          .location = "PremiereData",
          .detail = "removal named object '" + id +
                    "', which this document does not state",
      });
      continue;
    }
    ctx.removed.emplace_back(node->begin, node->end);
    ctx.edits->push_back(xml_edit{.offset = node->begin,
                                  .length = node->end - node->begin,
                                  .text = std::string{}});
  }

  // Media titles and paths.
  for (const media_ref& m : project.media) {
    xml_node* m_node = lookup(m.id);
    if (m_node == nullptr || m_node->tag != "Media") {
      continue;
    }
    const std::string location = "Media/" + m.id;
    if (!m.name.empty()) {
      ctx.set_child({.parent = m_node, .tag = "Title", .value = m.name, .location = location});
    }
    if (!m.path.empty()) {
      ctx.set_child({.parent = m_node,
                     .tag = "ActualMediaFilePath",
                     .value = m.path,
                     .location = location});
      ctx.set_child({.parent = m_node,
                     .tag = "FilePath",
                     .value = m.path,
                     .location = location});
    }
  }

  // Sequences, track items, subclips and effect values.
  for (const sequence& seq : project.sequences) {
    if (xml_node* seq_node = lookup(seq.id);
        seq_node != nullptr && seq_node->tag == "Sequence") {
      ctx.set_child({.parent = seq_node,
                     .tag = "Name",
                     .value = seq.name,
                     .location = std::string("Sequence/") + seq.id});
      // Markers are read from a Premiere project but not yet written back into one: an edit to them would be lost
      // without a word, so it is reported instead.
      std::vector<const xml_node*> consumed;
      std::size_t unreadable = 0;
      // Only the clips the model has count: an item the reader did not turn into a clip is not the user's edit.
      std::vector<std::string> model_ids;
      for (const track& trk : seq.tracks) {
        for (const clip_item& clip : trk.clips) {
          model_ids.push_back(clip.id);
        }
      }
      std::ranges::sort(model_ids);
      std::vector<std::vector<std::string>> file_links;
      for (std::vector<std::string>& ids : read_sequence_links(*seq_node, index, consumed)) {
        std::erase_if(ids, [&](const std::string& id) { return !std::ranges::binary_search(model_ids, id); });
        if (ids.size() >= 2) {
          file_links.push_back(std::move(ids));
        }
      }
      std::ranges::sort(file_links);
      if (file_links != link_groups_of(seq)) {
        ctx.report->record_dropped(import_finding{
            .kind = "prproj_link_edit_not_written",
            .location = std::string("Sequence/") + seq.id,
            .detail = "link changes are not written into an existing Premiere project yet",
        });
      }
      std::vector<transition_ref> model_transitions;
      for (const track& trk : seq.tracks) {
        model_transitions.insert(model_transitions.end(), trk.transitions.begin(), trk.transitions.end());
      }
      if (read_sequence_transitions(*seq_node, index) != model_transitions) {
        ctx.report->record_dropped(import_finding{
            .kind = "prproj_transition_edit_not_written",
            .location = std::string("Sequence/") + seq.id,
            .detail = "transition changes are not written into an existing Premiere project yet",
        });
      }
      if (read_sequence_markers(*seq_node, index, consumed, unreadable) != seq.markers) {
        ctx.report->record_dropped(import_finding{
            .kind = "prproj_marker_edit_not_written",
            .location = std::string("Sequence/") + seq.id,
            .detail = "marker changes are not written into an existing Premiere project yet",
        });
      }
    }

    for (const track& trk : seq.tracks) {
      for (const clip_item& clip : trk.clips) {
        xml_node* item_node = lookup(clip.id);
        if (item_node == nullptr) {
          continue;
        }
        xml_node* cti = item_node->find_child_mut("ClipTrackItem");
        if (cti == nullptr) {
          continue;
        }
        const std::string item_location = "ClipTrackItem/" + clip.id;
        if (xml_node* ti = cti->find_child_mut("TrackItem"); ti != nullptr) {
          ctx.set_child({.parent = ti,
                         .tag = "Start",
                         .value = std::to_string(clip.start_ticks),
                         .location = item_location});
          ctx.set_child({.parent = ti,
                         .tag = "End",
                         .value = std::to_string(clip.end_ticks),
                         .location = item_location});
        }
        if (xml_node* subclip_node = index.resolve(cti->find_child("SubClip"));
            subclip_node != nullptr) {
          if (!clip.name.empty()) {
            ctx.set_child({.parent = subclip_node,
                           .tag = "Name",
                           .value = clip.name,
                           .location = std::string("SubClip/") + clip.id});
          }
          if (xml_node* clip_node =
                  index.resolve(subclip_node->find_child("Clip"));
              clip_node != nullptr) {
            if (xml_node* base_clip = clip_node->find_child_mut("Clip");
                base_clip != nullptr) {
              ctx.set_child({.parent = base_clip,
                             .tag = "InPoint",
                             .value = std::to_string(clip.in_ticks),
                             .location = item_location});
              ctx.set_child({.parent = base_clip,
                             .tag = "OutPoint",
                             .value = std::to_string(clip.out_ticks),
                             .location = item_location});
            }
          }
        }

        for (const effect_ref& eff : clip.effects) {
          xml_node* comp_obj = lookup(eff.id);
          if (comp_obj == nullptr) {
            continue;
          }
          xml_node* comp_base = comp_obj->find_child_mut("Component");
          if (comp_base == nullptr) {
            continue;
          }
          const std::string comp_location = "Component/" + eff.id;
          ctx.set_child({.parent = comp_base,
                         .tag = "Bypass",
                         .value = eff.enabled ? "false" : "true",
                         .location = comp_location});
          xml_node* params = comp_base->find_child_mut("Params");
          if (params == nullptr) {
            continue;
          }
          for (const xml_node& p_entry : params->children) {
            xml_node* p_obj = index.resolve(&p_entry);
            if (p_obj == nullptr) {
              continue;
            }
            const std::string param_id = parameter_id_of(*p_obj);
            std::string p_location = comp_location;
            p_location.append("/Param[").append(param_id).append("]");
            if (param_id.empty()) {
              // Owner decision 5: never fall back to the display name. A
              // parameter the file does not identify is left alone.
              ctx.report->record_dropped(import_finding{
                  .kind = "prproj_param_without_id",
                  .location = p_location,
                  .detail = "parameter states no ParameterID; the writer will "
                            "not address it by name",
              });
              continue;
            }
            const effect_param_ref* wanted = nullptr;
            for (const effect_param_ref& ep : eff.numeric_params) {
              if (ep.parameter_id == param_id) {
                wanted = &ep;
                break;
              }
            }
            if (wanted == nullptr) {
              continue;
            }
            const xml_node* keyframes = p_obj->find_child("Keyframes");
            if (keyframes != nullptr && !trim_spaces(keyframes->text).empty()) {
              // Writing a value beside keyframes the model does not own
              // produces a document that contradicts itself. Refuse, and say
              // so, until the model carries the track.
              ctx.report->record_dropped(import_finding{
                  .kind = "prproj_keyframes_not_modelled",
                  .location = p_location + "/Keyframes",
                  .detail = "parameter states a keyframe list this model does "
                            "not own; its value was not written",
              });
              continue;
            }
            const xml_node* current = p_obj->find_child("CurrentValue");
            if (current == nullptr) {
              ctx.report->record_dropped(import_finding{
                  .kind = "prproj_param_value_not_written",
                  .location = p_location,
                  .detail = "parameter states no CurrentValue and this writer "
                            "does not insert elements",
              });
              continue;
            }
            if (text_states_number(current->text, wanted->value)) {
              continue;
            }
            const std::string formatted = format_real(wanted->value);
            if (formatted.empty()) {
              ctx.report->record_dropped(import_finding{
                  .kind = "prproj_param_value_not_written",
                  .location = p_location,
                  .detail = "value could not be formatted as a number",
              });
              continue;
            }
            ctx.set_text({.node = current,
                          .value = formatted,
                          .location = p_location + "/CurrentValue"});
          }
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Fresh .prproj writer.
//
// Writes the object graph Premiere Pro writes itself, reduced to what Premiere needs to open the project. Checked
// against Premiere Pro 2025 (25.x) on Windows: it rebuilds on open the project and view settings, the codec and the
// clip logging info, so those are not written; it shows a clip at 0 fps without the media's streams, refuses a
// project without the audio mixer objects (track fader, meter and panner, the master track and its inlet), and
// shows a placeholder panner without each audio clip's channel map, so those are written; and it reads sequence
// markers from their Marker objects. Every ObjectUID and ClipID is a GUID derived from the project's name and the
// object's position, so the same project always gives the same bytes.
namespace fresh {

constexpr std::string_view kVideoMediaType = "228cda18-3625-4d2d-951e-348879e4ed93";
constexpr std::string_view kAudioMediaType = "80b8e3d5-6dca-4195-aefb-cb5f407ab009";
constexpr std::string_view kDataMediaType = "d8143ffe-eec4-4d2a-a909-d5f7bf094dc5";
constexpr std::int64_t kAudioTicksPerSample = kTicksPerSecond / 48000;  // 5292000: Premiere's 48 kHz audio time base

struct channels {
  std::string_view layout;
  int type;   // Premiere ChannelType: 0 mono, 1 stereo
  int count;  // channels in the layout
};
constexpr channels kMono{R"([{"channellabel":0}])", 0, 1};
constexpr channels kStereo{R"([{"channellabel":100},{"channellabel":101}])", 1, 2};

[[nodiscard]] channels channels_of(const media_ref& m) noexcept {
  return m.audio_channels == 1 ? kMono : kStereo;
}

// An audio clip of a file names, channel by channel, the audio source each channel plays (Premiere's
// SecondaryContents: one SecondaryContent per channel, ChannelIndex 0, 1, ...). Without them Premiere 2025 opens the
// project but cannot tell how the clip's channels map, and its Panner shows a placeholder ("Dummy 100") instead of
// Balance. Measured against a project Premiere saved: every AudioClip whose source is a file carries them.
struct secondary_contents {
  std::vector<std::string> ids;
  std::string source;

  // The block inside the AudioClip, between its Clip and its AudioChannelLayout.
  void write_block(std::ostream& out) const {
    out << "\t\t<SecondaryContents Version=\"1\">\n";
    for (std::size_t i = 0; i < ids.size(); ++i) {
      out << "\t\t\t<SecondaryContentItem Index=\"" << i << "\" ObjectRef=\"" << ids[i] << "\"/>\n";
    }
    out << "\t\t</SecondaryContents>\n";
  }

  // The SecondaryContent objects themselves.
  void write_objects(std::ostream& out) const {
    for (std::size_t i = 0; i < ids.size(); ++i) {
      out << "\t<SecondaryContent ObjectID=\"" << ids[i]
          << "\" ClassID=\"f9d004b5-cb04-4e2f-af6f-64fadc2c4be9\" Version=\"1\">\n"
          << "\t\t<Content ObjectRef=\"" << source << "\"/>\n\t\t<ChannelIndex>" << i
          << "</ChannelIndex>\n\t</SecondaryContent>\n";
    }
  }
};

// Premiere writes Windows paths with backslashes; a path that starts with a drive letter is turned into that form.
[[nodiscard]] std::string premiere_path(const std::string& p) {
  std::string out = p;
  if (out.size() >= 2 && out[1] == ':') {
    std::replace(out.begin(), out.end(), '/', '\\');
  }
  return out;
}

class graph {
 public:
  explicit graph(std::string_view seed) : seed_(hash(seed, 1469598103934665603ULL)) {}

  [[nodiscard]] std::string id() { return std::to_string(next_id_++); }

  // A GUID in the 8-4-4-4-12 form Premiere uses, the same for the same project and call order.
  [[nodiscard]] std::string uid() {
    const std::uint64_t a = mix(seed_ + 0x9E3779B97F4A7C15ULL * ++next_uid_);
    const std::uint64_t b = mix(a ^ 0xD1B54A32D192ED03ULL);
    char buf[40];
    std::snprintf(buf, sizeof buf, "%08x-%04x-4%03x-%04x-%012llx", static_cast<unsigned>(a >> 32),
                  static_cast<unsigned>((a >> 16) & 0xFFFF), static_cast<unsigned>(a & 0x0FFF),
                  static_cast<unsigned>(0x8000 | ((b >> 48) & 0x3FFF)),
                  static_cast<unsigned long long>(b & 0xFFFFFFFFFFFFULL));
    return buf;
  }

  [[nodiscard]] std::size_t next_id() const noexcept { return next_id_; }

 private:
  static std::uint64_t hash(std::string_view s, std::uint64_t h) noexcept {
    for (const unsigned char c : s) {
      h = (h ^ c) * 1099511628211ULL;
    }
    return h;
  }
  static std::uint64_t mix(std::uint64_t z) noexcept {  // splitmix64 finaliser
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
  }

  std::uint64_t seed_;
  std::size_t next_id_ = 2;  // 1 is the Project
  std::uint64_t next_uid_ = 0;
};

// One media file as the project bin holds it.
struct media_objects {
  std::string media_uid;
  std::string master_uid;
  std::string item_uid;
  std::string video_source_id;  // empty: the file has no video
  std::string audio_source_id;  // empty: the file has no audio
  channels audio = kStereo;
  const media_ref* ref = nullptr;
};

void audio_component_chain(std::ostream& out, const std::string& id, channels ch, bool default_volume,
                           const std::vector<std::string>& components) {
  out << "\t<AudioComponentChain ObjectID=\"" << id
      << "\" ClassID=\"3cb131d1-d3c0-47ae-a19a-bdf75ea11674\" Version=\"3\">\n";
  if (default_volume) {
    out << "\t\t<DefaultVol>true</DefaultVol>\n\t\t<DefaultVolumeComponentID>1</DefaultVolumeComponentID>\n";
    if (ch.type == 1) out << "\t\t<DefaultChannelVolumeComponentID>2</DefaultChannelVolumeComponentID>\n";
  }
  out << "\t\t<ComponentChain Version=\"3\">\n";
  if (!components.empty()) {
    out << "\t\t\t<Components Version=\"1\">\n";
    for (std::size_t i = 0; i < components.size(); ++i) {
      out << "\t\t\t\t<Component Index=\"" << i << "\" ObjectRef=\"" << components[i] << "\"/>\n";
    }
    out << "\t\t\t</Components>\n";
  }
  out << "\t\t</ComponentChain>\n"
      << "\t\t<AudioChannelLayout>" << ch.layout << "</AudioChannelLayout>\n"
      << "\t\t<ChannelType>" << ch.type << "</ChannelType>\n"
      << "\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n"
      << "\t\t<AutomationMode>1</AutomationMode>\n"
      << "\t</AudioComponentChain>\n";
}

// The fader (volume, mute) and meter every audio track and the master track carry.
std::vector<std::string> fader_and_meter(std::ostream& out, graph& g) {
  const std::string fader = g.id(), meter = g.id(), volume = g.id(), mute = g.id();
  out << "\t<AudioFader ObjectID=\"" << fader << "\" ClassID=\"1a38c583-ed5c-11d5-abc4-c1cbf61ec590\" Version=\"3\">\n"
      << "\t\t<AudioComponent Version=\"3\">\n\t\t\t<Component Version=\"6\">\n\t\t\t\t<Params Version=\"1\">\n"
      << "\t\t\t\t\t<Param Index=\"0\" ObjectRef=\"" << volume << "\"/>\n"
      << "\t\t\t\t\t<Param Index=\"1\" ObjectRef=\"" << mute << "\"/>\n"
      << "\t\t\t\t</Params>\n\t\t\t\t<Bypass>false</Bypass>\n\t\t\t\t<Intrinsic>false</Intrinsic>\n"
      << "\t\t\t\t<ArchivedType>0</ArchivedType>\n\t\t\t\t<ID>1</ID>\n\t\t\t</Component>\n"
      << "\t\t\t<AudioChannelLayout>" << kStereo.layout << "</AudioChannelLayout>\n"
      << "\t\t\t<ChannelType>1</ChannelType>\n\t\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n"
      << "\t\t\t<AudioComponentType>1</AudioComponentType>\n\t\t</AudioComponent>\n\t</AudioFader>\n";
  out << "\t<AudioMeter ObjectID=\"" << meter << "\" ClassID=\"72ea4700-f615-11d5-abc4-c186585e63e0\" Version=\"2\">\n"
      << "\t\t<AudioComponent Version=\"3\">\n\t\t\t<Component Version=\"6\">\n"
      << "\t\t\t\t<Bypass>false</Bypass>\n\t\t\t\t<Intrinsic>false</Intrinsic>\n"
      << "\t\t\t\t<ArchivedType>0</ArchivedType>\n\t\t\t\t<ID>2</ID>\n\t\t\t</Component>\n"
      << "\t\t\t<AudioChannelLayout>" << kStereo.layout << "</AudioChannelLayout>\n"
      << "\t\t\t<ChannelType>1</ChannelType>\n\t\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n"
      << "\t\t\t<AudioComponentType>2</AudioComponentType>\n\t\t</AudioComponent>\n\t</AudioMeter>\n";
  out << "\t<AudioComponentParam ObjectID=\"" << volume
      << "\" ClassID=\"a714635e-a628-4b27-9d59-77eba47dbc1a\" Version=\"9\">\n"
      << "\t\t<UnitsString>dB</UnitsString>\n\t\t<ParameterControlType>2</ParameterControlType>\n"
      << "\t\t<UpperBound>5.6234130859375</UpperBound>\n\t\t<Timestamp>0</Timestamp>\n\t\t<Name>Volume</Name>\n"
      << "\t</AudioComponentParam>\n";
  out << "\t<AudioComponentParam ObjectID=\"" << mute
      << "\" ClassID=\"32657501-3aa4-445f-a49b-d09ecb9fa1ae\" Version=\"9\">\n"
      << "\t\t<ParameterControlType>4</ParameterControlType>\n\t\t<Timestamp>0</Timestamp>\n\t\t<Name>Mute</Name>\n"
      << "\t</AudioComponentParam>\n";
  return {fader, meter};
}

void pan_component(std::ostream& out, bool stereo_to_stereo, const std::string& id, const std::string& balance_id) {
  const char* tag = stereo_to_stereo ? "StereoToStereoPanProcessor" : "DefaultPanProcessor";
  const char* cls = stereo_to_stereo ? "7bf86a01-efbe-11d5-abc4-c1ce2b1e9090" : "33a94282-ee2c-11d5-abc4-c1cd7f9e3c10";
  out << "\t<" << tag << " ObjectID=\"" << id << "\" ClassID=\"" << cls << "\" Version=\""
      << (stereo_to_stereo ? 1 : 2) << "\">\n"
      << "\t\t<PanProcessor Version=\"3\">\n\t\t\t<AudioComponent Version=\"3\">\n\t\t\t\t<Component Version=\"6\">\n";
  if (stereo_to_stereo) {
    out << "\t\t\t\t\t<Params Version=\"1\">\n\t\t\t\t\t\t<Param Index=\"0\" ObjectRef=\"" << balance_id
        << "\"/>\n\t\t\t\t\t</Params>\n";
  }
  out << "\t\t\t\t\t<Bypass>false</Bypass>\n\t\t\t\t\t<Intrinsic>false</Intrinsic>\n"
      << "\t\t\t\t\t<ArchivedType>0</ArchivedType>\n\t\t\t\t\t<ID>4294967280</ID>\n\t\t\t\t</Component>\n"
      << "\t\t\t\t<AudioChannelLayout>" << kStereo.layout << "</AudioChannelLayout>\n"
      << "\t\t\t\t<ChannelType>1</ChannelType>\n\t\t\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n"
      << "\t\t\t\t<AudioComponentType>0</AudioComponentType>\n\t\t\t</AudioComponent>\n\t\t</PanProcessor>\n";
  if (!stereo_to_stereo) {
    out << "\t\t<DefaultPannerInputChannelType>1</DefaultPannerInputChannelType>\n"
        << "\t\t<DefaultPannerOutputChannelType>1</DefaultPannerOutputChannelType>\n";
  }
  out << "\t</" << tag << ">\n";
  if (stereo_to_stereo) {
    out << "\t<AudioComponentParam ObjectID=\"" << balance_id
        << "\" ClassID=\"a714635e-a628-4b27-9d59-77eba47dbc1a\" Version=\"9\">\n"
        << "\t\t<StartKeyframe>-91445760000000000,0.5,0,0,0,0,0,0</StartKeyframe>\n"
        << "\t\t<CurrentValue>0.5</CurrentValue>\n\t\t<ParameterControlType>2</ParameterControlType>\n"
        << "\t\t<Timestamp>0</Timestamp>\n\t\t<Name>Balance</Name>\n\t</AudioComponentParam>\n";
  }
}

// The AudioTrack part shared by clip tracks and the master track.
void audio_track_part(std::ostream& out, graph& g, const std::string& chain_id, const std::string& panner_id,
                      int sub_type, int assign) {
  out << "\t\t<AudioTrack Version=\"11\">\n\t\t\t<ComponentOwner Version=\"1\">\n"
      << "\t\t\t\t<Components ObjectRef=\"" << chain_id << "\"/>\n\t\t\t</ComponentOwner>\n"
      << "\t\t\t<Panner ObjectRef=\"" << panner_id << "\"/>\n\t\t\t<ChannelType>1</ChannelType>\n"
      << "\t\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n\t\t\t<AutomationMode>1</AutomationMode>\n"
      << "\t\t\t<SubType>" << sub_type << "</SubType>\n\t\t\t<Assign>" << assign << "</Assign>\n"
      << "\t\t\t<NextPannerID>4294967279</NextPannerID>\n\t\t\t<Solo>0</Solo>\n\t\t\t<MutedBySolo>0</MutedBySolo>\n"
      << "\t\t\t<ID>" << g.uid() << "</ID>\n\t\t</AudioTrack>\n";
}

void track_part(std::ostream& out, std::string_view media_type, std::size_t index, std::size_t track_id,
                const char* indent) {
  out << indent << "<Track Version=\"3\">\n"
      << indent << "\t<IsLocked>false</IsLocked>\n"
      << indent << "\t<MediaType>" << media_type << "</MediaType>\n"
      << indent << "\t<Index>" << index << "</Index>\n"
      << indent << "\t<IsMuted>false</IsMuted>\n"
      << indent << "\t<IsSyncLocked>true</IsSyncLocked>\n"
      << indent << "\t<ID>" << track_id << "</ID>\n"
      << indent << "</Track>\n";
}

// Clip effects in the form read_prproj() understands. Premiere does not read these components back as its own
// effects (they carry no ClassID or match name); they are kept so a project written and read here keeps them.
// Video transitions as Premiere 2025 writes them, measured on a project it saved with Cross Dissolve at the head of
// a clip, on a cut and at the tail of a clip: a VideoTransitionTrackItem (its start and end on the sequence, the
// cut's offset as Alignment, and whether a clip leaves and one arrives at the cut) holding a VideoFilterComponent
// with Premiere's match name and its one "Input" parameter. Only transitions seen written by Premiere are here.
struct premiere_transition {
  std::string_view display;
  std::string_view match;
};
constexpr std::array kPremiereTransitions{
    premiere_transition{"Cross Dissolve", "AE.ADBE Cross Dissolve New"},
};

[[nodiscard]] const premiere_transition* premiere_transition_for(std::string_view name) {
  auto same = [](std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) {
             return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
  };
  for (const premiere_transition& t : kPremiereTransitions) {
    if (same(name, t.display) || same(name, t.match)) {
      return &t;
    }
  }
  return nullptr;
}

// A track's transitions that have a Premiere form, with the ids their objects will get. Planned before the clips
// are written, because Premiere finds a transition through the clips too: each clip names the transition at its
// head and at its tail (ClipTrackItem/HeadTransition, TailTransition); without that it ignores the transition.
struct planned_transition {
  const transition_ref* tr = nullptr;
  const premiere_transition* pt = nullptr;
  std::int64_t offset = 0;  // the cut, from the transition's start
  std::int64_t cut = 0;     // the cut, on the sequence
  std::string item, filter, input;
};

std::vector<planned_transition> plan_transitions(graph& g, const track& trk, const std::string& where,
                                                 import_report& report) {
  std::vector<planned_transition> out;
  for (const transition_ref& tr : trk.transitions) {
    const premiere_transition* pt = premiere_transition_for(tr.name);
    if (trk.kind != track_kind::video || pt == nullptr || tr.duration_ticks <= 0) {
      report.dropped.push_back({"prproj_transition_not_written", where,
                                "'" + tr.name + "'" +
                                    (trk.kind != track_kind::video ? " on an audio track" : " has no Premiere form here")});
      continue;
    }
    planned_transition p;
    p.tr = &tr;
    p.pt = pt;
    p.offset = std::clamp<std::int64_t>(tr.cut_offset_ticks, 0, tr.duration_ticks);
    p.cut = tr.start_ticks + p.offset;
    p.item = g.id();
    p.filter = g.id();
    p.input = g.id();
    out.push_back(std::move(p));
  }
  return out;
}

// The transition whose cut is at `ticks` (a clip's start for its head, its end for its tail), or null.
[[nodiscard]] const planned_transition* transition_at(const std::vector<planned_transition>& planned,
                                                      std::int64_t ticks) {
  const auto it = std::ranges::find(planned, ticks, &planned_transition::cut);
  return it != planned.end() ? &*it : nullptr;
}

// Writes the planned transitions' objects.
void write_transitions(std::ostream& out, const std::vector<planned_transition>& planned, const track& trk) {
  for (const planned_transition& p : planned) {
    const transition_ref& tr = *p.tr;
    const premiere_transition* pt = p.pt;
    const std::int64_t offset = p.offset;
    const std::int64_t cut = p.cut;
    const std::string& item = p.item;
    const std::string& filter = p.filter;
    const std::string& input = p.input;
    const bool outgoing = std::ranges::any_of(trk.clips, [&](const clip_item& c) { return c.end_ticks == cut; });
    const bool incoming = std::ranges::any_of(trk.clips, [&](const clip_item& c) { return c.start_ticks == cut; });
    out << "\t<VideoTransitionTrackItem ObjectID=\"" << item
        << "\" ClassID=\"3eeaed31-f78e-4144-b8e8-077656517181\" Version=\"5\">\n"
        << "\t\t<TransitionTrackItem Version=\"3\">\n\t\t\t<TrackItem Version=\"3\">\n"
        << "\t\t\t\t<Start>" << tr.start_ticks << "</Start>\n\t\t\t\t<End>" << tr.start_ticks + tr.duration_ticks
        << "</End>\n\t\t\t</TrackItem>\n"
        << "\t\t\t<DisplayName>" << pt->display << "</DisplayName>\n\t\t\t<MatchName>" << pt->match << "</MatchName>\n"
        << "\t\t\t<Alignment>" << offset << "</Alignment>\n"
        << "\t\t\t<HasOutgoingClip>" << (outgoing ? "true" : "false") << "</HasOutgoingClip>\n"
        << "\t\t\t<HasIncomingClip>" << (incoming ? "true" : "false") << "</HasIncomingClip>\n"
        << "\t\t</TransitionTrackItem>\n\t\t<VideoFilterComponent ObjectRef=\"" << filter << "\"/>\n"
        << "\t\t<StartPosition>0.5,0.5</StartPosition>\n\t\t<EndPosition>0.5,0.5</EndPosition>\n"
        << "\t\t<CenterPosition>0.5,0.5</CenterPosition>\n\t\t<StartPercent>0</StartPercent>\n"
        << "\t\t<EndPercent>1</EndPercent>\n\t\t<BorderWidth>0</BorderWidth>\n\t\t<BorderColor>0,0,0</BorderColor>\n"
        << "\t\t<SwitchSources>false</SwitchSources>\n\t\t<Reverse>false</Reverse>\n\t\t<Direction>0</Direction>\n"
        << "\t\t<AntiAliasQuality>1</AntiAliasQuality>\n\t</VideoTransitionTrackItem>\n"
        << "\t<VideoFilterComponent ObjectID=\"" << filter
        << "\" ClassID=\"d10da199-beea-4dd1-b941-ed3a78766d50\" Version=\"9\">\n\t\t<Component Version=\"6\">\n"
        << "\t\t\t<Params Version=\"1\">\n\t\t\t\t<Param Index=\"0\" ObjectRef=\"" << input << "\"/>\n\t\t\t</Params>\n"
        << "\t\t\t<Bypass>false</Bypass>\n\t\t\t<DisplayName>" << pt->display << "</DisplayName>\n"
        << "\t\t\t<Intrinsic>false</Intrinsic>\n\t\t\t<ArchivedType>0</ArchivedType>\n\t\t\t<ID>0</ID>\n"
        << "\t\t</Component>\n\t\t<MatchName>" << pt->match << "</MatchName>\n\t\t<VideoFilterType>2</VideoFilterType>\n"
        << "\t</VideoFilterComponent>\n"
        << "\t<VideoComponentParam ObjectID=\"" << input
        << "\" ClassID=\"2f2eb0a3-318c-4a93-99fc-f1d319edc864\" Version=\"9\">\n"
        << "\t\t<ParameterID>1</ParameterID>\n\t\t<IsTimeVarying>false</IsTimeVarying>\n"
        << "\t\t<ParameterControlType>13</ParameterControlType>\n\t\t<Name>Input</Name>\n"
        << "\t\t<StartKeyframe>-91445760000000000,4294967293,0,0,0,0,0,0</StartKeyframe>\n"
        << "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>4294967295</UpperBound>\n\t</VideoComponentParam>\n";
  }
}

// Video effects as Premiere 2025 writes them, measured on a project it saved with Gaussian Blur (Blurriness 0 on
// one clip, 12 on another): a VideoFilterComponent with Premiere's ClassID, display and match name, and one
// VideoComponentParam per parameter, each with its type's ClassID, control type, bounds and a StartKeyframe that
// holds the value; CurrentValue is written only when the value is not the default. Only effects seen written by
// Premiere are here.
struct premiere_param {
  std::string_view id;         // ParameterID
  std::string_view name;       // Name (Premiere writes " " for a checkbox with its label on the box)
  std::string_view class_id;   // by parameter type
  int control_type;            // ParameterControlType
  std::string_view bounds;     // the elements written between StartKeyframe and the end, as Premiere writes them
  std::string_view extra;      // elements written before ParameterID
  double default_value;
  bool boolean;
};
struct premiere_effect {
  std::string_view display;
  std::string_view match;
  std::array<premiere_param, 3> params;
};
constexpr std::array kPremiereEffects{
    premiere_effect{"Gaussian Blur",
                    "AE.ADBE Gaussian Blur 2",
                    {premiere_param{"1", "Blurriness", "a4ff2d6e-7ac2-44f8-9d52-17d9ca50e542", 8,
                                    "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>30000</UpperBound>\n",
                                    "\t\t<UpperUIBound>50</UpperUIBound>\n", 0.0, false},
                     premiere_param{"2", "Blur Dimensions", "6e02e8bb-2569-46b2-8ab1-4ab11c43e9c8", 7,
                                    "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>2</UpperBound>\n", "", 0.0, false},
                     premiere_param{"3", " ", "cc12343e-f113-4d3b-ae05-b287db77d461", 4,
                                    "\t\t<LowerBound>false</LowerBound>\n\t\t<UpperBound>true</UpperBound>\n", "", 1.0,
                                    true}}},
};

[[nodiscard]] const premiere_effect* premiere_effect_for(std::string_view name) {
  auto same = [](std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) {
             return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
  };
  for (const premiere_effect& e : kPremiereEffects) {
    if (same(name, e.display) || same(name, e.match)) {
      return &e;
    }
  }
  return nullptr;
}

// A number the way Premiere writes it in a StartKeyframe: "12." for a whole number, otherwise the shortest form.
[[nodiscard]] std::string premiere_keyframe_number(double v) {
  if (std::isfinite(v) && v == std::trunc(v) && std::abs(v) < 1e15) {
    return std::to_string(static_cast<std::int64_t>(v)) + ".";
  }
  char buf[32];
  const auto r = std::to_chars(buf, buf + sizeof buf, v);
  return std::string(buf, r.ptr);
}
[[nodiscard]] std::string premiere_plain_number(double v) {
  char buf[32];
  const auto r = std::to_chars(buf, buf + sizeof buf, v);
  return std::string(buf, r.ptr);
}

// One effect in Premiere's form; returns the component's id. `component_id` is the chain's running ID (Premiere
// numbers a clip's own effects after its intrinsic Opacity 1 and Motion 2).
std::string premiere_effect_component(std::ostream& out, graph& g, const effect_ref& eff, const premiere_effect& pe,
                                      int component_id) {
  const std::string comp = g.id();
  std::array<std::string, 3> pids;
  for (std::string& pid : pids) pid = g.id();
  for (std::size_t i = 0; i < pe.params.size(); ++i) {
    const premiere_param& pp = pe.params[i];
    double value = pp.default_value;
    for (const effect_param_ref& ep : eff.numeric_params) {
      if ((!ep.parameter_id.empty() && ep.parameter_id == pp.id) ||
          (ep.parameter_id.empty() && !pp.boolean &&
           std::ranges::equal(ep.name, pp.name, [](char x, char y) {
             return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           }))) {
        value = ep.value;
      }
    }
    const std::string keyed = pp.boolean ? (value != 0.0 ? "true" : "false")
                              : pp.control_type == 8 ? premiere_keyframe_number(value)
                                                     : std::to_string(static_cast<std::int64_t>(std::llround(value)));
    out << "\t<VideoComponentParam ObjectID=\"" << pids[i] << "\" ClassID=\"" << pp.class_id << "\" Version=\"9\">\n"
        << pp.extra << "\t\t<ParameterID>" << pp.id << "</ParameterID>\n\t\t<IsTimeVarying>false</IsTimeVarying>\n";
    if (pp.control_type == 7) out << "\t\t<DiscontinuousInterpolate>true</DiscontinuousInterpolate>\n";
    out << "\t\t<ParameterControlType>" << pp.control_type << "</ParameterControlType>\n"
        << "\t\t<Name>" << escape_xml_text(pp.name) << "</Name>\n"
        << "\t\t<StartKeyframe>-91445760000000000," << keyed << ",0,0,0,0,0,0</StartKeyframe>\n";
    if (value != pp.default_value && !pp.boolean) {
      out << "\t\t<CurrentValue>" << premiere_plain_number(value) << "</CurrentValue>\n";
    }
    out << pp.bounds << "\t</VideoComponentParam>\n";
  }
  out << "\t<VideoFilterComponent ObjectID=\"" << comp
      << "\" ClassID=\"d10da199-beea-4dd1-b941-ed3a78766d50\" Version=\"9\">\n\t\t<Component Version=\"6\">\n"
      << "\t\t\t<Params Version=\"1\">\n";
  for (std::size_t i = 0; i < pids.size(); ++i) {
    out << "\t\t\t\t<Param Index=\"" << i << "\" ObjectRef=\"" << pids[i] << "\"/>\n";
  }
  out << "\t\t\t</Params>\n\t\t\t<Bypass>" << (eff.enabled ? "false" : "true") << "</Bypass>\n"
      << "\t\t\t<DisplayName>" << pe.display << "</DisplayName>\n\t\t\t<Intrinsic>false</Intrinsic>\n"
      << "\t\t\t<ArchivedType>0</ArchivedType>\n\t\t\t<ID>" << component_id << "</ID>\n\t\t</Component>\n"
      << "\t\t<MatchName>" << pe.match << "</MatchName>\n\t\t<VideoFilterType>2</VideoFilterType>\n"
      << "\t</VideoFilterComponent>\n";
  return comp;
}

// Premiere's two intrinsic video components, in the shape Premiere 2025 writes them. Measured on a project it saved
// with one clip scaled to 67% and moved off centre, and another at 50% opacity:
//
//   Motion (component id 1, eleven parameters). Position (1) and Anchor Point (6) are PointComponentParams whose
//   keyframe holds "<x>:<y>" as fractions with 0.5 at the centre, followed by six zeroes and "5,4,0,0,0,0".
//   Scale (2) and Scale Width (3) are percentages, and the one with UI bounds carries a CurrentValue as well.
//   Parameter 4 is the "Uniform Scale" checkbox, which Premiere stores with the name " ". Rotation (5) is degrees.
//   Anti-flicker Filter (7) and Crop Left/Top/Right/Bottom (8-11) are zero: this writer has no crop.
//
//   Opacity (component id 2, three parameters). Opacity (1) as a percentage, then the two blend-mode parameters.
//
// Premiere leaves out the <DefaultMotion>/<DefaultOpacity> marker of a component it actually writes, and keeps it
// for the one at its default: a clip with a real Motion carries <DefaultOpacity>true</DefaultOpacity> and no
// <DefaultMotion> element at all, and the other way round for a clip with a real Opacity. The marker names the
// component id it stands for (1 = Motion, 2 = Opacity), which is the pair this writer had swapped.
constexpr const char* kPremiereKeyframeStart = "-91445760000000000";

[[nodiscard]] std::string premiere_point_keyframe(double fx, double fy) {
  // The value part only: the writer puts the keyframe's time in front of it, as it does for every other parameter.
  return premiere_plain_number(fx) + ":" + premiere_plain_number(fy) + ",0,0,0,0,0,0,5,4,0,0,0,0";
}

// Position and Anchor Point are fractions of the frame with 0.5 at the centre; `pixels` is measured from the centre
// of the frame (position) or of the source (anchor), in pixels of that frame. Rounded to a ten-millionth: the value
// comes from a float, and Premiere shows what is written.
[[nodiscard]] double premiere_fraction(double pixels, double size) {
  const double v = 0.5 + (size > 0 ? pixels / size : 0.0);
  return std::round(v * 1e7) / 1e7;
}

// A percentage for Premiere's own fields (Scale, Opacity, Rotation): four decimals, so a float's noise does not reach
// the value Premiere displays.
[[nodiscard]] double premiere_percent(double v) { return std::round(v * 1e4) / 1e4; }

struct premiere_intrinsic_param {
  const char* tag = "VideoComponentParam";  // PointComponentParam for Position and Anchor Point
  const char* class_id = "fe47129e-6c94-4fc0-95d5-c056a517aaf3";
  int version = 9;
  int parameter_id = 0;
  int control_type = 2;
  const char* name = "";
  std::string keyed;    // the value inside StartKeyframe, after the time
  std::string extra;    // elements before ParameterID (UpperUIBound)
  std::string bounds;   // elements after CurrentValue
  std::string current;  // CurrentValue; empty when Premiere writes none for this parameter
  bool discontinuous = false;
};

[[nodiscard]] std::string premiere_intrinsic_param_out(std::ostream& out, graph& g, const premiere_intrinsic_param& pp) {
  const std::string id = g.id();
  out << "\t<" << pp.tag << " ObjectID=\"" << id << "\" ClassID=\"" << pp.class_id << "\" Version=\""
      << pp.version << "\">\n"
      << pp.extra << "\t\t<ParameterID>" << pp.parameter_id << "</ParameterID>\n"
      << "\t\t<IsTimeVarying>false</IsTimeVarying>\n";
  if (pp.discontinuous) out << "\t\t<DiscontinuousInterpolate>true</DiscontinuousInterpolate>\n";
  out << "\t\t<ParameterControlType>" << pp.control_type << "</ParameterControlType>\n"
      << "\t\t<Name>" << escape_xml_text(pp.name) << "</Name>\n"
      << "\t\t<StartKeyframe>" << kPremiereKeyframeStart << "," << pp.keyed << ",0,0,0,0,0,0</StartKeyframe>\n";
  if (!pp.current.empty()) out << "\t\t<CurrentValue>" << pp.current << "</CurrentValue>\n";
  out << pp.bounds << "\t</" << pp.tag << ">\n";
  return id;
}

// The ids of the two intrinsic components written for one clip; empty when that component is at its default.
struct premiere_intrinsic {
  std::string motion;
  std::string opacity;
};

[[nodiscard]] std::string premiere_intrinsic_component_out(std::ostream& out, graph& g,
                                                          const std::vector<premiere_intrinsic_param>& params,
                                                          int component_id, const char* display, const char* match) {
  std::vector<std::string> ids;
  ids.reserve(params.size());
  for (const premiere_intrinsic_param& pp : params) ids.push_back(premiere_intrinsic_param_out(out, g, pp));
  const std::string comp = g.id();
  out << "\t<VideoFilterComponent ObjectID=\"" << comp
      << "\" ClassID=\"d10da199-beea-4dd1-b941-ed3a78766d50\" Version=\"9\">\n\t\t<Component Version=\"6\">\n"
      << "\t\t\t<Params Version=\"1\">\n";
  for (std::size_t i = 0; i < ids.size(); ++i) {
    out << "\t\t\t\t<Param Index=\"" << i << "\" ObjectRef=\"" << ids[i] << "\"/>\n";
  }
  out << "\t\t\t</Params>\n\t\t\t<Bypass>false</Bypass>\n\t\t\t<DisplayName>" << display
      << "</DisplayName>\n\t\t\t<Intrinsic>true</Intrinsic>\n\t\t\t<ArchivedType>0</ArchivedType>\n"
      << "\t\t\t<ID>" << component_id << "</ID>\n\t\t</Component>\n\t\t<MatchName>" << match
      << "</MatchName>\n\t\t<VideoFilterType>2</VideoFilterType>\n\t</VideoFilterComponent>\n";
  return comp;
}

// The clip's Motion and Opacity, when they are not Premiere's defaults. `frame` is the sequence's frame size: Position
// and Anchor Point are stored as fractions of it (0.5 = the centre), which is what the one project Premiere saved for
// this measurement shows. A source whose own size differs from the frame would have its anchor measured against the
// source in Premiere's UI; nothing here can tell the two apart, so both are written against the frame, and the same
// rule reads them back.
premiere_intrinsic premiere_intrinsic_components(std::ostream& out, graph& g, const clip_item& clip,
                                                 const media_ref& media, std::uint32_t frame_w,
                                                 std::uint32_t frame_h) {
  premiere_intrinsic written;
  const motion_values& mv = clip.motion;
  const double fw = frame_w > 0 ? frame_w : 1920.0, fh = frame_h > 0 ? frame_h : 1080.0;
  const double sw = media.width > 0 ? media.width : fw, sh = media.height > 0 ? media.height : fh;
  // Premiere's Scale is a percentage of the source frame. The engine's is a multiplier of the fit-to-frame scale, so
  // a source larger than the sequence needs that fit folded in, or the clip would arrive at the wrong size.
  const double fit = std::min(fw / sw, fh / sh);
  const double scale_x = premiere_percent(mv.scale_x * fit * 100.0), scale_y = premiere_percent(mv.scale_y * fit * 100.0);
  const bool uniform = std::abs(mv.scale_x - mv.scale_y) < 1e-9;

  if (mv.motion_is_default()) {
    // Premiere keeps <DefaultMotion> for this clip; nothing to write.
  } else {
    std::vector<premiere_intrinsic_param> ps;
    ps.reserve(11);
    premiere_intrinsic_param position;
    position.tag = "PointComponentParam";
    position.class_id = "ca81d347-309b-44d2-acc7-1c572efb973c";
    position.version = 3;
    position.parameter_id = 1;
    position.control_type = 6;
    position.name = "Position";
    position.keyed = premiere_point_keyframe(premiere_fraction(mv.pos_x, fw), premiere_fraction(mv.pos_y, fh));
    ps.push_back(std::move(position));

    premiere_intrinsic_param scale;
    scale.parameter_id = 2;
    scale.name = "Scale";
    scale.extra = "\t\t<UpperUIBound>200</UpperUIBound>\n";
    scale.keyed = premiere_keyframe_number(scale_x);
    if (std::abs(scale_x - 100.0) > 1e-9) scale.current = premiere_plain_number(scale_x);
    scale.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>10000</UpperBound>\n";
    ps.push_back(std::move(scale));

    premiere_intrinsic_param scale_w;
    scale_w.parameter_id = 3;
    scale_w.name = "Scale Width";
    scale_w.extra = "\t\t<UpperUIBound>200</UpperUIBound>\n";
    const double width_pct = uniform ? 100.0 : scale_y;
    scale_w.keyed = premiere_keyframe_number(width_pct);
    if (std::abs(width_pct - 100.0) > 1e-9) scale_w.current = premiere_plain_number(width_pct);
    scale_w.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>10000</UpperBound>\n";
    ps.push_back(std::move(scale_w));

    premiere_intrinsic_param uniform_scale;
    uniform_scale.class_id = "cc12343e-f113-4d3b-ae05-b287db77d461";
    uniform_scale.parameter_id = 4;
    uniform_scale.control_type = 4;
    uniform_scale.name = " ";  // Premiere stores the checkbox's label on the box, so the name is a space
    uniform_scale.keyed = uniform ? "true" : "false";
    uniform_scale.bounds = "\t\t<LowerBound>false</LowerBound>\n\t\t<UpperBound>true</UpperBound>\n";
    ps.push_back(std::move(uniform_scale));

    premiere_intrinsic_param rotation;
    rotation.parameter_id = 5;
    rotation.control_type = 3;
    rotation.name = "Rotation";
    rotation.keyed = premiere_keyframe_number(premiere_percent(mv.rotation));
    rotation.bounds = "\t\t<LowerBound>-32768</LowerBound>\n\t\t<UpperBound>32767</UpperBound>\n";
    ps.push_back(std::move(rotation));

    premiere_intrinsic_param anchor;
    anchor.tag = "PointComponentParam";
    anchor.class_id = "ca81d347-309b-44d2-acc7-1c572efb973c";
    anchor.version = 3;
    anchor.parameter_id = 6;
    anchor.control_type = 6;
    anchor.name = "Anchor Point";
    anchor.keyed = premiere_point_keyframe(premiere_fraction(mv.anchor_x, fw), premiere_fraction(mv.anchor_y, fh));
    ps.push_back(std::move(anchor));

    premiere_intrinsic_param anti_flicker;
    anti_flicker.class_id = "a4ff2d6e-7ac2-44f8-9d52-17d9ca50e542";
    anti_flicker.parameter_id = 7;
    anti_flicker.control_type = 8;
    anti_flicker.name = "Anti-flicker Filter";
    anti_flicker.keyed = premiere_keyframe_number(0.0);
    anti_flicker.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>1</UpperBound>\n";
    ps.push_back(std::move(anti_flicker));

    const char* crops[4] = {"Crop Left", "Crop Top", "Crop Right", "Crop Bottom"};
    for (int i = 0; i < 4; ++i) {
      premiere_intrinsic_param crop;
      crop.parameter_id = 8 + i;
      crop.name = crops[i];
      crop.keyed = premiere_keyframe_number(0.0);
      crop.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>100</UpperBound>\n";
      ps.push_back(std::move(crop));
    }
    written.motion = premiere_intrinsic_component_out(out, g, ps, 1, "Motion", "AE.ADBE Motion");
  }

  if (mv.opacity_is_default()) {
    // Premiere keeps <DefaultOpacity> for this clip.
  } else {
    std::vector<premiere_intrinsic_param> ps;
    ps.reserve(3);
    premiere_intrinsic_param opacity;
    opacity.parameter_id = 1;
    opacity.name = "Opacity";
    opacity.keyed = premiere_keyframe_number(premiere_percent(mv.opacity * 100.0));
    opacity.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>100</UpperBound>\n";
    ps.push_back(std::move(opacity));

    premiere_intrinsic_param blend;
    blend.class_id = "6e02e8bb-2569-46b2-8ab1-4ab11c43e9c8";
    blend.parameter_id = 2;
    blend.control_type = 10;
    blend.name = "Blend Mode";
    blend.keyed = std::to_string(mv.blend);
    blend.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>29</UpperBound>\n";
    blend.discontinuous = true;
    ps.push_back(std::move(blend));

    premiere_intrinsic_param blend_extra;
    blend_extra.class_id = "6e02e8bb-2569-46b2-8ab1-4ab11c43e9c8";
    blend_extra.parameter_id = 3;
    blend_extra.control_type = 7;
    blend_extra.name = "Blend Mode";
    blend_extra.keyed = "0";
    blend_extra.bounds = "\t\t<LowerBound>0</LowerBound>\n\t\t<UpperBound>34</UpperBound>\n";
    blend_extra.discontinuous = true;
    ps.push_back(std::move(blend_extra));
    written.opacity = premiere_intrinsic_component_out(out, g, ps, 2, "Opacity", "AE.ADBE Opacity");
  }
  return written;
}

// The clip's effects that have a Premiere form, in that form. Any other effect is left out and reported: written in
// any other form it makes Premiere 2025 refuse the whole project as damaged (seen with a Transform effect in the
// writer's earlier generic form).
std::vector<std::string> effect_components(std::ostream& out, graph& g, const clip_item& clip, bool is_audio,
                                           const std::string& where, import_report& report) {
  std::vector<std::string> ids;
  int component_id = 3;
  for (const effect_ref& eff : clip.effects) {
    if (const premiere_effect* pe = is_audio ? nullptr : premiere_effect_for(eff.name); pe != nullptr) {
      ids.push_back(premiere_effect_component(out, g, eff, *pe, component_id++));
      continue;
    }
    report.dropped.push_back({"prproj_effect_not_written", where,
                              "'" + eff.name + "' has no Premiere form here" + (is_audio ? " (audio effect)" : "")});
  }
  return ids;
}

}  // namespace fresh

namespace {
[[nodiscard]] std::string build_fresh_prproj_xml_seeded(const timeline_project& project, import_report& report,
                                                        const std::string& seed);
}  // namespace

// Premiere treats every ObjectUID as a GUID: two projects that share one but differ in content must never meet in
// it (seen in Premiere 2025: with an earlier export of the same sequence open, a later one with transitions was
// refused as damaged). So the ids are derived from the project's name AND its content: the graph is written once
// with the name as seed, and again with the name and a hash of that first text. The same project still gives the
// same bytes; a different one gives different GUIDs.
[[nodiscard]] std::string build_fresh_prproj_xml(const timeline_project& project, import_report& report) {
  const std::string name_seed =
      project.name + "|" + (project.sequences.empty() ? std::string{} : project.sequences.front().name);
  import_report scratch;
  const std::string first = build_fresh_prproj_xml_seeded(project, scratch, name_seed);
  std::uint64_t h = 1469598103934665603ULL;
  for (const unsigned char c : first) {
    h = (h ^ c) * 1099511628211ULL;
  }
  return build_fresh_prproj_xml_seeded(project, report, name_seed + "|" + std::to_string(h));
}

namespace {
[[nodiscard]] std::string build_fresh_prproj_xml_seeded(const timeline_project& project, import_report& report,
                                                        const std::string& seed) {
  using namespace fresh;
  graph g(seed);
  std::ostringstream objects;  // every object after the Project and the root bin
  std::vector<std::string> bin_items;

  // ---- media: one bin item, master clip and Media per file
  const sequence* first = project.sequences.empty() ? nullptr : &project.sequences.front();
  std::unordered_map<std::string, media_objects> media;
  for (const media_ref& m : project.media) {
    media_objects mo;
    mo.ref = &m;
    mo.media_uid = g.uid();
    mo.master_uid = g.uid();
    mo.item_uid = g.uid();
    mo.audio = channels_of(m);
    bin_items.push_back(mo.item_uid);
    const std::string duration = std::to_string(std::max<std::int64_t>(m.duration_ticks, 1));
    std::vector<std::string> chains, clips;
    if (m.has_video) {
      const std::string clip_id = g.id();
      mo.video_source_id = g.id();
      clips.push_back(clip_id);
      objects << "\t<VideoClip ObjectID=\"" << clip_id
              << "\" ClassID=\"9308dbef-2440-4acb-9ab2-953b9a4e82ec\" Version=\"11\">\n"
              << "\t\t<Clip Version=\"18\">\n\t\t\t<Source ObjectRef=\"" << mo.video_source_id << "\"/>\n"
              << "\t\t\t<ClipID>" << g.uid() << "</ClipID>\n\t\t</Clip>\n\t\t<PosterFrame>0</PosterFrame>\n"
              << "\t</VideoClip>\n"
              << "\t<VideoMediaSource ObjectID=\"" << mo.video_source_id
              << "\" ClassID=\"e64ddf74-8fac-4682-8aa8-0e0ca2248949\" Version=\"2\">\n"
              << "\t\t<MediaSource Version=\"4\">\n\t\t\t<Content Version=\"10\">\n\t\t\t</Content>\n"
              << "\t\t\t<Media ObjectURef=\"" << mo.media_uid << "\"/>\n\t\t</MediaSource>\n"
              << "\t\t<OriginalDuration>" << duration << "</OriginalDuration>\n\t</VideoMediaSource>\n";
    }
    if (m.has_audio) {
      const std::string chain_id = g.id(), clip_id = g.id();
      mo.audio_source_id = g.id();
      chains.push_back(chain_id);
      clips.push_back(clip_id);
      audio_component_chain(objects, chain_id, mo.audio, true, {});
      secondary_contents channels_of_clip{{}, mo.audio_source_id};
      for (int c = 0; c < mo.audio.count; ++c) channels_of_clip.ids.push_back(g.id());
      objects << "\t<AudioClip ObjectID=\"" << clip_id
              << "\" ClassID=\"b8830d03-de02-41ee-84ec-fe566dc70cd9\" Version=\"8\">\n"
              << "\t\t<Clip Version=\"18\">\n\t\t\t<Source ObjectRef=\"" << mo.audio_source_id << "\"/>\n"
              << "\t\t\t<ClipID>" << g.uid() << "</ClipID>\n\t\t</Clip>\n";
      channels_of_clip.write_block(objects);
      objects << "\t\t<AudioChannelLayout>" << mo.audio.layout << "</AudioChannelLayout>\n\t</AudioClip>\n";
      channels_of_clip.write_objects(objects);
      objects
              << "\t<AudioMediaSource ObjectID=\"" << mo.audio_source_id
              << "\" ClassID=\"f588da05-fc2a-4fbc-9383-74d653b379e3\" Version=\"2\">\n"
              << "\t\t<MediaSource Version=\"4\">\n\t\t\t<Content Version=\"10\">\n\t\t\t</Content>\n"
              << "\t\t\t<Media ObjectURef=\"" << mo.media_uid << "\"/>\n\t\t</MediaSource>\n"
              << "\t\t<OriginalDuration>" << duration << "</OriginalDuration>\n\t</AudioMediaSource>\n";
    }
    objects << "\t<ClipProjectItem ObjectUID=\"" << mo.item_uid
            << "\" ClassID=\"cb4e0ed7-aca1-4171-8525-e3658dec06dd\" Version=\"1\">\n"
            << "\t\t<ProjectItem Version=\"1\">\n\t\t\t<Node Version=\"1\">\n\t\t\t</Node>\n"
            << "\t\t\t<Name>" << escape_xml_text(m.name) << "</Name>\n\t\t</ProjectItem>\n"
            << "\t\t<MasterClip ObjectURef=\"" << mo.master_uid << "\"/>\n\t</ClipProjectItem>\n";
    objects << "\t<MasterClip ObjectUID=\"" << mo.master_uid
            << "\" ClassID=\"fb11c33a-b0a9-4465-aa94-b6d5db2628cf\" Version=\"12\">\n";
    if (!chains.empty()) {
      objects << "\t\t<AudioComponentChains Version=\"1\">\n";
      for (std::size_t i = 0; i < chains.size(); ++i) {
        objects << "\t\t\t<AudioComponentChain Index=\"" << i << "\" ObjectRef=\"" << chains[i] << "\"/>\n";
      }
      objects << "\t\t</AudioComponentChains>\n";
    }
    objects << "\t\t<Clips Version=\"1\">\n";
    for (std::size_t i = 0; i < clips.size(); ++i) {
      objects << "\t\t\t<Clip Index=\"" << i << "\" ObjectRef=\"" << clips[i] << "\"/>\n";
    }
    objects << "\t\t</Clips>\n\t\t<Name>" << escape_xml_text(m.name) << "</Name>\n"
            << "\t\t<MasterClipChangeVersion>1</MasterClipChangeVersion>\n\t</MasterClip>\n";
    // stream details (checked against Premiere 2025: without them the media never loads)
    std::string audio_stream, video_stream;
    if (m.has_audio) {
      audio_stream = g.id();
      const std::uint32_t rate = m.audio_sample_rate > 0 ? m.audio_sample_rate : 48000;
      objects << "\t<AudioStream ObjectID=\"" << audio_stream
              << "\" ClassID=\"0b5cf52f-2b85-4863-890b-8844b64ecfe9\" Version=\"7\">\n"
              << "\t\t<AudioChannelLayout>" << mo.audio.layout << "</AudioChannelLayout>\n"
              << "\t\t<FrameRate>" << kTicksPerSecond / rate << "</FrameRate>\n"
              << "\t\t<Duration>" << duration << "</Duration>\n\t\t<SampleType>7</SampleType>\n\t</AudioStream>\n";
    }
    if (m.has_video) {
      video_stream = g.id();
      const std::int64_t frame =
          m.video_frame_ticks > 0 ? m.video_frame_ticks
                                  : frame_duration_ticks_from_fps(first ? first->fps : rational_rate{24, 1});
      const std::uint32_t w = m.width > 0 ? m.width : (first ? first->frame_width : 1920U);
      const std::uint32_t h = m.height > 0 ? m.height : (first ? first->frame_height : 1080U);
      objects << "\t<VideoStream ObjectID=\"" << video_stream
              << "\" ClassID=\"a36e4719-3ec6-4a0c-ab11-8b4aab377aa5\" Version=\"20\">\n"
              << "\t\t<FrameRate>" << frame << "</FrameRate>\n\t\t<Duration>" << duration << "</Duration>\n"
              << "\t\t<FrameRect>0,0," << w << "," << h << "</FrameRect>\n\t</VideoStream>\n";
    }
    objects << "\t<Media ObjectUID=\"" << mo.media_uid
            << "\" ClassID=\"7a5c103e-f3ac-4391-b6b4-7cc3d2f9a7ff\" Version=\"29\">\n";
    if (!audio_stream.empty()) objects << "\t\t<AudioStream ObjectRef=\"" << audio_stream << "\"/>\n";
    if (!video_stream.empty()) objects << "\t\t<VideoStream ObjectRef=\"" << video_stream << "\"/>\n";
    objects
            << "\t\t<FilePath>" << escape_xml_text(premiere_path(m.path)) << "</FilePath>\n"
            << "\t\t<Title>" << escape_xml_text(m.name) << "</Title>\n"
            << "\t\t<FileKey>" << g.uid() << "</FileKey>\n"
            << "\t\t<ConformedAudioRate>" << kAudioTicksPerSample << "</ConformedAudioRate>\n"
            << "\t\t<ActualMediaFilePath>" << escape_xml_text(premiere_path(m.path)) << "</ActualMediaFilePath>\n"
            << "\t</Media>\n";
    media.emplace(m.id, std::move(mo));
  }

  // ---- sequences
  for (const sequence& seq : project.sequences) {
    const std::string seq_uid = g.uid(), seq_master = g.uid(), seq_item = g.uid();
    bin_items.push_back(seq_item);
    const std::string vtg = g.id(), atg = g.id(), dtg = g.id();
    const std::int64_t frame_ticks = frame_duration_ticks_from_fps(seq.fps);
    const std::string frame_rect =
        "0,0," + std::to_string(seq.frame_width) + "," + std::to_string(seq.frame_height);
    std::int64_t seq_end = seq.duration_ticks;

    std::vector<std::string> video_tracks, audio_tracks;
    std::map<std::uint32_t, std::vector<std::string>> link_items;  // link group -> track items
    for (const track& trk : seq.tracks) {
      const bool is_audio = trk.kind == track_kind::audio;
      const std::string track_uid = g.uid();
      (is_audio ? audio_tracks : video_tracks).push_back(track_uid);
      const std::size_t index = (is_audio ? audio_tracks : video_tracks).size() - 1;
      std::vector<std::string> items;
      const std::vector<planned_transition> transitions =
          plan_transitions(g, trk, "sequence '" + seq.name + "', track '" + trk.name + "'", report);
      for (const clip_item& clip : trk.clips) {
        const auto mit = media.find(clip.media_id);
        const std::string where = "sequence '" + seq.name + "', clip '" + clip.name + "'";
        if (mit == media.end()) {
          report.dropped.push_back({"prproj_clip_without_media", where, "the clip names no media of the project"});
          continue;
        }
        const media_objects& mo = mit->second;
        const std::string& source = is_audio ? mo.audio_source_id : mo.video_source_id;
        if (source.empty()) {
          report.dropped.push_back({"prproj_clip_stream_missing", where,
                                    is_audio ? "the media has no audio" : "the media has no video"});
          continue;
        }
        seq_end = std::max(seq_end, clip.end_ticks);
        const std::string item = g.id(), chain = g.id(), subclip = g.id(), instance = g.id();
        items.push_back(item);
        if (clip.link_group != 0) link_items[clip.link_group].push_back(item);
        const std::vector<std::string> fx = effect_components(objects, g, clip, is_audio, where, report);
        // The two intrinsic components come first in the chain (Motion 1, Opacity 2, the clip's own effects after
        // them), and the marker for whichever one is at its default stays.
        premiere_intrinsic intrinsic;
        if (!is_audio && mo.ref != nullptr)
          intrinsic = premiere_intrinsic_components(objects, g, clip, *mo.ref, seq.frame_width, seq.frame_height);
        if (is_audio) {
          audio_component_chain(objects, chain, mo.audio, true, fx);
          secondary_contents channels_of_clip{{}, source};
          for (int c = 0; c < mo.audio.count; ++c) channels_of_clip.ids.push_back(g.id());
          objects << "\t<AudioClip ObjectID=\"" << instance
                  << "\" ClassID=\"b8830d03-de02-41ee-84ec-fe566dc70cd9\" Version=\"8\">\n"
                  << "\t\t<Clip Version=\"18\">\n\t\t\t<Source ObjectRef=\"" << source << "\"/>\n"
                  << "\t\t\t<ClipID>" << g.uid() << "</ClipID>\n"
                  << "\t\t\t<InPoint>" << clip.in_ticks << "</InPoint>\n"
                  << "\t\t\t<OutPoint>" << clip.out_ticks << "</OutPoint>\n\t\t</Clip>\n";
          channels_of_clip.write_block(objects);
          objects << "\t\t<AudioChannelLayout>" << mo.audio.layout << "</AudioChannelLayout>\n\t</AudioClip>\n";
          channels_of_clip.write_objects(objects);
        } else {
          objects << "\t<VideoComponentChain ObjectID=\"" << chain
                  << "\" ClassID=\"0970e08a-f58f-4108-b29a-1a717b8e12e2\" Version=\"3\">\n";
          if (intrinsic.motion.empty())
            objects << "\t\t<DefaultMotion>true</DefaultMotion>\n\t\t<DefaultMotionComponentID>1</DefaultMotionComponentID>\n";
          if (intrinsic.opacity.empty())
            objects << "\t\t<DefaultOpacity>true</DefaultOpacity>\n\t\t<DefaultOpacityComponentID>2</DefaultOpacityComponentID>\n";
          objects << "\t\t<ComponentChain Version=\"3\">\n";
          std::vector<std::string> components;
          if (!intrinsic.motion.empty()) components.push_back(intrinsic.motion);
          if (!intrinsic.opacity.empty()) components.push_back(intrinsic.opacity);
          components.insert(components.end(), fx.begin(), fx.end());
          if (!components.empty()) {
            objects << "\t\t\t<Components Version=\"1\">\n";
            for (std::size_t i = 0; i < components.size(); ++i) {
              objects << "\t\t\t\t<Component Index=\"" << i << "\" ObjectRef=\"" << components[i] << "\"/>\n";
            }
            objects << "\t\t\t</Components>\n";
          }
          objects << "\t\t</ComponentChain>\n\t</VideoComponentChain>\n";
          objects << "\t<VideoClip ObjectID=\"" << instance
                  << "\" ClassID=\"9308dbef-2440-4acb-9ab2-953b9a4e82ec\" Version=\"11\">\n"
                  << "\t\t<Clip Version=\"18\">\n\t\t\t<Source ObjectRef=\"" << source << "\"/>\n"
                  << "\t\t\t<ClipID>" << g.uid() << "</ClipID>\n"
                  << "\t\t\t<InPoint>" << clip.in_ticks << "</InPoint>\n"
                  << "\t\t\t<OutPoint>" << clip.out_ticks << "</OutPoint>\n\t\t</Clip>\n"
                  << "\t\t<PosterFrame>0</PosterFrame>\n\t</VideoClip>\n";
        }
        objects << "\t<SubClip ObjectID=\"" << subclip
                << "\" ClassID=\"e0c58dc9-dbdd-4166-aef7-5db7e3f22e84\" Version=\"6\">\n"
                << "\t\t<Clip ObjectRef=\"" << instance << "\"/>\n"
                << "\t\t<MasterClip ObjectURef=\"" << mo.master_uid << "\"/>\n"
                << "\t\t<OrigChGrp>0</OrigChGrp>\n\t\t<Name>" << escape_xml_text(clip.name) << "</Name>\n\t</SubClip>\n";
        objects << "\t<" << (is_audio ? "AudioClipTrackItem" : "VideoClipTrackItem") << " ObjectID=\"" << item
                << "\" ClassID=\""
                << (is_audio ? "064ec682-9ba6-11d5-af2d-9ca32c7d6164\" Version=\"11\">\n"
                             : "368b0406-29e3-4923-9fcd-094fbf9a1089\" Version=\"8\">\n")
                << "\t\t<ClipTrackItem Version=\"8\">\n\t\t\t<ComponentOwner Version=\"1\">\n"
                << "\t\t\t\t<Components ObjectRef=\"" << chain << "\"/>\n\t\t\t</ComponentOwner>\n"
                << "\t\t\t<TrackItem Version=\"3\">\n\t\t\t\t<Start>" << clip.start_ticks << "</Start>\n"
                << "\t\t\t\t<End>" << clip.end_ticks << "</End>\n\t\t\t</TrackItem>\n"
                << "\t\t\t<SubClip ObjectRef=\"" << subclip << "\"/>\n";
        if (const planned_transition* head = transition_at(transitions, clip.start_ticks); head != nullptr) {
          objects << "\t\t\t<HeadTransition ObjectRef=\"" << head->item << "\"/>\n";
        }
        if (const planned_transition* tail = transition_at(transitions, clip.end_ticks); tail != nullptr) {
          objects << "\t\t\t<TailTransition ObjectRef=\"" << tail->item << "\"/>\n";
        }
        objects << "\t\t</ClipTrackItem>\n";
        if (is_audio) {
          objects << "\t\t<ID>" << g.uid() << "</ID>\n\t</AudioClipTrackItem>\n";
        } else {
          objects << "\t\t<FrameRect>" << frame_rect << "</FrameRect>\n"
                  << "\t\t<PixelAspectRatio>1,1</PixelAspectRatio>\n\t</VideoClipTrackItem>\n";
        }
      }
      write_transitions(objects, transitions, trk);
      // the track itself; audio track IDs follow the master track's ID 1
      const std::size_t track_id = is_audio ? index + 2 : index + 1;
      const std::string_view mtype = is_audio ? kAudioMediaType : kVideoMediaType;
      objects << "\t<" << (is_audio ? "AudioClipTrack" : "VideoClipTrack") << " ObjectUID=\"" << track_uid
              << "\" ClassID=\""
              << (is_audio ? "097f6203-99ae-11d5-84f2-8cf14bde7040\" Version=\"6\">\n"
                           : "f68dcd81-8805-11d5-af2d-9bfa89d4ddd4\" Version=\"1\">\n")
              << "\t\t<ClipTrack Version=\"2\">\n";
      track_part(objects, mtype, index, track_id, "\t\t\t");
      objects << "\t\t\t<ClipItems Version=\"3\">\n";
      if (!items.empty()) {
        objects << "\t\t\t\t<TrackItems Version=\"1\">\n";
        for (std::size_t i = 0; i < items.size(); ++i) {
          objects << "\t\t\t\t\t<TrackItem Index=\"" << i << "\" ObjectRef=\"" << items[i] << "\"/>\n";
        }
        objects << "\t\t\t\t</TrackItems>\n";
      }
      objects << "\t\t\t\t<MediaType>" << mtype << "</MediaType>\n\t\t\t\t<Index>" << index << "</Index>\n"
              << "\t\t\t</ClipItems>\n\t\t\t<TransitionItems Version=\"3\">\n";
      if (!transitions.empty()) {
        objects << "\t\t\t\t<TrackItems Version=\"1\">\n";
        for (std::size_t i = 0; i < transitions.size(); ++i) {
          objects << "\t\t\t\t\t<TrackItem Index=\"" << i << "\" ObjectRef=\"" << transitions[i].item << "\"/>\n";
        }
        objects << "\t\t\t\t</TrackItems>\n";
      }
      objects << "\t\t\t\t<MediaType>" << mtype << "</MediaType>\n\t\t\t\t<Index>" << index << "</Index>\n"
              << "\t\t\t</TransitionItems>\n\t\t</ClipTrack>\n";
      if (is_audio) {
        const std::string chain = g.id(), panner = g.id(), balance = g.id();
        std::ostringstream parts;
        audio_component_chain(parts, chain, kStereo, false, fader_and_meter(parts, g));
        pan_component(parts, true, panner, balance);
        audio_track_part(objects, g, chain, panner, 1, 1);
        objects << "\t\t<RecordChannel>0</RecordChannel>\n\t</AudioClipTrack>\n" << parts.str();
      } else {
        objects << "\t</VideoClipTrack>\n";
      }
    }
    // Sequence markers, as Premiere 2025 writes them (see read_sequence_markers): one Marker object per marker
    // holding its DVAMarker JSON, and a Markers list the sequence's MarkerOwner points at.
    std::string marker_list;
    if (!seq.markers.empty()) {
      using qcore::json::value;
      marker_list = g.id();
      std::vector<std::pair<std::string, std::string>> entries;  // marker GUID, object id
      for (const marker& mk : seq.markers) {
        const std::string guid = g.uid(), obj = g.id();
        entries.emplace_back(guid, obj);
        const value dva = value::object({{"DVAMarker",
            value::object({
                {"mComment", value::string(mk.comment)},
                {"mDuration", value::object({{"ticks", value::integer(std::max<std::int64_t>(mk.duration_ticks, 0))}})},
                {"mMarkerID", value::string(guid)},
                {"mName", value::string(mk.name)},
                {"mStartTime", value::object({{"ticks", value::integer(mk.position_ticks)}})},
                {"mType", value::string("Comment")},
            })}});
        objects << "\t<Marker ObjectID=\"" << obj
                << "\" ClassID=\"a45508e0-3ff7-4d04-90a7-2e0dfff4c910\" Version=\"3\">\n"
                << "\t\t<DVAMarker>" << escape_xml_text(dva.to_string()) << "</DVAMarker>\n\t</Marker>\n";
      }
      objects << "\t<Markers ObjectID=\"" << marker_list
              << "\" ClassID=\"bee50706-b524-416c-9f03-b596ce5f6866\" Version=\"4\">\n\t\t<Markers Version=\"1\">\n";
      for (std::size_t i = 0; i < entries.size(); ++i) {
        objects << "\t\t\t<Marker Version=\"1\" Index=\"" << i << "\">\n\t\t\t\t<First>" << entries[i].first
                << "</First>\n\t\t\t\t<Second ObjectRef=\"" << entries[i].second << "\"/>\n\t\t\t</Marker>\n";
      }
      objects << "\t\t</Markers>\n\t\t<ByGUID>byGUID</ByGUID>\n"
              << "\t\t<LastMetadataState>00000000-0000-0000-0000-000000000000</LastMetadataState>\n"
              << "\t\t<LastContentState>00000000-0000-0000-0000-000000000000</LastContentState>\n\t</Markers>\n";
    }

    // master track, its inlet, mixer
    const std::string mix = g.id(), mix_chain = g.id(), mix_pan = g.id(), inlet = g.id();
    {
      std::ostringstream parts;
      audio_component_chain(parts, mix_chain, kStereo, false, fader_and_meter(parts, g));
      pan_component(parts, false, mix_pan, {});
      objects << "\t<AudioMixTrack ObjectID=\"" << mix
              << "\" ClassID=\"4b1d8400-e89e-11d5-abc4-a1a13b1e80a0\" Version=\"4\">\n";
      audio_track_part(objects, g, mix_chain, mix_pan, 3, 0);
      track_part(objects, kAudioMediaType, 0, 1, "\t\t");
      objects << "\t\t<Inlet ObjectRef=\"" << inlet << "\"/>\n\t</AudioMixTrack>\n" << parts.str();
      objects << "\t<AudioTrackInlet ObjectID=\"" << inlet
              << "\" ClassID=\"be3af080-e8c6-11d5-abc4-a1c6d5dee670\" Version=\"3\">\n\t\t<Sources Version=\"1\">\n";
      for (std::size_t i = 0; i < audio_tracks.size(); ++i) {
        objects << "\t\t\t<Source Index=\"" << i << "\" ObjectURef=\"" << audio_tracks[i] << "\"/>\n";
      }
      objects << "\t\t</Sources>\n\t\t<AudioChannelLayout>" << kMono.layout << "</AudioChannelLayout>\n"
              << "\t\t<ChannelType>0</ChannelType>\n\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n"
              << "\t</AudioTrackInlet>\n";
    }

    // track groups
    objects << "\t<VideoTrackGroup ObjectID=\"" << vtg
            << "\" ClassID=\"9e9abf7a-0918-49c2-91ae-991b5dde77bb\" Version=\"13\">\n\t\t<TrackGroup Version=\"1\">\n";
    if (!video_tracks.empty()) {
      objects << "\t\t\t<Tracks Version=\"1\">\n";
      for (std::size_t i = 0; i < video_tracks.size(); ++i) {
        objects << "\t\t\t\t<Track Index=\"" << i << "\" ObjectURef=\"" << video_tracks[i] << "\"/>\n";
      }
      objects << "\t\t\t</Tracks>\n";
    }
    objects << "\t\t\t<FrameRate>" << frame_ticks << "</FrameRate>\n"
            << "\t\t\t<NextTrackID>" << video_tracks.size() + 1 << "</NextTrackID>\n\t\t</TrackGroup>\n"
            << "\t\t<FrameRect>" << frame_rect << "</FrameRect>\n\t</VideoTrackGroup>\n";
    objects << "\t<AudioTrackGroup ObjectID=\"" << atg
            << "\" ClassID=\"9b9238b9-53a8-4cc3-b03f-b36246d052e6\" Version=\"6\">\n\t\t<TrackGroup Version=\"1\">\n";
    if (!audio_tracks.empty()) {
      objects << "\t\t\t<Tracks Version=\"1\">\n";
      for (std::size_t i = 0; i < audio_tracks.size(); ++i) {
        objects << "\t\t\t\t<Track Index=\"" << i << "\" ObjectURef=\"" << audio_tracks[i] << "\"/>\n";
      }
      objects << "\t\t\t</Tracks>\n";
    }
    objects << "\t\t\t<FrameRate>" << kAudioTicksPerSample << "</FrameRate>\n"
            << "\t\t\t<NextTrackID>" << audio_tracks.size() + 2 << "</NextTrackID>\n\t\t</TrackGroup>\n"
            << "\t\t<MasterTrack ObjectRef=\"" << mix << "\"/>\n\t\t<AutomationSafeFlags>0</AutomationSafeFlags>\n"
            << "\t\t<NumAdaptiveChannels>2</NumAdaptiveChannels>\n\t\t<ID>" << g.uid() << "</ID>\n"
            << "\t</AudioTrackGroup>\n";
    objects << "\t<DataTrackGroup ObjectID=\"" << dtg
            << "\" ClassID=\"b714b71d-6838-48dd-9b77-db19088ced7e\" Version=\"1\">\n\t\t<TrackGroup Version=\"1\">\n"
            << "\t\t\t<FrameRate>" << frame_ticks << "</FrameRate>\n\t\t\t<NextTrackID>1</NextTrackID>\n"
            << "\t\t</TrackGroup>\n\t</DataTrackGroup>\n";

    // links between the video and audio of one shot
    std::vector<std::string> links;
    for (const auto& [group, items] : link_items) {
      if (items.size() < 2) continue;
      const std::string link = g.id();
      links.push_back(link);
      objects << "\t<Link ObjectID=\"" << link
              << "\" ClassID=\"149d4ea5-a7d4-4b34-9bb7-16d783904bf2\" Version=\"1\">\n"
              << "\t\t<TrackItemGroup Version=\"1\">\n\t\t\t<TrackItems Version=\"1\">\n";
      for (std::size_t i = 0; i < items.size(); ++i) {
        objects << "\t\t\t\t<TrackItem Index=\"" << i << "\" ObjectRef=\"" << items[i] << "\"/>\n";
      }
      objects << "\t\t\t</TrackItems>\n\t\t</TrackItemGroup>\n\t</Link>\n";
    }

    // the sequence, and the bin item and master clip that show it in the project
    const std::string end = std::to_string(std::max<std::int64_t>(seq_end, 1));
    objects << "\t<Sequence ObjectUID=\"" << seq_uid
            << "\" ClassID=\"6a15d903-8739-11d5-af2d-9b7855ad8974\" Version=\"11\">\n"
            << "\t\t<Node Version=\"1\">\n\t\t</Node>\n";
    if (!marker_list.empty()) {
      objects << "\t\t<MarkerOwner Version=\"1\">\n\t\t\t<Markers ObjectRef=\"" << marker_list
              << "\"/>\n\t\t</MarkerOwner>\n";
    }
    objects << "\t\t<PersistentGroupContainer Version=\"1\">\n\t\t\t<LinkContainer Version=\"1\">\n";
    if (!links.empty()) {
      objects << "\t\t\t\t<Links Version=\"1\">\n";
      for (std::size_t i = 0; i < links.size(); ++i) {
        objects << "\t\t\t\t\t<Link Index=\"" << i << "\" ObjectRef=\"" << links[i] << "\"/>\n";
      }
      objects << "\t\t\t\t</Links>\n";
    }
    objects << "\t\t\t</LinkContainer>\n\t\t</PersistentGroupContainer>\n\t\t<TrackGroups Version=\"1\">\n"
            << "\t\t\t<TrackGroup Version=\"1\" Index=\"0\">\n\t\t\t\t<First>" << kVideoMediaType << "</First>\n"
            << "\t\t\t\t<Second ObjectRef=\"" << vtg << "\"/>\n\t\t\t</TrackGroup>\n"
            << "\t\t\t<TrackGroup Version=\"1\" Index=\"1\">\n\t\t\t\t<First>" << kAudioMediaType << "</First>\n"
            << "\t\t\t\t<Second ObjectRef=\"" << atg << "\"/>\n\t\t\t</TrackGroup>\n"
            << "\t\t\t<TrackGroup Version=\"1\" Index=\"2\">\n\t\t\t\t<First>" << kDataMediaType << "</First>\n"
            << "\t\t\t\t<Second ObjectRef=\"" << dtg << "\"/>\n\t\t\t</TrackGroup>\n"
            << "\t\t</TrackGroups>\n\t\t<Name>" << escape_xml_text(seq.name) << "</Name>\n\t</Sequence>\n";
    const std::string vsrc = g.id(), asrc = g.id(), vclip = g.id(), aclip = g.id(), schain = g.id();
    objects << "\t<VideoSequenceSource ObjectID=\"" << vsrc
            << "\" ClassID=\"4752dfa9-7a7e-4a3b-a25b-cafde1a8d036\" Version=\"3\">\n"
            << "\t\t<SequenceSource Version=\"4\">\n\t\t\t<Content Version=\"10\">\n\t\t\t</Content>\n"
            << "\t\t\t<Sequence ObjectURef=\"" << seq_uid << "\"/>\n\t\t</SequenceSource>\n"
            << "\t\t<OriginalDuration>" << end << "</OriginalDuration>\n\t</VideoSequenceSource>\n";
    objects << "\t<AudioSequenceSource ObjectID=\"" << asrc
            << "\" ClassID=\"e8d4cc83-38cb-491f-9d94-e5f7e3b205ee\" Version=\"7\">\n"
            << "\t\t<SequenceSource Version=\"4\">\n\t\t\t<Content Version=\"10\">\n\t\t\t</Content>\n"
            << "\t\t\t<Sequence ObjectURef=\"" << seq_uid << "\"/>\n\t\t</SequenceSource>\n"
            << "\t\t<OriginalDuration>" << end << "</OriginalDuration>\n\t</AudioSequenceSource>\n";
    objects << "\t<VideoClip ObjectID=\"" << vclip
            << "\" ClassID=\"9308dbef-2440-4acb-9ab2-953b9a4e82ec\" Version=\"11\">\n"
            << "\t\t<Clip Version=\"18\">\n\t\t\t<Source ObjectRef=\"" << vsrc << "\"/>\n"
            << "\t\t\t<ClipID>" << g.uid() << "</ClipID>\n\t\t</Clip>\n\t\t<PosterFrame>0</PosterFrame>\n"
            << "\t</VideoClip>\n";
    objects << "\t<AudioClip ObjectID=\"" << aclip
            << "\" ClassID=\"b8830d03-de02-41ee-84ec-fe566dc70cd9\" Version=\"8\">\n"
            << "\t\t<Clip Version=\"18\">\n\t\t\t<Source ObjectRef=\"" << asrc << "\"/>\n"
            << "\t\t\t<ClipID>" << g.uid() << "</ClipID>\n\t\t</Clip>\n"
            << "\t\t<AudioChannelLayout>" << kStereo.layout << "</AudioChannelLayout>\n\t</AudioClip>\n";
    audio_component_chain(objects, schain, kStereo, true, {});
    objects << "\t<ClipProjectItem ObjectUID=\"" << seq_item
            << "\" ClassID=\"cb4e0ed7-aca1-4171-8525-e3658dec06dd\" Version=\"1\">\n"
            << "\t\t<ProjectItem Version=\"1\">\n\t\t\t<Node Version=\"1\">\n\t\t\t</Node>\n"
            << "\t\t\t<Name>" << escape_xml_text(seq.name) << "</Name>\n\t\t</ProjectItem>\n"
            << "\t\t<MasterClip ObjectURef=\"" << seq_master << "\"/>\n\t</ClipProjectItem>\n";
    objects << "\t<MasterClip ObjectUID=\"" << seq_master
            << "\" ClassID=\"fb11c33a-b0a9-4465-aa94-b6d5db2628cf\" Version=\"12\">\n"
            << "\t\t<AudioComponentChains Version=\"1\">\n\t\t\t<AudioComponentChain Index=\"0\" ObjectRef=\""
            << schain << "\"/>\n\t\t</AudioComponentChains>\n"
            << "\t\t<Clips Version=\"1\">\n\t\t\t<Clip Index=\"0\" ObjectRef=\"" << vclip << "\"/>\n"
            << "\t\t\t<Clip Index=\"1\" ObjectRef=\"" << aclip << "\"/>\n\t\t</Clips>\n"
            << "\t\t<Name>" << escape_xml_text(seq.name) << "</Name>\n"
            << "\t\t<MasterClipChangeVersion>1</MasterClipChangeVersion>\n\t</MasterClip>\n";
  }

  // ---- the project and its root bin
  const std::string root_uid = g.uid();
  std::ostringstream out;
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<PremiereData Version=\"3\">\n"
      << "\t<Project ObjectRef=\"1\"/>\n"
      << "\t<Project ObjectID=\"1\" ClassID=\"62ad66dd-0dcd-42da-a660-6d8fbde94876\" Version=\"43\">\n"
      << "\t\t<Node Version=\"1\">\n\t\t</Node>\n"
      << "\t\t<RootProjectItem ObjectURef=\"" << root_uid << "\"/>\n"
      << "\t\t<NextID>1000001</NextID>\n\t</Project>\n"
      << "\t<RootProjectItem ObjectUID=\"" << root_uid
      << "\" ClassID=\"1c307a89-9318-47d7-a583-bf2553736543\" Version=\"1\">\n"
      << "\t\t<ProjectItem Version=\"1\">\n\t\t\t<Node Version=\"1\">\n\t\t\t\t<ID>1000000</ID>\n\t\t\t</Node>\n"
      << "\t\t\t<Name>Root Bin</Name>\n\t\t</ProjectItem>\n"
      << "\t\t<ProjectItemContainer Version=\"1\">\n\t\t\t<Items Version=\"1\">\n";
  for (std::size_t i = 0; i < bin_items.size(); ++i) {
    out << "\t\t\t\t<Item Index=\"" << i << "\" ObjectURef=\"" << bin_items[i] << "\"/>\n";
  }
  out << "\t\t\t</Items>\n\t\t</ProjectItemContainer>\n\t</RootProjectItem>\n"
      << objects.str() << "</PremiereData>\n";
  return out.str();
}
}  // namespace

}  // namespace

qcore::result<timeline_project> read_prproj(
    std::span<const std::uint8_t> gzip_bytes) {
  const auto xml_str = gunzip_verified(gzip_bytes);
  if (!xml_str.has_value()) {
    return qcore::result<timeline_project>::err(xml_str.error());
  }

  const auto parsed_xml = parse_xml(xml_str.value());
  if (!parsed_xml.has_value()) {
    return qcore::result<timeline_project>::err(parsed_xml.error());
  }

  const xml_node& root = parsed_xml.value();
  if (root.tag != "PremiereData") {
    return qcore::result<timeline_project>::err(make_error(
        errors::kMalformedXml,
        "prproj: expected root <PremiereData>, got <" + root.tag + ">"));
  }

  const std::string* ver_attr = root.attr("Version");
  if (ver_attr == nullptr || ver_attr->empty()) {
    return qcore::result<timeline_project>::err(make_error(
        errors::kMissingField,
        "prproj: <PremiereData> missing Version attribute"));
  }
  std::int64_t ver_num = 0;
  if (!parse_i64(*ver_attr, ver_num) ||
      ver_num < static_cast<std::int64_t>(kMinSupportedPrprojVersion)) {
    // The floor, not a ceiling: below version 1 the element graph this reader
    // walks does not exist, so there is nothing to parse rather than
    // something unknown.
    return qcore::result<timeline_project>::err(make_error(
        errors::kUnsupportedVersion,
        "prproj: PremiereData Version '" + *ver_attr +
            "' is below the oldest version this reader understands (" +
            std::to_string(kMinSupportedPrprojVersion) + ")"));
  }

  timeline_project project;
  project.source_format = "prproj";
  project.source_version = *ver_attr;
  project.preserved_prproj_xml = xml_str.value();
  project.preserved_prproj_gzip.assign(gzip_bytes.begin(), gzip_bytes.end());
  project.report.record_understood();
  if (static_cast<std::uint32_t>(ver_num) > kMaxSupportedPrprojVersion) {
    // Owner decision 4: parse what is known and record the rest, never refuse.
    // Everything this reader does not recognise is still carried by the
    // preserved source, so a newer file opens, edits and saves.
    project.report.record_dropped(import_finding{
        .kind = "prproj_newer_version",
        .location = "PremiereData",
        .detail = "PremiereData Version " + *ver_attr +
                  " is newer than the version this reader was written against (" +
                  std::to_string(kMaxSupportedPrprojVersion) +
                  "); known elements were parsed and everything else is "
                  "carried unchanged in the preserved source",
    });
  }

  object_index index;
  index.by_id.reserve(root.children.size());
  index.by_uid.reserve(root.children.size());

  std::unordered_set<std::string> reported_unknown_tags;

  for (const xml_node& child : root.children) {
    if (const std::string* oid = child.attr("ObjectID"); oid != nullptr) {
      index.by_id[*oid] = &child;
    }
    if (const std::string* ouid = child.attr("ObjectUID"); ouid != nullptr) {
      index.by_uid[*ouid] = &child;
    }
  }

  // Sequence markers and links are read below; the objects that hold them are not "not carried over".
  std::vector<const xml_node*> marker_objects;
  {
    std::size_t ignored = 0;
    for (const xml_node& child : root.children) {
      if (child.tag == "Sequence") {
        (void)read_sequence_markers(child, index, marker_objects, ignored);
        (void)read_sequence_links(child, index, marker_objects);
      }
    }
  }

  for (const xml_node& child : root.children) {
    const bool read_as_marker = std::ranges::find(marker_objects, &child) != marker_objects.end();
    if (!is_known_prproj_root_tag(child.tag) && !read_as_marker &&
        !prproj_object_holds_nothing_of_the_users(child)) {
      if (reported_unknown_tags.insert(child.tag).second) {
        project.report.record_dropped(import_finding{
            .kind = "prproj_unknown_class",
            .location = "PremiereData/" + child.tag,
            .detail = "unsupported Premiere object class '" + child.tag + "'",
        });
      }
    }

    for (const xml_node& sub : child.children) {
      if (const std::string* enc = sub.attr("Encoding");
          enc != nullptr && *enc == "base64") {
        project.report.record_dropped(import_finding{
            .kind = "prproj_opaque_blob",
            .location = child.tag + "/" + sub.tag,
            .detail = "opaque base64 Premiere blob preserved verbatim",
        });
      }
    }
  }

  for (const xml_node& child : root.children) {
    if (child.tag != "Media") {
      continue;
    }
    media_ref m;
    if (const std::string* uid = child.attr("ObjectUID"); uid != nullptr) {
      m.id = *uid;
    } else if (const std::string* id = child.attr("ObjectID"); id != nullptr) {
      m.id = *id;
    }
    m.name = child.child_text("Title");
    m.path = child.child_text("ActualMediaFilePath");
    if (m.path.empty()) {
      m.path = child.child_text("FilePath");
    }
    // What the file itself states about availability. The names below are the
    // ones a project uses to mark an item offline, or to point at a proxy or a
    // render file; a project that states none of them leaves all three false
    // and the availability pass answers from the path alone.
    auto states_true = [&](std::string_view tag) {
      const std::string text = child.child_text(tag);
      return text == "true" || text == "1";
    };
    m.offline_stated = states_true("Offline") || states_true("IsOffline") ||
                       states_true("MediaOffline");
    m.proxy_stated = !child.child_text("ProxyPath").empty() ||
                     !child.child_text("ProxyFilePath").empty() ||
                     states_true("ProxyMedia");
    m.render_stated = !child.child_text("RenderFilePath").empty() ||
                      states_true("RenderFile");
    project.media.push_back(std::move(m));
    project.report.record_understood();
  }

  for (const xml_node& seq_node : root.children) {
    if (seq_node.tag != "Sequence") {
      continue;
    }
    sequence seq;
    if (const std::string* uid = seq_node.attr("ObjectUID"); uid != nullptr) {
      seq.id = *uid;
    } else if (const std::string* id = seq_node.attr("ObjectID"); id != nullptr) {
      seq.id = *id;
    }
    seq.name = seq_node.child_text("Name");
    if (project.name.empty()) {
      project.name = seq.name;
    }
    project.report.record_understood();
    {
      std::vector<const xml_node*> consumed;
      std::size_t unreadable = 0;
      seq.markers = read_sequence_markers(seq_node, index, consumed, unreadable);
      if (unreadable > 0) {
        project.report.record_dropped(import_finding{
            .kind = "prproj_marker_unreadable",
            .location = "Sequence/" + seq.name,
            .detail = std::to_string(unreadable) + " marker(s) whose data could not be read",
        });
      }
    }

    const xml_node* tgs = seq_node.find_child("TrackGroups");
    if (tgs != nullptr) {
      std::uint32_t video_track_idx = 0;
      std::uint32_t audio_track_idx = 0;

      for (const xml_node& tg_pair : tgs->children) {
        if (tg_pair.tag != "TrackGroup") {
          continue;
        }
        const xml_node* second = tg_pair.find_child("Second");
        const xml_node* tg_obj = index.resolve(second);
        if (tg_obj == nullptr) {
          continue;
        }

        const bool is_video_group = (tg_obj->tag == "VideoTrackGroup");
        const bool is_audio_group = (tg_obj->tag == "AudioTrackGroup");
        if (!is_video_group && !is_audio_group) {
          continue;
        }

        const xml_node* tg_inner = tg_obj->find_child("TrackGroup");
        if (tg_inner == nullptr) {
          continue;
        }

        if (is_video_group) {
          std::int64_t frame_dur = 0;
          if (parse_i64(tg_inner->child_text("FrameRate"), frame_dur) &&
              frame_dur > 0) {
            seq.fps = fps_from_frame_duration_ticks(frame_dur);
          }
        }

        const xml_node* tracks_el = tg_inner->find_child("Tracks");
        if (tracks_el == nullptr) {
          continue;
        }

        for (const xml_node& trk_ref : tracks_el->children) {
          const xml_node* trk_obj = index.resolve(&trk_ref);
          if (trk_obj == nullptr) {
            continue;
          }
          track trk;
          trk.kind = is_audio_group ? track_kind::audio : track_kind::video;
          trk.index = is_audio_group ? audio_track_idx++ : video_track_idx++;
          trk.name = (is_audio_group ? "A" : "V") + std::to_string(trk.index + 1);

          const xml_node* clip_track = trk_obj->find_child("ClipTrack");
          for (transition_ref& tr : read_track_transitions(clip_track, index)) {
            trk.transitions.push_back(std::move(tr));
            project.report.record_understood();
          }
          if (clip_track != nullptr) {
            const xml_node* clip_items = clip_track->find_child("ClipItems");
            if (clip_items != nullptr) {
              const xml_node* track_items = clip_items->find_child("TrackItems");
              if (track_items != nullptr) {
                for (const xml_node& ti_ref : track_items->children) {
                  const xml_node* item_obj = index.resolve(&ti_ref);
                  if (item_obj == nullptr) {
                    continue;
                  }
                  const xml_node* cti = item_obj->find_child("ClipTrackItem");
                  if (cti == nullptr) {
                    continue;
                  }
                  const xml_node* ti = cti->find_child("TrackItem");
                  if (ti == nullptr) {
                    continue;
                  }

                  clip_item clip;
                  if (const std::string* oid = item_obj->attr("ObjectID");
                      oid != nullptr) {
                    clip.id = *oid;
                  }
                  std::int64_t start_v = 0;
                  std::int64_t end_v = 0;
                  if (parse_i64(ti->child_text("Start"), start_v)) {
                    clip.start_ticks = start_v;
                  }
                  if (parse_i64(ti->child_text("End"), end_v)) {
                    clip.end_ticks = end_v;
                  }
                  seq.duration_ticks = std::max(seq.duration_ticks, clip.end_ticks);

                  resolve_subclip_media(*cti, index, clip);
                  collect_clip_effects(*item_obj, index, clip, project.report);
                  if (clip.name.empty()) {
                    clip.name = "Clip " + clip.id;
                  }

                  trk.clips.push_back(std::move(clip));
                  project.report.record_understood();
                }
              }
            }
          }

          seq.tracks.push_back(std::move(trk));
          project.report.record_understood();
        }
      }
    }

    {
      std::vector<const xml_node*> consumed;
      std::uint32_t next_group = 0;
      for (const std::vector<std::string>& ids : read_sequence_links(seq_node, index, consumed)) {
        std::vector<clip_item*> members;
        for (track& trk : seq.tracks) {
          for (clip_item& clip : trk.clips) {
            if (std::ranges::binary_search(ids, clip.id)) {
              members.push_back(&clip);
            }
          }
        }
        if (members.size() < 2) {
          continue;
        }
        ++next_group;
        for (clip_item* clip : members) {
          clip->link_group = next_group;
        }
      }
    }

    project.sequences.push_back(std::move(seq));
  }

  return qcore::result<timeline_project>::ok(std::move(project));
}

qcore::result<std::vector<std::uint8_t>> write_prproj(
    const timeline_project& project) {
  import_report discarded;
  return write_prproj(project, discarded);
}

qcore::result<std::vector<std::uint8_t>> write_prproj(
    const timeline_project& project, import_report& report) {
  std::string xml_payload;
  if (!project.preserved_prproj_xml.empty()) {
    auto parsed = parse_xml(project.preserved_prproj_xml);
    if (!parsed.has_value()) {
      return qcore::result<std::vector<std::uint8_t>>::err(parsed.error());
    }
    xml_node root = std::move(parsed).take_value();
    std::vector<xml_edit> edits;
    preserved_edit_context ctx;
    ctx.edits = &edits;
    ctx.report = &report;
    collect_preserved_prproj_edits(root, project, ctx);
    auto spliced =
        apply_xml_edits(project.preserved_prproj_xml, std::move(edits));
    if (!spliced.has_value()) {
      return qcore::result<std::vector<std::uint8_t>>::err(spliced.error());
    }
    xml_payload = std::move(spliced).take_value();
    // A save that changed nothing returns the file exactly as it arrived,
    // gzip container included, so "open and save without edits" is byte
    // identity rather than byte identity after decompression.
    if (xml_payload == project.preserved_prproj_xml &&
        !project.preserved_prproj_gzip.empty()) {
      return qcore::result<std::vector<std::uint8_t>>::ok(
          project.preserved_prproj_gzip);
    }
  } else {
    if (project.sequences.empty()) {
      return qcore::result<std::vector<std::uint8_t>>::err(make_error(
          errors::kMissingField,
          "prproj: cannot write fresh .prproj with zero sequences"));
    }
    xml_payload = build_fresh_prproj_xml(project, report);
  }

  return gzip_compress(xml_payload);
}

// ---------------------------------------------------------------------------
// ORDER 65 §4.4 item 3 (Stage E): the reader produces qcore-project objects.
// ---------------------------------------------------------------------------

namespace {

[[nodiscard]] bool parse_u32(std::string_view sv, std::uint32_t& out) noexcept {
  const auto* first = sv.data();
  const auto* last = sv.data() + sv.size();
  if (first == last) {
    return false;
  }
  std::uint32_t value = 0;
  const auto res = std::from_chars(first, last, value);
  if (res.ec != std::errc() || res.ptr != last) {
    return false;
  }
  out = value;
  return true;
}

[[nodiscard]] bool parse_double(std::string_view sv, double& out) noexcept {
  const auto* first = sv.data();
  const auto* last = sv.data() + sv.size();
  if (first == last) {
    return false;
  }
  double value = 0.0;
  const auto res = std::from_chars(first, last, value);
  if (res.ec != std::errc() || res.ptr != last) {
    return false;
  }
  out = value;
  return true;
}

[[nodiscard]] std::string trim_ascii(std::string_view sv) {
  std::size_t begin = 0;
  std::size_t end = sv.size();
  auto is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
  };
  while (begin < end && is_space(sv[begin])) {
    ++begin;
  }
  while (end > begin && is_space(sv[end - 1])) {
    --end;
  }
  return std::string(sv.substr(begin, end - begin));
}

// The standard base64 alphabet, no URL variant. Whitespace is skipped; data
// after padding is refused; any other character is refused. A payload this
// does not decode is reported as dropped rather than stored half-decoded.
[[nodiscard]] bool decode_base64(std::string_view text,
                                 std::vector<std::uint8_t>& out) {
  out.clear();
  std::uint32_t accumulator = 0;
  int bits = 0;
  bool saw_padding = false;
  for (const char c : text) {
    if (c == '\n' || c == '\r' || c == ' ' || c == '\t') {
      continue;
    }
    if (c == '=') {
      saw_padding = true;
      continue;
    }
    if (saw_padding) {
      return false;
    }
    int value = -1;
    if (c >= 'A' && c <= 'Z') {
      value = c - 'A';
    } else if (c >= 'a' && c <= 'z') {
      value = c - 'a' + 26;
    } else if (c >= '0' && c <= '9') {
      value = c - '0' + 52;
    } else if (c == '+') {
      value = 62;
    } else if (c == '/') {
      value = 63;
    } else {
      return false;
    }
    accumulator = (accumulator << 6U) | static_cast<std::uint32_t>(value);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(
          static_cast<std::uint8_t>((accumulator >> bits) & 0xFFU));
    }
  }
  return true;
}

// The value a parameter element states. A file may leave a parameter without a
// value, which is `none` and not zero (qcore::project::property_value).
[[nodiscard]] project::property_value read_parameter_value(
    const xml_node& param, bool& decoded_ok) {
  decoded_ok = true;
  const xml_node* value_node = param.find_child("StartKeyframeValue");
  if (value_node == nullptr) {
    value_node = param.find_child("CurrentValue");
  }
  if (value_node == nullptr) {
    value_node = param.find_child("Value");
  }
  if (value_node == nullptr) {
    return project::property_value{};
  }

  const std::string* encoding = value_node->attr("Encoding");
  if (encoding != nullptr && *encoding == "base64") {
    project::blob_value blob;
    if (!decode_base64(value_node->text, blob.bytes)) {
      decoded_ok = false;
      return project::property_value{};
    }
    if (const std::string* hash = value_node->attr("BinaryHash");
        hash != nullptr) {
      blob.hash = *hash;
    }
    return project::property_value::blob(std::move(blob));
  }

  const std::string text = trim_ascii(value_node->text);
  if (text.empty()) {
    return project::property_value{};
  }
  if (text == "true" || text == "false") {
    return project::property_value::boolean(text == "true");
  }
  std::int64_t integer = 0;
  if (text.find('.') == std::string::npos && parse_i64(text, integer)) {
    return project::property_value::integer(integer);
  }
  double real = 0.0;
  if (parse_double(text, real)) {
    return project::property_value::real(real);
  }
  return project::property_value::text(text);
}

[[nodiscard]] bool attr_is_true(const xml_node& node,
                                std::string_view name) noexcept {
  const std::string* value = node.attr(name);
  return value != nullptr && (*value == "true" || *value == "1");
}

// A parameter element states its own stable id in ParameterID, which is the
// property's identity (ORDER 65 §4.3). A file states that id in two forms:
// as an attribute on the parameter element, and as a <ParameterID> child
// element. Both forms are read, so a real .prproj file and a document that
// states the attribute form produce the same properties. An element that
// states a control type but no id in either form cannot be keyed, so it is
// reported rather than given an invented id: a made-up id would collide with
// a real one in the same set.
//
// The position a file writes when a property is not animated: -100 hours in
// ticks. It is a position, not a keyframe, and a reader that kept it would
// turn every parameter in the file into a time-varying one.
//
// Time-varying rule (ORDER 65 item 4): a property is time-varying when the
// file marks IsTimeVarying true (attribute or child element), or when its
// StartKeyframe record or StartKeyframePosition states a position other
// than the sentinel above. A StartKeyframe whose position is the sentinel
// means not animated, however the record's value field reads.
inline constexpr std::int64_t kNoKeyframePosition = -91445760000000000LL;

// The ParameterID a parameter element states, in either form, or an empty
// string when it states none.
[[nodiscard]] std::string parameter_id_text(const xml_node& param) {
  if (const std::string* id = param.attr("ParameterID"); id != nullptr) {
    return *id;
  }
  return trim_ascii(param.child_text("ParameterID"));
}

// The first-keyframe position a parameter states, from its StartKeyframe
// record (position ticks first, then the value) or its StartKeyframePosition
// element. False when the parameter states neither in a parseable form.
[[nodiscard]] bool start_keyframe_position(const xml_node& param,
                                           std::int64_t& ticks) {
  const std::string start = trim_ascii(param.child_text("StartKeyframe"));
  if (!start.empty()) {
    const std::size_t comma = start.find(',');
    if (comma != std::string::npos &&
        parse_i64(trim_ascii(std::string_view(start).substr(0, comma)),
                  ticks)) {
      return true;
    }
  }
  const std::string position =
      trim_ascii(param.child_text("StartKeyframePosition"));
  return !position.empty() && parse_i64(position, ticks);
}

[[nodiscard]] bool parameter_is_time_varying(const xml_node& param) {
  if (attr_is_true(param, "IsTimeVarying") ||
      trim_ascii(param.child_text("IsTimeVarying")) == "true") {
    return true;
  }
  std::int64_t ticks = 0;
  return start_keyframe_position(param, ticks) &&
         ticks != kNoKeyframePosition;
}

// Builds one property on `target` from a parameter element whose identity
// has already been settled. A duplicate id, an undecodable value or a bad
// id is reported in `report` and the property is not kept.
void add_property(const xml_node& param, std::uint32_t id,
                  const std::string& location, project::object& target,
                  import_report& report,
                  std::vector<prproj_keyframe_track>& tracks) {
  project::property_def definition;
  definition.id = project::property_id{id};
  if (const std::string* control = param.attr("ParameterControlType");
      control != nullptr) {
    std::uint32_t parsed = 0;
    if (parse_u32(*control, parsed)) {
      definition.control = parsed;
    }
  } else {
    const std::string control_text = param.child_text("ParameterControlType");
    std::uint32_t parsed = 0;
    if (!control_text.empty() && parse_u32(control_text, parsed)) {
      definition.control = parsed;
    }
  }
  if (const std::string lower = param.child_text("LowerBound");
      !lower.empty()) {
    if (parse_double(lower, definition.bounds.lower)) {
      definition.bounds.has_lower = true;
    }
  }
  if (const std::string upper = param.child_text("UpperBound");
      !upper.empty()) {
    if (parse_double(upper, definition.bounds.upper)) {
      definition.bounds.has_upper = true;
    }
  }
  definition.units = param.child_text("UnitsString");
  definition.time_varying = parameter_is_time_varying(param);

  bool decoded_ok = false;
  project::property_value value = read_parameter_value(param, decoded_ok);
  if (!decoded_ok) {
    report.record_dropped(import_finding{
        .kind = "prproj_property_bad_blob",
        .location = location,
        .detail = "parameter value is not valid base64 and was not kept",
    });
    return;
  }

  const bool time_varying = definition.time_varying;
  const project::property_id property_key = definition.id;
  const auto inserted = target.properties.insert(std::move(definition),
                                                 std::move(value));
  if (!inserted.has_value()) {
    report.record_dropped(import_finding{
        .kind = "prproj_duplicate_property_id",
        .location = location,
        .detail = "parameter id " + std::to_string(id) +
                  " appears twice in one object; the second was not kept",
    });
    return;
  }

  if (!time_varying) {
    return;
  }
  // StartKeyframe states the first keyframe as one comma-separated record:
  // position ticks, value, then the fields this reader does not interpret.
  // The file states no interpolation code, so the track keeps the model's
  // hold, which is the vocabulary's own answer for an unknown code.
  project::keyframe_track track;
  const std::string start = trim_ascii(param.child_text("StartKeyframe"));
  bool have_key = false;
  if (!start.empty()) {
    std::string_view rest(start);
    const std::size_t comma = rest.find(',');
    if (comma != std::string_view::npos) {
      std::int64_t ticks = 0;
      const std::string ticks_text = trim_ascii(rest.substr(0, comma));
      rest.remove_prefix(comma + 1U);
      const std::size_t second = rest.find(',');
      const std::string value_text = trim_ascii(rest.substr(0, second));
      double real = 0.0;
      if (parse_i64(ticks_text, ticks) && parse_double(value_text, real) &&
          ticks != kNoKeyframePosition) {
        have_key = track
                       .insert(project::keyframe{
                           .ticks = ticks,
                           .value = project::property_value::real(real),
                           .mode = project::interpolation::hold,
                       })
                       .has_value();
      }
    }
  }
  if (!have_key) {
    const std::string position_text =
        trim_ascii(param.child_text("StartKeyframePosition"));
    const std::string value_text =
        trim_ascii(param.child_text("StartKeyframeValue"));
    std::int64_t ticks = 0;
    double real = 0.0;
    if (parse_i64(position_text, ticks) && parse_double(value_text, real) &&
        ticks != kNoKeyframePosition) {
      have_key = track
                     .insert(project::keyframe{
                         .ticks = ticks,
                         .value = project::property_value::real(real),
                         .mode = project::interpolation::hold,
                     })
                     .has_value();
    }
  }
  if (have_key) {
    tracks.push_back(prproj_keyframe_track{
        .object = 0,
        .property = property_key,
        .track = std::move(track),
    });
  }
}

void collect_object_properties(const xml_node& object_node,
                               const std::string& object_path,
                               project::object& target,
                               import_report& report,
                               std::vector<prproj_keyframe_track>& tracks) {
  // Parameters stated inline, as children of the object element itself.
  for (const xml_node& child : object_node.children) {
    const std::string id_text = parameter_id_text(child);
    if (id_text.empty()) {
      continue;
    }
    const std::string location = object_path + "/" + child.tag;
    std::uint32_t id = 0;
    if (!parse_u32(id_text, id)) {
      report.record_dropped(import_finding{
          .kind = "prproj_property_bad_id",
          .location = location,
          .detail = "parameter id '" + id_text + "' is not an unsigned integer",
      });
      continue;
    }
    add_property(child, id, location, target, report, tracks);
  }

}

struct model_walk_state {
  std::map<std::string, std::size_t> tags;
  std::vector<std::string> class_ids;
  std::unordered_set<std::string> seen_class_ids;
  std::vector<std::pair<bool, std::string>> references;
  std::size_t element_count = 0;
  std::size_t duplicate_object_ids = 0;
  // Clip objects seen anywhere, with the id the file states and the path it
  // sits at, and the track-item objects a <TrackItems> list names. Together
  // they say which clips sit on no timeline at all.
  std::vector<std::tuple<std::string, std::string, std::string>> clip_objects;
  std::vector<std::string> track_item_ids;
};

// One pass over the document. An object is any element that states an ObjectID
// or an ObjectUID, at any depth: this fixture states 819 numeric ids and 20
// GUIDs under <PremiereData>, and only 154 of those elements are first-level,
// so a reader that kept first-level elements alone would leave most references
// dangling.
void walk_model(const xml_node& node, const std::string& path,
                project::object_table::index owner, bool has_owner,
                prproj_model& model, model_walk_state& state,
                const std::unordered_map<std::uint32_t, const xml_node*>&
                    objects_by_id) {
  state.element_count += 1;
  state.tags[node.tag] += 1;

  if (const std::string* class_id_text = node.attr("ClassID");
      class_id_text != nullptr && !class_id_text->empty()) {
    if (state.seen_class_ids.insert(*class_id_text).second) {
      state.class_ids.push_back(*class_id_text);
    }
  }
  if (const std::string* ref = node.attr("ObjectRef"); ref != nullptr) {
    state.references.emplace_back(false, *ref);
  }
  if (const std::string* ref = node.attr("ObjectURef"); ref != nullptr) {
    state.references.emplace_back(true, *ref);
  }

  if (const std::string* encoding = node.attr("Encoding");
      encoding != nullptr && *encoding == "base64") {
    prproj_blob blob;
    blob.tag = node.tag;
    blob.location = path;
    blob.owner = owner;
    blob.has_owner = has_owner;
    const bool decoded = decode_base64(node.text, blob.value.bytes);
    if (const std::string* hash = node.attr("BinaryHash"); hash != nullptr) {
      blob.value.hash = *hash;
    }
    if (decoded) {
      model.blobs.push_back(std::move(blob));
    } else {
      model.timeline.report.record_dropped(import_finding{
          .kind = "prproj_opaque_blob_undecodable",
          .location = path,
          .detail = "base64 payload could not be decoded and was not kept",
      });
    }
  }

  // Content this model recognises but does not type, recorded rather than
  // silently dropped: a keyframe list on a parameter, and an empty <Sequence>
  // marker (four of them sit inside <SequenceSource> in a real file and are not
  // timelines).
  if (node.tag == "TrackItems") {
    for (const xml_node& entry : node.children) {
      if (const std::string* ref = entry.attr("ObjectRef"); ref != nullptr) {
        state.track_item_ids.push_back(*ref);
      }
    }
  }
  if (node.tag == "Keyframes" && !trim_ascii(node.text).empty()) {
    model.timeline.report.record_dropped(import_finding{
        .kind = "prproj_keyframes_not_modelled",
        .location = path,
        .detail = "keyframe list is not modelled; the preserved source keeps "
                  "it unchanged",
    });
  }
  if (node.tag == "Sequence" && node.children.empty()) {
    model.timeline.report.record_dropped(import_finding{
        .kind = "prproj_empty_sequence_marker",
        .location = path,
        .detail = "empty <Sequence> marker is not a timeline",
    });
  }

  project::object_table::index child_owner = owner;
  bool child_has_owner = has_owner;
  const std::string* number_text = node.attr("ObjectID");
  const std::string* guid_text = node.attr("ObjectUID");
  if (number_text != nullptr || guid_text != nullptr) {
    project::object value;
    bool has_number = false;
    bool has_guid = false;
    if (number_text != nullptr) {
      if (parse_u32(*number_text, value.number)) {
        has_number = true;
      } else {
        model.timeline.report.record_dropped(import_finding{
            .kind = "prproj_object_bad_id",
            .location = path,
            .detail = "ObjectID '" + *number_text +
                      "' is not an unsigned integer",
        });
      }
    }
    if (guid_text != nullptr) {
      const auto parsed = project::class_id::parse(*guid_text);
      if (parsed.has_value()) {
        value.guid = parsed.value();
        has_guid = true;
      } else {
        model.timeline.report.record_dropped(import_finding{
            .kind = "prproj_object_bad_guid",
            .location = path,
            .detail = "ObjectUID '" + *guid_text + "' is not a 16-byte GUID",
        });
      }
    }
    if (number_text != nullptr &&
        (node.tag == "VideoClip" || node.tag == "AudioClip")) {
      state.clip_objects.emplace_back(node.tag, *number_text, path);
    }
    if (const std::string* class_text = node.attr("ClassID");
        class_text != nullptr) {
      const auto parsed = project::class_id::parse(*class_text);
      if (parsed.has_value()) {
        value.type = parsed.value();
      } else {
        model.timeline.report.record_dropped(import_finding{
            .kind = "prproj_object_bad_class_id",
            .location = path,
            .detail = "ClassID '" + *class_text + "' is not a 16-byte GUID",
        });
      }
    }
    value.name = node.child_text("Name");
    std::vector<prproj_keyframe_track> object_tracks;
    collect_object_properties(node, path, value, model.timeline.report,
                              object_tracks);

    // Kept before the move: the duplicate path below resolves the row by
    // these ids, and `value` no longer holds them after add() takes it.
    const std::uint32_t object_number = value.number;
    const project::class_id object_guid = value.guid;
    const auto added = model.objects.add(std::move(value));
    if (added.has_value()) {
      const project::object_table::index row = added.value();
      for (prproj_keyframe_track& track : object_tracks) {
        track.object = row;
        model.keyframe_tracks.push_back(std::move(track));
      }
      if (has_number && has_guid) {
        model.dual_objects += 1;
      } else if (has_number) {
        model.numeric_objects += 1;
      } else {
        model.guid_objects += 1;
      }
      child_owner = row;
      child_has_owner = true;
    } else {
      // The table keeps one row per id. The fixture states 135 ids twice, so a
      // duplicate is data, not corruption: the first row wins and the count is
      // reported once below. The duplicate occurrence still sits inside that
      // row's object for ownership purposes: a <Params> list under a repeated
      // ObjectID (the fixture's StereoToStereoPanProcessor 89 is one) states
      // properties of the row the table already holds, so the walk resolves
      // the id to its row and keeps descending as that row's owner.
      state.duplicate_object_ids += 1;
      if (has_number) {
        if (const auto row = model.objects.resolve(
                project::object_ref::numeric_ref(object_number));
            row.has_value()) {
          child_owner = row.value();
          child_has_owner = true;
        }
      } else if (has_guid) {
        if (const auto row = model.objects.resolve(
                project::object_ref::guid_ref(object_guid));
            row.has_value()) {
          child_owner = row.value();
          child_has_owner = true;
        }
      }
    }
  }

  // Parameters stated as objects of their own: a component lists them under
  // <Params> as <Param Index="n" ObjectRef="m"/> and the referenced element
  // (an AudioComponentParam in the fixture) carries the parameter's fields.
  // The <Params> list sits under elements that state no ObjectID of their
  // own (Component, AudioComponent), so the properties belong to the
  // nearest owning object the walk is inside. The property's identity is
  // the ParameterID the parameter element states when it states one; the
  // fixture's parameter elements state none, and there the identity is the
  // Index the file itself states for that slot in the component's parameter
  // list, which is file data, not an invented id.
  if (node.tag == "Params" && child_has_owner) {
    for (const xml_node& param_ref : node.children) {
      if (param_ref.tag != "Param") {
        continue;
      }
      const std::string location = path + "/Param";
      const std::string* ref_text = param_ref.attr("ObjectRef");
      std::uint32_t ref = 0;
      if (ref_text == nullptr || !parse_u32(*ref_text, ref)) {
        continue;
      }
      const auto found = objects_by_id.find(ref);
      if (found == objects_by_id.end()) {
        continue;
      }
      const xml_node& param = *found->second;
      const std::string id_text = parameter_id_text(param);
      std::uint32_t id = 0;
      if (!id_text.empty()) {
        if (!parse_u32(id_text, id)) {
          model.timeline.report.record_dropped(import_finding{
              .kind = "prproj_property_bad_id",
              .location = location,
              .detail = "parameter id '" + id_text +
                        "' is not an unsigned integer",
          });
          continue;
        }
      } else if (const std::string* index_text = param_ref.attr("Index");
                 index_text == nullptr || !parse_u32(*index_text, id)) {
        model.timeline.report.record_dropped(import_finding{
            .kind = "prproj_property_no_id",
            .location = location,
            .detail = "parameter object " + *ref_text +
                      " states no ParameterID and its Param slot states no "
                      "Index, so the property cannot be keyed",
        });
        continue;
      }
      std::vector<prproj_keyframe_track> param_tracks;
      add_property(param, id, location, model.objects.at(child_owner),
                   model.timeline.report, param_tracks);
      for (prproj_keyframe_track& track : param_tracks) {
        track.object = child_owner;
        model.keyframe_tracks.push_back(std::move(track));
      }
    }
  }

  for (const xml_node& child : node.children) {
    walk_model(child, path + "/" + child.tag, child_owner, child_has_owner,
               model, state, objects_by_id);
  }
}

// Builds the project model from a parsed <PremiereData> root. Every element the
// model does not keep ends up in timeline.report.dropped with its tag and its
// location.
void build_prproj_model(const xml_node& root, prproj_model& model) {
  // First occurrence of each numeric ObjectID, so a <Param ObjectRef> can be
  // resolved to the parameter element it names. First wins, matching the
  // object table's own duplicate rule.
  std::unordered_map<std::uint32_t, const xml_node*> objects_by_id;
  std::vector<const xml_node*> pending{&root};
  while (!pending.empty()) {
    const xml_node* node = pending.back();
    pending.pop_back();
    if (const std::string* number_text = node->attr("ObjectID");
        number_text != nullptr) {
      std::uint32_t number = 0;
      if (parse_u32(*number_text, number)) {
        objects_by_id.emplace(number, node);
      }
    }
    for (const xml_node& child : node->children) {
      pending.push_back(&child);
    }
  }

  model_walk_state state;
  walk_model(root, "PremiereData", 0, false, model, state, objects_by_id);

  model.element_count = state.element_count > 0 ? state.element_count - 1U : 0U;
  model.class_ids = std::move(state.class_ids);
  model.tag_counts.assign(state.tags.begin(), state.tags.end());
  model.reference_count = state.references.size();

  if (!state.clip_objects.empty() && !state.track_item_ids.empty()) {
    // Everything reachable from a track item is on a timeline. Anything else
    // is a clip the file states but no timeline shows: Premiere keeps them in
    // the project, this model has no place for them, and the preserved source
    // carries them unchanged. Saying so is the difference between a documented
    // gap and a silent one.
    std::unordered_set<std::uint32_t> reachable;
    std::vector<std::pair<std::uint32_t, int>> worklist;
    for (const std::string& id_text : state.track_item_ids) {
      std::uint32_t id = 0;
      if (parse_u32(id_text, id) && reachable.insert(id).second) {
        worklist.emplace_back(id, 0);
      }
    }
    while (!worklist.empty()) {
      const auto [id, depth] = worklist.back();
      worklist.pop_back();
      if (depth >= 4) {
        continue;
      }
      const auto it = objects_by_id.find(id);
      if (it == objects_by_id.end()) {
        continue;
      }
      std::vector<const xml_node*> stack{it->second};
      while (!stack.empty()) {
        const xml_node* node = stack.back();
        stack.pop_back();
        if (const std::string* ref = node->attr("ObjectRef"); ref != nullptr) {
          std::uint32_t next = 0;
          if (parse_u32(*ref, next) && reachable.insert(next).second) {
            worklist.emplace_back(next, depth + 1);
          }
        }
        for (const xml_node& child : node->children) {
          stack.push_back(&child);
        }
      }
    }

    std::size_t off_timeline = 0;
    std::string examples;
    for (const auto& [tag, id, path] : state.clip_objects) {
      std::uint32_t number = 0;
      if (!parse_u32(id, number) || reachable.count(number) != 0U) {
        continue;
      }
      ++off_timeline;
      if (examples.size() < 200) {
        if (!examples.empty()) {
          examples += ", ";
        }
        examples += path;
      }
    }
    if (off_timeline > 0) {
      model.timeline.report.record_dropped(import_finding{
          .kind = "prproj_offtimeline_clip",
          .location = "PremiereData",
          .detail = std::to_string(off_timeline) +
                    " VideoClip/AudioClip object(s) are reachable from no track "
                    "item, so no timeline shows them and this model does not "
                    "keep them; the preserved source carries them unchanged. "
                    "First: " + examples,
      });
    }
  }

  if (state.duplicate_object_ids > 0) {
    model.timeline.report.record_dropped(import_finding{
        .kind = "prproj_duplicate_object_id",
        .location = "PremiereData",
        .detail = std::to_string(state.duplicate_object_ids) +
                  " elements state an ObjectID the table already holds; the "
                  "first row for each id was kept",
    });
  }

  for (const auto& [is_guid, text] : state.references) {
    project::object_ref reference;
    if (is_guid) {
      const auto parsed = project::class_id::parse(text);
      if (!parsed.has_value()) {
        model.unresolved_references += 1;
        continue;
      }
      reference = project::object_ref::guid_ref(parsed.value());
    } else {
      std::uint32_t number = 0;
      if (!parse_u32(text, number)) {
        model.unresolved_references += 1;
        continue;
      }
      reference = project::object_ref::numeric_ref(number);
    }
    if (!model.objects.resolve(reference).has_value()) {
      model.unresolved_references += 1;
    }
  }
}

}  // namespace

qcore::result<prproj_model> read_prproj_model_xml(std::string_view xml) {
  const auto parsed_xml = parse_xml(xml);
  if (!parsed_xml.has_value()) {
    return qcore::result<prproj_model>::err(parsed_xml.error());
  }
  const xml_node& root = parsed_xml.value();
  if (root.tag != "PremiereData") {
    return qcore::result<prproj_model>::err(make_error(
        errors::kMalformedXml,
        "prproj: expected root <PremiereData>, got <" + root.tag + ">"));
  }
  const std::string* version = root.attr("Version");
  if (version == nullptr || version->empty()) {
    return qcore::result<prproj_model>::err(make_error(
        errors::kMissingField,
        "prproj: <PremiereData> missing Version attribute"));
  }
  std::int64_t version_number = 0;
  if (!parse_i64(*version, version_number) ||
      version_number < static_cast<std::int64_t>(kMinSupportedPrprojVersion)) {
    return qcore::result<prproj_model>::err(make_error(
        errors::kUnsupportedVersion,
        "prproj: PremiereData Version '" + *version +
            "' is below the oldest version this reader understands (" +
            std::to_string(kMinSupportedPrprojVersion) + ")"));
  }

  prproj_model model;
  model.timeline.source_format = "prproj";
  model.timeline.source_version = *version;
  if (static_cast<std::uint32_t>(version_number) > kMaxSupportedPrprojVersion) {
    model.timeline.report.record_dropped(import_finding{
        .kind = "prproj_newer_version",
        .location = "PremiereData",
        .detail = "PremiereData Version " + *version +
                  " is newer than the version this reader was written against (" +
                  std::to_string(kMaxSupportedPrprojVersion) +
                  "); known elements were parsed and everything else is "
                  "carried unchanged in the preserved source",
    });
  }
  build_prproj_model(root, model);
  return qcore::result<prproj_model>::ok(std::move(model));
}

qcore::result<prproj_model> read_prproj_model(
    std::span<const std::uint8_t> gzip_bytes) {
  const auto xml_string = gunzip_verified(gzip_bytes);
  if (!xml_string.has_value()) {
    return qcore::result<prproj_model>::err(xml_string.error());
  }
  auto model_result = read_prproj_model_xml(xml_string.value());
  if (!model_result.has_value()) {
    return qcore::result<prproj_model>::err(model_result.error());
  }
  // The flat timeline view is the existing reader's, unchanged, so this change
  // does not touch the audited path. Two passes over an inflated payload of at
  // most kMaxPrprojUncompressedBytes is the cost of keeping that path intact
  // in the same change; the model is what item 4 adds.
  const auto timeline = read_prproj(gzip_bytes);
  if (!timeline.has_value()) {
    return qcore::result<prproj_model>::err(timeline.error());
  }
  prproj_model model = std::move(model_result).value();
  // The model pass's own findings survive the flat view replacing `timeline`;
  // they describe what the model could not type, which the flat reader never
  // looks at.
  std::vector<import_finding> model_findings =
      std::move(model.timeline.report.dropped);
  model.timeline = timeline.value();
  for (import_finding& finding : model_findings) {
    model.timeline.report.record_dropped(std::move(finding));
  }
  return qcore::result<prproj_model>::ok(std::move(model));
}

}  // namespace qcore::interchange
