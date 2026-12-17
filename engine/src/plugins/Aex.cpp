// Draft Core engine - Adobe After Effects effect plugins through qd-aex-host.exe (see qd/plugins/Aex.h).
#include "qd/plugins/Aex.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <thread>

#include "AexProtocol.h"
#include "qd/core/Json.h"
#include "qd/core/Log.h"
#include "qd/graph/Node.h"
#include "qd/plugins/Plugins.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <wincrypt.h>
#endif

namespace qd::plugins {
namespace {

namespace proto = aexproto;

struct ParamSpec {
    int index = 0;     // the plugin's own parameter index (1 = first after the input layer)
    std::string kind;  // float | slider | angle | checkbox | color | popup | point | hidden
    std::string key, label;
    double min = 0, max = 1, sliderMin = 0, sliderMax = 1, def = 0;
    Color defColor;
    Vec2 defPoint;  // point: the plugin's default, in percent of the layer's width and height
    std::vector<std::string> choices;
};

// A point parameter left at the plugin's default (its percentages are turned into pixels at render time, where
// the layer's size is known). Any position the user sets is in the layer's authoring pixels.
constexpr float kPointAtDefault = -1.0e7f;

struct EffectSpec {
    std::string name;
    std::vector<ParamSpec> params;  // one entry per plugin parameter after the input layer, in order
};

#ifdef _WIN32

std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    if (!w.empty() && w.back() == L'\0') w.pop_back();
    return w;
}

std::string defaultHostExe() {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
    const std::filesystem::path p = std::filesystem::path(std::wstring(buf, n)).parent_path() / L"qd-aex-host.exe";
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

// One running qd-aex-host.exe for one plugin. Requests are serialised; a dead or stuck host is replaced.
class HostProcess {
public:
    HostProcess(std::string exe, std::string plugin) : m_exe(std::move(exe)), m_plugin(std::move(plugin)) {}
    ~HostProcess() { stop(); }
    HostProcess(const HostProcess&) = delete;
    HostProcess& operator=(const HostProcess&) = delete;

    // Ends the host process; the next request starts a new one (hosts start when an effect first renders).
    void shutdown() {
        std::lock_guard lock(m_mutex);
        stop();
    }

    Result<std::vector<char>> request(proto::Op op, const std::vector<char>& payload) {
        std::lock_guard lock(m_mutex);
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!m_process && !start()) return makeError("could not start qd-aex-host.exe for " + m_plugin);
            proto::Header h;
            h.op = std::uint32_t(op);
            h.size = payload.size();
            std::uint32_t status = 0;
            std::vector<char> reply;
            if (write(&h, sizeof h) && (payload.empty() || write(payload.data(), payload.size())) &&
                readReply(status, reply)) {
                if (status != 0) return makeError(std::string(reply.begin(), reply.end()));
                return reply;
            }
            stop();  // crashed, hung or closed: a fresh host for the next attempt
            if (op == proto::Op::Render) break;  // never render a frame twice on a host that just died on it
        }
        return makeError("the plugin's host stopped (" + m_plugin + ")");
    }

private:
    bool start() {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &inWrite, &sa, 1 << 20) || !CreatePipe(&outRead, &outWrite, &sa, 1 << 20)) return false;
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = inRead;
        si.hStdOutput = outWrite;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + wide(m_exe) + L"\" \"" + wide(m_plugin) + L"\"";
        const BOOL ok = CreateProcessW(wide(m_exe).c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                       nullptr, &si, &pi);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        if (!ok) {
            CloseHandle(inWrite);
            CloseHandle(outRead);
            return false;
        }
        CloseHandle(pi.hThread);
        m_process = pi.hProcess;
        m_in = inWrite;
        m_out = outRead;
        return true;
    }

    void stop() {
        if (m_process) {
            if (WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT) {
                proto::Header quit;
                quit.op = std::uint32_t(proto::Op::Quit);
                DWORD put = 0;
                WriteFile(m_in, &quit, sizeof quit, &put, nullptr);
                if (WaitForSingleObject(m_process, 2000) == WAIT_TIMEOUT) TerminateProcess(m_process, 1);
            }
            CloseHandle(m_process);
        }
        if (m_in) CloseHandle(m_in);
        if (m_out) CloseHandle(m_out);
        m_process = m_in = m_out = nullptr;
    }

    bool write(const void* data, size_t n) {
        auto* p = static_cast<const char*>(data);
        while (n) {
            DWORD put = 0;
            if (!WriteFile(m_in, p, DWORD(std::min<size_t>(n, 1u << 24)), &put, nullptr) || !put) return false;
            p += put;
            n -= put;
        }
        return true;
    }

    // Reads with a deadline: a plugin stuck in a loop must not freeze the editor.
    bool read(void* data, size_t n) {
        auto* p = static_cast<char*>(data);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (n) {
            DWORD avail = 0;
            if (!PeekNamedPipe(m_out, nullptr, 0, nullptr, &avail, nullptr)) return false;
            if (!avail) {
                if (std::chrono::steady_clock::now() > deadline) return false;
                if (WaitForSingleObject(m_process, 1) == WAIT_OBJECT_0) {
                    if (!PeekNamedPipe(m_out, nullptr, 0, nullptr, &avail, nullptr) || !avail) return false;
                } else {
                    continue;
                }
            }
            DWORD got = 0;
            if (!ReadFile(m_out, p, DWORD(std::min<size_t>(n, avail)), &got, nullptr) || !got) return false;
            p += got;
            n -= got;
        }
        return true;
    }

    bool readReply(std::uint32_t& status, std::vector<char>& payload) {
        proto::Header h;
        if (!read(&h, sizeof h) || h.magic != proto::kMagic || h.size > proto::kMaxPayload) return false;
        status = h.op;
        payload.resize(size_t(h.size));
        return h.size == 0 || read(payload.data(), payload.size());
    }

    std::mutex m_mutex;
    std::string m_exe, m_plugin;
    HANDLE m_process = nullptr, m_in = nullptr, m_out = nullptr;
};

