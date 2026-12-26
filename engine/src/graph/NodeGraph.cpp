#include "qd/graph/NodeGraph.h"

#include <cmath>
#include <cstdlib>
#include <set>

#include "qd/gpu/Gpu.h"

namespace qd {

ObjectId NodeGraph::add(NodePtr node) {
    ObjectId id = node->id();
    m_nodes[id] = std::move(node);
    return id;
}

bool NodeGraph::remove(ObjectId id) {
    if (!m_nodes.erase(id)) return false;
    std::erase_if(m_connections, [id](const Connection& c) { return c.from == id || c.to == id; });
    if (m_output == id) m_output = 0;
    return true;
}

NodePtr NodeGraph::find(ObjectId id) const {
    auto it = m_nodes.find(id);
    return it == m_nodes.end() ? nullptr : it->second;
}

ObjectId NodeGraph::inputOf(ObjectId to, int input) const {
    for (const auto& c : m_connections)
        if (c.to == to && c.input == input) return c.from;
    return 0;
}

bool NodeGraph::reachable(ObjectId from, ObjectId target) const {
    // Is `target` upstream of (an input of, recursively) `from`?
    std::vector<ObjectId> stack{from};
    std::set<ObjectId> seen;
    while (!stack.empty()) {
        ObjectId cur = stack.back();
        stack.pop_back();
        if (cur == target) return true;
        if (!seen.insert(cur).second) continue;
        for (const auto& c : m_connections)
            if (c.to == cur) stack.push_back(c.from);
    }
    return false;
}

Result<void> NodeGraph::connect(ObjectId from, ObjectId to, int input) {
    auto src = find(from), dst = find(to);
    if (!src || !dst) return makeError("connect: unknown node");
    if (input < 0 || input >= dst->inputCount()) return makeError("connect: input index out of range");
    if (from == to || reachable(from, to)) return makeError("connect: would create a cycle");
    disconnect(to, input);
    m_connections.push_back({from, to, input});
    return {};
}

void NodeGraph::disconnect(ObjectId to, int input) {
    std::erase_if(m_connections, [&](const Connection& c) { return c.to == to && c.input == input; });
}

RenderContext NodeGraph::contextOf(ObjectId id, const RenderContext& ctx, int depth) const {
    RenderContext own = ctx;
    own.pinned = {};
    const NodePtr node = find(id);
    if (!node || depth > 8 || !node->findParam("pin_to")) return own;
    const std::string& to = node->param("pin_to").s;
    const int edges = int(std::lround(node->getFloat("pin_edges", ctx.time)));
    if (to.empty() || !(edges & 15)) return own;
    std::array<float, 4> now{0, 0, float(ctx.width), float(ctx.height)};
    if (to != "frame") {
        const ObjectId other = std::strtoull(to.c_str(), nullptr, 10);
        const NodePtr target = other == id ? nullptr : find(other);
        const auto box = target ? target->drawnBox(contextOf(other, ctx, depth + 1)) : std::nullopt;
        if (!box) return own;  // gone, or nothing in it: the layer stays where it was put
        for (std::size_t i = 0; i < 4; ++i) now[i] = (*box)[i] / std::max(ctx.quality, 1e-6f);
    }
    const Vec2 from = node->getVec2("pin_from", ctx.time), upto = node->getVec2("pin_upto", ctx.time);
    const std::array<float, 4> was{from.x, from.y, upto.x, upto.y};
    for (std::size_t i = 0; i < 4; ++i)
        if (edges & (1 << i)) own.pinned[i] = now[i] - was[i];
    // An edge that is free goes with the one across from it, so the layer keeps its size.
    for (std::size_t i = 0; i < 4; ++i)
        if (!(edges & (1 << i))) own.pinned[i] = edges & (1 << ((i + 2) % 4)) ? own.pinned[(i + 2) % 4] : 0;
    return own;
}

ConstImagePtr NodeGraph::eval(ObjectId id, const RenderContext& ctx, std::map<ObjectId, ConstImagePtr>& memo) const {
    if (auto it = memo.find(id); it != memo.end()) return it->second;
    NodePtr node = find(id);
    if (!node) return nullptr;
    std::vector<ConstImagePtr> inputs(static_cast<size_t>(node->inputCount()));
    for (int i = 0; i < node->inputCount(); ++i) {
        ObjectId src = inputOf(id, i);
        if (src) inputs[static_cast<size_t>(i)] = eval(src, ctx, memo);
    }
    ConstImagePtr result;
    if (node->enabled()) result = node->process(contextOf(id, ctx), inputs);
    else result = node->inputCount() > 0 ? inputs[0] : nullptr; // bypass
    memo[id] = result;
    return result;
}

gpu::TexturePtr NodeGraph::evalGpu(ObjectId id, gpu::Device& dev, const RenderContext& ctx,
                                   std::map<ObjectId, gpu::TexturePtr>& memo) const {
    if (auto it = memo.find(id); it != memo.end()) return it->second;
    NodePtr node = find(id);
    if (!node) return nullptr;
    std::vector<gpu::TexturePtr> ownedInputs(static_cast<size_t>(node->inputCount()));
    std::vector<gpu::Texture*> rawInputs(static_cast<size_t>(node->inputCount()), nullptr);
    for (int i = 0; i < node->inputCount(); ++i) {
        ObjectId src = inputOf(id, i);
        if (src) {
            ownedInputs[static_cast<size_t>(i)] = evalGpu(src, dev, ctx, memo);
            rawInputs[static_cast<size_t>(i)] = ownedInputs[static_cast<size_t>(i)].get();
        }
    }
    gpu::TexturePtr result;
    const RenderContext own = contextOf(id, ctx);
    if (!node->enabled()) {
        result = node->inputCount() > 0 ? ownedInputs[0] : nullptr;
    } else {
        if (node->supportsGpu()) result = node->processGpu(dev, own, rawInputs);
        if (!result) {
            std::vector<ConstImagePtr> cpuInputs(static_cast<size_t>(node->inputCount()));
            for (int i = 0; i < node->inputCount(); ++i)
                if (rawInputs[static_cast<size_t>(i)])
                    cpuInputs[static_cast<size_t>(i)] = std::make_shared<Image>(dev.download(*rawInputs[static_cast<size_t>(i)]));
            if (ImagePtr out = node->process(own, cpuInputs)) result = dev.upload(*out);
        }
    }
    memo[id] = result;
    return result;
}

ConstImagePtr NodeGraph::evaluate(const RenderContext& ctx) const { return evaluateNode(m_output, ctx); }

ConstImagePtr NodeGraph::evaluateNode(ObjectId id, const RenderContext& ctx) const {
    std::map<ObjectId, ConstImagePtr> memo;
    return eval(id, ctx, memo);
}

gpu::TexturePtr NodeGraph::evaluateGpu(gpu::Device& dev, const RenderContext& ctx) const {
    return evaluateNodeGpu(m_output, dev, ctx);
}

gpu::TexturePtr NodeGraph::evaluateNodeGpu(ObjectId id, gpu::Device& dev, const RenderContext& ctx) const {
    std::map<ObjectId, gpu::TexturePtr> memo;
    return evalGpu(id, dev, ctx, memo);
}

std::vector<ObjectId> NodeGraph::topologicalOrder() const {
    std::map<ObjectId, int> indeg;
    for (const auto& [id, n] : m_nodes) indeg[id] = 0;
    for (const auto& c : m_connections) indeg[c.to]++;
    std::vector<ObjectId> ready, order;
    for (const auto& [id, d] : indeg) if (d == 0) ready.push_back(id);
    while (!ready.empty()) {
        ObjectId cur = ready.back();
        ready.pop_back();
        order.push_back(cur);
        for (const auto& c : m_connections)
            if (c.from == cur && --indeg[c.to] == 0) ready.push_back(c.to);
    }
    return order;
}

Json NodeGraph::toJson() const {
    Json j = Json::object();
    Json nodes = Json::array();
    for (ObjectId id : topologicalOrder()) nodes.push(m_nodes.at(id)->toJson());
    j["nodes"] = std::move(nodes);
    Json conns = Json::array();
    for (const auto& c : m_connections) {
        Json cj = Json::object();
        cj["from"] = Json(c.from);
        cj["to"] = Json(c.to);
        cj["input"] = c.input;
        conns.push(std::move(cj));
    }
    j["connections"] = std::move(conns);
    j["output"] = Json(m_output);
    return j;
}

Result<NodeGraph> NodeGraph::fromJson(const Json& j) {
    NodeGraph g;
    for (const auto& nj : j.at("nodes").asArray()) {
        NodePtr n = nodeFromJson(nj);
        if (!n) return makeError("graph: cannot create node of type '" + nj.at("type").asString() + "'");
        g.add(std::move(n));
    }
    for (const auto& cj : j.at("connections").asArray()) {
        auto r = g.connect(cj.at("from").asU64(), cj.at("to").asU64(), static_cast<int>(cj.at("input").asInt()));
        if (!r) return r.error();
    }
    g.setOutput(j.at("output").asU64());
    return g;
}

} // namespace qd
