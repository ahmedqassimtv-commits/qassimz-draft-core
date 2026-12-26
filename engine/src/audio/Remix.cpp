#include "qd/audio/Remix.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>

#include "qd/audio/FilterRun.h"

namespace qd::audio {
namespace {

constexpr int kHop = 256;           // of the onsets: 11.6 ms at 22050
constexpr int kFine = 1024, kWide = 4096;
constexpr int kBands = 20;
constexpr double kFade = 0.04;      // seconds: how long one piece fades into the next
constexpr int kAround = 4;          // beats on each side that are compared with a beat
constexpr int kShortest = 4;        // beats: no piece is shorter
constexpr int kWays = 12;           // jumps kept to each beat

std::vector<float> powerAt(const std::vector<float>& x, std::ptrdiff_t from, int size, const std::vector<float>& window, std::vector<std::complex<float>>& room) {
    room.assign(std::size_t(size), {});
    for (int i = 0; i < size; ++i)
        if (const std::ptrdiff_t k = from + i; k >= 0 && k < std::ptrdiff_t(x.size())) room[std::size_t(i)] = x[std::size_t(k)] * window[std::size_t(i)];
    fft(room, false);
    std::vector<float> out(std::size_t(size / 2));
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = std::norm(room[i]);
    return out;
}

std::vector<float> hann(int size) {
    std::vector<float> w(std::size_t(size), 0.f);
    for (int i = 0; i < size; ++i) w[std::size_t(i)] = float(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / size));
    return w;
}

// The beats: how often they come is where the onsets repeat, and where they stand is the row of onsets that is both strong
// and even (dynamic programming, after Ellis 2007).
std::vector<int> beatFrames(std::vector<float> onset, double perSecond) {
    const int n = int(onset.size());
    const double mean = std::accumulate(onset.begin(), onset.end(), 0.0) / std::max(1, n);
    double var = 0;
    for (float& v : onset) v = float(v - mean), var += double(v) * v;
    const double dev = std::sqrt(var / std::max(1, n));
    if (dev > 1e-9)
        for (float& v : onset) v = float(v / dev);
    const int least = int(perSecond * 60 / 200), most = std::min(n / 2, int(perSecond * 60 / 50));
    int period = int(perSecond * 0.5);
    double best = 0;
    for (int lag = std::max(1, least); lag <= most; ++lag) {
        double sum = 0;
        for (int i = lag; i < n; ++i) sum += double(onset[std::size_t(i)]) * onset[std::size_t(i - lag)];
        const double from = std::log2(double(lag) / (perSecond * 0.5));  // near 120 a minute when it could be either
        sum *= std::exp(-0.5 * from * from / 0.81) / (n - lag);
        if (sum > best) best = sum, period = lag;
    }
    std::vector<double> score(std::size_t(n), 0.0);
    std::vector<int> before(std::size_t(n), -1);
    for (int t = 0; t < n; ++t) {
        double most2 = 0;
        for (int k = t - 2 * period; k <= t - std::max(1, period / 2); ++k) {
            if (k < 0) continue;
            const double off = std::log(double(t - k) / period), v = score[std::size_t(k)] - 100 * off * off;
            if (v > most2) most2 = v, before[std::size_t(t)] = k;
        }
        score[std::size_t(t)] = onset[std::size_t(t)] + most2;
    }
    std::vector<int> out;
    if (!n) return out;
    int at = int(std::max_element(score.begin() + std::max(0, n - 2 * period), score.end()) - score.begin());
    for (; at >= 0; at = before[std::size_t(at)]) out.push_back(at);
    std::reverse(out.begin(), out.end());
    return out;
}

float apart(const std::vector<float>& a, const std::vector<float>& b) {
    float sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i) sum += (a[i] - b[i]) * (a[i] - b[i]);
    return std::sqrt(sum);
}

