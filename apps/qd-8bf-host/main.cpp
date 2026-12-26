// qd-8bf-host - runs one filter plug-in made for Photoshop (.8bf) for the engine, in this process of its own. The engine
// sends the picture and waits; the plug-in opens its window over the program's, works through the picture piece by piece,
// and the picture goes back. The process then waits to be asked again, so what the plug-in remembers is still there.
// Started by engine/src/photo/PluginRun.cpp with the numbers of two pipes; the wire is engine/src/photo/PluginProtocol.h.
#include "Api.h"

#include <objbase.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <vector>

#include "../../engine/src/photo/PluginProtocol.h"
#include "qd/core/Json.h"

using namespace host8bf;
using qd::Json;
namespace wire = qd::photo::plugin_wire;

namespace {
HANDLE g_in = nullptr, g_out = nullptr;
bool g_cancelled = false;

[[noreturn]] void leave() { TerminateProcess(GetCurrentProcess(), 0); std::abort(); }  // the plug-in's own ending is not waited for
bool read(void* to, std::size_t n) { auto* p = static_cast<char*>(to); while (n) { DWORD got = 0; if (!ReadFile(g_in, p, static_cast<DWORD>(std::min<std::size_t>(n, 1u << 20)), &got, nullptr) || !got) return false; p += got; n -= got; } return true; }
void send(wire::Kind kind, const void* data = nullptr, std::size_t n = 0) {
    const wire::Frame f{wire::kMagic, static_cast<std::uint32_t>(kind), n};
    const auto put = [](const void* from, std::size_t size) { const auto* p = static_cast<const char*>(from); while (size) { DWORD done = 0; if (!WriteFile(g_out, p, static_cast<DWORD>(std::min<std::size_t>(size, 1u << 20)), &done, nullptr) || !done) leave(); p += done; size -= done; } };
    put(&f, sizeof f);
    if (n) put(data, n);
}
std::wstring wide(const std::string& s) { std::wstring w(static_cast<std::size_t>(std::max(1, MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0))), L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size())); w.pop_back(); return w; }
std::string utf8(const char* s, std::size_t n) { std::wstring w(static_cast<std::size_t>(std::max(0, MultiByteToWideChar(CP_ACP, 0, s, static_cast<int>(n), nullptr, 0))), L'\0'); MultiByteToWideChar(CP_ACP, 0, s, static_cast<int>(n), w.data(), static_cast<int>(w.size())); std::string o(static_cast<std::size_t>(std::max(0, WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr))), '\0'); WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), o.data(), static_cast<int>(o.size()), nullptr, nullptr); return o; }

struct Work {
    int w = 0, h = 0, kind = 1;
    std::vector<std::uint8_t> from, to, selection;
};
Work g_work;
Record g_record{};
Recorded g_recorded{};
WindowOf g_window{};
std::array<std::uint8_t, 256> g_error{};
std::intptr_t g_data = 0;

