// Draft Core engine - waveform peaks (see Peaks.h).
#include "qd/audio/Peaks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "qd/audio/AudioBuffer.h"
#include "qd/core/SafeFile.h"
#include "qd/media/Media.h"

namespace qd::audio {
namespace {

void join(Peak& into, const Peak& p, double weight, double& total) {
    if (total <= 0) into = {p.low, p.high, 0};
    into.low = std::min(into.low, p.low);
    into.high = std::max(into.high, p.high);
    into.energy += static_cast<float>(p.energy * weight);
    total += weight;
}

Peak over(const float* s, std::size_t count, int stride) {
    if (count == 0) return {};
    Peak p{s[0], s[0], 0};
    double sum = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const float v = s[i * static_cast<std::size_t>(stride)];
        p.low = std::min(p.low, v);
        p.high = std::max(p.high, v);
        sum += static_cast<double>(v) * v;
    }
    p.energy = static_cast<float>(sum / static_cast<double>(count));
    return p;
}

// Paths are UTF-8 everywhere in the engine; Windows opens them by their wide name.
std::filesystem::path utf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

constexpr std::array<char, 8> kMagic{'E', 'D', 'P', 'E', 'A', 'K', '0', '1'};

} // namespace

std::vector<Peak> measure(const AudioBuffer& samples, double start, int rate, int channel, double from, double to, int columns) {
    std::vector<Peak> out(static_cast<std::size_t>(std::max(0, columns)));
    const int ch = samples.channels();
    const auto frames = static_cast<double>(samples.frames());
    if (ch <= 0 || rate <= 0 || frames <= 0 || to <= from) return out;
    const float* s = samples.data() + std::clamp(channel, 0, ch - 1);
    const double per = (to - from) / columns * rate, first = (from - start) * rate;
    for (int c = 0; c < columns; ++c) {
        // The sample before the column is counted too, so neighbouring columns meet and a steep wave has no gaps.
        const double a = std::floor(first + per * c), b = std::floor(first + per * (c + 1)) + 1;
        const double lo = std::max(0.0, a), hi = std::min(frames, std::max(b, a + 1));
        if (hi <= lo) continue;
        out[static_cast<std::size_t>(c)] = over(s + static_cast<std::size_t>(lo) * static_cast<std::size_t>(ch), static_cast<std::size_t>(hi - lo), ch);
    }
    return out;
}

Result<void> Peaks::build(MediaReader& reader, const std::atomic<bool>* cancel) {
    const MediaInfo& info = reader.info();
    if (!info.hasAudio) return makeError("no sound in this file");
    const int rate = info.sampleRate > 0 ? info.sampleRate : 48000, channels = info.channels == 1 ? 1 : 2;
    const double seconds = info.duration.toDouble();
    if (!(seconds > 0)) return makeError("the sound has no length");
    const auto frames = static_cast<std::int64_t>(std::llround(seconds * rate));
    {
        std::lock_guard lock(m_lock);
        m_levels.assign(1, {});
        m_levels[0].peaks.reserve(static_cast<std::size_t>((frames / kStretch + 1) * channels));
        m_done = 0;
    }
    m_rate = rate;
    m_channels = channels;
    m_seconds = seconds;
    const auto chunk = static_cast<std::int64_t>(kStretch) * 512;
    for (std::int64_t at = 0; at < frames; at += chunk) {
        if (cancel && cancel->load()) return makeError("cancelled");
        const auto want = static_cast<std::size_t>(std::min(chunk, frames - at));
        auto block = reader.audio(Rational(at, rate), want, {rate, channels});
        if (!block) return block.error();
        const AudioBuffer& b = block.value();
        std::vector<Peak> fresh;
        for (std::size_t i = 0; i < b.frames(); i += kStretch)
            for (int c = 0; c < channels; ++c)
                fresh.push_back(over(b.data() + i * static_cast<std::size_t>(channels) + static_cast<std::size_t>(c),
                                     std::min<std::size_t>(kStretch, b.frames() - i), channels));
        std::lock_guard lock(m_lock);
        auto& base = m_levels[0].peaks;
        base.insert(base.end(), fresh.begin(), fresh.end());
        m_done = base.size() / static_cast<std::size_t>(channels);
    }
    addUpper();
    return {};
}

void Peaks::addUpper() {
    std::lock_guard lock(m_lock);
    const auto ch = static_cast<std::size_t>(std::max(1, m_channels.load()));
    m_levels.resize(1);
    while (m_levels.back().peaks.size() / ch > 1024) {
        const auto& below = m_levels.back().peaks;
        const std::size_t n = below.size() / ch;
        Level up;
        up.peaks.reserve((n / kStep + 1) * ch);
        for (std::size_t i = 0; i < n; i += kStep)
            for (std::size_t c = 0; c < ch; ++c) {
                Peak p;
                double total = 0;
                for (std::size_t k = i; k < std::min(n, i + kStep); ++k) join(p, below[k * ch + c], 1, total);
                p.energy = static_cast<float>(p.energy / total);
                up.peaks.push_back(p);
            }
        m_levels.push_back(std::move(up));
    }
}

