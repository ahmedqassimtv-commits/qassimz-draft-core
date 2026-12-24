// Draft Core engine (EffectDraft Suite) - the effect contract: rectangles, frame leases, manifests.
#include "qd/core/Loading.h"
#include "qd/fx/Effect.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

#include "qd/core/Json.h"

namespace qd::fx {
namespace {

std::string trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

// An effect id becomes a folder name and a project-file key, so it may hold only what both can carry.
bool validId(const std::string& id) {
    if (id.empty() || id.size() > 96) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

bool parseControl(const std::string& name, ParameterControl& out) {
    if (name.empty() || name == "slider") { out = ParameterControl::Slider; return true; }
    if (name == "checkbox") { out = ParameterControl::Checkbox; return true; }
    if (name == "popup") { out = ParameterControl::Popup; return true; }
    if (name == "colour" || name == "color") { out = ParameterControl::Colour; return true; }
    return false;
}

bool validLibraryName(const std::string& name) {
    if (name.empty() || name.size() > 128) return false;
    if (name == "." || name == "..") return false;
    return name.find('/') == std::string::npos && name.find('\\') == std::string::npos && name.find(':') == std::string::npos;
}

} // namespace

PixelRect intersect(const PixelRect& a, const PixelRect& b) {
    if (a.empty() || b.empty()) return {};
    const int x0 = std::max(a.x, b.x);
    const int y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.right(), b.right());
    const int y1 = std::min(a.bottom(), b.bottom());
    if (x1 <= x0 || y1 <= y0) return {};
    return {x0, y0, x1 - x0, y1 - y0};
}

bool contains(const PixelRect& outer, const PixelRect& inner) {
    if (inner.empty()) return true;
    if (outer.empty()) return false;
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() &&
           inner.bottom() <= outer.bottom();
}

bool sameRect(const PixelRect& a, const PixelRect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

// ---------------------------------------------------------------- leases
FrameLease::FrameLease(Image* image, const PixelRect& rect, bool writable, Release release, void* user) noexcept
    : m_image(image), m_rect(rect), m_writable(writable), m_release(release), m_user(user) {}

FrameLease::~FrameLease() { release(); }

FrameLease::FrameLease(FrameLease&& other) noexcept
    : m_image(other.m_image), m_rect(other.m_rect), m_writable(other.m_writable), m_release(other.m_release),
      m_user(other.m_user) {
    other.m_image = nullptr;
    other.m_release = nullptr;
    other.m_user = nullptr;
}

FrameLease& FrameLease::operator=(FrameLease&& other) noexcept {
    if (this != &other) {
        release();
        m_image = other.m_image;
        m_rect = other.m_rect;
        m_writable = other.m_writable;
        m_release = other.m_release;
        m_user = other.m_user;
        other.m_image = nullptr;
        other.m_release = nullptr;
        other.m_user = nullptr;
    }
    return *this;
}

void FrameLease::release() noexcept {
    if (m_release != nullptr) {
        Release hook = m_release;
        void* user = m_user;
        m_release = nullptr;
        m_user = nullptr;
        m_image = nullptr;
        hook(user);
    }
    m_image = nullptr;
}

Color SourceFrame::at(int x, int y) const {
    const PixelRect& r = m_lease.rect();
    if (m_lease.image() == nullptr || x < 0 || y < 0 || x >= r.width || y >= r.height) return {};
    return m_lease.image()->pixel(r.x + x, r.y + y);
}

Color TargetFrame::at(int x, int y) const {
    const PixelRect& r = m_lease.rect();
    if (m_lease.image() == nullptr || x < 0 || y < 0 || x >= r.width || y >= r.height) return {};
    return m_lease.image()->pixel(r.x + x, r.y + y);
}

void TargetFrame::set(int x, int y, Color value) const {
    const PixelRect& r = m_lease.rect();
    if (m_lease.image() == nullptr || !m_lease.writable() || x < 0 || y < 0 || x >= r.width || y >= r.height) return;
    m_lease.image()->setPixel(r.x + x, r.y + y, value);
}

// ---------------------------------------------------------------- manifest
Result<EffectManifest> parseEffectManifest(std::string_view json) {
    Result<Json> parsed = Json::parse(json);
    if (!parsed) return makeError("effect.json is not valid JSON: " + parsed.error().message);
    const Json& root = parsed.value();
    if (!root.isObject()) return makeError("effect.json must be a JSON object");

    EffectManifest manifest;
    if (!root.at("id").isString()) return makeError("effect.json has no id");
    manifest.id = trim(root.at("id").asString());
    if (!validId(manifest.id)) {
        return makeError("effect.json id '" + manifest.id +
                         "' must be lower case letters, digits, '.', '_' or '-', 1-96 characters");
    }
    if (!root.at("name").isString() || trim(root.at("name").asString()).empty()) {
        return makeError("effect.json " + manifest.id + " has no name");
    }
    manifest.name = trim(root.at("name").asString());
    if (!root.at("version").isString() || trim(root.at("version").asString()).empty()) {
        return makeError("effect.json " + manifest.id + " has no version");
    }
    manifest.version = trim(root.at("version").asString());
    manifest.category = root.at("category").isString() ? trim(root.at("category").asString()) : std::string{};
    if (!root.at("library").isString()) return makeError("effect.json " + manifest.id + " names no library");
    manifest.library = trim(root.at("library").asString());
    if (!validLibraryName(manifest.library)) {
        return makeError("effect.json " + manifest.id + " library '" + manifest.library +
                         "' must be a file name in the effect's own folder, not a path");
    }

    const Json& parameters = root.at("parameters");
    if (!parameters.isNull() && !parameters.isArray()) {
        return makeError("effect.json " + manifest.id + ": parameters must be an array");
    }
    if (parameters.isArray()) {
        for (const Json& entry : parameters.asArray()) {
            if (!entry.isObject()) return makeError("effect.json " + manifest.id + ": a parameter is not an object");
            EffectParameter parameter;
            if (!entry.at("id").isString() || trim(entry.at("id").asString()).empty()) {
                return makeError("effect.json " + manifest.id + ": a parameter has no id");
            }
            parameter.id = trim(entry.at("id").asString());
            if (!validId(parameter.id)) {
                return makeError("effect.json " + manifest.id + ": parameter id '" + parameter.id + "' is not valid");
            }
            const bool duplicate = std::any_of(manifest.parameters.begin(), manifest.parameters.end(),
                                               [&](const EffectParameter& p) { return p.id == parameter.id; });
            if (duplicate) return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id + "' repeats");
            parameter.name = entry.at("name").isString() ? trim(entry.at("name").asString()) : parameter.id;
            parameter.units = entry.at("units").isString() ? trim(entry.at("units").asString()) : std::string{};
            const std::string control =
                entry.at("control").isString() ? trim(entry.at("control").asString()) : std::string{};
            if (!parseControl(control, parameter.control)) {
                return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id + "' control '" +
                                 control + "' is not slider, checkbox, popup or colour");
            }
            parameter.minimum = entry.at("minimum").isNumber() ? entry.at("minimum").asNumber() : 0.0;
            parameter.maximum = entry.at("maximum").isNumber() ? entry.at("maximum").asNumber() : 1.0;
            parameter.defaultValue =
                entry.at("default").isNumber() ? entry.at("default").asNumber() : parameter.minimum;
            parameter.components = static_cast<int>(entry.at("components").isNumber()
                                                        ? entry.at("components").asInt(1)
                                                        : (parameter.control == ParameterControl::Colour ? 4 : 1));
            if (parameter.components < 1 || parameter.components > 4) {
                return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id +
                                 "' components must be 1 to 4");
            }
            if (parameter.control == ParameterControl::Colour && parameter.components != 4) {
                return makeError("effect.json " + manifest.id + ": colour parameter '" + parameter.id +
                                 "' needs 4 components");
            }
            if (parameter.control == ParameterControl::Checkbox) {
                parameter.minimum = 0.0;
                parameter.maximum = 1.0;
                if (parameter.defaultValue != 0.0 && parameter.defaultValue != 1.0) {
                    return makeError("effect.json " + manifest.id + ": checkbox '" + parameter.id +
                                     "' default must be 0 or 1");
                }
            }
            if (!(parameter.minimum < parameter.maximum)) {
                return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id +
                                 "' needs minimum < maximum");
            }
            if (parameter.defaultValue < parameter.minimum || parameter.defaultValue > parameter.maximum) {
                return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id +
                                 "' default is outside its range");
            }
            if (parameter.control == ParameterControl::Popup) {
                const Json& choices = entry.at("choices");
                if (!choices.isArray() || choices.size() < 2U) {
                    return makeError("effect.json " + manifest.id + ": popup '" + parameter.id +
                                     "' needs at least two choices");
                }
                for (const Json& choice : choices.asArray()) {
                    if (!choice.isString() || trim(choice.asString()).empty()) {
                        return makeError("effect.json " + manifest.id + ": popup '" + parameter.id +
                                         "' has a choice that is not a name");
                    }
                    parameter.choices.push_back(trim(choice.asString()));
                }
                parameter.minimum = 0.0;
                parameter.maximum = static_cast<double>(parameter.choices.size() - 1U);
                if (parameter.defaultValue < 0.0 || parameter.defaultValue > parameter.maximum ||
                    parameter.defaultValue != static_cast<double>(static_cast<int>(parameter.defaultValue))) {
                    return makeError("effect.json " + manifest.id + ": popup '" + parameter.id +
                                     "' default must be a whole index into its choices");
                }
            }
            manifest.parameters.push_back(std::move(parameter));
        }
    }
    return manifest;
}

