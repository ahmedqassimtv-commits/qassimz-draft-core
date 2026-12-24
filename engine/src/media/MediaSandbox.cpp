#include "qd/media/MediaSandbox.h"

#include "qd/core/SafeFile.h"

#ifdef _WIN32
#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <thread>
#include <filesystem>
#include <mutex>
#include <optional>

#include "qcore/host/worker_supervisor.hpp"
#include "qcore/ipc/first_frame.hpp"
#include "qcore/ipc/protocol.hpp"
#include "qcore/security/process_hardening.hpp"
#include "qcore/storage/rollback_store.hpp"
#endif

namespace qd {

const char* sandboxVerdictName(SandboxVerdict v) {
    switch (v) {
        case SandboxVerdict::Ok: return "ok";
        case SandboxVerdict::Unsupported: return "unsupported";
        case SandboxVerdict::Rejected: return "rejected";
        case SandboxVerdict::Crashed: return "crashed";
        case SandboxVerdict::Unavailable: return "unavailable";
    }
    return "unavailable";
}

#ifdef _WIN32

namespace {

namespace host = qcore::host;
namespace sec = qcore::security;
namespace ipc = qcore::ipc;

std::string describe(const qcore::error& e) {
    return e.message.empty() ? ("error " + std::to_string(e.code)) : e.message;
}

// A disk inside the computer, or a card or stick put into it, which is how footage arrives from a camera. Not another
// computer: a file there can change hands, or stop answering, while it is being read.
bool onThisComputer(const std::filesystem::path& file) {
    const std::wstring root = file.root_name().native();  // a copy: root_name() is gone at the end of this line
    if (!file.is_absolute() || root.size() != 2U || root[1] != L':') return false;
    const UINT kind = ::GetDriveTypeW(file.root_path().c_str());
    return kind == DRIVE_FIXED || kind == DRIVE_REMOVABLE;
}

// Where the file really is. A person keeps whole folders behind a link (a drive that filled up, a library moved to
// another disk), so the folder is followed to its real place and every check below is then made there: a drive of
// this computer, no reparse point anywhere on the way, a regular file. The file itself is not followed: a link in place of
// a file is refused as before. A folder that cannot be followed is left as it was given, for the checks to refuse.
std::filesystem::path behindFolderLinks(const std::filesystem::path& file) {
    if (!onThisComputer(file) || !file.has_filename()) return file;  // nothing off this computer is even asked for
    const HANDLE raw = ::CreateFileW(file.parent_path().c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return file;
    const sec::unique_file_handle folder(raw);
    std::wstring real(32768, L'\0');
    const DWORD n = ::GetFinalPathNameByHandleW(folder.native_handle(), real.data(), static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (n == 0 || n >= real.size()) return file;
    real.resize(n);
    // \\?\D:\folder is a drive; \\?\UNC\... is another computer, and the drive check refuses it.
    if (real.rfind(L"\\\\?\\", 0) != 0 || real.size() < 7 || real[5] != L':') return std::filesystem::path(real) / file.filename();
    return std::filesystem::path(real.substr(4)) / file.filename();
}

SandboxResult verdict(SandboxVerdict v, std::string reason) {
    SandboxResult r;
    r.verdict = v;
    r.reason = std::move(reason);
    return r;
}

} // namespace

struct MediaSandbox::Impl {
    std::unique_ptr<qcore::storage::persistent_rollback_guard> rollback;
    std::unique_ptr<host::worker_supervisor> supervisor;
    std::mutex requestMutex;  // one first-frame request at a time (the worker's own limit)
};

MediaSandbox::MediaSandbox(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

MediaSandbox::~MediaSandbox() {
    if (m_impl && m_impl->supervisor) (void)m_impl->supervisor->stop();
}

Result<std::unique_ptr<MediaSandbox>> MediaSandbox::start(const std::string& stateDirectory,
                                                          const std::string& workerExe) {
    if (stateDirectory.empty()) return makeError("isolated decoding: no state folder");
    auto impl = std::make_unique<Impl>();
    const std::filesystem::path state = pathFromUtf8(stateDirectory);
    // Private to the current user (DACL), as qcore secures its own data directory.
    if (auto r = sec::secure_data_directory(state); !r.has_value())
        return makeError("isolated decoding: cannot secure " + stateDirectory + ": " + describe(r.error()));
    auto guard = qcore::storage::persistent_rollback_guard::open(state / "rollback-state.qsec");
    if (!guard.has_value())
        return makeError("isolated decoding: rollback guard: " + describe(guard.error()));
    impl->rollback = std::move(guard).take_value();

    host::worker_supervisor_options o;
    if (!workerExe.empty()) o.worker_exe = pathFromUtf8(workerExe);
    o.require_app_container = true;    // no unrestricted fallback
    o.require_signed_worker = true;    // digest pin from this build, or an approved signature
    o.rollback_guard = impl->rollback.get();
    auto made = host::worker_supervisor::create(std::move(o));
    if (!made.has_value()) return makeError("isolated decoding: " + describe(made.error()));
    impl->supervisor = std::move(made).take_value();
    if (auto r = impl->supervisor->start(); !r.has_value())
        return makeError("isolated decoding: cannot start the worker: " + describe(r.error()));
    auto first = impl->supervisor->wait_first_outcome(std::chrono::seconds(20));
    if (!first.has_value()) {
        (void)impl->supervisor->stop();
        return makeError("isolated decoding: " + describe(first.error()));
    }
    if (first.value().state != host::worker_state::running) {
        const std::string why = first.value().last_error ? describe(*first.value().last_error)
                                                         : std::string(host::worker_state_name(first.value().state));
        (void)impl->supervisor->stop();
        return makeError("isolated decoding: the worker did not start: " + why);
    }
    return std::unique_ptr<MediaSandbox>(new MediaSandbox(std::move(impl)));
}

SandboxStatus MediaSandbox::status() const {
    SandboxStatus s;
    const auto st = m_impl->supervisor->status();
    s.running = st.state == host::worker_state::running;
    s.state = std::string(host::worker_state_name(st.state));
    s.restarts = st.restart_count;
    s.workerPid = st.worker_pid;
    if (st.last_error) s.lastError = describe(*st.last_error);
    return s;
}

SandboxResult MediaSandbox::firstFrame(const std::string& path, std::chrono::milliseconds timeout) {
    std::lock_guard serial(m_impl->requestMutex);
    const std::filesystem::path file = behindFolderLinks(pathFromUtf8(path));

    // A worker restarting after an earlier file is waited for (bounded), so a later file is never blamed for
    // a crash it did not cause. Only a worker that was running when this request went out can be "Crashed".
    for (auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);;) {
        const auto st = m_impl->supervisor->status();
        if (st.state == host::worker_state::running) break;
        if (st.state == host::worker_state::failed || st.state == host::worker_state::stopped ||
            std::chrono::steady_clock::now() >= until)
            return verdict(SandboxVerdict::Unavailable,
                           "the isolated worker is " + std::string(host::worker_state_name(st.state)) +
                               (st.last_error ? ": " + describe(*st.last_error) : std::string()));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    // The same gate qcore's host applies before granting a file to the worker.
    if (!onThisComputer(file))
        return verdict(SandboxVerdict::Rejected, "the file is on a network drive, not on this computer: copy it to one of its drives first");
    auto opened = sec::open_file_no_reparse(file);
    if (!opened.has_value()) return verdict(SandboxVerdict::Rejected, describe(opened.error()));
    auto input = std::make_shared<sec::unique_file_handle>(std::move(opened).take_value());
    LARGE_INTEGER size{};
    if (::GetFileType(input->native_handle()) != FILE_TYPE_DISK ||
        ::GetFileSizeEx(input->native_handle(), &size) == FALSE)
        return verdict(SandboxVerdict::Rejected, "the file cannot be read");
    if (size.QuadPart <= 0) return verdict(SandboxVerdict::Rejected, "the file is empty");
    if (static_cast<std::uint64_t>(size.QuadPart) > ipc::kFirstFrameMaxInput)
        return verdict(SandboxVerdict::Rejected, "the file is larger than 16 TB");
    auto output = std::make_shared<sec::unique_file_handle>(::CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, ipc::kFirstFrameOutputCapacity, nullptr));
    if (!*output) return verdict(SandboxVerdict::Unavailable, "could not allocate the output section");

    struct Wait {
        std::mutex m;
        std::condition_variable cv;
        std::optional<qcore::result<std::vector<std::uint8_t>>> reply;
    };
    auto wait = std::make_shared<Wait>();
    m_impl->supervisor->call_first_frame({input, output}, [wait](qcore::result<std::vector<std::uint8_t>> r) {
        std::lock_guard l(wait->m);
        wait->reply.emplace(std::move(r));
        wait->cv.notify_all();
    });
    std::unique_lock l(wait->m);
    if (!wait->cv.wait_for(l, timeout, [&] { return wait->reply.has_value(); }))
        return verdict(SandboxVerdict::Crashed, "the worker did not answer in time on this file");
    auto reply = std::move(*wait->reply);
    l.unlock();

    if (!reply.has_value()) {
        const auto& e = reply.error();
        // The worker read the file and declined it, and is still running. Its reason does not cross the channel
        // (qcore sends only the error code, by design), and none is needed: what matters is that the file was
        // read safely. Danger is the worker dying or hanging, below.
        if (e.code == ipc::errors::kIpcHandlerFailed)
            return verdict(SandboxVerdict::Unsupported, "the isolated worker read the file safely but cannot decode it");
        if (e.code == ipc::errors::kIpcNotConnected || e.code == ipc::errors::kIpcTransportError ||
            e.code == ipc::errors::kIpcTimeout || e.code == ipc::errors::kIpcCancelled) {
            // The worker was there when the request was queued: it went away while reading this file.
            return verdict(SandboxVerdict::Crashed, "the worker stopped while reading this file (" + describe(e) + ")");
        }
        return verdict(SandboxVerdict::Unavailable, describe(e));
    }
    const auto header = ipc::parse_first_frame_reply(reply.value());
    if (!header || header->png_size == 0 || header->png_size > ipc::kFirstFrameOutputCapacity ||
        header->width == 0 || header->height == 0 || header->width > ipc::kFirstFrameMaxDimension ||
        header->height > ipc::kFirstFrameMaxDimension)
        return verdict(SandboxVerdict::Rejected, "the worker's answer is malformed");
    const auto* bytes = static_cast<const std::uint8_t*>(
        ::MapViewOfFile(output->native_handle(), FILE_MAP_READ, 0, 0, header->png_size));
    if (!bytes) return verdict(SandboxVerdict::Unavailable, "could not map the worker's output");
    SandboxResult ok;
    ok.verdict = SandboxVerdict::Ok;
    ok.width = static_cast<int>(header->width);
    ok.height = static_cast<int>(header->height);
    ok.png.assign(bytes, bytes + header->png_size);
    ::UnmapViewOfFile(bytes);
    // A PNG starts with its 8-byte signature; anything else is not what the worker promised.
    static const std::uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (ok.png.size() < 8 || !std::equal(kPng, kPng + 8, ok.png.begin()))
        return verdict(SandboxVerdict::Rejected, "the worker's output is not a PNG");
    return ok;
}

#else  // not Windows

struct MediaSandbox::Impl {};
MediaSandbox::MediaSandbox(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}
MediaSandbox::~MediaSandbox() = default;

Result<std::unique_ptr<MediaSandbox>> MediaSandbox::start(const std::string&, const std::string&) {
    return makeError("isolated decoding is available on Windows only (the worker runs in an AppContainer)");
}
SandboxStatus MediaSandbox::status() const { return {}; }
SandboxResult MediaSandbox::firstFrame(const std::string&, std::chrono::milliseconds) {
    SandboxResult r;
    r.reason = "isolated decoding is available on Windows only";
    return r;
}

#endif

} // namespace qd
