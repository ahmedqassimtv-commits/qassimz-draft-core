#pragma once
// Draft Core engine (EffectDraft Suite) - timeline interchange with other editors.
//
//   Format                         Import  Export  Used by
//   Final Cut Pro 7 XML (xmeml)     yes     yes    Premiere Pro (File > Export > Final Cut Pro XML), Resolve, Avid
//   FCPXML 1.8 - 1.11               yes     yes    Final Cut Pro, Resolve
//   CMX 3600 EDL                    yes     yes    every NLE, online/finishing houses
//   OpenTimelineIO (.otio JSON)     yes     yes    Resolve, Hiero/Nuke Studio, Avid, pipelines
//   Premiere project (.prproj)      yes     yes    Premiere Pro (through qcore-interchange: gzip CRC and size checked,
//                                                  64 MiB limit). Export writes the object graph Premiere 2025 writes
//                                                  (media streams with the file's real size, rate and channels; linked
//                                                  video/audio; the clip's Motion and Opacity as its intrinsic
//                                                  components; markers; transitions and the effects it has a measured
//                                                  Premiere form for); Premiere 2025 opens it. Titles, a speed change
//                                                  and a keyframed effect parameter are refused, not written wrong.
//
// Stereo in FCP7 XML is written as Premiere writes it: two exploded tracks (premiereTrackType="Stereo",
// sourcetrack 1 and 2) with <link>s between a shot's video and audio; a track of mono files is one stereo track
// (totalExplodedTrackCount 1) of mono clips, as Premiere's own export writes it.
// Reading merges exploded tracks back into one clip and turns <link>s into link groups.
//
// What carries over: sequences, frame size and rate, video/audio tracks, clips with source in/out and
// media paths, enable state, motion (position/scale/rotation), opacity, audio level, dissolves and other
// transitions mapped to ours, effects mapped by Adobe name (with keyframed parameters in XML).
// Anything without an equivalent is reported in ImportReport::warnings, never silently dropped.
#include <string>
#include <vector>

#include "qd/project/Project.h"

namespace qd::interchange {

enum class Format { Auto, FCP7Xml, FCPXML, EDL, OTIO, PremiereProject };

struct ImportReport {
    std::vector<std::string> warnings;
    int sequences = 0, clips = 0, transitions = 0;
    int effectsMapped = 0, effectsUnmapped = 0;
    std::vector<std::string> missingMedia;  // referenced files that don't exist on this machine
};

// What exportPrproj() must do about content the .prproj writer cannot carry. A .prproj that opens in Premiere and
// quietly differs from the edit is worse than an export that stops, so a loss that changes what the edit is
// (a speed change, a keyframed effect parameter, a title, a mix) fails the export and names itself; content that
// is left out without changing the rest (clip markers, keyframed motion written as its first value, a blend mode
// other than Normal) is reported and the export goes ahead.
// Either way the export writes nothing when it fails.
struct PrprojExportOptions {
    // Write the file anyway, leaving out what the writer cannot carry. Off by default.
    bool allowLossy = false;
    // When not null, filled with one line per kind of loss found, whether or not the export goes ahead.
    std::vector<std::string>* losses = nullptr;
};

Format formatFromPath(const std::string& path);
const char* formatName(Format f);

Result<ProjectPtr> importFile(const std::string& path, ImportReport* report = nullptr, Format format = Format::Auto);
Result<void> exportSequence(const Project& project, const Sequence& seq, const std::string& path,
                            Format format = Format::Auto, const PrprojExportOptions& prproj = {});

// Parsers on in-memory text (used by the file functions; handy for tests and the UXP bridge).
Result<ProjectPtr> importFcp7Xml(const std::string& xml, const std::string& baseDir, ImportReport& rep);
Result<ProjectPtr> importFcpxml(const std::string& xml, const std::string& baseDir, ImportReport& rep);
Result<ProjectPtr> importEdl(const std::string& text, FrameRate rate, ImportReport& rep);
Result<ProjectPtr> importOtio(const std::string& json, ImportReport& rep);
Result<ProjectPtr> importPremiereProject(const std::string& xml, ImportReport& rep);

std::string exportFcp7Xml(const Sequence& seq);
std::string exportFcpxml(const Sequence& seq);
std::string exportEdl(const Sequence& seq);
std::string exportOtio(const Sequence& seq);
// gzip-compressed .prproj bytes. Refuses, and writes nothing, when the sequence holds content the writer cannot
// carry; the error names each kind of loss and where it is.
Result<std::vector<uint8_t>> exportPrproj(const Sequence& seq, const PrprojExportOptions& options = {});

// Our node / audio-effect type for an Adobe effect name or match name ("Gaussian Blur", "AE.ADBE Gaussian Blur 2").
std::string videoEffectForAdobe(const std::string& name);
std::string audioEffectForAdobe(const std::string& name);
std::string transitionForAdobe(const std::string& name);

std::string pathToFileUrl(const std::string& path, bool localhost = false);
std::string fileUrlToPath(const std::string& url);

} // namespace qd::interchange
