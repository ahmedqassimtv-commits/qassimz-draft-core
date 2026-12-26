#include "qd/audio/Channels.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "qd/core/Math.h"

namespace qd::audio {
namespace {

std::atomic<Mixdown> g_mixdown{Mixdown::FrontRearLfe};

enum Speaker { L, R, C, Lfe, Ls, Rs };

// 5.1 in two: left and right whole, the centre in both, the rear and the low end under them; divided by all that is taken,
// so the sum never runs over.
void intoTwo(Shares& s, Mixdown how) {
    const bool rear = how == Mixdown::FrontRear || how == Mixdown::FrontRearLfe, low = how == Mixdown::FrontLfe || how == Mixdown::FrontRearLfe;
    const float center = 6.0f / 9, side = rear ? 4.0f / 9 : 0.0f, under = low ? 4.0f / 9 : 0.0f, all = 1 + center + side + under;
    for (int out = 0; out < 2; ++out) {
        s.at(out, out) = 1 / all;
        s.at(out, C) = center / all;
        s.at(out, Lfe) = under / all;
        s.at(out, Ls + out) = side / all;
    }
}

}  // namespace

Mixdown mixdown() { return g_mixdown.load(std::memory_order_relaxed); }
void setMixdown(Mixdown how) { g_mixdown.store(how, std::memory_order_relaxed); }

void Shares::add(float* out, const float* in, std::size_t frames, const Shares* end, float t0, float t1) const {
    // One pair of channels at a time: most of a table is nothing.
    for (int o = 0; o < to; ++o)
        for (int i = 0; i < from; ++i) {
            const float a = at(o, i), b = end ? end->at(o, i) : a;
            if (a == 0 && b == 0) continue;
            const float* s = in + i;
            float* d = out + o;
            const float first = a + (b - a) * t0, step = end && frames ? (b - a) * (t1 - t0) / static_cast<float>(frames) : 0.0f;
            for (std::size_t k = 0; k < frames; ++k, s += from, d += to) *d += *s * (first + step * static_cast<float>(k));
        }
}

Shares foldShares(MixFormat kind, int from, int to, Mixdown how) {
    Shares s;
    s.from = std::clamp(from, 1, kMostChannels), s.to = std::clamp(to, 1, kMostChannels);
    if (s.from == s.to) {
        for (int c = 0; c < s.to; ++c) s.at(c, c) = 1;
        return s;
    }
    if (s.to == 1) {  // what two would hold, together
        const Shares two = foldShares(kind, from, 2, how);
        for (int i = 0; i < s.from; ++i) s.at(0, i) = (two.at(0, i) + two.at(1, i)) / 2;
        return s;
    }
    if (s.from == 1) {  // on both sides, and not from a centre speaker that may not be there
        s.at(0, 0) = s.at(1, 0) = 1;
        return s;
    }
    if (kind == MixFormat::Surround && s.from == 6 && s.to < 6) {
        intoTwo(s, how);  // in three to five as in two: which speakers those are is not known
        return s;
    }
    // Channels without places: one on the left and the next on the right, and so round; more outputs than channels stay silent.
    const int round = s.to < s.from ? s.to & ~1 : s.to;
    for (int i = 0; i < s.from; ++i) s.at(i % round, i) = 1;
    return s;
}

AudioBuffer folded(const AudioBuffer& in, MixFormat from, int to) {
    AudioBuffer out(in.frames(), std::clamp(to, 1, kMostChannels));
    foldShares(from, in.channels(), to, mixdown()).add(out.data(), in.data(), in.frames());
    return out;
}

int trackChannels(TrackSound track, int mix) {
    switch (track) {
    case TrackSound::Mono: return 1;
    case TrackSound::Surround: return 6;
    case TrackSound::Adaptive: return std::clamp(mix, 1, kMostChannels);
    case TrackSound::Standard: break;
    }
    return 2;
}

Shares placeShares(TrackSound track, MixFormat mix, int channels, const Place& at, Mixdown how) {
    Shares s;
    s.from = trackChannels(track, channels), s.to = std::clamp(channels, 1, kMostChannels);
    const auto routed = [&](int channel) {
        const std::uint32_t all = s.to >= 32 ? ~std::uint32_t(0) : (std::uint32_t(1) << s.to) - 1;
        const std::uint32_t own = channel < 32 ? std::uint32_t(1) << channel : 0u;
        return all & (std::size_t(channel) < at.routes.size() ? at.routes[std::size_t(channel)] : own);
    };
    // The same law as everywhere else (mixInto): equal power, and 1 on both sides in the middle.
    const float angle = (std::clamp(at.pan, -1.0f, 1.0f) + 1) * 0.25f * kPi;
    const std::array<float, 2> side{std::cos(angle) * std::sqrt(2.0f), std::sin(angle) * std::sqrt(2.0f)};
    const auto in = [&](int right) { return s.from == 1 ? 0 : right; };
    const bool two = track == TrackSound::Standard || track == TrackSound::Mono || (track == TrackSound::Adaptive && mix == MixFormat::Stereo);
    switch (mix) {
    case MixFormat::Mono:
        if (s.from == 6) return foldShares(MixFormat::Surround, 6, 1, how);
        for (int i = 0; i < s.from; ++i) s.at(0, i) = 1 / static_cast<float>(s.from);
        return s;
    case MixFormat::Stereo:
        if (!two) return foldShares(MixFormat::Surround, 6, 2, how);  // 5.1 has no balance in two
        for (int c = 0; c < 2; ++c) s.at(c, in(c)) = side[std::size_t(c)];
        return s;
    case MixFormat::Surround: {
        if (!two) {
            for (int c = 0; c < 6; ++c) s.at(c, c) = 1;
            return s;
        }
        const float turn = (std::clamp(at.depth, -1.0f, 1.0f) + 1) * 0.25f * kPi, front = at.depth >= 1 ? 0.0f : std::cos(turn), rear = std::sin(turn);
        // Only what lies between left and right can come from the centre: at either side there is none of it.
        const float share = std::clamp(at.center, 0.0f, 1.0f) * std::max(0.0f, std::sin(2 * angle)), sides = std::sqrt(std::max(0.0f, 1 - share)), middle = std::sqrt(share / 2);
        for (int c = 0; c < 2; ++c) {
            const float g = side[std::size_t(c)];
            s.at(c, in(c)) += g * front * sides;
            s.at(C, in(c)) += g * front * middle;
            s.at(Ls + c, in(c)) += g * rear;
            s.at(Lfe, in(c)) += g * std::max(0.0f, at.lfe) / 2;
        }
        return s;
    }
    case MixFormat::Multichannel:
        for (int c = 0; c < (two ? 2 : s.from); ++c) {
            const std::uint32_t bits = routed(c);
            for (int o = 0; o < s.to; ++o)
                if (bits >> o & 1u) s.at(o, two ? in(c) : c) += two ? side[std::size_t(c)] : 1.0f;
        }
        return s;
    }
    return s;
}

DeviceFold::DeviceFold(MixFormat from, int fromChannels, int toChannels)
    : m_kind(from), m_how(mixdown()), m_shares(foldShares(from, fromChannels, toChannels, m_how)), m_room(kPiece * std::size_t(m_shares.from)) {}

std::size_t DeviceFold::pull(float* out, std::size_t frames, const Source& source, std::span<float> peaks) {
    const std::size_t from = std::size_t(m_shares.from), to = std::size_t(m_shares.to);
    if (const Mixdown now = mixdown(); now != m_how) m_shares = foldShares(m_kind, m_shares.from, m_shares.to, m_how = now);
    std::ranges::fill(peaks, 0.0f);
    std::fill_n(out, frames * to, 0.0f);
    std::size_t done = 0;
    while (done < frames) {
        const std::size_t want = std::min(kPiece, frames - done), got = std::min(want, source ? source(m_room.data(), want) : 0);
        for (std::size_t i = 0; i < got * from; ++i)
            if (const std::size_t c = i % from; c < peaks.size()) peaks[c] = std::max(peaks[c], std::fabs(m_room[i]));
        float* d = out + done * to;
        m_shares.add(d, m_room.data(), got);
        // Many channels on one side can run over: they bend as the mix itself does at its end.
        for (std::size_t i = 0; i < got * to; ++i)
            if (const float a = std::fabs(d[i]); a > 0.9f && from != to) d[i] = std::copysign(0.9f + 0.1f * std::tanh((a - 0.9f) * 10.0f), d[i]);
        done += got;
        if (got < want) break;
    }
    return done;
}

}  // namespace qd::audio