// Seconds to move the start of a piece by, so its waves lie on those it takes over from.
double fit(const Beats& b, double from, double to) {
    const int half = int(b.rate * kFade / 2), reach = int(b.rate * 0.012), p = int(from * b.rate), q = int(to * b.rate), n = int(b.sound.size());
    if (p - half < 0 || p + half >= n || q - half - reach < 0 || q + half + reach >= n) return 0;
    double best = 0;
    int by = 0;
    for (int s = -reach; s <= reach; ++s) {
        double ab = 0, bb = 1e-9;
        for (int i = -half; i < half; i += 2) {
            const double x = b.sound[std::size_t(p + i)], y = b.sound[std::size_t(q + s + i)];
            ab += x * y, bb += y * y;
        }
        if (const double v = ab / std::sqrt(bb); v > best) best = v, by = s;
    }
    return double(by) / b.rate;
}

// How many beats a bar has and where each beat stands in it. The first beat of a bar is where the harmony moves and the low
// drum falls: for every length of a bar the row of first beats that has most of both is found, and the length whose row
// stands out most from the rest is taken. A bar may begin anew, which costs little where the music has stopped.
void countBars(Beats& b) {
    const int n = int(b.at.size());
    const auto even = [n](std::vector<double>& v) {
        const double mean = std::accumulate(v.begin(), v.end(), 0.0) / n;
        double var = 0;
        for (double& x : v) x -= mean, var += x * x;
        if (const double dev = std::sqrt(var / n); dev > 1e-9)
            for (double& x : v) x = std::min(3.0, x / dev);
        else std::ranges::fill(v, 0.0);
    };
    constexpr int kLow = 5;
    std::vector<double> moves(std::size_t(n), 0.0), low(std::size_t(n), 0.0), loud(std::size_t(n), 0.0);
    for (int i = 0; i < n; ++i) {
        const std::size_t at = std::size_t(i);
        loud[at] = std::accumulate(b.tone[at].begin(), b.tone[at].end(), 0.0) / kBands;
        low[at] = std::accumulate(b.tone[at].begin(), b.tone[at].begin() + kLow, 0.0) / kLow;
        if (i > 0) moves[at] = apart(b.notes[at], b.notes[at - 1]);
        if (i > 1 && i + 1 < n) moves[at] += apart(b.notes[at + 1], b.notes[at - 2]) - 0.5 * (apart(b.notes[at], b.notes[at + 1]) + apart(b.notes[at - 1], b.notes[at - 2]));
    }
    const double quiet = *std::ranges::max_element(loud) - 3;  // a thousandth of the loudest
    std::vector<bool> still(std::size_t(n), false);
    for (std::size_t i = 0; i < still.size(); ++i) still[i] = loud[i] < quiet;
    for (int i = n - 1; i > 0; --i) low[std::size_t(i)] -= still[std::size_t(i - 1)] ? low[std::size_t(i)] : low[std::size_t(i - 1)];  // what the beat adds to the one before
    low[0] = 0;
    even(moves), even(low);
    b.bar = 4;
    b.place.resize(std::size_t(n));
    for (int i = 0; i < n; ++i) b.place[std::size_t(i)] = i % 4;
    double best = 3.5;  // under this no length stands out, and four is what most music has
    for (int bar = 2; bar <= 8; ++bar) {
        std::vector<double> now(std::size_t(bar), 0.0), next(std::size_t(bar), 0.0);
        std::vector<std::int8_t> from(std::size_t(n) * std::size_t(bar), 0);
        for (int i = 0; i < n; ++i) {
            const std::size_t at = std::size_t(i);
            const double here = still[at] ? 0 : moves[at] + low[at];
            const int most = int(std::ranges::max_element(now) - now.begin());
            for (int p = 0; p < bar; ++p) {
                const int before = (p + bar - 1) % bar;
                double v = now[std::size_t(before)];
                int was = before;
                if (const double anew = now[std::size_t(most)] - (i > 0 && still[at - 1] ? 1.0 : 12.0); i > 0 && p == 0 && anew > v) v = anew, was = most;
                next[std::size_t(p)] = v + (p == 0 ? here : 0);
                from[at * std::size_t(bar) + std::size_t(p)] = std::int8_t(was);
            }
            now.swap(next);
        }
        int p = int(std::ranges::max_element(now) - now.begin());
        const double sum = now[std::size_t(p)];
        std::vector<int> place(std::size_t(n), 0);
        int firsts = 0;
        for (int i = n - 1; i >= 0; --i) {
            place[std::size_t(i)] = p;
            firsts += p == 0 && !still[std::size_t(i)];
            p = from[std::size_t(i) * std::size_t(bar) + std::size_t(p)];
        }
        if (const double stands = sum / std::sqrt(std::max(1, firsts)); stands > best) best = stands, b.bar = bar, b.place = std::move(place);
    }
}

}  // namespace

