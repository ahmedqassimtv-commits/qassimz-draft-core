// qcore::interchange::model — integer-tick timeline document model and
// explicit loss/drop reporting (ORDER 64 Stages 9-12).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "qcore/media/time.hpp"

namespace qcore::interchange {

// The tick base moved to engine/qcore-media (ORDER 65 item 1): there is one
// definition in the tree now, qcore::media::kTicksPerSecond, and this is a
// using-declaration for the old name so every caller here compiles unchanged.
// This module migrates onto the qcore-project model and its media types in
// ORDER 65 item 4, which removes the rest of the local time arithmetic below.
using qcore::media::kTicksPerSecond;

struct rational_rate {
  std::int64_t num = 24;
  std::int64_t den = 1;

  bool operator==(const rational_rate& other) const = default;
};

// Frames to ticks. This module keeps its own rate type and hands the
// arithmetic to qcore::media, which owns the one definition of the tick base:
// the conversion is exact for a long timeline and refuses, rather than
// returning a plausible tick, when the count does not fit in int64 or the rate
// has no meaning.
[[nodiscard]] inline qcore::result<std::int64_t> frames_to_ticks(
    std::int64_t frames, rational_rate rate) {
  return qcore::media::frames_to_ticks(
      frames, qcore::media::rational_rate{rate.num, rate.den});
}

[[nodiscard]] inline std::int64_t ticks_to_frames(std::int64_t ticks,
                                                  rational_rate rate) noexcept {
  if (rate.num <= 0 || rate.den <= 0) {
    return 0;
  }
  const std::int64_t ticks_per_frame = (kTicksPerSecond * rate.den) / rate.num;
  if (ticks_per_frame <= 0) {
    return 0;
  }
  return ticks / ticks_per_frame;
}

struct media_ref {
  std::string id;
  std::string name;
  std::string path;
  std::int64_t duration_ticks = 0;
  // What the file itself says about this item's availability. A report that
  // probed only the filesystem would call a project's own offline marker news,
  // and would call generated media missing.
  bool offline_stated = false;
  bool proxy_stated = false;
  bool render_stated = false;
  // What the file holds, when the caller knows it (a fresh .prproj needs it: Premiere builds a master clip per
  // stream). audio_channels 0 = not known; the writer then assumes stereo, the common case.
  bool has_video = true;
  bool has_audio = true;
  std::uint32_t audio_channels = 0;
  // Stream details Premiere reads from the project instead of probing the file (without them it shows the clip at
  // 0 fps and never loads it). 0 = not known; the writer then uses the first sequence's frame rate and size and 48 kHz.
  std::int64_t video_frame_ticks = 0;  // Premiere ticks per frame
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t audio_sample_rate = 0;

  bool operator==(const media_ref& other) const = default;
};

// What a media item's availability turned out to be. `unchecked` is what a
// project says before report_media_availability() has run; the rest are that
// pass's answers.
enum class media_availability : std::uint8_t {
  unchecked = 0,
  present = 1,
  missing = 2,
  // Media the project generates rather than reads: black video, a graphic, a
  // title, a colour matte. Its FilePath is a packed FourCC, not a file.
  generated = 3,
  // The item states no path at all.
  no_path = 4,
  // The project already states the item offline: the user knows, and this
  // report is not the place to tell them again as if it were new.
  stated_offline = 5,
};

struct media_status {
  std::string media_id;
  std::string name;
  std::string path;
  media_availability state = media_availability::unchecked;
  // For generated media: the four characters the packed value decodes to
  // ("Blak", "Grap") and the label this reader resolves them to. Empty
  // otherwise.
  std::string generated_type;
  std::string generated_label;
  bool proxy_stated = false;
  bool render_stated = false;
};

struct effect_param_ref {
  std::string name;
  double value = 0.0;
  // The parameter id the source file states for this parameter (Premiere's
  // own ParameterID), when it states one. It is the parameter's identity: a
  // component can carry two parameters with the same display name, and a
  // writer that matched on `name` would write one parameter's value into the
  // other. Empty means the file stated no id, and a writer must then leave the
  // parameter alone rather than guess.
  std::string parameter_id;

  bool operator==(const effect_param_ref& other) const = default;
};

struct effect_ref {
  std::string id;
  std::string name;
  bool enabled = true;
  std::vector<effect_param_ref> numeric_params;

  bool operator==(const effect_ref& other) const = default;
};

struct marker {
  std::string name;
  std::int64_t position_ticks = 0;
  std::int64_t duration_ticks = 0;
  std::string comment;

  bool operator==(const marker& other) const = default;
};

struct transition_ref {
  std::string name;
  std::int64_t start_ticks = 0;
  std::int64_t duration_ticks = 0;
  // Where the cut sits inside the transition, from its start (Premiere's Alignment): 0 = the transition starts at
  // the cut, duration_ticks / 2 = centred on it, duration_ticks = it ends at the cut.
  std::int64_t cut_offset_ticks = 0;