// One of the three pieces of the picture the plug-in has at a time: what it reads, what it writes, and the selection.
struct Piece {
    std::vector<std::uint8_t> px;
    Box16 at;
    int lo = 0, hi = -1;
    bool there = false;
};
Piece g_inPiece, g_outPiece, g_maskPiece;
std::int16_t fill(Piece& p, const Box16& r, int lo, int hi, const std::uint8_t* from, int channels, std::int16_t padding, Fixed rate, void*& data, std::int32_t& rowBytes) {
    const int planes = hi - lo + 1, w = r.right - r.left, h = r.bottom - r.top;
    if (planes < 1 || planes > 16 || lo < 0) return kFilterBadParameters;
    rate = std::max<Fixed>(rate, 1);
    const auto part = [&](int size) { return rate == kOne ? size : static_cast<int>((static_cast<std::int64_t>(size) * kOne + rate - 1) / rate); };
    const int iw = part(g_work.w), ih = part(g_work.h);
    if (padding == -3 && (r.left < 0 || r.top < 0 || r.right > iw || r.bottom > ih)) return kBadParameter;
    p = {std::vector<std::uint8_t>(static_cast<std::size_t>(w) * h * planes, static_cast<std::uint8_t>(padding >= 0 ? padding : 0)), r, lo, hi, true};
    const int step = std::max(1, rate / kOne);
    for (int y = 0; y < h; ++y) {
        int sy = r.top + y;
        if (sy < 0 || sy >= ih) { if (padding != -1) continue; sy = std::clamp(sy, 0, ih - 1); }
        std::uint8_t* o = p.px.data() + static_cast<std::size_t>(y) * w * planes;
        for (int x = 0; x < w; ++x, o += planes) {
            int sx = r.left + x;
            if (sx < 0 || sx >= iw) { if (padding != -1) continue; sx = std::clamp(sx, 0, iw - 1); }
            if (rate == kOne) { const std::uint8_t* s = from + (static_cast<std::size_t>(sy) * g_work.w + sx) * channels; for (int c = 0; c < planes; ++c) o[c] = lo + c < channels ? s[lo + c] : 0; continue; }
            // Smaller: one pixel is the middle of those it stands for.
            const int bx = std::min(g_work.w - 1, static_cast<int>(static_cast<std::int64_t>(sx) * rate / kOne)), by = std::min(g_work.h - 1, static_cast<int>(static_cast<std::int64_t>(sy) * rate / kOne)), ex = std::min(g_work.w, bx + step), ey = std::min(g_work.h, by + step);
            for (int c = 0; c < planes && lo + c < channels; ++c) { unsigned sum = 0; for (int j = by; j < ey; ++j) for (int i = bx; i < ex; ++i) sum += from[(static_cast<std::size_t>(j) * g_work.w + i) * channels + static_cast<std::size_t>(lo + c)]; o[c] = static_cast<std::uint8_t>(sum / static_cast<unsigned>((ex - bx) * (ey - by))); }
        }
    }
    data = p.px.data();
    rowBytes = w * planes;
    return kFine;
}
void store() {  // what was written goes into the result, where the picture is and where something may change
    Piece& p = g_outPiece;
    if (!p.there) return;
    const int planes = p.hi - p.lo + 1, w = p.at.right - p.at.left, most = g_work.kind == 4 || g_work.kind == 5 ? 4 : 3;
    const Box16 f = g_record.filterRect;
    for (int y = std::max(p.at.top, f.top); y < std::min(p.at.bottom, f.bottom); ++y)
        for (int x = std::max(p.at.left, f.left); x < std::min(p.at.right, f.right); ++x) {
            const std::uint8_t* s = p.px.data() + (static_cast<std::size_t>(y - p.at.top) * w + (x - p.at.left)) * planes;
            std::uint8_t* o = g_work.to.data() + (static_cast<std::size_t>(y) * g_work.w + x) * 4;
            for (int c = 0; c < planes; ++c) if (p.lo + c < most) o[p.lo + c] = s[c];
        }
}
std::int16_t advance() {
    if (aborted()) return kCancelled;
    Record& r = g_record;
    store();
    std::int16_t e = kFine;
    if (r.haveMask && !r.maskRect.empty()) e = fill(g_maskPiece, r.maskRect, 0, 0, g_work.selection.data(), 1, r.maskPadding, r.maskRate, r.maskData, r.maskRowBytes);
    else { g_maskPiece = {}; r.maskData = nullptr; r.maskRowBytes = 0; }
    if (e != kFine) return e;
    if (!r.inRect.empty()) e = fill(g_inPiece, r.inRect, r.inLoPlane, r.inHiPlane, g_work.from.data(), 4, r.inputPadding, r.inputRate, r.inData, r.inRowBytes);
    else { g_inPiece = {}; r.inData = nullptr; r.inRowBytes = 0; }
    if (e != kFine) return e;
    if (!r.outRect.empty()) e = fill(g_outPiece, r.outRect, r.outLoPlane, r.outHiPlane, g_work.to.data(), 4, r.outputPadding, kOne, r.outData, r.outRowBytes);
    else { g_outPiece = {}; r.outData = nullptr; r.outRowBytes = 0; }
    if (e != kFine) g_outPiece = {};
    return e;
}
void hostProc(std::int16_t, std::intptr_t*) {}
void event(void*) {}

