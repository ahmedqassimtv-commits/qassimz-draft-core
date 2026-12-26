#include "qd/media/Interpretation.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace qd {

std::string Interpretation::tag() const {
    if (plain()) return {};
    return std::to_string(fps.num) + "/" + std::to_string(fps.den) + (ignoreAlpha ? "i" : "") + (invertAlpha ? "v" : "") + (colorSpace.empty() ? "" : "c" + colorSpace);
}

namespace {
class InterpretedReader final : public MediaReader {
public:
    InterpretedReader(std::unique_ptr<MediaReader> inner, const Interpretation& how) : m_inner(std::move(inner)), m_how(how), m_info(m_inner->info()) {
        if (how.fps > Rational(0) && m_info.hasVideo && !m_info.isStill && m_info.frameRate.fps > Rational(0)) {
            m_rate = how.fps / m_info.frameRate.fps;
            m_info.fileRate = m_info.frameRate.fps;
            m_info.frameRate = FrameRate{how.fps};
            m_info.duration = m_info.duration / m_rate;
        }
        m_info.interpretation = how.tag() + m_info.interpretation;
    }
    const MediaInfo& info() const override { return m_info; }
    void setColor(const color::MediaColor& how) override {  // said to the file's reader before it was wrapped
        m_inner->setColor(how);
    }
    Result<ConstImagePtr> videoFrame(Time t) override { return shown(m_inner->videoFrame(t * m_rate)); }
    Result<ConstImagePtr> videoFrameAt(Time t, int width, int height) override { return shown(m_inner->videoFrameAt(t * m_rate, width, height)); }
    void prepare(Time t) override { m_inner->prepare(t * m_rate); }
    Result<AudioBuffer> audio(Time start, size_t frames, AudioFormat fmt) override {
        // The same samples over another stretch of time: asked for at the rate that puts them there.
        const AudioFormat asked{std::max(1, int(std::lround(double(fmt.sampleRate) / m_rate.toDouble()))), fmt.channels};
        auto got = m_inner->audio(start * m_rate, frames, asked);
        if (!got || asked.sampleRate == fmt.sampleRate) return got;
        AudioBuffer out(frames, fmt.channels);
        std::copy_n(got.value().data(), std::min(got.value().samples().size(), out.samples().size()), out.data());
        return out;
    }
    // Copying the file's own frames into an export would copy them as they were: compressedFormat() stays "not supported".

private:
    Result<ConstImagePtr> shown(Result<ConstImagePtr> r) const {
        if (!r || !r.value() || (!m_how.ignoreAlpha && !m_how.invertAlpha)) return r;
        auto out = std::make_shared<Image>(*r.value());
        for (int y = 0; y < out->height(); ++y)
            for (int x = 0; x < out->width(); ++x) {
                Color c = out->pixel(x, y);  // multiplied by its alpha
                const float was = c.a, now = m_how.ignoreAlpha ? 1.0f : 1.0f - std::clamp(c.a, 0.0f, 1.0f), k = was > 1e-5f ? now / was : 0.0f;
                out->setPixel(x, y, Color(c.r * k, c.g * k, c.b * k, now));
            }
        return ConstImagePtr(out);
    }

    std::unique_ptr<MediaReader> m_inner;
    Interpretation m_how;
    MediaInfo m_info;
    Rational m_rate{1};  // seconds of the file in one second as it is shown
};
} // namespace

std::unique_ptr<MediaReader> interpreted(std::unique_ptr<MediaReader> inner, const Interpretation& how) {
    if (!inner || how.plain()) return inner;
    return std::make_unique<InterpretedReader>(std::move(inner), how);
}

} // namespace qd
