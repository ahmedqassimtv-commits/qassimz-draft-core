// Draft Core engine (EffectDraft Suite) - Sequence Settings: the frame, its rate and the sound's rate of a sequence that
// is already being worked in. Everything stays where it is in time; one undo step. Its name and its removal too.
#include <algorithm>
#include <iterator>
#include <utility>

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

class NameCommand final : public Command {
public:
    NameCommand(Sequence& seq, std::string to) : m_seq(seq), m_from(seq.name), m_to(std::move(to)) {}
    std::string name() const override { return "Rename Sequence"; }
    Result<void> redo() override { m_seq.name = m_to; return {}; }
    void undo() override { m_seq.name = m_from; }

private:
    Sequence& m_seq;
    std::string m_from, m_to;
};

class HabitCommand final : public Command {
public:
    HabitCommand(Sequence& seq, bool Sequence::* habit, bool on) : m_seq(seq), m_habit(habit), m_on(on), m_was(seq.*habit) {}
    std::string name() const override { return m_habit == &Sequence::softCuts ? "Soft Audio Cuts" : "Automation Follows Clips"; }
    Result<void> redo() override { return set(m_on), Result<void>{}; }
    void undo() override { set(m_was); }

private:
    void set(bool on) { m_seq.*m_habit = on, m_seq.touch(); }
    Sequence& m_seq;
    bool Sequence::* m_habit;
    bool m_on, m_was;
};

class RemoveCommand final : public Command {
public:
    RemoveCommand(Project& project, SequencePtr seq) : m_project(project), m_seq(std::move(seq)) {}
    std::string name() const override { return "Delete Sequence"; }
    Result<void> redo() override {
        const auto at = std::ranges::find(m_project.sequences, m_seq);
        if (at == m_project.sequences.end()) return makeError("sequence not found");
        m_at = at - m_project.sequences.begin();
        m_project.sequences.erase(at);
        return {};
    }
    void undo() override { m_project.sequences.insert(m_project.sequences.begin() + std::min<std::ptrdiff_t>(m_at, std::ssize(m_project.sequences)), m_seq); }

private:
    Project& m_project;
    SequencePtr m_seq;  // earlier steps still work on it
    std::ptrdiff_t m_at = 0;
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

Result<void> Editor::setSoundHabit(Sequence& seq, bool Sequence::* habit, bool on) {
    return m_history.push(std::make_unique<HabitCommand>(seq, habit, on));
}

Result<void> Editor::renameSequence(Sequence& seq, const std::string& name) {
    if (name.empty()) return makeError("a sequence needs a name");
    if (name == seq.name) return {};
    return m_history.push(std::make_unique<NameCommand>(seq, name));
}

Result<void> Editor::removeSequence(ObjectId id) {
    const SequencePtr seq = m_project->findSequence(id);
    if (!seq) return makeError("sequence not found");
    if (m_project->sequences.size() < 2) return makeError("a project keeps at least one sequence");
    for (const auto& other : m_project->sequences)
        if (other != seq && m_project->sequenceUses(*other, id)) return makeError("\"" + seq->name + "\" lies in \"" + other->name + "\"; take it out of there first");
    return m_history.push(std::make_unique<RemoveCommand>(*m_project, seq));
}

}  // namespace qd
