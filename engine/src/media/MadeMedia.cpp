#include "qd/media/MadeMedia.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <numbers>
#include <vector>

#include "qd/text/Text.h"

namespace qd {
namespace {
constexpr std::string_view kScheme = "made:";
struct Kind { Made kind; const char *key, *title; };
constexpr std::array<Kind, 6> kKinds{{{Made::Bars, "bars", "Bars and Tone"}, {Made::Black, "black", "Black Video"}, {Made::Matte, "matte", "Color Matte"},
                                      {Made::Clear, "clear", "Transparent Video"}, {Made::Leader, "leader", "Counting Leader"}, {Made::Adjustment, "adjustment", "Adjustment Layer"}}};
constexpr double kLeader = 8;  // 8 to 2, a second each, and one of black: the film begins two seconds after the 2 does
constexpr int kFirst = 8, kLast = 2;

using Bytes = std::vector<std::uint8_t>;
struct Plate {  // 8 bits a channel, straight alpha
    int w, h;
    Bytes px;
    Plate(int width, int height, std::array<std::uint8_t, 4> c) : w(width), h(height), px(std::size_t(width) * std::size_t(height) * 4) {
        for (std::size_t i = 0; i < px.size(); i += 4) std::copy(c.begin(), c.end(), px.begin() + std::ptrdiff_t(i));
    }
    void box(double x0, double y0, double x1, double y1, std::array<std::uint8_t, 3> c) {
        for (int y = int(std::lround(y0 * h)); y < int(std::lround(y1 * h)); ++y)
            for (int x = int(std::lround(x0 * w)); x < int(std::lround(x1 * w)); ++x) std::copy(c.begin(), c.end(), px.begin() + (std::ptrdiff_t(y) * w + x) * 4);
    }
    ConstImagePtr done() && { return std::make_shared<Image>(Image::fromRGBA8(std::move(px), w, h, w * 4)); }
};

// The bars of SMPTE EG 1: 75 % colours, the same ones backwards, and black with a step below and above it.
Plate bars(int w, int h) {
    using Ink = std::array<std::uint8_t, 3>;
    constexpr std::uint8_t k = 191;
    constexpr Ink grey{k, k, k}, yellow{k, k, 0}, cyan{0, k, k}, green{0, k, 0}, magenta{k, 0, k}, red{k, 0, 0}, blue{0, 0, k}, black{0, 0, 0};
    Plate out(w, h, {0, 0, 0, 255});
    const std::array<Ink, 7> top{grey, yellow, cyan, green, magenta, red, blue}, middle{blue, black, magenta, black, cyan, black, grey};
    for (std::size_t i = 0; i < 7; ++i) {
        const double x0 = double(i) / 7, x1 = double(i + 1) / 7;
        out.box(x0, 0, x1, 2.0 / 3, top[i]);
        out.box(x0, 2.0 / 3, x1, 0.75, middle[i]);
    }
    constexpr double q = 5.0 / 28;  // four fields under the first five bars
    out.box(0, 0.75, q, 1, {0, 33, 76}), out.box(q, 0.75, 2 * q, 1, {255, 255, 255}), out.box(2 * q, 0.75, 3 * q, 1, {50, 0, 106});
    out.box(5.0 / 7 + 2.0 / 21, 0.75, 6.0 / 7, 1, {10, 10, 10});  // a little over black; under it there is nothing in this range
    return out;
}

class MadeReader final : public MediaReader {
public:
    explicit MadeReader(const std::string& path, const MadeItem& item) : m_item(item) {
        m_info.path = path;
        m_info.width = item.width, m_info.height = item.height, m_info.frameRate = item.rate;
        m_info.hasVideo = true;
        m_info.videoCodec = madeTitle(item.kind);
        const bool runs = item.kind == Made::Bars || item.kind == Made::Leader;
        m_info.isStill = !runs;
        m_info.duration = item.kind == Made::Bars ? Time(3600) : runs ? Time(int(kLeader)) : Time(5);
        if (runs) m_info.hasAudio = true, m_info.sampleRate = 48000, m_info.channels = 2, m_info.audioCodec = "Tone";
    }
    const MediaInfo& info() const override { return m_info; }

    Result<ConstImagePtr> videoFrame(Time t) override {
        const std::lock_guard lock(m_lock);
        const int w = m_item.width, h = m_item.height;
        if (m_item.kind == Made::Leader) return leader(std::clamp(t.toDouble(), 0.0, kLeader));
        if (!m_still) {
            const auto c = m_item.colour;
            switch (m_item.kind) {
            case Made::Bars: m_still = bars(w, h).done(); break;
            case Made::Matte: m_still = Plate(w, h, {std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c), 255}).done(); break;
            case Made::Black: m_still = Plate(w, h, {0, 0, 0, 255}).done(); break;
            default: m_still = Plate(w, h, {0, 0, 0, 0}).done(); break;
            }
        }
        return m_still;
    }

