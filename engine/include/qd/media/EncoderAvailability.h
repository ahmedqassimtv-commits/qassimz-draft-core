// Draft Core engine (Qassimz Draft) - what this machine can encode.
#pragma once

#include <string>

namespace qd {

// Why this build cannot encode `family` ("h264", "hevc", "av1") here, in words a person can act on; "" when it can.
// *hardware (optional) says the encoder that will be used is a hardware one, which is what tells a closed build that
// a coding is reachable without its GPL software encoder.
//
// Defined beside the export rows and used by them and by the proxy presets: a proxy preset and an export row must
// never give two different answers about the same machine, and the sentence a user reads must be one sentence.
std::string familyUnavailableReason(const std::string& family, bool* hardware);

}  // namespace qd