#else

class HostProcess {
public:
    HostProcess(std::string, std::string) {}
    void shutdown() {}
    Result<std::vector<char>> request(proto::Op, const std::vector<char>&) {
        return makeError("Adobe effect plugins run on Windows only");
    }
};

#endif

// Working pixels (linear, premultiplied) <-> the wire (sRGB-encoded, straight alpha, float ARGB). Values above
// 1.0 keep going (the sRGB curve is extended as a power curve), so HDR survives a float-aware effect.
[[maybe_unused]] float encode(float linear) { return linear <= 1.0f ? linearToSrgb(std::max(0.0f, linear)) : std::pow(linear, 1.0f / 2.4f); }
[[maybe_unused]] float decode(float encoded) { return encoded <= 1.0f ? srgbToLinear(std::max(0.0f, encoded)) : std::pow(encoded, 2.4f); }

class AexFx final : public Node {
public:
    AexFx(std::string type, std::shared_ptr<HostProcess> host, std::shared_ptr<const EffectSpec> spec)
        : Node(std::move(type), 1), m_host(std::move(host)), m_spec(std::move(spec)) {
        for (const ParamSpec& p : m_spec->params) {
            if (p.kind == "float" || p.kind == "slider")
                addFloat(p.key, p.label, float(p.def), float(p.sliderMin), float(p.sliderMax));
            else if (p.kind == "angle") addFloat(p.key, p.label, float(p.def), -360.0f, 360.0f);
            else if (p.kind == "checkbox") addBool(p.key, p.label, p.def != 0);
            else if (p.kind == "color") addColor(p.key, p.label, p.defColor);
            else if (p.kind == "popup" && !p.choices.empty())
                addChoice(p.key, p.label, p.choices, std::clamp(int(p.def) - 1, 0, int(p.choices.size()) - 1));
            else if (p.kind == "point") addVec2(p.key, p.label, Vec2{kPointAtDefault, kPointAtDefault});
        }
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        if (w <= 0 || h <= 0) return std::make_shared<Image>(src);
        proto::RenderRequest rq;
        rq.width = std::uint32_t(w);
        rq.height = std::uint32_t(h);
        rq.timeNum = ctx.time.num;
        rq.timeDen = ctx.time.den;
        const Time frame = ctx.rate.frameDuration();
        rq.frameNum = frame.num;
        rq.frameDen = frame.den;
        rq.paramCount = std::uint32_t(m_spec->params.size());
        // Room past each edge, kept inside the largest frame the host accepts.
        const int sideRoom = std::max(0, int(proto::kMaxSide) - std::max(w, h)) / 2;
        rq.maxGrow = std::uint32_t(std::clamp(ctx.maxGrow, 0, sideRoom));
        const size_t valuesBytes = size_t(rq.paramCount) * 4 * sizeof(double);
        const size_t pixelBytes = size_t(w) * size_t(h) * 4 * sizeof(float);
        std::vector<char> payload(sizeof rq + valuesBytes + pixelBytes);
        std::memcpy(payload.data(), &rq, sizeof rq);
        auto* values = reinterpret_cast<double*>(payload.data() + sizeof rq);
        for (size_t i = 0; i < m_spec->params.size(); ++i) {
            const ParamSpec& p = m_spec->params[i];
            double* v = values + i * 4;
            v[0] = p.def;
            if (p.kind == "float" || p.kind == "slider" || p.kind == "angle" || p.kind == "checkbox") {
                v[0] = getFloat(p.key, ctx.time);
            } else if (p.kind == "popup" && !p.choices.empty()) {
                v[0] = getFloat(p.key, ctx.time) + 1.0;  // After Effects pop-ups count from 1
            } else if (p.kind == "point") {
                // The plugin sees the frame it renders: positions in its pixels (preview scale included).
                const Vec2 at = getVec2(p.key, ctx.time);
                const bool atDefault = at.x <= kPointAtDefault * 0.5f;
                v[0] = atDefault ? p.defPoint.x / 100.0 * w : at.x * ctx.quality;
                v[1] = atDefault ? p.defPoint.y / 100.0 * h : at.y * ctx.quality;
            } else if (p.kind == "color") {
                const Color c = getColor(p.key, ctx.time);  // linear; plugin colours are sRGB-encoded
                v[0] = linearToSrgb(c.r); v[1] = linearToSrgb(c.g); v[2] = linearToSrgb(c.b); v[3] = c.a;
            }
        }
        auto* px = reinterpret_cast<float*>(payload.data() + sizeof rq + valuesBytes);
        for (int y = 0; y < h; ++y) {
            const float* s = src.row(y);
            for (int x = 0; x < w; ++x, s += 4, px += 4) {
                const float a = std::clamp(s[3], 0.0f, 1.0f);
                px[0] = a;
                for (int c = 0; c < 3; ++c) px[1 + c] = a > 0 ? encode(s[c] / a) : 0.0f;
            }
        }
        auto reply = m_host->request(proto::Op::Render, payload);
        if (!reply) {
            QD_WARN("{}: {}; passing the picture through", typeName(), reply.error().message);
            return std::make_shared<Image>(src);
        }
        const std::vector<char>& bytes = reply.value();
        proto::RenderReply rr;
        if (bytes.size() >= sizeof rr) std::memcpy(&rr, bytes.data(), sizeof rr);
        const std::int64_t g = rq.maxGrow;
        const std::int64_t right = std::int64_t(rr.originX) + rr.width, bottom = std::int64_t(rr.originY) + rr.height;
        const bool fits = bytes.size() >= sizeof rr && rr.originX <= 0 && rr.originY <= 0 && -rr.originX <= g &&
                          -rr.originY <= g && right >= w && bottom >= h && right <= w + g && bottom <= h + g &&
                          bytes.size() == sizeof rr + size_t(rr.width) * rr.height * 4 * sizeof(float);
        if (!fits) {
            QD_WARN("{}: wrong reply size; passing the picture through", typeName());
            return std::make_shared<Image>(src);
        }
        // Grow evenly on every side so the frame's centre stays the picture's centre (clips are placed by it).
        const int gx = int(std::max<std::int64_t>(-rr.originX, right - w));
        const int gy = int(std::max<std::int64_t>(-rr.originY, bottom - h));
        auto out = (gx == 0 && gy == 0) ? std::make_shared<Image>(Image::uninitialized(w, h))
                                        : std::make_shared<Image>(w + 2 * gx, h + 2 * gy);  // transparent margins
        std::vector<float> back(size_t(rr.width) * rr.height * 4);
        std::memcpy(back.data(), bytes.data() + sizeof rr, back.size() * sizeof(float));
        const float* r = back.data();
        const int dx = rr.originX + gx, dy = rr.originY + gy;
        for (int y = 0; y < int(rr.height); ++y) {
            float* d = out->row(dy + y) + size_t(dx) * 4;
            for (int x = 0; x < int(rr.width); ++x, d += 4, r += 4) {
                const float a = std::clamp(r[0], 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c) d[c] = decode(r[1 + c]) * a;
                d[3] = a;
            }
        }
        return out;
    }

private:
    std::shared_ptr<HostProcess> m_host;
    std::shared_ptr<const EffectSpec> m_spec;
};

