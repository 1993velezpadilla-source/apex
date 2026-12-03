#pragma once
#include <JuceHeader.h>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include "RoutingNode.h"         // RoutingNodeType
#include "RoutingConnection.h"   // ConnectionType, TapPoint
#include "../UtilityCore/Types.h" // RouteID

namespace DAW {

/**
 * RoutingSnapshot — immutable, plain-data picture of the routing graph.
 *
 * Published atomically by RoutingSnapshotPublisher on the message thread
 * after every graph or connection-state change.
 * The audio thread reads this via RoutingSnapshotPublisher::get() with zero locks.
 *
 * Rules:
 *  - Snapshot-owned immutable data only. No pointers into RoutingGraph.
 *    Lookup indexes are fully prepared before publication.
 *  - No ConnectionGainRampCore inside EdgeSnapshot.
 *  - Fully copyable and moveable.
 */
struct RoutingSnapshot
{
    struct StringHash
    {
        size_t operator()(const juce::String& value) const noexcept
        {
            return (size_t) value.hashCode64();
        }
    };

    // ── Node metadata ─────────────────────────────────────────────────────
    struct NodeSnapshot
    {
        juce::String    id;
        juce::String    trackId;
        RoutingNodeType type   = RoutingNodeType::Track;
        bool            active = true;
    };

    // ── Edge (connection) metadata ─────────────────────────────────────────
    struct EdgeSnapshot
    {
        RouteID        id;
        juce::String   sourceNodeId;
        juce::String   destNodeId;
        ConnectionType type               = ConnectionType::Direct;
        TapPoint       tapPoint           = TapPoint::PreFX;
        float          gain               = 1.0f;   // target gain at publish time — NOT a live ramp
        bool           active             = true;
        bool           bypassed           = false;
        // Runtime-only transition tombstone. The editable graph no longer owns
        // this route; the renderer keeps it just long enough to ramp to silence.
        bool           retiring            = false;
        juce::String   destinationPluginId;
        int            destinationBusIndex = 1;
        size_t         preparedDestinationIndex = static_cast<size_t>(-1);
    };

    std::vector<juce::String>  processingOrder;   // topo-sorted, producer-first
    std::vector<NodeSnapshot>  nodes;
    std::vector<EdgeSnapshot>  edges;
    std::unordered_map<juce::String, size_t, StringHash> nodeIndexById;
    uint64_t                   version = 0;

    // Built only on the control thread, after all retirement tombstones
    // have been appended. Store indices, never pointers into movable vectors.
    std::unordered_map<juce::String, std::vector<size_t>, StringHash> outgoingEdgeIndices;
    bool outgoingEdgeIndexReady = false;
    std::unordered_map<juce::String, std::vector<size_t>, StringHash> incomingSidechainIndices;
    bool incomingSidechainIndexReady = false;

    // One slot per original topological entry, including duplicates and
    // unresolved IDs. Built after the publisher's final master reordering.
    static constexpr size_t missingProcessingNode = static_cast<size_t>(-1);
    std::vector<size_t> processingNodeIndices;
    bool processingNodeIndexReady = false;

    size_t resolveProcessingNodeIndex(const juce::String& id) const noexcept
    {
        const auto indexed = nodeIndexById.find(id);
        if (indexed != nodeIndexById.end() && indexed->second < nodes.size())
            return indexed->second;
        // Preserve legacy behavior for hand-built snapshots without a map.
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].id == id) return i;
        return missingProcessingNode;
    }

    void buildProcessingNodeIndex()
    {
        processingNodeIndexReady = false;
        processingNodeIndices.clear();
        processingNodeIndices.reserve(processingOrder.size());
        for (const auto& id : processingOrder)
            processingNodeIndices.push_back(resolveProcessingNodeIndex(id));
        processingNodeIndexReady = true;
    }

    const NodeSnapshot* processingNodeAt(size_t slot) const noexcept
    {
        if (slot >= processingOrder.size()) return nullptr;
        const auto index = processingNodeIndexReady && processingNodeIndices.size() == processingOrder.size()
            ? processingNodeIndices[slot] : resolveProcessingNodeIndex(processingOrder[slot]);
        return index < nodes.size() ? &nodes[index] : nullptr;
    }

    // Keep inactive and bypassed routes in the index; the renderer still
    // evaluates every existing eligibility predicate on the adopted generation.
    // Resolve the exact destination ID after all retirement edges are appended.
    void buildDestinationIndices()
    {
        for (auto& edge : edges)
        {
            const auto i = resolveProcessingNodeIndex(edge.destNodeId);
            edge.preparedDestinationIndex = i < nodes.size() && nodes[i].id == edge.destNodeId
                ? i : missingProcessingNode;
        }
    }

    void buildIncomingSidechainIndex()
    {
        incomingSidechainIndexReady = false;
        incomingSidechainIndices.clear();
        for (size_t i = 0; i < edges.size(); ++i)
            if (edges[i].type == ConnectionType::Sidechain)
                incomingSidechainIndices[edges[i].destNodeId].push_back(i);
        incomingSidechainIndexReady = true;
    }

    void buildOutgoingEdgeIndex()
    {
        outgoingEdgeIndexReady = false;
        outgoingEdgeIndices.clear();
        outgoingEdgeIndices.reserve(nodes.size());
        for (size_t i = 0; i < edges.size(); ++i)
            outgoingEdgeIndices[edges[i].sourceNodeId].push_back(i);
        outgoingEdgeIndexReady = true;
    }

    // A non-owning range valid only for the lifetime of the adopted immutable
    // snapshot. Unindexed hand-built snapshots retain the legacy full scan;
    // callers still apply their existing source/type/active filters.
    struct EdgeRange
    {
        const std::vector<EdgeSnapshot>* all;
        const std::vector<size_t>* indices;
        size_t count;
        struct Iterator
        {
            const std::vector<EdgeSnapshot>* all;
            const std::vector<size_t>* indices;
            size_t pos;
            const EdgeSnapshot& operator*() const noexcept
            { return (*all)[indices ? (*indices)[pos] : pos]; }
            Iterator& operator++() noexcept { ++pos; return *this; }
            bool operator!=(const Iterator& other) const noexcept
            { return pos != other.pos; }
        };
        Iterator begin() const noexcept { return {all, indices, 0}; }
        Iterator end() const noexcept { return {all, indices, count}; }
    };

    EdgeRange outgoingEdges(const juce::String& source) const noexcept
    {
        if (!outgoingEdgeIndexReady) return {&edges, nullptr, edges.size()};
        const auto it = outgoingEdgeIndices.find(source);
        if (it == outgoingEdgeIndices.end()) return {&edges, nullptr, 0};
        return {&edges, &it->second, it->second.size()};
    }

    EdgeRange incomingSidechainEdges(const juce::String& destination) const noexcept
    {
        if (!incomingSidechainIndexReady) return {&edges, nullptr, edges.size()};
        const auto it = incomingSidechainIndices.find(destination);
        if (it == incomingSidechainIndices.end()) return {&edges, nullptr, 0};
        return {&edges, &it->second, it->second.size()};
    }
};

} // namespace DAW
