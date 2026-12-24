#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "../RoutingCore/RoutingGraph.h"

namespace DAW {

/**
 * BubblegumSendLevelCore — manages per-target send level via RoutingConnection::gain.
 *
 * Knob drag (vertical: up = increase, down = decrease) adjusts level.
 * Level range: 0.0 .. 2.0 (unity = 1.0).
 */
class BubblegumSendLevelCore
{
public:
    float getLevel(const RoutingGraph& graph,
                   const TrackID& sourceId,
                   const TrackID& targetId) const
    {
        auto* conn = findSendConnection(graph, sourceId, targetId);
        return conn ? conn->gain.load(std::memory_order_relaxed) : 0.0f;
    }

    void setLevel(RoutingGraph& graph,
                  const TrackID& sourceId,
                  const TrackID& targetId,
                  float level)
    {
        auto* conn = findSendConnection(graph, sourceId, targetId);
        if (conn)
            graph.setSendGain(sourceId, targetId, conn->id, level);
    }

    void adjustLevel(RoutingGraph& graph,
                     const TrackID& sourceId,
                     const TrackID& targetId,
                     float delta)
    {
        auto* conn = findSendConnection(graph, sourceId, targetId);
        if (conn)
            graph.setSendGain(sourceId, targetId, conn->id, conn->gain.load(std::memory_order_relaxed) + delta);
    }

private:
    RoutingConnection* findSendConnection(const RoutingGraph& graph,
                                          const TrackID& sourceId,
                                          const TrackID& targetId) const
    {
        auto* srcNode  = graph.getNodeByTrackId(sourceId);
        auto* destNode = graph.getNodeByTrackId(targetId);
        if (!srcNode || !destNode) return nullptr;

        for (auto* c : graph.getOutputConnectionsRef(srcNode->id))
            if (c->destNodeId == destNode->id
                && (c->type == ConnectionType::Send || c->type == ConnectionType::PreSend))
                return c;
        return nullptr;
    }
};

} // namespace DAW
