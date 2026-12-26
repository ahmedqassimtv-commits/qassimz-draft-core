#pragma once
// Draft Core engine (EffectDraft Suite) - the Project panel (Premiere's Project panel): every piece of media the
// user imported and the bins they sorted it into. Saved with the project. Clips on timelines still refer to
// media by path; an item here is the media as the user sees it in the panel (name, bin, label colour).
// Edits go through Editor (one undo step each), never directly.
#include <map>
#include <set>
#include <string>
#include <vector>

#include "qd/media/Interpretation.h"
#include "qd/core/Id.h"
#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/core/Time.h"

namespace qd {

struct Bin {
    ObjectId id = 0;
    std::string name;
    ObjectId parent = 0;  // 0 = top level
    // A search bin: it holds nothing of its own and shows whatever in the project matches these words.
    std::string search;
};

// Label colours by index (Premiere has sixteen); 0 means "no label" (the media type's default colour).
constexpr int kLabelCount = 16;

struct MediaItem {
    ObjectId id = 0;
    std::string path;   // absolute path of the source file
    std::string name;   // shown in the panel; starts as the file name
    ObjectId bin = 0;   // 0 = top level
    int label = 0;      // 0 = none, 1..kLabelCount
    // A subclip: a part [in, out) of the file with a name of its own. A file has one item that is the whole of it and
    // any number of subclips. out 0 = the whole file.
    Time in, out;
    bool held = false;  // Restrict Trims to Subclip: a clip made of it is trimmed no further than its ends
    // Where it lies in the freeform view, in tiles from the top left corner; below 0 = not placed yet.
    float x = -1, y = -1;
    bool isSubclip() const { return out > Time{}; }
};

struct ProjectPanel {
    std::vector<Bin> bins;
    std::vector<MediaItem> items;

    const Bin* findBin(ObjectId id) const;
    const MediaItem* findItem(ObjectId id) const;
    const MediaItem* findPath(const std::string& path) const;  // the item that is the whole file
    // Files made offline on purpose: they are there, or not, and are not read until they are linked again.
    std::set<std::string> offline;
    std::map<std::string, Interpretation> interpret;  // by path; only what is not plain
    // Auto Detect Log: files are read in the space their camera wrote down, P3 and Rec.601 too. A project from before there
    // was a choice does not have it, and looks as it did.
    bool detectColor = false;
    // True if `bin` is `ancestor` or sits somewhere inside it.
    bool binInside(ObjectId bin, ObjectId ancestor) const;

    Json toJson() const;
    static Result<ProjectPanel> fromJson(const Json& j);
};

} // namespace qd
