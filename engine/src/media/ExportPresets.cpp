// Draft Core (EffectDraft Space) - export presets: the settings of one export, kept under a name in a .fdpreset
// file, listed with the export matrix's own answer for this build and this machine.
//
// The file is plain JSON so a person can read it, and it carries its own `type` and `version` so a file that is not
// a preset, or one from a newer build, is refused by what it says instead of being half-read. Nothing in it belongs
// to the machine that wrote it: no output path, no range, no sequence.
#include "qd/media/ExportPresets.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/SafeFile.h"
#include "qd/media/ExportFormats.h"

namespace qd {
namespace {

namespace fs = std::filesystem;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool endsWithPresetExtension(const std::string& name) {
    const std::string ext = lower(kExportPresetExtension);
    if (name.size() < ext.size()) return false;
    return lower(name.substr(name.size() - ext.size())) == ext;
}

// The matrix's answer for a preset: does this build, on this machine, write these settings now - and if not, the
// sentence a person reads. The profile and the sound coding are checked against the row's own lists, which is the
// same rule qd_export_run applies, so the list cannot offer a preset the export would refuse.
void applyAvailability(ExportPreset& preset) {
    const ExportFormat* f = findExportFormat(preset.format);
    if (!f) {
        preset.available = false;
        preset.reason = "this build has no export format called '" + preset.format + "'";
        preset.formatLabel = preset.format;
        return;
    }
    preset.formatLabel = f->label;
    preset.available = f->available;
    preset.reason = f->reason;
    if (!preset.available) return;
    if (!preset.profile.empty() &&
        std::find(f->profiles.begin(), f->profiles.end(), preset.profile) == f->profiles.end()) {
        preset.available = false;
        preset.reason = f->label + " has no " + preset.profile + " profile";
        if (!f->profiles.empty()) {
            preset.reason += "; it offers ";
            for (size_t i = 0; i < f->profiles.size(); ++i) {
                if (i) preset.reason += ", ";
                preset.reason += f->profiles[i];
            }
        }
        return;
    }
    if (!preset.audioCodec.empty()) {
        const auto& options = f->audioOptions;
        const bool allowed = std::any_of(options.begin(), options.end(),
                                         [&](const ExportAudioOption& a) { return a.codec == preset.audioCodec; });
        if (!allowed) {
            preset.available = false;
            preset.reason = f->label + " does not take " + preset.audioCodec + " sound";
        }
    }
}

Json toJson(const ExportPreset& preset) {
    Json j = Json::object();
    j["type"] = Json(kExportPresetType);
    j["version"] = Json(kExportPresetVersion);
    j["name"] = Json(preset.name);
    j["format"] = Json(preset.format);
    j["profile"] = Json(preset.profile);
    j["crf"] = Json(preset.crf);
    j["hardware"] = Json(preset.hardware);
    j["audioCodec"] = Json(preset.audioCodec);
    j["audioBitrate"] = Json(preset.audioBitrate);
    j["bitDepth"] = Json(preset.bitDepth);
    return j;
}

std::string stemOf(const std::string& fileName) {
    const std::string::size_type dot = fileName.rfind('.');
    return dot == std::string::npos ? fileName : fileName.substr(0, dot);
}

} // namespace

std::string exportPresetFileStem(const std::string& name) {
    std::string out;
    bool dash = false;
    for (const char raw : name) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (std::isalnum(c)) {
            out += static_cast<char>(std::tolower(c));
            dash = false;
        } else if (!out.empty() && !dash) {
            out += '-';
            dash = true;
        }
        if (out.size() >= 64) break;
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

ExportPreset exportPresetFromRequest(const std::string& name, const ExportJobRequest& req) {
    ExportPreset preset;
    preset.name = name;
    preset.format = req.format.empty() ? "h264-mp4" : req.format;
    preset.profile = req.profile;
    preset.crf = req.crf;
    preset.hardware = req.hardware;
    preset.audioCodec = req.audioCodec;
    preset.audioBitrate = req.audioBitrate;
    preset.bitDepth = req.bitDepth;
    applyAvailability(preset);
    return preset;
}

void exportPresetApply(const ExportPreset& preset, ExportJobRequest* req) {
    if (!req) return;
    req->format = preset.format;
    req->profile = preset.profile;
    req->crf = preset.crf;
    req->hardware = preset.hardware;
    req->audioCodec = preset.audioCodec;
    req->audioBitrate = preset.audioBitrate;
    req->bitDepth = preset.bitDepth;
}

Result<ExportPreset> readExportPreset(const std::string& path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) return makeError("cannot open " + path);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    auto parsed = Json::parse(buffer.str());
    if (!parsed) return makeError(path + ": " + parsed.error().message);
    const Json& j = *parsed;
    if (!j.isObject()) return makeError(path + " is not an export preset");
    const std::string type = j.at("type").asString();
    if (type != kExportPresetType) {
        return makeError(path + " is not an export preset (its type is '" + type + "')");
    }
    const int64_t version = j.at("version").asInt(kExportPresetVersion);
    if (version > kExportPresetVersion) {
        return makeError(path + " comes from a newer build (preset version " + std::to_string(version) + ", this build reads " +
                         std::to_string(kExportPresetVersion) + ")");
    }
    ExportPreset preset;
    preset.path = path;
    preset.name = j.at("name").asString();
    if (preset.name.empty()) preset.name = stemOf(fs::path(pathFromUtf8(path)).filename().string());
    preset.format = j.at("format").asString();
    if (preset.format.empty()) preset.format = "h264-mp4";
    preset.profile = j.at("profile").asString();
    preset.crf = static_cast<int>(j.at("crf").asInt(0));
    preset.hardware = j.at("hardware").asBool(true);
    preset.audioCodec = j.at("audioCodec").asString();
    preset.audioBitrate = static_cast<int>(j.at("audioBitrate").asInt(0));
    preset.bitDepth = static_cast<int>(j.at("bitDepth").asInt(0));
    applyAvailability(preset);
    return preset;
}

Result<std::string> saveExportPreset(const std::string& dir, const ExportPreset& preset) {
    if (dir.empty()) return makeError("presets: no folder");
    const std::string stem = exportPresetFileStem(preset.name);
    if (stem.empty()) return makeError("presets: '" + preset.name + "' has no name a file can be called");
    if (!findExportFormat(preset.format.empty() ? "h264-mp4" : preset.format)) {
        return makeError("presets: this build has no export format called '" + preset.format + "'");
    }
    std::error_code ec;
    fs::create_directories(pathFromUtf8(dir), ec);
    if (ec) return makeError("presets: cannot create " + dir + ": " + ec.message());
    const std::string target = (pathFromUtf8(dir) / (stem + kExportPresetExtension)).string();
    ExportPreset written = preset;
    if (written.name.empty()) written.name = stem;
    const auto saved = writeFileAtomic(target, toJson(written).dump(2) + "\n");
    if (!saved) return makeError("presets: " + saved.error().message);
    return target;
}

std::vector<ExportPreset> listExportPresets(const std::string& dir) {
    std::vector<ExportPreset> presets;
    if (dir.empty()) return presets;
    std::error_code ec;
    if (!fs::exists(pathFromUtf8(dir), ec)) return presets;
    std::vector<std::string> files;
    for (fs::directory_iterator it(pathFromUtf8(dir), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string name = it->path().filename().string();
        if (endsWithPresetExtension(name)) files.push_back(it->path().string());
    }
    std::sort(files.begin(), files.end());
    for (const std::string& file : files) {
        auto read = readExportPreset(file);
        if (read) {
            presets.push_back(*read);
            continue;
        }
        // A file that cannot be read is listed with its reason: a person sees a preset that needs fixing instead of
        // a preset that quietly vanished from the list.
        ExportPreset broken;
        broken.name = stemOf(fs::path(pathFromUtf8(file)).filename().string());
        broken.path = file;
        broken.available = false;
        broken.reason = read.error().message;
        presets.push_back(broken);
    }
    std::stable_sort(presets.begin(), presets.end(),
                     [](const ExportPreset& a, const ExportPreset& b) { return lower(a.name) < lower(b.name); });
    return presets;
}

Result<std::string> importExportPreset(const std::string& dir, const std::string& source) {
    if (dir.empty()) return makeError("presets: no folder");
    auto read = readExportPreset(source);
    if (!read) return makeError(read.error().message);
    std::error_code ec;
    fs::create_directories(pathFromUtf8(dir), ec);
    if (ec) return makeError("presets: cannot create " + dir + ": " + ec.message());
    const std::string stem = exportPresetFileStem(read->name);
    if (stem.empty()) return makeError("presets: " + source + " has no name a file can be called");
    // A free file name, so importing a preset twice, or one whose name is taken by different settings, adds a copy
    // instead of replacing what is already there.
    std::string target = (pathFromUtf8(dir) / (stem + kExportPresetExtension)).string();
    for (int n = 2; fs::exists(pathFromUtf8(target), ec) && n < 1000; ++n) {
        target = (pathFromUtf8(dir) / (stem + "-" + std::to_string(n) + kExportPresetExtension)).string();
    }
    fs::copy_file(pathFromUtf8(source), pathFromUtf8(target), fs::copy_options::overwrite_existing, ec);
    if (ec) return makeError("presets: cannot copy " + source + " to " + target + ": " + ec.message());
    return target;
}

Result<std::string> exportExportPreset(const std::string& dir, const std::string& name, const std::string& dest) {
    if (dest.empty()) return makeError("presets: no destination file");
    const std::string stem = exportPresetFileStem(name);
    if (stem.empty()) return makeError("presets: '" + name + "' has no name a file can be called");
    const std::string source = (pathFromUtf8(dir) / (stem + kExportPresetExtension)).string();
    if (!fs::exists(pathFromUtf8(source))) return makeError("presets: no preset called '" + name + "' in " + dir);
    std::error_code ec;
    const fs::path parent = pathFromUtf8(dest).parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    fs::copy_file(pathFromUtf8(source), pathFromUtf8(dest), fs::copy_options::overwrite_existing, ec);
    if (ec) return makeError("presets: cannot write " + dest + ": " + ec.message());
    return dest;
}

std::string exportPresetsJson(const std::string& dir) {
    Json root = Json::object();
    root["dir"] = Json(dir);
    Json rows = Json::array();
    for (const ExportPreset& preset : listExportPresets(dir)) {
        Json row = Json::object();
        row["name"] = Json(preset.name);
        row["format"] = Json(preset.format);
        row["formatLabel"] = Json(preset.formatLabel);
        row["profile"] = Json(preset.profile);
        row["crf"] = Json(preset.crf);
        row["hardware"] = Json(preset.hardware);
        row["audioCodec"] = Json(preset.audioCodec);
        row["audioBitrate"] = Json(preset.audioBitrate);
        row["bitDepth"] = Json(preset.bitDepth);
        row["available"] = Json(preset.available);
        row["reason"] = Json(preset.reason);
        row["path"] = Json(preset.path);
        rows.push(std::move(row));
    }
    root["presets"] = std::move(rows);
    return root.dump(2);
}

} // namespace qd