void prepare(const Json& j) {
    Record& r = g_record;
    const Mem parameters = r.parameters;  // the plug-in's own, from the last time
    r = {};
    r.parameters = parameters;
    const auto short_ = [](int v) { return static_cast<std::int16_t>(std::clamp(v, -32768, 32767)); };
    const auto& f = j.at("filter").asArray();
    const auto n = [](const Json& v) { return static_cast<int>(v.asNumber()); };
    r.aborted = aborted;
    r.progress = progress;
    r.imageSize = r.wholeSize = {short_(g_work.h), short_(g_work.w)};
    if (f.size() == 4) r.filterRect = {short_(n(f[1])), short_(n(f[0])), short_(n(f[1]) + n(f[3])), short_(n(f[0]) + n(f[2]))};
    r.maxSpace = r.bufferSpace = space();
    const Shown& s = shown();
    for (int i = 0; i < 3; ++i) { r.foreColour[i] = s.fore[i]; r.backColour[i] = s.back[i]; }
    const auto deep = [](const std::uint8_t* c) { return Colour16{static_cast<std::uint16_t>(c[0] * 257), static_cast<std::uint16_t>(c[1] * 257), static_cast<std::uint16_t>(c[2] * 257)}; };
    r.foreground = deep(s.fore);
    r.background = deep(s.back);
    r.hostSignature = code("8BIM");
    r.hostProc = hostProc;
    r.imageMode = 3;
    r.imageHRes = r.imageVRes = static_cast<Fixed>(s.ppi * kOne);
    r.monitor = {static_cast<Fixed>(2.2 * kOne), static_cast<Fixed>(0.64 * kOne), static_cast<Fixed>(0.33 * kOne), static_cast<Fixed>(0.30 * kOne), static_cast<Fixed>(0.60 * kOne), static_cast<Fixed>(0.15 * kOne), static_cast<Fixed>(0.06 * kOne), static_cast<Fixed>(0.3127 * kOne), static_cast<Fixed>(0.3290 * kOne), 0};
    r.platform = &g_window;
    r.buffers = &kBuffers;
    r.resources = &kResources;
    r.processEvent = event;
    r.show = show;
    r.handles = &kHandles;
    r.filterCase = static_cast<std::int16_t>(g_work.kind);
    r.dummyPlaneValue = -1;
    r.advance = advance;
    r.supportsAbsolute = 1;
    r.getPropertyOld = kProperties.get;
    r.supportsPadding = 1;
    r.inputPadding = r.outputPadding = r.maskPadding = -3;
    r.samplingSupport = 1;
    r.inputRate = r.maskRate = kOne;
    r.colours = colours;
    const bool layer = g_work.kind >= 4, kept = g_work.kind >= 6, selected = !g_work.selection.empty();
    r.planes = layer ? 4 : 3;
    r.haveMask = selected;
    r.autoMask = selected && !j.at("outside").asBool();
    r.inLayerPlanes = r.absLayerPlanes = layer ? 3 : 0;
    r.inTransparencyMask = r.absTransparencyMask = layer ? 1 : 0;
    r.inNonLayerPlanes = r.absNonLayerPlanes = layer ? 0 : 3;
    r.outLayerPlanes = layer ? 3 : 0;
    r.outTransparencyMask = layer && !kept ? 1 : 0;
    r.outNonLayerPlanes = layer ? 0 : 3;
    r.inColumnBytes = r.planes;
    r.outColumnBytes = layer && !kept ? 4 : 3;
    r.inPlaneBytes = r.outPlaneBytes = 1;
    r.images = &kImages;
    r.properties = &kProperties;
    r.inTileHeight = r.absTileHeight = r.outTileHeight = r.maskTileHeight = short_(std::min(g_work.h, 1024));
    r.inTileWidth = r.absTileWidth = r.outTileWidth = r.maskTileWidth = short_(std::min(g_work.w, 1024));
    const bool silent = j.at("silent").asBool();
    g_recorded.play = silent ? 0 : 1;
    g_recorded.record = silent ? 2 : 0;
    g_recorded.write = &kWrite;
    g_recorded.read = &kRead;
    r.recorded = &g_recorded;
    g_error.fill(0);
    r.errorText = g_error.data();
    r.suites = &kSuites;
    r.depth = 8;
    r.canUseProfiles = 0;
}
std::string wordsFor(std::int16_t e) {
    switch (e) {
    case kSeeText: return utf8(reinterpret_cast<const char*>(g_error.data() + 1), g_error[0]);
    case kNoMemory: return "There was not memory enough for it";
    case kFilterBadMode: return "It does not work on pictures like this one";
    case kFilterBadParameters: return "It was given settings it does not know";
    case kHostLacks: return "It asks for something only Photoshop has";
    default: return "It stopped with error " + std::to_string(e);
    }
}
bool some() { return !g_record.inRect.empty() || !g_record.outRect.empty() || !g_record.maskRect.empty(); }

