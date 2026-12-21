#pragma once
// Draft Core (EffectDraft Space) - export settings a person keeps under a name and hands to another machine.
//
// A preset is one `.fdpreset` file: the settings of one export (the format row from exportFormats(), the profile,
// the quality, whether the GPU encodes, the sound coding and its rate, and a still's bit depth) and nothing that
// only makes sense where it was written - no output path, no range, no sequence. The list a page shows is built
// here, and every row carries the export matrix's own answer for this build and this machine: a preset naming a
// format this copy cannot write, a profile the coding does not have, or a sound coding the container refuses, is
// listed with `available` false and the reason in words a person reads - never dropped, and never offered and then
// failed at the muxer.
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/media/ExportQueue.h"

namespace qd {

// The extension every preset file carries. It is registered with the installer and listed in check_dist.
inline constexpr const char* kExportPresetExtension = ".fdpreset";
// The `type` field inside the file, so a file that is not a preset is refused by what it says it is.
inline constexpr const char* kExportPresetType = "fdpreset";
// The format version this build writes and the newest it reads. A newer file is refused with its number, not
// half-read.
inline constexpr int kExportPresetVersion = 1;

struct ExportPreset {
    std::string name;          // what the person called it ("YouTube 1080p")
    std::string format = "h264-mp4";  // an id from exportFormats()
    std::string formatLabel;   // the matrix row's own words, filled in when the file is read
    std::string profile;       // ProRes / DNxHR profile ("" = the format's own)
    int crf = 0;               // quality 0..51 (0 = the format's own, which is 20)
    bool hardware = true;      // let the GPU encode when this machine has an encoder
    std::string audioCodec;    // "" = the format's own sound
    int audioBitrate = 0;      // 0 = the format's own rate
    int bitDepth = 0;          // stills: 0 = the format's own (8, or 16 for PNG and TIFF)
    bool available = true;     // can this build and this machine write it now?
    std::string reason;        // why not, in words a person reads ("" when it can)
    std::string path;          // the file it was read from ("" for one not yet saved)
};

// The settings of `req` as a preset called `name`. The output path, the base name and the range stay with the
// export: a preset is the settings a person reuses, not the file they happen to be writing.
ExportPreset exportPresetFromRequest(const std::string& name, const ExportJobRequest& req);

// Put a preset's settings onto a request, leaving its path, name and range alone.
void exportPresetApply(const ExportPreset& preset, ExportJobRequest* req);

// The name as a file name: letters, digits and single dashes, lower case, at most 64 characters. Empty when the
// name has nothing a file can be called.
std::string exportPresetFileStem(const std::string& name);

// Read one file. Refuses - with the reason - a file that cannot be read, is not JSON, is not a preset (its `type`),
// or comes from a newer version. A preset whose settings this build cannot write is still a preset: it is read,
// and carries available = false with the reason.
Result<ExportPreset> readExportPreset(const std::string& path);

// Write `<dir>/<stem>.fdpreset`, replacing a file of the same name. Returns the file written. Refuses a name with
// nothing to call a file, a format this build does not have, and a folder it cannot create.
Result<std::string> saveExportPreset(const std::string& dir, const ExportPreset& preset);

// Every `.fdpreset` in `dir`, sorted by the name inside the file and then by file name. A file that cannot be read
// is listed with available = false and its reason, so a person sees a broken preset instead of a short list. A
// folder that does not exist is an empty list, not an error.
std::vector<ExportPreset> listExportPresets(const std::string& dir);

// Copy a preset file into `dir` (an import from another machine), refusing a file that is not a preset. The copy
// keeps the name inside the file, and takes a free file name if one is taken.
Result<std::string> importExportPreset(const std::string& dir, const std::string& source);

// Copy the preset called `name` in `dir` out to `dest` (an export to another machine). Refuses an unknown name.
Result<std::string> exportExportPreset(const std::string& dir, const std::string& name, const std::string& dest);

// The list as the program shows it:
// {"dir":"...","presets":[{"name","format","formatLabel","profile","crf","hardware","audioCodec","audioBitrate",
//  "bitDepth","available","reason","path"}]}
std::string exportPresetsJson(const std::string& dir);

} // namespace qd