[[maybe_unused]] std::string slug(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c)) out += char(std::tolower(c));
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out.empty() ? "effect" : out;
}

[[maybe_unused]] std::shared_ptr<EffectSpec> specFromJson(const Json& j, AdobeEffectInfo& info) {
    auto spec = std::make_shared<EffectSpec>();
    spec->name = j.at("name").asString();
    info.deep = j.at("deep").asBool();
    info.smartRender = j.at("smartRender").asBool();
    info.floatColor = j.at("float").asBool();
    for (const Json& m : j.at("missingSuites").asArray()) info.missingSuites.push_back(m.asString());
    for (const Json& pj : j.at("params").asArray()) {
        ParamSpec p;
        p.index = int(pj.at("index").asInt());
        p.kind = pj.at("type").asString();
        p.key = "p" + std::to_string(p.index);
        p.label = pj.at("name").asString().empty() ? p.key : pj.at("name").asString();
        if (p.kind == "float" || p.kind == "slider") {
            p.min = pj.at("min").asNumber();
            p.max = pj.at("max").asNumber();
            p.sliderMin = pj.contains("sliderMin") ? pj.at("sliderMin").asNumber() : p.min;
            p.sliderMax = pj.contains("sliderMax") ? pj.at("sliderMax").asNumber() : p.max;
            p.def = pj.at("default").asNumber();
        } else if (p.kind == "angle" || p.kind == "checkbox" || p.kind == "popup") {
            p.def = pj.at("default").asNumber();
            if (p.kind == "popup")
                for (const Json& c : pj.at("choices").asArray()) p.choices.push_back(c.asString());
        } else if (p.kind == "color") {
            const auto& c = pj.at("default").asArray();
            if (c.size() == 4)
                p.defColor = Color(srgbToLinear(float(c[0].asNumber())), srgbToLinear(float(c[1].asNumber())),
                                   srgbToLinear(float(c[2].asNumber())), float(c[3].asNumber()));
        } else if (p.kind == "point") {
            const auto& d = pj.at("default").asArray();
            if (d.size() == 2) p.defPoint = Vec2{float(d[0].asNumber()), float(d[1].asNumber())};
        } else {
            p.kind = "hidden";  // groups, layers, arbitrary data...: the plugin keeps its defaults
        }
        if (p.kind != "hidden") info.parameters.push_back(p.label);
        spec->params.push_back(std::move(p));
    }
    return spec;
}

