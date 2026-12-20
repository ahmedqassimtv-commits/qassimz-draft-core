#include "qd/hub/Hub.h"
#include <filesystem>
#include <map>
#include "qcore/app/app_registry.hpp"
#include "qd/core/Log.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace qd::hub {

// ---------------------------------------------------------------- versions
Result<Version> Version::parse(const std::string& s) {
    Version v;
    std::string core = s, pre;
    if (auto dash = s.find('-'); dash != std::string::npos) { core = s.substr(0, dash); pre = s.substr(dash + 1); }
    if (!core.empty() && (core[0] == 'v' || core[0] == 'V')) core = core.substr(1);
    int n = std::sscanf(core.c_str(), "%d.%d.%d", &v.major, &v.minor, &v.patch);
    if (n < 1 || v.major < 0 || v.minor < 0 || v.patch < 0) return makeError("invalid version '" + s + "'");
    v.pre = pre;
    return v;
}

std::string Version::str() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch) + (pre.empty() ? "" : "-" + pre);
}

bool operator<(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major;
    if (a.minor != b.minor) return a.minor < b.minor;
    if (a.patch != b.patch) return a.patch < b.patch;
    if (a.pre.empty() != b.pre.empty()) return !a.pre.empty(); // 1.0.0-beta < 1.0.0
    return a.pre < b.pre;
}

// ---------------------------------------------------------------- app family
namespace detail {
extern const char* const kSuiteManifest;
}

namespace {
// What the hub shows that the manifest does not carry: role line, tile colour, file types, executable.
struct Presentation {
    const char* role;
    const char* accent;
    std::vector<std::string> extraExtensions;
    const char* executable;
};
const std::map<std::string, Presentation>& presentation() {
    static const std::map<std::string, Presentation> p = {
        {"draft-space", {"Install, update and launch the apps", "#4069FD", {}, "Draft Space/DraftSpace.exe"}},
        {"filmdraft-pro", {"Video editing", "#4069FD", {".qdmovie", ".prproj", ".xml", ".fcpxml", ".edl", ".otio"}, "FilmDraft Pro/FilmDraftPro2027.exe"}},
        {"motion-draft-pro", {"Motion graphics & VFX", "#9B5CF6", {".aep"}, "Motion Draft Pro/MotionDraftPro.exe"}},
        {"foto-draft", {"Photo editing & design", "#14B8A6", {".psd", ".psb"}, "Foto Draft/FotoDraft.exe"}},
        {"sound-draft", {"Audio editing & mixing", "#2D9D78", {".sesx"}, "Sound Draft/SoundDraft.exe"}},
    };
    return p;
}

const char* statusName(qcore::app::app_status s) {
    switch (s) {
    case qcore::app::app_status::active_on_main: return "active";
    case qcore::app::app_status::planned: return "planned";
    case qcore::app::app_status::deferred: return "deferred";
    }
    return "planned";
}
} // namespace

const std::string& suiteManifest() {
    static const std::string text = detail::kSuiteManifest;
    return text;
}

const std::vector<AppInfo>& apps() {
    static const std::vector<AppInfo> list = [] {
        std::vector<AppInfo> out;
        auto reg = qcore::app::app_registry::parse_manifest(suiteManifest());
        if (!reg.has_value()) {
            // The manifest is part of the source and a test parses it, so this is a build defect.
            QD_ERROR("suite manifest rejected: {}", reg.error().message);
            return out;
        }
        for (const auto& a : reg.value().apps()) {
            AppInfo info;
            info.id = a.id;
            info.name = a.display_name;
            info.adobeEquivalent = a.adobe_equivalent;
            info.status = statusName(a.status);
            info.maturity = "L" + std::to_string(static_cast<int>(a.maturity));
            info.wave = a.wave;
            if (a.native_extension) info.extensions.push_back(*a.native_extension);
            if (auto it = presentation().find(a.id); it != presentation().end()) {
                info.role = it->second.role;
                info.accent = it->second.accent;
                info.executable = it->second.executable;
                info.extensions.insert(info.extensions.end(), it->second.extraExtensions.begin(), it->second.extraExtensions.end());
            }
            out.push_back(std::move(info));
        }
        return out;
    }();
    return list;
}

const AppInfo* findApp(const std::string& id) {
    for (const auto& a : apps())
        if (a.id == id) return &a;
    return nullptr;
}

Result<AppFolders> appFolders(const std::string& suiteRoot, const std::string& appId) {
    auto p = qcore::app::resolve_app_paths(std::filesystem::path(std::u8string(suiteRoot.begin(), suiteRoot.end())), appId);
    if (!p.has_value()) return makeError("app folders: " + p.error().message);
    auto u8 = [](const std::filesystem::path& x) { const auto s = x.u8string(); return std::string(s.begin(), s.end()); };
    return AppFolders{u8(p.value().root), u8(p.value().data_dir), u8(p.value().settings_dir), u8(p.value().cache_dir),
                      u8(p.value().recovery_dir)};
}

