#pragma once
// Draft Core engine (EffectDraft Suite) - where one shot ends and the next begins in a finished film (Scene Edit
// Detection). Every frame is compared with the one before it, in brightness, colour and where its light lies; a cut is
// a change that stands out from the changes around it, so a fast pan or a hand-held shot is not taken for one.
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/core/Time.h"

namespace qd {
class MediaReader;

// The first frame of every shot but the first in [from, to) of the file, in media time. sensitivity 0..1: more finds
// softer cuts, and more that are not cuts. Opens its own reader: any thread. The second reads through one it is given.
Result<std::vector<Time>> findSceneCuts(const std::string& path, Time from, Time to, double sensitivity = 0.5,
                                        const std::function<void(double)>& onProgress = {}, const std::atomic<bool>* cancel = nullptr);
Result<std::vector<Time>> findSceneCuts(MediaReader& reader, Time from, Time to, double sensitivity = 0.5,
                                        const std::function<void(double)>& onProgress = {}, const std::atomic<bool>* cancel = nullptr);

// The same from the frame-to-frame changes alone (0..1 each, changes[i] = from frame i to i + 1): the frames cuts fall on.
std::vector<std::size_t> cutsIn(const std::vector<double>& changes, double sensitivity);

}  // namespace qd