struct AdobeRegistry {
    std::mutex mutex;
    std::set<std::string> scanned;
    std::vector<AdobeEffectInfo> infos;
    std::vector<std::shared_ptr<HostProcess>> hosts;  // kept for the life of the process
};
AdobeRegistry& registry() {
    static AdobeRegistry* r = new AdobeRegistry();  // never freed: nodes hold its hosts until exit
    return *r;
}

} // namespace

Result<void> scanAdobe(const std::string& directory, const std::string& hostExe) {
#ifndef _WIN32
    (void)directory;
    (void)hostExe;
    return makeError("Adobe effect plugins run on Windows only");
#else
    AdobeRegistry& reg = registry();
    std::lock_guard lock(reg.mutex);
    namespace fs = std::filesystem;
    const fs::path dir(std::u8string(directory.begin(), directory.end()));
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return {};  // no Adobe plugins folder: nothing to do
    const std::string exe = hostExe.empty() ? defaultHostExe() : hostExe;
    if (!fs::exists(fs::path(std::u8string(exe.begin(), exe.end())), ec))
        return makeError("qd-aex-host.exe is not built on this machine (it needs the After Effects SDK): " + exe);
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string ext = it->path().extension().string();
        std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (ext == ".aex" || ext == ".prm") files.push_back(it->path());
    }
    std::ranges::sort(files);
    for (const fs::path& f : files) {
        const auto u = f.u8string();
        const std::string path(u.begin(), u.end());
        if (!reg.scanned.insert(path).second) continue;
        AdobeEffectInfo info;
        info.path = path;
        if (isAdobeOwnEffect(path, readPluginFileOrigin(path))) {
            // Listed so the user can see it was found, never started (see Aex.h).
            info.name = f.stem().string();
            info.error = "Adobe's own effect: not run (Draft Core has its own version)";
            reg.infos.push_back(std::move(info));
            continue;
        }
        if (auto described = describeAdobeEffect(path)) {
            if (auto j = Json::parse(described.value())) {
                info.name = j.value().at("name").asString();
                info.category = j.value().at("category").asString();
            }
        }
        auto host = std::make_shared<HostProcess>(exe, path);
        auto reply = host->request(aexproto::Op::Describe, {});
        if (!reply) {
            info.error = reply.error().message;
            QD_WARN("Adobe effect not set up: {}: {}", path, info.error);
            reg.infos.push_back(std::move(info));
            continue;
        }
        auto j = Json::parse(std::string(reply.value().begin(), reply.value().end()));
        if (!j) {
            info.error = "the host's description is not valid JSON";
            reg.infos.push_back(std::move(info));
            continue;
        }
        host->shutdown();  // started again when the effect first renders
        auto spec = specFromJson(j.value(), info);
        if (info.name.empty()) info.name = spec->name.empty() ? f.stem().string() : spec->name;
        info.nodeType = "aex." + slug(info.name);
        const std::string type = info.nodeType;
        const std::string category = "Adobe: " + (info.category.empty() ? std::string("Effects") : info.category);
        NodeRegistry::instance().add(type, info.name, category,
                                     [type, host, spec] { return std::make_shared<AexFx>(type, host, spec); }, info.name);
        reg.hosts.push_back(std::move(host));
        QD_INFO("Adobe effect {} ({}) registered as {}", info.name, path, type);
        reg.infos.push_back(std::move(info));
    }
    return {};
