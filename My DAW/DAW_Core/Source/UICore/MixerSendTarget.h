#pragma once
#include "../RoutingCore/RoutingGraph.h"

namespace DAW
{
// Check on the message thread at layout time and again on tap. A pre-send,
// a bypassed connection and a folder return are all occupied audio paths.
// A sidechain can coexist with a send and keeps its own hit target.
inline bool canAddMixerSend(const RoutingGraph& graph, const TrackID& source, const TrackID& target, bool sidechain = false)
{
    if (source.isEmpty() || target.isEmpty() || source == target) return false;
    auto* from = graph.getNodeByTrackId(source);
    auto* to = graph.getNodeByTrackId(target);
    if (!from || !to || from == to || from->type == RoutingNodeType::Master) return false;
    for (auto* edge : graph.getOutputConnectionsRef(from->id))
        if (edge && edge->destNodeId == to->id && (edge->type == ConnectionType::Sidechain) == sidechain)
            return false;
    return !graph.wouldCreateCycle(from->id, to->id);
}
}