Result<Beats> beatsOf(std::vector<float> mono, const std::function<bool(double)>& tell) {
    Beats out;
    out.sound = std::move(mono);
    const auto& x = out.sound;
    out.seconds = double(x.size()) / out.rate;
    if (out.seconds < 4) return makeError("the music is too short to be remixed");
    const double perSecond = double(out.rate) / kHop;
    std::vector<std::complex<float>> room;
    const auto fine = hann(kFine), wide = hann(kWide);

    // Low to high in equal steps of pitch.
    std::array<int, kBands + 1> edges{};
    for (int b = 0; b <= kBands; ++b) edges[std::size_t(b)] = std::clamp(int(std::lround(60 * std::pow(9000.0 / 60, double(b) / kBands) * kFine / out.rate)), 1, kFine / 2 - 1);
    const std::size_t frames = x.size() / kHop;
    std::vector<std::array<float, kBands>> bands(frames);
    std::vector<float> onset(frames, 0.f);
    for (std::size_t f = 0; f < frames; ++f) {
        if (tell && f % 512 == 0 && !tell(0.6 * double(f) / double(frames))) return makeError("stopped");
        const auto p = powerAt(x, std::ptrdiff_t(f) * kHop - kFine / 2, kFine, fine, room);
        for (std::size_t b = 0; b < kBands; ++b) {
            float sum = 0;
            const int to = std::max(edges[b] + 1, edges[b + 1]);
            for (int k = edges[b]; k < to; ++k) sum += p[std::size_t(k)];
            bands[f][b] = std::log10(1e-4f + sum / float(to - edges[b]));
            if (f) onset[f] += std::max(0.f, bands[f][b] - bands[f - 1][b]);
        }
    }
    const auto beats = beatFrames(onset, perSecond);
    if (beats.size() < 2 * kShortest + 1) return makeError("no beat was found in the music");

    for (std::size_t i = 0; i < beats.size(); ++i) {
        if (tell && i % 16 == 0 && !tell(0.6 + 0.4 * double(i) / double(beats.size()))) return makeError("stopped");
        const std::size_t from = std::size_t(beats[i]), to = std::min(frames, i + 1 < beats.size() ? std::size_t(beats[i + 1]) : from + std::size_t(beats[i] - beats[i - 1]));
        out.at.push_back(double(beats[i]) / perSecond);
        std::vector<float> tone(kBands, 0.f), notes(12, 0.f);
        for (std::size_t f = from; f < to; ++f)
            for (std::size_t b = 0; b < kBands; ++b) tone[b] += bands[f][b] / float(to - from);
        for (std::size_t at = from * kHop; at < to * kHop; at += kWide / 2) {
            const auto p = powerAt(x, std::ptrdiff_t(at), kWide, wide, room);
            for (std::size_t k = 1; k < p.size(); ++k) {
                const double hz = double(k) * out.rate / kWide;
                if (hz < 110 || hz > 3500) continue;
                const int note = (int(std::lround(12 * std::log2(hz / 440))) % 12 + 12) % 12;
                notes[std::size_t(note)] += std::sqrt(p[k]);
            }
        }
        const float size = std::sqrt(std::inner_product(notes.begin(), notes.end(), notes.begin(), 0.f));
        for (float& v : notes) v = size > 1e-6f ? v / size : 0.f;
        out.tone.push_back(std::move(tone));
        out.notes.push_back(std::move(notes));
    }
    countBars(out);
    return out;
}