#endif
}

namespace {
std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
} // namespace

bool isAdobeOwnEffect(const std::string& path, const PluginFileOrigin& origin) {
    const std::string company = lower(origin.company), signer = lower(origin.signer);
    if (company.find("adobe") != std::string::npos || signer.find("adobe") != std::string::npos) return true;
    if (!company.empty() || !signer.empty()) return false;  // another maker named itself
    // No publisher in the file: inside an Adobe program's own folder it is treated as Adobe's.
    std::string p = lower(path);
    std::ranges::replace(p, '\\', '/');
    for (const char* folder : {"/adobe after effects", "/adobe premiere", "/adobe media encoder", "/adobe photoshop"})
        if (p.find(folder) != std::string::npos) return true;
    return false;
}

#ifdef _WIN32
namespace {
std::wstring widen(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())).wstring(); }
std::string narrowW(const std::wstring& w) {
    const auto u = std::filesystem::path(w).u8string();
    return std::string(u.begin(), u.end());
}

std::string versionCompany(const std::wstring& file) {
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(file.c_str(), &handle);
    if (size == 0) return {};
    std::vector<char> data(size);
    if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data())) return {};
    struct Translation { WORD language, codePage; };
    Translation* tr = nullptr;
    UINT trLen = 0;
    std::vector<Translation> tries{{0x0409, 0x04B0}, {0x0409, 0x04E4}};  // US English, Unicode / Windows-1252
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &trLen) && tr)
        tries.insert(tries.begin(), tr, tr + trLen / sizeof(Translation));
    for (const Translation& t : tries) {
        wchar_t key[64];
        swprintf(key, std::size(key), L"\\StringFileInfo\\%04x%04x\\CompanyName", t.language, t.codePage);
        wchar_t* value = nullptr;
        UINT len = 0;
        if (VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&value), &len) && value && len > 1)
            return narrowW(std::wstring(value, len - 1));
    }
    return {};
}

