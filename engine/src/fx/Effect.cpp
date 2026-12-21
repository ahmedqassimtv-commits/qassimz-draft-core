// Draft Core engine (EffectDraft Suite) - the effect contract: rectangles, frame leases, manifests.
#include "qd/fx/Effect.h"

#include <algorithm>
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
            parameter.minimum = entry.at("minimum").isNumber() ? entry.at("minimum").asNumber() : 0.0;
            parameter.maximum = entry.at("maximum").isNumber() ? entry.at("maximum").asNumber() : 1.0;
            parameter.defaultValue =
                entry.at("default").isNumber() ? entry.at("default").asNumber() : parameter.minimum;
            if (!(parameter.minimum < parameter.maximum)) {
                return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id +
                                 "' needs minimum < maximum");
            }
            if (parameter.defaultValue < parameter.minimum || parameter.defaultValue > parameter.maximum) {
                return makeError("effect.json " + manifest.id + ": parameter '" + parameter.id +
                                 "' default is outside its range");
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

} // namespace qd::fx