Result<Remixed> remix(const Beats& beats, const RemixWish& wish) {
    const int n = int(beats.at.size());
    if (n < 2 * kShortest + 1) return makeError("no beat was found in the music");
    // What is played: the lead-in, beats 0..n-2, and from the last beat to the end.
    const double each = (beats.at.back() - beats.at.front()) / (n - 1), rest = beats.at.front() + (beats.seconds - beats.at.back());
    if (wish.seconds < rest + kShortest * each) return makeError("the music cannot be made that short");
    const int wanted = std::clamp(int(std::lround((wish.seconds - rest) / each)), kShortest, 6000);
    const int N = n - 1;  // places a piece may go on from; the last beat is played once, at the end

    // How unlike two beats are, with what stands around them.
    const std::size_t cells = std::size_t(n) * std::size_t(n);
    std::vector<float> one(cells, 0.f), alike(cells, 0.f);
    const auto cell = [n](int i, int j) { return std::size_t(i) * std::size_t(n) + std::size_t(j); };
    double notes = 0, tones = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < i; j += 3) notes += apart(beats.notes[std::size_t(i)], beats.notes[std::size_t(j)]), tones += apart(beats.tone[std::size_t(i)], beats.tone[std::size_t(j)]);
    const float pairs = float(n) * float(n) / 6, byNotes = float((1.25 - wish.variations) / std::max(1e-6, notes / pairs)), byTone = float((0.25 + wish.variations) / std::max(1e-6, tones / pairs));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < i; ++j)
            one[cell(i, j)] = one[cell(j, i)] = byNotes * apart(beats.notes[std::size_t(i)], beats.notes[std::size_t(j)]) + byTone * apart(beats.tone[std::size_t(i)], beats.tone[std::size_t(j)]);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            float sum = 0, weight = 0;
            for (int k = -kAround; k < kAround; ++k) {
                const float w = 1.f / (1.f + 0.35f * float(k < 0 ? -k - 1 : k));
                weight += w;
                sum += w * (i + k < 0 || j + k < 0 || i + k >= n || j + k >= n ? 3.f : one[cell(i + k, j + k)]);
            }
            alike[cell(i, j)] = sum / weight;
        }

    // To each beat, the few it may be jumped to from: instead of going on at `from`, the music goes on at `to`.
    struct Way { int from; float cost; };
    std::vector<std::vector<Way>> ways(std::size_t(n), std::vector<Way>{});
    const float cut = 1.6f - 1.3f * wish.segments;
    for (int to = 0; to < n; ++to) {
        auto& all = ways[std::size_t(to)];
        for (int from = 1; from < n; ++from)
            if (std::abs(from - to) >= kShortest) all.push_back({from, cut + 4 * alike[cell(from, to)] + (beats.place[std::size_t(from)] != beats.place[std::size_t(to)] ? 1.2f : 0.f)});
        const std::size_t keep = std::min<std::size_t>(kWays, all.size());
        std::partial_sort(all.begin(), all.begin() + std::ptrdiff_t(keep), all.end(), [](const Way& a, const Way& b) { return a.cost < b.cost; });
        all.resize(keep);
    }

    // The cheapest way to stand before beat p after k beats, with the last c of them in a row (c stops at kShortest).
    constexpr float kNo = std::numeric_limits<float>::infinity();
    constexpr int C = kShortest;
    const int slack = std::clamp(int(4.8 / each), kShortest, 8), last = wanted + slack;  // about five seconds either way
    const std::size_t wideOf = std::size_t(n) * C;
    std::vector<float> now(wideOf, kNo), next(wideOf, kNo);
    std::vector<std::int16_t> came(wideOf * std::size_t(last + 1), -1);  // the beat that was jumped from; -1: straight on
    std::vector<std::uint8_t> run(wideOf * std::size_t(last + 1), 0);    // the c it came from
    const auto state = [](int p, int c) { return std::size_t(p) * C + std::size_t(c - 1); };
    // Playing beat p moves from p to p + 1. The first piece starts at beat 0.
    const float along = 0.03f * wish.segments;
    std::fill(now.begin(), now.end(), kNo);
    now[state(1, 1)] = 0;
    float best = kNo;
    int bestK = -1, bestC = C;
    const auto ends = [&](int k) {
        for (int c = 1; c <= C; ++c)
            if (const float v = now[state(N, c)]; v < kNo)
                if (const float all = v + 0.12f * float(std::abs(k - wanted)); all < best) best = all, bestK = k, bestC = c;
    };
    for (int k = 2; k <= last; ++k) {
        std::fill(next.begin(), next.end(), kNo);
        const std::size_t row = std::size_t(k) * wideOf;
        for (int p = 0; p + 1 < n; ++p) {
            for (int c = 1; c <= C; ++c) {
                const float v = now[state(p, c)];
                if (v == kNo) continue;
                const int to = std::min(C, c + 1);
                if (const float all = v + (c == C ? along : 0.f); all < next[state(p + 1, to)]) next[state(p + 1, to)] = all, came[row + state(p + 1, to)] = -1, run[row + state(p + 1, to)] = std::uint8_t(c);
            }
            for (const Way& w : ways[std::size_t(p)]) {
                const float all = now[state(w.from, C)] + w.cost;
                if (all < next[state(p + 1, 1)]) next[state(p + 1, 1)] = all, came[row + state(p + 1, 1)] = std::int16_t(w.from), run[row + state(p + 1, 1)] = C;
            }
        }
        now.swap(next);
        if (std::abs(k - wanted) <= slack) ends(k);
    }
    if (bestK < 0) return makeError("the music has no way of that length");

    struct Jump { int from, to; };
    std::vector<Jump> jumps;
    for (int k = bestK, p = N, c = bestC; k >= 2; --k) {
        const std::size_t at = std::size_t(k) * wideOf + state(p, c);
        const int from = came[at];
        c = run[at];
        if (from >= 0) jumps.push_back({from, p - 1}), p = from;
        else --p;
    }
    std::reverse(jumps.begin(), jumps.end());

    Remixed out;
    out.pieces.push_back({0, 0});
    for (const Jump& j : jumps) {
        const double leaves = beats.at[std::size_t(j.from)], enters = beats.at[std::size_t(j.to)];
        const RemixPiece& was = out.pieces.back();
        out.pieces.push_back({was.at + leaves - was.from, enters + fit(beats, leaves, enters)});
    }
    out.seconds = out.pieces.back().at + beats.seconds - out.pieces.back().from;
    return out;
}

