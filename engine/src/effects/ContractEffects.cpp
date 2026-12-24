// Draft Core - the effects written to the engine's own effect contract (qd/fx/Effect.h), as nodes in a clip's chain.
//
// The node is the host the contract speaks of: it asks what the effect wants to read, hands it the picture (and the one
// before it, when it asks for that and the renderer has it) at the size the picture was made in, and puts what the effect
// drew on the picture it was given. The effects draw boxes, lines and letters measured in points of the full picture, so
// a preview at half size draws them at full size and brings the drawing down.
#include <algorithm>
#include <cmath>

#include "qd/fx/Effect.h"
#include "qd/fx/LinearOverlay.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

namespace qd {
namespace {

class ContractNode final : public Node {
public:
    ContractNode(std::string type, fx::EffectPtr (*make)()) : Node(std::move(type), 1), m_make(make), m_about(make()->describe()) {
        if (wantsPrevious()) addChoice("find", "Find", {"What Moves", "The Target Colour"}, 0);
        for (const auto& p : m_about.parameters) {
            switch (p.control) {
            case fx::ParameterControl::Slider: addFloat(p.id, p.name, float(p.defaultValue), float(p.minimum), float(p.maximum)); break;
            case fx::ParameterControl::Checkbox: addBool(p.id, p.name, p.defaultValue >= 0.5); break;
            case fx::ParameterControl::Popup: addChoice(p.id, p.name, p.choices, int(std::lround(p.defaultValue))); break;
            case fx::ParameterControl::Colour: addColor(p.id, p.name, Color(0.95f, 0.22f, 0.18f, 1)); break;
            }
        }
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (in.empty() || !in[0] || in[0]->empty()) return nullptr;
        const Image& given = *in[0];
        const bool small = ctx.quality < 0.999f;
        const auto whole = [&](const Image& i) {
            return ops::resize(i, std::max(1, int(std::lround(i.width() / ctx.quality))), std::max(1, int(std::lround(i.height() / ctx.quality))));
        };
        Image source = small ? whole(given) : given;
        const int w = source.width(), h = source.height();
        Image previous;
        if (wantsPrevious() && getFloat("find", ctx.time) < 0.5f)
            if (const auto it = ctx.externals.find("previous_frame"); it != ctx.externals.end() && it->second && !it->second->empty()) {
                previous = small ? whole(*it->second) : *it->second;
                if (previous.width() != w || previous.height() != h) previous = ops::resize(previous, w, h);
            }

        std::vector<double> values;
        for (const auto& p : m_about.parameters) {
            if (p.control == fx::ParameterControl::Colour) {
                const Color c = getColor(p.id, ctx.time);
                values.insert(values.end(), {c.r, c.g, c.b, c.a});
            } else values.push_back(std::clamp(double(getFloat(p.id, ctx.time)), p.minimum, p.maximum));
        }
        const fx::PixelRect all{0, 0, w, h};
        Image drawn = source;
        fx::RenderRequest r;
        r.source = fx::SourceFrame(fx::FrameLease(&source, all, false, nullptr, nullptr));
        if (!previous.empty()) r.previous = fx::SourceFrame(fx::FrameLease(&previous, all, false, nullptr, nullptr));
        r.target = fx::TargetFrame(fx::FrameLease(&drawn, all, true, nullptr, nullptr));
        r.time = ctx.time.toDouble();
        r.parameters = values.data();
        r.parameterCount = values.size();
        if (!m_make()->render(r)) return nullptr;  // the picture stays as it was

        if (!small) return std::make_shared<Image>(std::move(drawn));
        // What was drawn, brought down to the size of the preview and laid on the picture that came in.
        for (std::size_t i = 0, n = drawn.pixelCount() * 4; i < n; ++i) drawn.data()[i] -= source.data()[i];
        drawn = ops::resize(drawn, given.width(), given.height());
        auto out = std::make_shared<Image>(given);
        for (std::size_t i = 0, n = out->pixelCount() * 4; i < n; ++i) out->data()[i] += drawn.data()[i];
        return out;
    }

private:
    bool wantsPrevious() const {
        const auto a = m_make()->preRender({{0, 0, 16, 16}, {0, 0, 16, 16}, 32, 0.0});
        return a && a.value().temporal.requested;
    }

    fx::EffectPtr (*m_make)();
    fx::EffectDescriptor m_about;
};

} // namespace

void registerContractEffects(NodeRegistry& r) {
    r.add("fx.linear.overlay", "Linear Overlay", "Technical", [] { return std::make_shared<ContractNode>("fx.linear.overlay", &fx::createLinearOverlay); });
}

} // namespace qd