double Peaks::ready() const {
    std::lock_guard lock(m_lock);
    return m_rate > 0 ? std::min(m_seconds.load(), static_cast<double>(m_done) * kStretch / m_rate) : 0.0;
}

bool Peaks::columns(int channel, double from, double to, int columns, std::vector<Peak>& out) const {
    out.assign(static_cast<std::size_t>(std::max(0, columns)), {});
    const int rate = m_rate, channels = m_channels;
    if (rate <= 0 || channels <= 0 || columns <= 0 || to <= from) return true;
    const double per = (to - from) / columns * rate;  // samples under one column
    std::lock_guard lock(m_lock);
    std::size_t level = 0;
    double stretch = kStretch;
    // At least two stretches to a column, so what one brings in from its neighbour stays under half a column.
    while (level + 1 < m_levels.size() && stretch * kStep * 2 <= per) { ++level; stretch *= kStep; }
    if (m_levels.empty()) return true;
    const auto& p = m_levels[level].peaks;
    const auto ch = static_cast<std::size_t>(channels), c = static_cast<std::size_t>(std::clamp(channel, 0, channels - 1));
    const double n = static_cast<double>(p.size() / ch);
    for (int i = 0; i < columns; ++i) {
        const double a = (from * rate + per * i) / stretch, b = a + per / stretch;
        if (b <= 0 || a >= n) continue;
        const auto lo = static_cast<std::size_t>(std::max(0.0, std::floor(a)));
        const auto hi = static_cast<std::size_t>(std::min(n, std::max(std::ceil(b), std::floor(a) + 1)));
        Peak q;
        double total = 0;
        for (std::size_t k = lo; k < hi; ++k) {
            // Energy counts by how much of the stretch is under the column; the extremes count whole.
            const double share = std::min(b, static_cast<double>(k) + 1) - std::max(a, static_cast<double>(k));
            join(q, p[k * ch + c], std::max(share, 1e-6), total);
        }
        if (total > 0) q.energy = static_cast<float>(q.energy / total);
        out[static_cast<std::size_t>(i)] = q;
    }
    return per >= kStretch;
}

Result<void> Peaks::save(const std::string& path, const std::string& key) const {
    std::lock_guard lock(m_lock);
    if (m_levels.empty() || m_levels[0].peaks.empty()) return makeError("nothing measured");
    std::string out(kMagic.begin(), kMagic.end());
    auto put = [&out](const auto& v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(static_cast<std::uint32_t>(key.size()));
    out += key;
    put(static_cast<std::int32_t>(m_rate.load()));
    put(static_cast<std::int32_t>(m_channels.load()));
    put(m_seconds.load());
    put(static_cast<std::uint64_t>(m_levels[0].peaks.size()));
    out.append(reinterpret_cast<const char*>(m_levels[0].peaks.data()), m_levels[0].peaks.size() * sizeof(Peak));
    return writeFileAtomic(path, out);
}

Result<void> Peaks::load(const std::string& path, const std::string& key) {
    std::ifstream in(utf8(path), std::ios::binary);
    if (!in) return makeError("no peaks kept for this file");
    const std::string all((std::istreambuf_iterator<char>(in)), {});
    std::size_t at = 0;
    auto take = [&](void* to, std::size_t n) {
        if (n > all.size() - at) return false;
        std::memcpy(to, all.data() + at, n);
        at += n;
        return true;
    };
    std::array<char, 8> magic{};
    std::uint32_t keySize = 0;
    std::int32_t rate = 0, channels = 0;
    std::uint64_t count = 0;
    double seconds = 0;
    if (!take(magic.data(), magic.size()) || magic != kMagic || !take(&keySize, sizeof keySize) || keySize != key.size() || keySize > all.size() - at)
        return makeError("these peaks are of something else");
    if (all.compare(at, keySize, key) != 0) return makeError("the file changed since its peaks were kept");
    at += keySize;
    if (!take(&rate, sizeof rate) || !take(&channels, sizeof channels) || !take(&seconds, sizeof seconds) || !take(&count, sizeof count) ||
        rate <= 0 || channels < 1 || channels > 2 || !(seconds > 0) || count == 0 || (all.size() - at) / sizeof(Peak) != count ||
        (all.size() - at) % sizeof(Peak) != 0 || count % static_cast<std::uint64_t>(channels) != 0)
        return makeError("damaged peaks file");
    {
        std::lock_guard lock(m_lock);
        m_levels.assign(1, {});
        m_levels[0].peaks.resize(static_cast<std::size_t>(count));
        std::memcpy(m_levels[0].peaks.data(), all.data() + at, static_cast<std::size_t>(count) * sizeof(Peak));
        m_done = static_cast<std::size_t>(count) / static_cast<std::size_t>(channels);
    }
    m_rate = rate;
    m_channels = channels;
    m_seconds = seconds;
    addUpper();
    return {};
}

} // namespace qd::audio