    Result<AudioBuffer> audio(Time start, std::size_t frames, AudioFormat fmt) override {
        AudioBuffer out(frames, fmt.channels);
        if (!m_info.hasAudio) return out;
        const double from = start.toDouble(), beep = kFirst - kLast;
        const double shown = 1 / std::max(1.0, m_item.rate.fps.toDouble());
        const float level = 0.2512f;  // -12 dB
        for (std::size_t i = 0; i < frames; ++i) {
            const double t = from + double(i) / fmt.sampleRate;
            if (t < 0 || t >= m_info.duration.toDouble()) continue;
            if (m_item.kind == Made::Leader && (t < beep || t >= beep + shown)) continue;  // one frame of it, two seconds before the film
            const float v = level * float(std::sin(2 * std::numbers::pi * 1000 * std::fmod(t, 1.0)));
            for (int c = 0; c < std::min(2, fmt.channels); ++c) out.data()[i * std::size_t(fmt.channels) + std::size_t(c)] = v;
        }
        return out;
    }

private:
    Result<ConstImagePtr> leader(double t) {
        const int w = m_item.width, h = m_item.height;
        const int number = kFirst - int(t + 1e-6);
        const double part = t - std::floor(t + 1e-6);
        if (number < kLast) {
            if (!m_still) m_still = Plate(w, h, {0, 0, 0, 255}).done();
            return m_still;
        }
        if (m_turn.empty()) {  // which way each point lies from the middle, clockwise from the top, and what is drawn over the ground
            m_turn.resize(std::size_t(w) * std::size_t(h)), m_ink.assign(m_turn.size(), 0);
            const double cx = w / 2.0, cy = h / 2.0, ring = h * 0.42, thin = std::max(1.0, h / 360.0);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double dx = x + 0.5 - cx, dy = y + 0.5 - cy, r = std::hypot(dx, dy), a = std::atan2(dx, -dy) / (2 * std::numbers::pi);
                    const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
                    m_turn[i] = std::uint16_t((a < 0 ? a + 1 : a) * 65535);
                    if (std::fabs(dx) < thin / 2 || std::fabs(dy) < thin / 2) m_ink[i] = 1;
                    if (std::fabs(r - ring) < thin * 1.5 || std::fabs(r - ring * 0.9) < thin * 1.5) m_ink[i] = 2;
                }
        }
        auto digit = m_digits.find(number);
        if (digit == m_digits.end()) {
            text::TextStyle s;
            s.text = std::to_string(number), s.weight = 700, s.size = float(h) * 0.52f, s.fill = Color(1, 1, 1, 1);
            Bytes mask(m_turn.size(), 0);
            if (auto drawn = text::render(s)) {
                const Image& im = drawn.value();
                int x0 = im.width(), x1 = 0, y0 = im.height(), y1 = 0;  // where the figure itself is
                for (int y = 0; y < im.height(); ++y)
                    for (int x = 0; x < im.width(); ++x)
                        if (im.row(y)[x * 4 + 3] > 0.02f) x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x)
                        if (const int X = x + (w - x0 - x1) / 2, Y = y + (h - y0 - y1) / 2; X >= 0 && X < w && Y >= 0 && Y < h)
                            mask[std::size_t(Y) * std::size_t(w) + std::size_t(X)] = std::uint8_t(std::lround(std::clamp(im.row(y)[x * 4 + 3], 0.f, 1.f) * 255));
            }
            digit = m_digits.emplace(number, std::move(mask)).first;
        }
        Bytes px(m_turn.size() * 4);
        const auto swept = std::uint16_t(std::clamp(part, 0.0, 1.0) * 65535);
        for (std::size_t i = 0; i < m_turn.size(); ++i) {
            int v = m_turn[i] < swept ? 88 : 128;
            if (m_ink[i]) v = m_ink[i] == 1 ? 40 : 235;
            v += (16 - v) * digit->second[i] / 255;
            px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = std::uint8_t(v), px[i * 4 + 3] = 255;
        }
        return ConstImagePtr(std::make_shared<Image>(Image::fromRGBA8(std::move(px), w, h, w * 4)));
    }

    MadeItem m_item;
    MediaInfo m_info;
    std::mutex m_lock;
    ConstImagePtr m_still;
    std::vector<std::uint16_t> m_turn;
    Bytes m_ink;
    std::map<int, Bytes> m_digits;
};
}  // namespace

bool isMade(const std::string& path) { return path.starts_with(kScheme); }

std::string madeTitle(Made kind) {
    for (const Kind& k : kKinds)
        if (k.kind == kind) return k.title;
    return {};
}

std::string sourceTitle(const std::string& path) {
    if (const auto item = readMade(path)) return madeTitle(item.value().kind);
    return path.substr(path.find_last_of("/\\") + 1);
}

std::string madePath(const MadeItem& item) {
    const auto kind = std::ranges::find(kKinds, item.kind, &Kind::kind);
    char s[128];
    std::snprintf(s, sizeof s, "made:%s %dx%d %lld-%lld %06x %u", kind->key, item.width, item.height, static_cast<long long>(item.rate.fps.num), static_cast<long long>(item.rate.fps.den), item.colour & 0xFFFFFFu, item.number);
    return s;
}

Result<MadeItem> readMade(const std::string& path) {
    if (!isMade(path)) return makeError("not made here");
    char kind[24] = {};
    int w = 0, h = 0;
    long long num = 0, den = 0;
    unsigned colour = 0, number = 0;
    if (std::sscanf(path.c_str(), "made:%23s %dx%d %lld-%lld %x %u", kind, &w, &h, &num, &den, &colour, &number) != 7) return makeError("what this is made of cannot be read");
    const auto is = std::ranges::find_if(kKinds, [&](const Kind& k) { return std::string_view(k.key) == kind; });
    if (is == kKinds.end() || w < 1 || h < 1 || w > 16384 || h > 16384 || num <= 0 || den <= 0 || num > 1000000 || den > 100000 || num / den > 1000) return makeError("what this is made of cannot be read");
    MadeItem out;
    out.kind = is->kind, out.width = w, out.height = h, out.rate.fps = Rational(num, den), out.colour = colour & 0xFFFFFF, out.number = number;
    return out;
}

Result<std::unique_ptr<MediaReader>> openMade(const std::string& path) {
    auto item = readMade(path);
    if (!item) return item.error();
    return std::unique_ptr<MediaReader>(std::make_unique<MadeReader>(path, item.value()));
}

}  // namespace qd
