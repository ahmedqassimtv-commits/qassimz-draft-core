#pragma once
// Draft Core engine (EffectDraft Space) - native document format.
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
#include <map>
#include <string>
#include <vector>

#include "qd/project/Project.h"

namespace qd {

class ZipArchive {
public:
    void add(const std::string& name, std::vector<uint8_t> data, bool compress = true);
    void add(const std::string& name, const std::string& text, bool compress = true);
    Result<void> write(const std::string& path) const;

    static Result<ZipArchive> read(const std::string& path);
    const std::vector<uint8_t>* find(const std::string& name) const;
    std::vector<std::string> names() const;

private:
    struct Entry { std::string name; std::vector<uint8_t> data; bool compress; };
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
