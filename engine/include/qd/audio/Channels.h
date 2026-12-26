#pragma once
// Draft Core engine (EffectDraft Suite) - which channel is which: what a sequence is mixed to, what a track holds, and
// the shares by which the channels of the one become the channels of the other. Everything here is plain arithmetic on a
// table of its own; nothing allocates but `folded` and the making of a DeviceFold.
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "qd/audio/AudioBuffer.h"

namespace qd::audio {

inline constexpr int kMostChannels = 32;

// What a sequence is mixed to. Surround is 5.1 in the order L R C LFE Ls Rs; the channels of Multichannel have no places.
enum class MixFormat { Stereo, Surround, Mono, Multichannel };
// What a track holds. Standard takes one or two channels, Adaptive as many as the mix has.
enum class TrackSound { Standard, Mono, Surround, Adaptive };

// Which speakers of 5.1 are heard in two (or in one): a setting of the program, not of a project.
enum class Mixdown { Front, FrontRear, FrontLfe, FrontRearLfe };
Mixdown mixdown();
void setMixdown(Mixdown how);

// How much of each channel that comes in goes to each that comes out.
struct Shares {
    int from = 0, to = 0;
    std::array<float, std::size_t(kMostChannels) * std::size_t(kMostChannels)> share{};
    float& at(int out, int in) { return share[std::size_t(out) * std::size_t(kMostChannels) + std::size_t(in)]; }
    float at(int out, int in) const { return share[std::size_t(out) * std::size_t(kMostChannels) + std::size_t(in)]; }
    // out += in, through the shares: `frames` frames, interleaved. With `end`, the shares go over from these to those:
    // the first frame stands at t0 of the way and the one after the last at t1.
    void add(float* out, const float* in, std::size_t frames, const Shares* end = nullptr, float t0 = 0, float t1 = 1) const;
};

// A mix heard, nested or written with another number of channels. Nothing of it is lost but the speakers a Mixdown leaves
// out: channels without places are heard on the left and on the right in turn.
Shares foldShares(MixFormat from, int fromChannels, int toChannels, Mixdown how);
AudioBuffer folded(const AudioBuffer& in, MixFormat from, int toChannels);

// Where a track stands in the mix. `routes`: for each channel of the track, the channels of a multichannel mix it goes to,
// one bit for each; none: each to its own number.
struct Place {
    float pan = 0;       // -1 left .. 1 right
    float depth = 0;     // -1 front .. 1 rear
    float center = 0;    // 0..1: how much of what stands in front between left and right comes from the centre speaker
    float lfe = 0;       // gain into the low-frequency channel
    std::span<const std::uint32_t> routes;
};
int trackChannels(TrackSound track, int mixChannels);
Shares placeShares(TrackSound track, MixFormat mix, int mixChannels, const Place& place, Mixdown how);

// What a device with another number of outputs is given. Made off the audio thread; `pull` neither allocates nor locks.
class DeviceFold {
public:
    using Source = std::function<std::size_t(float*, std::size_t)>;
    DeviceFold(MixFormat from, int fromChannels, int toChannels);
    // `frames` frames for the device out of `source`; `peaks` (as many as the mix has channels) gets how loud each of them was.
    std::size_t pull(float* out, std::size_t frames, const Source& source, std::span<float> peaks = {});

private:
    static constexpr std::size_t kPiece = 512;
    MixFormat m_kind;
    Mixdown m_how;
    Shares m_shares;
    std::vector<float> m_room;
};

}  // namespace qd::audio