Entry g_entry = nullptr;
std::string g_opened;
std::int16_t call(Selector s) { std::int16_t e = kFine; g_entry(static_cast<std::int16_t>(s), &g_record, &g_data, &e); return e; }
std::int16_t filter(bool silent) {
    std::int16_t e = kFine;
    if (!silent) e = call(Selector::Parameters);
    if (e != kFine) return e;
    if ((e = call(Selector::Prepare)) != kFine) return e;
    if ((e = call(Selector::Start)) != kFine) return e;
    while (some()) {
        e = advance();
        if (e == kFine) e = call(Selector::Continue);
        if (e == kFine && aborted()) e = kCancelled;
        if (e != kFine) { (void)call(Selector::Finish); return e; }
    }
    if ((e = advance()) != kFine) return e;  // the last piece
    return call(Selector::Finish);
}
void work(const Json& j) {
    const auto text = [&](const char* k) { return j.at(k).asString(); };
    const std::string path = text("path"), entry = text("entry");
    if (g_opened != path + "|" + entry) {
        const std::filesystem::path file = wide(path);
        SetCurrentDirectoryW(file.parent_path().c_str());  // some look there for what is theirs
        const HMODULE m = LoadLibraryExW(file.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const DWORD why = GetLastError();
        g_entry = m ? reinterpret_cast<Entry>(reinterpret_cast<void*>(GetProcAddress(m, entry.c_str()))) : nullptr;
        if (!g_entry) { const std::string s = m ? "The file has no \"" + entry + "\" to call" : why == ERROR_MOD_NOT_FOUND ? "Windows did not open it: something it needs is not on this computer" : "Windows did not open it (error " + std::to_string(why) + ")"; send(wire::Kind::Failed, s.data(), s.size()); return; }
        g_opened = path + "|" + entry;
        g_data = 0;
        g_record = {};
    }
    g_cancelled = false;
    g_inPiece = g_outPiece = g_maskPiece = {};
    prepare(j);
    const std::int16_t e = filter(j.at("silent").asBool());
    if (e == kFine) send(wire::Kind::Done, g_work.to.data(), g_work.to.size());
    else if (e == kCancelled || e > 0 || g_cancelled) send(wire::Kind::Cancelled);  // above nought: it has said why itself
    else { const std::string s = wordsFor(e); send(wire::Kind::Failed, s.data(), s.size()); }
}
}  // namespace