  bool operator==(const transition_ref& other) const = default;
};

// A clip's motion and opacity, the two components every Premiere clip carries as its intrinsic Motion (component
// id 1) and Opacity (component id 2). Units are the engine's: position and anchor in pixels from the centre of the
// frame, scale as a multiplier (1 = 100%), rotation in degrees, opacity 0..1. The writer turns them into what
// Premiere stores: position and anchor as fractions of the frame with 0.5 at the centre, scale and opacity as
// percentages.
struct motion_values {
  double pos_x = 0;
  double pos_y = 0;
  double scale_x = 1;
  double scale_y = 1;
  double rotation = 0;
  double anchor_x = 0;
  double anchor_y = 0;
  double opacity = 1;
  // Premiere's own blend-mode number; 18 is Normal, measured on a project Premiere 2025 saved. Only Normal is
  // written: the other numbers are not known here, and a guessed one would change the look of the clip.
  int blend = 18;
  // Any of the values above is keyframed. The writer writes the first value and the caller reports the animation.
  bool animated = false;

  bool motion_is_default() const {
    return pos_x == 0 && pos_y == 0 && scale_x == 1 && scale_y == 1 && rotation == 0 && anchor_x == 0 &&
           anchor_y == 0;
  }
  bool opacity_is_default() const { return opacity == 1; }

  bool operator==(const motion_values& other) const = default;
};

struct clip_item {
  std::string id;
  std::string name;
  std::string media_id;
  std::int64_t start_ticks = 0;
  std::int64_t end_ticks = 0;
  std::int64_t in_ticks = 0;
  std::int64_t out_ticks = 0;
  std::vector<effect_ref> effects;
  // Optional serialized qcore-color JSON preset attached to this clip (e.g.
  // mapped from Premiere Lumetri Color or authored natively in .qdproj).
  std::string color_preset_json;
  // Clips with the same non-zero group are linked (the video and audio of one shot move together).
  std::uint32_t link_group = 0;
  // Motion and opacity. A clip whose motion is_default() gets Premiere's <DefaultMotion> marker instead of a
  // Motion component, and the same for opacity.
  motion_values motion;

  bool operator==(const clip_item& other) const = default;
};

enum class track_kind : std::uint8_t {
  video = 0,
  audio = 1,
};

struct track {
  track_kind kind = track_kind::video;
  std::uint32_t index = 0;
  std::string name;
  std::vector<clip_item> clips;
  std::vector<transition_ref> transitions;
  std::string id;

  bool operator==(const track& other) const = default;
};

struct sequence {
  std::string id;
  std::string name;
  rational_rate fps{24, 1};
  std::int64_t duration_ticks = 0;
  std::vector<track> tracks;
  std::vector<marker> markers;
  // Frame size of the sequence (a fresh .prproj states it on the video track group).
  std::uint32_t frame_width = 1920;
  std::uint32_t frame_height = 1080;

  bool operator==(const sequence& other) const = default;
};

struct bin {
  std::string id;
  std::string name;
  std::vector<std::string> item_ids;

  bool operator==(const bin& other) const = default;
};

struct import_finding {
  std::string kind;
  std::string location;
  std::string detail;

  bool operator==(const import_finding& other) const = default;
};

struct import_report {
  std::size_t understood_count = 0;
  std::vector<import_finding> dropped;
  // One row per media item, filled by report_media_availability(). Decision 3:
  // missing media is reported here and never fails the open.
  std::vector<media_status> media;

  void record_understood() noexcept { understood_count += 1; }
  void record_dropped(import_finding finding) {
    dropped.push_back(std::move(finding));
  }
};

struct timeline_project {
  std::string name;
  std::string source_format;
  std::string source_version;
  std::vector<bin> bins;
  std::vector<media_ref> media;
  std::vector<sequence> sequences;
  std::vector<std::string> lut_paths;
  // Project-level serialized qcore-color JSON presets stored in .qdproj.
  std::vector<std::string> color_presets_json;
  // When loaded from a .prproj file, retains the original uncompressed XML so
  // write_prproj() can splice edits into it without losing opaque Premiere
  // classes or base64 blobs, or any byte the model does not own.
  std::string preserved_prproj_xml;
  // The gzip container the file arrived in. A save with no edits writes these
  // bytes back unchanged, so opening a project and saving it untouched returns
  // the identical file, container and all.
  std::vector<std::uint8_t> preserved_prproj_gzip;
  // Objects the document no longer holds, by the ObjectID or ObjectUID the
  // file states for them. Deletion is expressed here before the writer exists:
  // write_prproj() drops the element's span and leaves every other byte alone.
  std::vector<std::string> removed_object_ids;
  import_report report;
};

}  // namespace qcore::interchange
