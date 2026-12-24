#pragma once
// Draft Core engine - isolated media decoding (stage 3 of the qassimz-core merge).
//
// Untrusted media is opened first in qassimz-ipc-worker, never in the editor process. The worker is qcore's
// (merged from qassimz-core) and runs with its full production posture, nothing relaxed:
//   * before every launch the worker binary is verified: its SHA-256 must match the digest the build pinned
//     (or an approved Authenticode signature); the persistent, DPAPI-protected rollback guard refuses older
//     signed manifests;
//   * it runs in an AppContainer (no fallback to an unrestricted process) inside a kill-on-close Job Object,
//     loads DLLs from System32 only, and loads FFmpeg from worker-codecs beside it only when every file
//     matches the build's codec pin;
//   * the channel is a per-launch named pipe whose DACL admits the current user only; both ends check each
//     other's PID; the handshake proves a 32-byte session token passed through the environment;
//   * the worker gets exactly two capabilities per request: the input file (opened here read-only, on a
//     drive of this computer (a disk or a card, never the network), no reparse points, regular file, at most 16 TiB; a linked folder is followed first and all of
//     that is asked of its real place) and an 8 MiB output section. It can open
//     nothing else.
// Video goes through the worker's pinned FFmpeg (allowlisted containers and codecs); photos and design files
// (PNG, JPEG, TIFF, WebP, PSD/PSB, ORA, PDN, KRA, XCF) through qcore's own image readers in the same worker.
// A file that makes the worker crash or hang fails that request; the supervisor restarts the worker with
// bounded backoff and the editor keeps running.
//
// Windows only. Elsewhere start() fails with a clear message and callers keep their in-process path.
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "qd/core/Result.h"

namespace qd {

// What the worker made of a file.
enum class SandboxVerdict {
    Ok,           // decoded: the file is readable and the first frame is in `png`
    Unsupported,  // the worker read it, declined to decode it and kept running (not a danger sign)
    Rejected,     // refused here before the worker saw it: not a local regular file, reparse point, too large...
    Crashed,      // the worker died or stopped answering on this file: treat the file as dangerous
    Unavailable,  // no isolated worker (not Windows, or the worker failed verification / cannot start)
};

struct SandboxResult {
    SandboxVerdict verdict = SandboxVerdict::Unavailable;
    std::string reason;          // the worker's or the supervisor's own words
    int width = 0, height = 0;   // when Ok
    std::vector<std::uint8_t> png;
};

struct SandboxStatus {
    bool running = false;
    std::string state;           // stopped | starting | running | restarting | failed | stopping
    std::uint32_t restarts = 0;
    std::uint32_t workerPid = 0;
    std::string lastError;
};

const char* sandboxVerdictName(SandboxVerdict v);

class MediaSandbox {
public:
    // Starts the worker and waits for its first outcome (verified, sandboxed, handshaken, ping-proven).
    // stateDirectory: private folder for the rollback guard (secured to the current user).
    // workerExe: empty = qassimz-ipc-worker.exe beside the running program (the shipped layout).
    static Result<std::unique_ptr<MediaSandbox>> start(const std::string& stateDirectory,
                                                       const std::string& workerExe = {});
    ~MediaSandbox();
    MediaSandbox(const MediaSandbox&) = delete;
    MediaSandbox& operator=(const MediaSandbox&) = delete;

    SandboxStatus status() const;
    // Opens `path` in the worker and decodes its first frame. Blocks up to `timeout`; one request at a time.
    SandboxResult firstFrame(const std::string& path,
                             std::chrono::milliseconds timeout = std::chrono::seconds(20));

    struct Impl;

private:
    explicit MediaSandbox(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

} // namespace qd