// The subject of the certificate the file is signed with, read without verifying the signature: a damaged or
// altered signature still says who signed it.
std::string signerName(const std::wstring& file) {
    HCERTSTORE store = nullptr;
    HCRYPTMSG msg = nullptr;
    if (!CryptQueryObject(CERT_QUERY_OBJECT_FILE, file.c_str(), CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
                          CERT_QUERY_FORMAT_FLAG_BINARY, 0, nullptr, nullptr, nullptr, &store, &msg, nullptr))
        return {};
    std::string name;
    DWORD infoSize = 0;
    if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, nullptr, &infoSize) && infoSize > 0) {
        std::vector<BYTE> buf(infoSize);
        if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, buf.data(), &infoSize)) {
            const auto* info = reinterpret_cast<const CMSG_SIGNER_INFO*>(buf.data());
            CERT_INFO find{};
            find.Issuer = info->Issuer;
            find.SerialNumber = info->SerialNumber;
            if (PCCERT_CONTEXT cert = CertFindCertificateInStore(store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                                                                 CERT_FIND_SUBJECT_CERT, &find, nullptr)) {
                wchar_t subject[512];
                const DWORD n = CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, subject, DWORD(std::size(subject)));
                if (n > 1) name = narrowW(std::wstring(subject, n - 1));
                CertFreeCertificateContext(cert);
            }
        }
    }
    CryptMsgClose(msg);
    CertCloseStore(store, 0);
    return name;
}

std::filesystem::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) out = p;
    CoTaskMemFree(p);
    return out;
}
} // namespace
#endif

PluginFileOrigin readPluginFileOrigin(const std::string& path) {
#ifdef _WIN32
    const std::wstring w = widen(path);
    return {versionCompany(w), signerName(w)};
#else
    (void)path;
    return {};
#endif
}

std::vector<std::string> installedPluginFolders() {
    std::vector<std::string> out;
#ifdef _WIN32
    namespace fs = std::filesystem;
    std::error_code ec;
    auto add = [&](const fs::path& p) {
        if (!p.empty() && fs::is_directory(p, ec)) out.push_back(narrowW(p.wstring()));
    };
    // Draft Core's own: Common\Plug-ins beside the program folders of the installed layout.
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
    add(fs::path(std::wstring(buf, n)).parent_path().parent_path() / L"Common" / L"Plug-ins");
    // Adobe's shared folder, where plugin makers install (every version: 7.0\MediaCore and older).
    add(knownFolder(FOLDERID_ProgramFilesCommon) / L"Adobe" / L"Common" / L"Plug-ins");
    // The Plug-ins folders of installed After Effects and Premiere versions.
    const fs::path adobe = knownFolder(FOLDERID_ProgramFiles) / L"Adobe";
    if (fs::is_directory(adobe, ec)) {
        std::vector<fs::path> apps;
        for (const auto& e : fs::directory_iterator(adobe, fs::directory_options::skip_permission_denied, ec)) {
            const std::string name = lower(narrowW(e.path().filename().wstring()));
            if (name.starts_with("adobe after effects") || name.starts_with("adobe premiere")) apps.push_back(e.path());
        }
        std::ranges::sort(apps);
        for (const fs::path& app : apps) {
            add(app / L"Support Files" / L"Plug-ins");
            add(app / L"Plug-ins");
        }
    }
#endif
    return out;
}

Result<void> scanInstalledAdobe(const std::string& hostExe) {
    std::string problems;
    for (const std::string& folder : installedPluginFolders())
        if (auto r = scanAdobe(folder, hostExe); !r) problems += (problems.empty() ? "" : "; ") + r.error().message;
    if (!problems.empty()) return makeError(problems);
    return {};
}

std::vector<AdobeEffectInfo> adobeEffects() {
    std::lock_guard lock(registry().mutex);
    return registry().infos;
}

std::string adobeStatusJson() {
    Json arr = Json::array();
    for (const AdobeEffectInfo& e : adobeEffects()) {
        Json o = Json::object();
        o["path"] = e.path;
        o["name"] = e.name;
        o["category"] = e.category;
        o["nodeType"] = e.nodeType;
        o["deep"] = e.deep;
        o["smartRender"] = e.smartRender;
        o["float"] = e.floatColor;
        o["error"] = e.error;
        Json params = Json::array();
        for (const auto& p : e.parameters) params.push(Json(p));
        o["parameters"] = std::move(params);
        Json missing = Json::array();
        for (const auto& m : e.missingSuites) missing.push(Json(m));
        o["missingSuites"] = std::move(missing);
        arr.push(std::move(o));
    }
    Json j = Json::object();
    j["effects"] = std::move(arr);
    return j.dump(0);
}

} // namespace qd::plugins
