#pragma once
// Draft Core engine (EffectDraft Suite) - directed acyclic node graph (compositions, After-Effects/Nuke style).
#include <map>
#include <vector>

#include "qd/graph/Node.h"

namespace qd {

class NodeGraph {
public:
    struct Connection {
        ObjectId from;   // producing node
        ObjectId to;     // consuming node
        int input;       // input index on `to`
    };

    ObjectId add(NodePtr node);
    bool remove(ObjectId id);
    NodePtr find(ObjectId id) const;
    const std::map<ObjectId, NodePtr>& nodes() const { return m_nodes; }
    const std::vector<Connection>& connections() const { return m_connections; }

    // Connect output of `from` to input slot of `to`. Fails if it would create a cycle.
    Result<void> connect(ObjectId from, ObjectId to, int input);
    void disconnect(ObjectId to, int input);

    void setOutput(ObjectId id) { m_output = id; }
    ObjectId output() const { return m_output; }

    // Evaluate the output node at ctx.time. Each node is evaluated at most once per call.
    // ctx as this node is to be drawn with: where a layer has "pin_to" (another layer's id, or "frame"), its pinned edges go
    // as far as the edges of that one have gone from where they were when it was pinned.
    RenderContext contextOf(ObjectId id, const RenderContext& ctx, int depth = 0) const;
    ConstImagePtr evaluate(const RenderContext& ctx) const;
    ConstImagePtr evaluateNode(ObjectId id, const RenderContext& ctx) const;
    // GPU evaluation of the output node, falling back per-node to CPU+upload when a node has no GPU kernel.
    gpu::TexturePtr evaluateGpu(gpu::Device& dev, const RenderContext& ctx) const;
    gpu::TexturePtr evaluateNodeGpu(ObjectId id, gpu::Device& dev, const RenderContext& ctx) const;

    // Topological order of all nodes (inputs before consumers).
    std::vector<ObjectId> topologicalOrder() const;

    Json toJson() const;
    static Result<NodeGraph> fromJson(const Json& j);

private:
    ObjectId inputOf(ObjectId to, int input) const;
    bool reachable(ObjectId from, ObjectId target) const;
    ConstImagePtr eval(ObjectId id, const RenderContext& ctx, std::map<ObjectId, ConstImagePtr>& memo) const;
    gpu::TexturePtr evalGpu(ObjectId id, gpu::Device& dev, const RenderContext& ctx,
                            std::map<ObjectId, gpu::TexturePtr>& memo) const;

    std::map<ObjectId, NodePtr> m_nodes;
    std::vector<Connection> m_connections;
    ObjectId m_output = 0;
};

} // namespace qd
