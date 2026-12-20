#pragma once
// Draft Core engine (EffectDraft Space) - the Project panel (Premiere's Project panel): every piece of media the
// user imported and the bins they sorted it into. Saved with the project. Clips on timelines still refer to
// media by path; an item here is the media as the user sees it in the panel (name, bin, label colour).
// Edits go through Editor (one undo step each), never directly.
#include <string>
#include <vector>

#include "qd/core/Id.h"
#include "qd/core/Json.h"
#include "qd/core/Result.h"

namespace qd {

struct Bin {
    ObjectId id = 0;
    std::string name;
    ObjectId parent = 0;  // 0 = top level
};

// Label colours by index (Premiere has sixteen); 0 means "no label" (the media type's default colour).
constexpr int kLabelCount = 16;

struct MediaItem {
    ObjectId id = 0;
    std::string path;   // absolute path of the source file
    std::string name;   // shown in the panel; starts as the file name
    ObjectId bin = 0;   // 0 = top level
    int label = 0;      // 0 = none, 1..kLabelCount
};

struct ProjectPanel {
    std::vector<Bin> bins;
    std::vector<MediaItem> items;

    const Bin* findBin(ObjectId id) const;
    const MediaItem* findItem(ObjectId id) const;
    const MediaItem* findPath(const std::string& path) const;
    // True if `bin` is `ancestor` or sits somewhere inside it.
    bool binInside(ObjectId bin, ObjectId ancestor) const;

    Json toJson() const;
    static Result<ProjectPanel> fromJson(const Json& j);
};

} // namespace qd
