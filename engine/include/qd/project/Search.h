// Draft Core - looks through a whole project for words: what its titles and captions say, its markers, its files and what is
// known about them, and the clips of every sequence.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "qd/project/Project.h"

namespace qd {

struct Found {
    enum class Kind { Text, Marker, File, Clip } kind = Kind::File;
    ObjectId item = 0;                // of the Project panel, for a file
    ObjectId sequence = 0, clip = 0;  // where it is, when it is in a sequence
    double time = 0;                  // seconds into the sequence
    std::string name;                 // what it is called, or what it says
    std::string where;                // the words were found here when not in the name: "camera: ...", or a marker's comment
    std::string sequenceName;
};

// As a person means it: capitals, vowel marks and the shapes an alef, a ya or a ta marbuta can have make no difference.
std::string plainWords(std::string_view text);
// Every word has to be there, in any order. A file is opened for what is written in it, as the Project panel does. The caller holds the project's lock. At most `most`, in the order of the kinds.
std::vector<Found> searchProject(Project& project, std::string_view words, std::size_t most = 500);
const char* foundKindName(Found::Kind kind);  // "text" | "marker" | "file" | "clip"

}  // namespace qd