namespace host8bf {
Shown& shown() { static Shown s; return s; }
Flag aborted() {
    DWORD there = 0;
    if (!PeekNamedPipe(g_in, nullptr, 0, nullptr, &there, nullptr)) leave();  // the program is gone
    if (there >= sizeof(wire::Frame)) { wire::Frame f; if (!read(&f, sizeof f)) leave(); if (static_cast<wire::Kind>(f.kind) == wire::Kind::Cancel) g_cancelled = true; }
    return g_cancelled;
}
void progress(std::int32_t done, std::int32_t total) {
    static std::uint32_t last = 1000;
    const auto now = static_cast<std::uint32_t>(std::clamp<std::int64_t>(total > 0 ? static_cast<std::int64_t>(done) * 100 / total : 0, 0, 100));
    if (now != last) { last = now; send(wire::Kind::Progress, &now, sizeof now); }
}
}  // namespace host8bf

int main(int count, char** args) {
    if (count < 3) return 2;
    g_in = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::strtoull(args[1], nullptr, 10)));
    g_out = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::strtoull(args[2], nullptr, 10)));
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);  // a fall is told by the program, not by Windows
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS*) -> LONG { TerminateProcess(GetCurrentProcess(), 3); return EXCEPTION_EXECUTE_HANDLER; });
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (;;) {
        wire::Frame f;
        if (!read(&f, sizeof f) || f.magic != wire::kMagic || f.size > wire::kMost) leave();
        if (static_cast<wire::Kind>(f.kind) != wire::Kind::Start) continue;  // a "stop" that came after the end
        std::uint32_t length = 0;
        if (f.size < sizeof length || !read(&length, sizeof length) || length > f.size - sizeof length || length > (1u << 20)) leave();
        std::string said(length, '\0');
        if (!read(said.data(), said.size())) leave();
        const auto j = Json::parse(said);
        if (!j) leave();
        const Json& ask = j.value();
        const auto n = [&](const char* k) { return static_cast<int>(ask.at(k).asNumber()); };
        g_work = {n("width"), n("height"), n("case"), {}, {}, {}};
        if (g_work.w < 1 || g_work.h < 1 || g_work.w > 30000 || g_work.h > 30000) leave();
        const std::size_t pixels = static_cast<std::size_t>(g_work.w) * g_work.h, selected = ask.at("selected").asBool() ? pixels : 0;
        if (f.size != sizeof length + length + pixels * 4 + selected) leave();
        g_work.from.resize(pixels * 4);
        g_work.selection.resize(selected);
        if (!read(g_work.from.data(), g_work.from.size()) || !read(g_work.selection.data(), g_work.selection.size())) leave();
        g_work.to = g_work.from;
        Shown& s = shown();
        s.w = g_work.w; s.h = g_work.h; s.rgba = g_work.from.data(); s.ppi = std::clamp(ask.at("ppi").asNumber(72), 1.0, 30000.0); s.title = ask.at("title").asString(); s.name = wide(ask.at("name").asString());
        for (std::size_t i = 0; i < 3; ++i) { const auto of = [&](const char* k) { const auto& l = ask.at(k).asArray(); return static_cast<std::uint8_t>(i < l.size() ? std::clamp(l[i].asNumber(), 0.0, 255.0) : 0); }; s.fore[i] = of("fore"); s.back[i] = of("back"); }
        // A window that is not seen, where the program's is: the plug-in's opens in the middle of it.
        const auto& at = ask.at("window").asArray();
        const auto side = [&](std::size_t i) { return i < at.size() ? static_cast<int>(at[i].asNumber()) : 0; };
        if (!s.window) s.window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, side(0), side(1), std::max(1, side(2)), std::max(1, side(3)), nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        else SetWindowPos(s.window, nullptr, side(0), side(1), std::max(1, side(2)), std::max(1, side(3)), SWP_NOZORDER | SWP_NOACTIVATE);
        g_window.window = s.window;
        SetForegroundWindow(s.window);
        work(ask);
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
    }
}
