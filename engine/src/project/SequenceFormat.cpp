// Draft Core engine (EffectDraft Suite) - Sequence Settings: the frame, its rate and the sound's rate of a sequence that
// is already being worked in. Everything stays where it is in time; one undo step.
#include "qd/project/Project.h"

namespace qd {
namespace {

class FormatCommand final : public Command {
public:
    FormatCommand(Sequence& seq, const Editor::Format& to, bool scaleMotion)
        : m_seq(seq), m_from{seq.width, seq.height, seq.frameRate, seq.audioFormat.sampleRate}, m_to(to), m_scale(scaleMotion) {}
    std::string name() const override { return "Sequence Settings"; }
    Result<void> redo() override {
        m_motion.clear();
        const float kx = float(m_to.width) / float(m_from.width), ky = float(m_to.height) / float(m_from.height);
        each([&](Clip& c) {
            m_motion.push_back(c.motion.position);
            if (m_scale) c.motion.position.mapValues([&](Vec2 p) { return Vec2{p.x * kx, p.y * ky}; });
        });
        apply(m_to);
        return {};
    }
    void undo() override {
        std::size_t i = 0;
        each([&](Clip& c) {
            if (i < m_motion.size()) c.motion.position = m_motion[i++];
        });
        apply(m_from);
    }

private:
    template <typename F>
    void each(F f) {
        for (const auto& t : m_seq.videoTracks)
            for (const auto& c : t->clips) f(*c);
    }
    void apply(const Editor::Format& f) {
        m_seq.width = f.width;
        m_seq.height = f.height;
        m_seq.frameRate = f.frameRate;
        m_seq.audioFormat.sampleRate = f.sampleRate;
        m_seq.touch();
    }

    Sequence& m_seq;
    Editor::Format m_from, m_to;
    bool m_scale;
    std::vector<AnimatedProperty<Vec2>> m_motion;  // where the clips stood, in the order `each` meets them
};

}  // namespace

Result<void> Editor::setSequenceFormat(Sequence& seq, const Format& to, bool scaleMotion) {
    if (to.width < 16 || to.height < 16 || to.width > 16384 || to.height > 16384) return makeError("the frame must be from 16 to 16384 pixels");
    if (to.width % 2 || to.height % 2) return makeError("the frame's width and height must be even");
    if (to.frameRate.fps < Rational(1) || to.frameRate.fps > Rational(240)) return makeError("the frame rate must be from 1 to 240");
    if (to.sampleRate < 8000 || to.sampleRate > 192000) return makeError("the sample rate must be from 8000 to 192000");
    if (to.width == seq.width && to.height == seq.height && to.frameRate.fps == seq.frameRate.fps && to.sampleRate == seq.audioFormat.sampleRate)
        return {};
    return m_history.push(std::make_unique<FormatCommand>(seq, to, scaleMotion));
}

}  // namespace qd