Result<EffectManifest> readEffectManifest(const std::string& folder) {
    const std::string path = folder + "/" + kEffectManifestFile;
    std::ifstream file(path, std::ios::binary);
    if (!file) return makeError("no " + std::string(kEffectManifestFile) + " in " + folder);
    std::ostringstream text;
    text << file.rdbuf();
    return parseEffectManifest(text.str());
}


EffectScan scanEffectFolders(const std::string& userFolder, const std::string& shippedFolder) {
    EffectScan scan;
    std::vector<std::string> seen;  // ids already accepted, so the user's copy wins over the shipped one
    // User first, program second: the order is the precedence.
    for (const std::string* folder : {&userFolder, &shippedFolder}) {
        if (folder->empty()) continue;
        std::error_code ec;
        std::filesystem::directory_iterator it(*folder, ec);
        if (ec) continue;  // no such folder is normal: a machine with no user effects has none
        for (const auto& entry : it) {
            if (!entry.is_directory(ec) || ec) continue;
            const std::string path = entry.path().string();
            loading(entry.path().filename().string());
            auto manifest = readEffectManifest(path);
            if (!manifest) {
                scan.refused.push_back({path, manifest.error().message});
                continue;
            }
            if (std::find(seen.begin(), seen.end(), manifest.value().id) != seen.end()) continue;  // the first copy wins
            seen.push_back(manifest.value().id);
            scan.accepted.push_back({std::move(manifest.value()), path});
        }
    }
    return scan;
}

} // namespace qd::fx