Result<AudioBuffer> readRemixed(const std::vector<RemixPiece>& pieces, int64_t first, std::size_t count, int rate, int channels, const SourceSamples& source) {
    AudioBuffer out(count, channels);
    const int64_t half = std::max<int64_t>(1, std::llround(kFade / 2 * rate)), end = first + int64_t(count);
    const auto sampleOf = [rate](double s) { return int64_t(std::llround(s * rate)); };
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const bool leads = i > 0, follows = i + 1 < pieces.size();
        const int64_t at = sampleOf(pieces[i].at), stops = follows ? sampleOf(pieces[i + 1].at) : std::numeric_limits<int64_t>::max() / 2;
        const int64_t a = std::max(first, leads ? at - half : std::min(first, at)), z = std::min(end, follows ? stops + half : stops);
        if (a >= z) continue;
        auto got = source(sampleOf(pieces[i].from) + a - at, std::size_t(z - a));
        if (!got) return got;
        const float* from = got.value().data();
        float* to = out.data() + (a - first) * channels;
        const std::size_t has = std::min(std::size_t(z - a), got.value().frames());
        // The two shares of a joint are the two halves of one curve, so what is the same in both stays as loud as it was.
        const auto share = [half](int64_t past) { const double t = std::clamp(double(past + half) / double(2 * half), 0.0, 1.0); return float(t * t * (3 - 2 * t)); };
        for (std::size_t f = 0; f < has; ++f) {
            const int64_t s = a + int64_t(f);
            const float gain = (leads && s < at + half ? share(s - at) : 1.f) * (follows && s > stops - half ? 1 - share(s - stops) : 1.f);
            for (int c = 0; c < channels; ++c) to[f * std::size_t(channels) + std::size_t(c)] += from[f * std::size_t(channels) + std::size_t(c)] * gain;
        }
    }
    return out;
}

}  // namespace qd::audio
