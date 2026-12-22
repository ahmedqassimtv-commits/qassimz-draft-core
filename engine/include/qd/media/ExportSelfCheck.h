#pragma once
// A proof that every export row this machine offers actually writes a file a reader opens, and says which row did
// not. The point is the sentence a person reads when something is wrong: a format that "works" is proved to come out
// at the size and length it should, and when it does not, one line says which and why.
//
// It runs from the interface (through the C API, logged like any other event) and from the command line
// (`FilmDraftPro2027.exe --self-check-exports`), so CI can run it on Windows and a person can run it after a build.

#include <functional>
#include <string>
#include <vector>

namespace qd {

struct SelfCheckRow {
    std::string id;        // the export row's id, "hevc-mp4"
    std::string label;     // what a person reads, "H.265 (HEVC) · MP4"
    std::string codec;     // the coding as written in the file
    std::string encoder;   // the encoder that actually ran ("hevc_amf", "libvpx-vp9", "")
    bool hardware = false; // that encoder runs on the GPU
    std::string kind;      // "video", "audio", "sequence", "still"
    long long bytes = 0;
    int frames = 0;
    int width = 0, height = 0;
    double seconds = 0;
    bool ran = false;      // the row was offered here and was tried
    bool ok = false;
    std::string reason;    // why it failed, in words; empty when ok

    // One line, the shape the log wants: which row, what came out, pass or fail, and why.
    std::string line() const;
};

struct SelfCheckResult {
    std::vector<SelfCheckRow> rows;
    int passed = 0, failed = 0, skipped = 0;
    std::string folder;
    std::string summary() const;  // "exports: 31 rows, 29 written and read back, 2 failed, 2 not offered here"
};

// `folder` is where the files are written (created if missing, emptied of this check's own files). `onRow` is called
// as each row finishes, so a caller can log the line as it happens instead of waiting for the end.
SelfCheckResult runExportSelfCheck(const std::string& folder, double seconds = 1.0,
                                   const std::function<void(const SelfCheckRow&)>& onRow = {});

}  // namespace qd