// ---------------------------------------------------------------- feed & plan
Result<std::vector<Release>> parseFeed(const Json& feed) {
    if (feed.at("format").asString() != "qassimz-draft-feed") return makeError("not an EffectDraft Suite update feed");
    std::vector<Release> out;
    for (const auto& r : feed.at("releases").asArray()) {
        Release rel;
        rel.app = r.at("app").asString();
        auto v = Version::parse(r.at("version").asString());
        if (!v) return v.error();
        rel.version = v.value();
        rel.channel = r.at("channel").asString().empty() ? "stable" : r.at("channel").asString();
        rel.url = r.at("url").asString();
        rel.sha256 = r.at("sha256").asString();
        rel.size = r.at("size").asU64();
        if (r.contains("minEngine")) {
            auto me = Version::parse(r.at("minEngine").asString());
            if (!me) return me.error();
            rel.minEngine = me.value();
        }
        for (const auto& n : r.at("notes").asArray()) rel.notes.push_back(n.asString());
        if (rel.app.empty() || rel.url.rfind("https://", 0) != 0 || rel.sha256.size() != 64)
            return makeError("feed entry for '" + rel.app + "' must have an https url and a sha256");
        out.push_back(std::move(rel));
    }
    return out;
}

std::vector<PlanStep> planUpdates(const std::vector<Installed>& installed, const std::vector<Release>& feed,
                                  const std::string& channel, const Version& engine, const std::vector<std::string>& wanted) {
    std::vector<PlanStep> plan;
    std::vector<std::string> ids;
    for (const auto& i : installed) ids.push_back(i.app);
    for (const auto& w : wanted) if (std::find(ids.begin(), ids.end(), w) == ids.end()) ids.push_back(w);
    for (const auto& id : ids) {
        // newest release on an allowed channel (beta users also get stable builds)
        const Release* best = nullptr;
        for (const auto& r : feed) {
            if (r.app != id) continue;
            if (r.channel != "stable" && r.channel != channel) continue;
            if (!best || best->version < r.version) best = &r;
        }
        PlanStep step;
        step.app = id;
        auto inst = std::find_if(installed.begin(), installed.end(), [&](const Installed& i) { return i.app == id; });
        if (inst != installed.end()) step.from = inst->version.str();
        if (!best) { step.action = PlanStep::Action::UpToDate; plan.push_back(step); continue; }
        step.to = best->version.str();
        step.release = *best;
        if (engine < best->minEngine) {
            step.action = PlanStep::Action::Blocked;
            step.reason = "requires Draft Core " + best->minEngine.str() + " (installed " + engine.str() + ")";
        } else if (inst == installed.end()) {
            step.action = PlanStep::Action::Install;
        } else if (inst->version < best->version) {
            step.action = PlanStep::Action::Update;
        } else {
            step.action = PlanStep::Action::UpToDate;
        }
        plan.push_back(step);
    }
    return plan;
}

Json planToJson(const std::vector<PlanStep>& plan) {
    Json arr = Json::array();
    for (const auto& s : plan) {
        Json j = Json::object();
        j["app"] = s.app;
        j["action"] = s.action == PlanStep::Action::Install ? "install" : s.action == PlanStep::Action::Update ? "update"
                    : s.action == PlanStep::Action::Blocked ? "blocked" : "up-to-date";
        j["from"] = s.from;
        j["to"] = s.to;
        if (!s.release.url.empty()) { j["url"] = s.release.url; j["sha256"] = s.release.sha256; j["size"] = Json(s.release.size); }
        if (!s.reason.empty()) j["reason"] = s.reason;
        Json notes = Json::array();
        for (const auto& n : s.release.notes) notes.push(n);
        j["notes"] = std::move(notes);
        arr.push(std::move(j));
    }
    return arr;
}

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)
namespace {
constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf[64];
    size_t len = 0;
    uint64_t total = 0;
    void block(const uint8_t* p) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25), ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22), mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void update(const uint8_t* p, size_t n) {
        total += n;
        while (n) {
            size_t take = std::min(n, 64 - len);
            std::memcpy(buf + len, p, take);
            len += take; p += take; n -= take;
            if (len == 64) { block(buf); len = 0; }
        }
    }
    std::string finish() {
        uint64_t bits = total * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (len != 56) update(&zero, 1);
        uint8_t lenBytes[8];
        for (int i = 0; i < 8; ++i) lenBytes[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(lenBytes, 8);
        char hex[65];
        for (int i = 0; i < 8; ++i) std::snprintf(hex + i * 8, 9, "%08x", h[i]);
        return std::string(hex, 64);
    }
};
} // namespace

std::string sha256Hex(const void* data, size_t size) {
    Sha256 s;
    s.update(static_cast<const uint8_t*>(data), size);
    return s.finish();
}

Result<std::string> sha256File(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return makeError("cannot read " + path);
    Sha256 s;
    std::vector<char> buf(1 << 16);
    while (f) {
        f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        s.update(reinterpret_cast<const uint8_t*>(buf.data()), static_cast<size_t>(f.gcount()));
    }
    return s.finish();
}

} // namespace qd::hub
