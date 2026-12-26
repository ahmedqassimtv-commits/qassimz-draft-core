// Draft Core engine - the process a plug-in runs in, seen from this side (see Plugins.h).
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "PluginProtocol.h"
#include "qd/core/Json.h"
#include "qd/photo/Plugins.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace qd::photo {
namespace wire = plugin_wire;

#ifdef _WIN32
namespace {
struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE v) : h(v) {}
    Handle(Handle&& o) noexcept : h(std::exchange(o.h, nullptr)) {}
    Handle& operator=(Handle&& o) noexcept { if (this != &o) { close(); h = std::exchange(o.h, nullptr); } return *this; }
    ~Handle() { close(); }
    void close() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); h = nullptr; }
};
std::filesystem::path pathOf(const std::string& s) { return {std::u8string(s.begin(), s.end())}; }
std::filesystem::path hostBeside() {
    std::array<wchar_t, 32768> own{};
    const DWORD n = GetModuleFileNameW(nullptr, own.data(), static_cast<DWORD>(own.size()));
    return std::filesystem::path(std::wstring(own.data(), n)).parent_path() / L"qd-8bf-host.exe";
}
}  // namespace
#endif

struct PluginRun::Process {
#ifdef _WIN32
    Handle process, job, in, out;
#endif
    std::mutex writing;
    mutable std::mutex telling;  // of what follows
    std::string why;
    std::vector<std::uint8_t> made;
    std::optional<std::chrono::steady_clock::time_point> stopped;  // when it was told to
    std::jthread worker;

#ifdef _WIN32
    bool write(const void* data, std::size_t n) {
        const auto* p = static_cast<const char*>(data);
        while (n) { DWORD put = 0; if (!WriteFile(in.h, p, static_cast<DWORD>(std::min<std::size_t>(n, 1u << 20)), &put, nullptr) || !put) return false; p += put; n -= put; }
        return true;
    }
    bool read(void* data, std::size_t n) {
        auto* p = static_cast<char*>(data);
        while (n) { DWORD got = 0; if (!ReadFile(out.h, p, static_cast<DWORD>(std::min<std::size_t>(n, 1u << 20)), &got, nullptr) || !got) return false; p += got; n -= got; }
        return true;
    }
    bool alive() const { return process.h && WaitForSingleObject(process.h, 0) == WAIT_TIMEOUT; }
    void kill() { if (process.h) { TerminateProcess(process.h, 1); WaitForSingleObject(process.h, 2000); } }  // it only asks: whoever is told that it ended finds it so
    // Only its two pipes go into the process; it lives in a job, so nothing of it is left when this program ends, and what
    // it may take of the memory has a limit. It still runs as the person who started this program does: a plug-in's own
    // window, its files and its licence need that. See docs/FORMATS_AND_PLUGINS.md.
    static Result<std::unique_ptr<Process>> start(const std::string& host) {
        const std::filesystem::path exe = host.empty() ? hostBeside() : pathOf(host);
        std::error_code e;
        if (!std::filesystem::exists(exe, e)) return makeError("qd-8bf-host.exe, which runs plug-ins, is not beside the program");
        auto p = std::make_unique<Process>();
        SECURITY_ATTRIBUTES pass{sizeof pass, nullptr, TRUE};
        Handle theirIn, theirOut;
        if (!CreatePipe(&theirIn.h, &p->in.h, &pass, 1 << 20) || !CreatePipe(&p->out.h, &theirOut.h, &pass, 1 << 20)) return makeError("Windows gave no pipe to the plug-in's process");
        SetHandleInformation(p->in.h, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(p->out.h, HANDLE_FLAG_INHERIT, 0);
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<char> room(size);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
        std::array<HANDLE, 2> given{theirIn.h, theirOut.h};
        if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return makeError("Windows did not prepare the plug-in's process");
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof si;
        si.lpAttributeList = list;
        PROCESS_INFORMATION pi{};
        std::wstring line = L"\"" + exe.wstring() + L"\" " + std::to_wstring(reinterpret_cast<std::uintptr_t>(theirIn.h)) + L" " + std::to_wstring(reinterpret_cast<std::uintptr_t>(theirOut.h));
        const bool begun = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, given.data(), sizeof given, nullptr, nullptr) &&
                           CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(list);
        if (!begun) return makeError("the plug-in's process did not start");
        const Handle thread(pi.hThread);
        p->process = Handle(pi.hProcess);
        p->job = Handle(CreateJobObjectW(nullptr, nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limits.ProcessMemoryLimit = static_cast<SIZE_T>(8) << 30;
        if (!p->job.h || !SetInformationJobObject(p->job.h, JobObjectExtendedLimitInformation, &limits, sizeof limits) || !AssignProcessToJobObject(p->job.h, p->process.h)) {
            p->kill();  // it never runs without its limits
            return makeError("the plug-in's process could not be kept inside its limits");
        }
        AllowSetForegroundWindow(pi.dwProcessId);
        ResumeThread(thread.h);
        return p;
    }
#else
    bool write(const void*, std::size_t) { return false; }
    bool read(void*, std::size_t) { return false; }
    bool alive() const { return false; }
    void kill() {}
    static Result<std::unique_ptr<Process>> start(const std::string&) { return makeError("plug-ins made for Photoshop run on Windows only"); }
#endif
    void say(std::string s) { const std::lock_guard lock(telling); why = std::move(s); }
};

PluginRun::PluginRun(FilterPlugin plugin, std::unique_ptr<Process> process) : m_plugin(std::move(plugin)), m_process(std::move(process)) {}
PluginRun::~PluginRun() {
    m_process->kill();  // which ends what the worker waits for
    if (m_process->worker.joinable()) m_process->worker.join();
}
Result<std::unique_ptr<PluginRun>> PluginRun::start(const FilterPlugin& plugin, PluginAsk ask, const std::string& host) {
    if (!plugin.why.empty()) return makeError(plugin.why);
    auto process = Process::start(host);
    if (!process) return process.error();
    std::unique_ptr<PluginRun> run(new PluginRun(plugin, std::move(*process)));
    if (auto r = run->again(std::move(ask)); !r) return r.error();
    return run;
}
bool PluginRun::alive() const { return m_state != State::Running && m_process->alive(); }
Result<void> PluginRun::again(PluginAsk ask) {
    const auto pixels = static_cast<std::size_t>(std::max(0, ask.w)) * static_cast<std::size_t>(std::max(0, ask.h));
    if (!pixels || ask.w > 30000 || ask.h > 30000) return makeError("plug-ins take pictures of up to 30,000 pixels a side");
    if (ask.rgba.size() != pixels * 4 || (!ask.selection.empty() && ask.selection.size() != pixels)) return makeError("not a picture");
    if (!m_process->alive()) return makeError("the plug-in's process has ended");
    if (m_process->worker.joinable()) m_process->worker.join();
    m_process->stopped.reset();
    m_process->made.clear();
    m_progress = 0;
    m_state = State::Running;
    m_process->worker = std::jthread([this, a = std::move(ask)]() mutable { work(std::move(a)); });
    return {};
}
void PluginRun::work(PluginAsk a) {
    bool clear = false;
    for (std::size_t i = 3; i < a.rgba.size() && !clear; i += 4) clear = a.rgba[i] != 255;
    const int kind = pluginCase(m_plugin, clear, !a.selection.empty());
    if (!kind) { m_process->say("It does not take a layer like this one"); m_state = State::Failed; return; }
    const auto list = [](const auto&... v) { return Json(Json::Array{Json(static_cast<int>(v))...}); };
    Json j = Json::object();
    j["path"] = Json(m_plugin.path); j["entry"] = Json(m_plugin.entry); j["name"] = Json(m_plugin.name); j["title"] = Json(a.title);
    j["width"] = Json(a.w); j["height"] = Json(a.h); j["case"] = Json(kind); j["selected"] = Json(!a.selection.empty()); j["silent"] = Json(a.silent); j["ppi"] = Json(a.ppi);
    j["outside"] = Json(m_plugin.told && (m_plugin.takes[static_cast<std::size_t>(kind - 1) * 4 + 2] & 8) != 0);
    j["filter"] = list(a.filter.x, a.filter.y, a.filter.w, a.filter.h);
    j["window"] = list(a.window[0], a.window[1], a.window[2], a.window[3]);
    j["fore"] = list(a.fore[0], a.fore[1], a.fore[2]); j["back"] = list(a.back[0], a.back[1], a.back[2]);
    const std::string said = j.dump(0);
    const auto length = static_cast<std::uint32_t>(said.size());
    wire::Frame f{wire::kMagic, static_cast<std::uint32_t>(wire::Kind::Start), sizeof length + said.size() + a.rgba.size() + a.selection.size()};
    bool ok = false;
    {
        const std::lock_guard lock(m_process->writing);
        ok = m_process->write(&f, sizeof f) && m_process->write(&length, sizeof length) && m_process->write(said.data(), said.size()) && m_process->write(a.rgba.data(), a.rgba.size()) && m_process->write(a.selection.data(), a.selection.size());
    }
    const std::size_t size = a.rgba.size();
    a = {};
    while (ok) {
        ok = m_process->read(&f, sizeof f) && f.magic == wire::kMagic && f.size <= wire::kMost;
        if (!ok) break;
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(f.size));
        ok = m_process->read(bytes.data(), bytes.size());
        if (!ok) break;
        const auto what = static_cast<wire::Kind>(f.kind);
        if (what == wire::Kind::Progress && bytes.size() == 4) { std::uint32_t v = 0; std::memcpy(&v, bytes.data(), 4); m_progress = static_cast<int>(std::min(v, 100u)); }
        else if (what == wire::Kind::Cancelled) { m_state = State::Cancelled; return; }
        else if (what == wire::Kind::Failed) { m_process->say(std::string(bytes.begin(), bytes.end())); m_state = State::Failed; return; }
        else if (what == wire::Kind::Done && bytes.size() == size) { { const std::lock_guard lock(m_process->telling); m_process->made = std::move(bytes); } m_state = State::Done; return; }
        else break;
    }
    bool told = false;
    { const std::lock_guard lock(m_process->telling); told = m_process->stopped.has_value(); if (!told) m_process->why = "\"" + m_plugin.name + "\" stopped by itself. The picture is as it was"; }
    m_process->kill();
    m_state = told ? State::Cancelled : State::Failed;
}
PluginRun::State PluginRun::state() {
    bool late = false;
    if (m_state == State::Running) { const std::lock_guard lock(m_process->telling); late = m_process->stopped && std::chrono::steady_clock::now() - *m_process->stopped > std::chrono::seconds(3); }
    if (late) m_process->kill();
    return m_state;
}
std::string PluginRun::why() const { const std::lock_guard lock(m_process->telling); return m_process->why; }
std::vector<std::uint8_t> PluginRun::take() { const std::lock_guard lock(m_process->telling); return std::exchange(m_process->made, {}); }
void PluginRun::cancel() {
    { const std::lock_guard lock(m_process->telling); if (m_state != State::Running || m_process->stopped) return; m_process->stopped = std::chrono::steady_clock::now(); }
    if (const std::unique_lock lock(m_process->writing, std::try_to_lock); lock) { const wire::Frame f{wire::kMagic, static_cast<std::uint32_t>(wire::Kind::Cancel), 0}; (void)m_process->write(&f, sizeof f); }
}

}  // namespace qd::photo
