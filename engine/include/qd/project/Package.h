#pragma once
// Draft Core engine (EffectDraft Suite) - native document format.
//
// File extensions (one container format, different "kind" in the manifest):
//   .fdproj    FilmDraft Pro (video editing project; earlier versions wrote .qdmovie, still read)
//   .qdmotion  MotionDraft Pro (motion graphics composition)
//   .qdphoto   FotoDraft (layered image document)
//   .qdsound   AudioDraft (audio session)
//   .qdraft    generic / any app
//
// Container: ZIP (deflate), the same proven approach as .docx/.sketch/.fig-style formats:
//   mimetype            "application/x-qassimz-draft" (stored first, uncompressed, for sniffing)
//   manifest.json       format version, kind, app version, created/modified, required features
//   project.json        the full document model (sequences, tracks, clips, graphs, keyframes)
//   thumbnail.ppm       poster frame for file browsers / recent files
//   media/...           optional: collected media ("package project" / consolidate)
// Unknown entries are preserved by readers -> forward compatible.
// Collected media stream between disk and package: neither direction holds a media file in memory. A package past
// 4 GB (or 65535 entries) uses the ZIP64 records; a smaller one is written without them, byte for byte as before.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "qd/project/Project.h"

namespace qd {

class ZipArchive {
public:
    // The largest size, offset or count the plain ZIP records hold. Past it an entry uses ZIP64.
    static constexpr uint64_t kPlainZipLimit = 0xFFFFFFFFu;

    void add(const std::string& name, std::vector<uint8_t> data, bool compress = true);
    void add(const std::string& name, const std::string& text, bool compress = true);
    // Adds a file as it is on disk (stored, not compressed). It is read when the archive is written.
    void addFile(const std::string& name, const std::string& sourcePath);
    // `plainLimit` is lowered by tests, so the ZIP64 records are exercised without writing 4 GB.
    Result<void> write(const std::string& path, uint64_t plainLimit = kPlainZipLimit) const;

    // Loads every entry. Stored entries whose name starts with `leaveInFile` (when it is not empty) are listed but stay
    // in the file: find() does not return them, extract() copies them out.
    static Result<ZipArchive> read(const std::string& path, const std::string& leaveInFile = {});
    const std::vector<uint8_t>* find(const std::string& name) const;
    std::vector<std::string> names() const;

    // Copies an entry left in the file to `destination`, checking its checksum on the way. Nothing appears at
    // `destination` unless the whole entry is sound.
    Result<void> extract(const std::string& name, const std::string& destination) const;
    // True when `file` has the entry's size and the same bytes at its start, middle and end.
    bool looksLike(const std::string& name, const std::string& file) const;

private:
    struct Entry {
        std::string name;
        std::vector<uint8_t> data;
        bool compress = false;
        std::string file;      // where the bytes are when they are not in `data`
        uint64_t offset = 0;   // of the first byte inside `file`
        uint64_t size = 0;
        uint32_t crc = 0;      // entries read from a package: the checksum it declares
    };
    const Entry* leftInFile(const std::string& name) const;
    std::vector<Entry> m_entries;
};

enum class DocumentKind { Movie, Motion, Photo, Generic, Sound };

struct PackageOptions {
    DocumentKind kind = DocumentKind::Movie;
    const Image* thumbnail = nullptr;
    bool collectMedia = false; // copy referenced media into the package
};

const char* documentExtension(DocumentKind kind);

Result<void> savePackage(const Project& project, const std::string& path, const PackageOptions& opts = {});
// Loads a package. If media was collected, it is extracted next to the package into
// "<name>_media/" and clip paths are re-linked.
Result<ProjectPtr> loadPackage(const std::string& path);

} // namespace qd
