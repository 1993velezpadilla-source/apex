#pragma once
#include <JuceHeader.h>
#include <memory>
#include <atomic>
#include <cstdint>
#include <vector>
#include <algorithm>
#include "RoutingSnapshot.h"

// Forward declaration — full include pulled in via RoutingGraph.h users.
namespace DAW { class RoutingGraph; }

namespace DAW {

/**
 * RoutingSnapshotPublisher — lock-free bridge between message thread and audio thread.
 *
 * Message thread calls publish(graph) after any graph or connection-state change.
 * Audio thread calls get() — atomic shared ownership, no editable graph access.
 * C++17 atomic shared_ptr operations are not guaranteed lock-free.
 *
 * Pattern mirrors FolderBusStateModel (see Source/FolderBusCore/FolderBusStateModel.h).
 */
class RoutingSnapshotPublisher
{
public:
    RoutingSnapshotPublisher()
        : snapshot_(std::make_shared<RoutingSnapshot>()) {}

    /**
     * Called from the message thread after any graph or connection-state change.
     * Builds a fresh RoutingSnapshot from current graph state and publishes atomically.
     * graph must be held under its graphLock_ by the caller.
     */
    void publish(const RoutingGraph& graph);

    // Message thread. A scalar gain changes neither the prepared edge order
    // nor any latency. Preserve the PDC generation and all immutable indices.
    // Readers holding the previous snapshot keep its original target gain.
    bool publishGain(const RouteID& route, float gain)
    {
        const auto current = std::atomic_load_explicit(&snapshot_, std::memory_order_acquire);
        for (size_t i = 0; i < current->edges.size(); ++i)
        {
            const auto& edge = current->edges[i];
            if (edge.retiring || edge.id != route) continue;
            if (edge.gain != gain)
            {
                // Recycle only a retired, unobservable copy of this exact
                // topology. Other dials may have moved since it was retired.
                // Readers that still hold a generation keep immutable gains.
                std::shared_ptr<RoutingSnapshot> updated;
                for (auto& spare : retiredSnapshots_)
                    if (spare->version == current->version && spare.use_count() == 1)
                    {
                        updated = std::move(spare);
                        break;
                    }
                if (updated)
                {
                    jassert(updated->edges.size() == current->edges.size());
                    for (size_t j = 0; j < current->edges.size(); ++j)
                        updated->edges[j].gain = current->edges[j].gain;
                }
                else
                    updated = std::make_shared<RoutingSnapshot>(*current);
                updated->edges[i].gain = gain;
                replace(current, std::move(updated));
            }
            return true;
        }
        return false;
    }

    /**
     * Acquire a strong reader reference. Do not resurrect retired generations
     * via weak_ptr::lock(); retirement assumes no new readers of retired data.
     */
    std::shared_ptr<const RoutingSnapshot> get() const noexcept
    {
        return std::atomic_load_explicit(&snapshot_, std::memory_order_acquire);
    }

private:
    std::shared_ptr<RoutingSnapshot> snapshot_;
    // Single serialized control writer owns this list. Only reclaim an old
    // generation when the list is its sole strong owner. Publisher teardown
    // must occur after readers drain; no weak promotion of retired snapshots.
    std::vector<std::shared_ptr<RoutingSnapshot>> retiredSnapshots_;
    void collectRetiredOnControlThread()
    {
        retiredSnapshots_.erase(
            std::remove_if(retiredSnapshots_.begin(), retiredSnapshots_.end(),
                [](const auto& snapshot) { return !snapshot || snapshot.use_count() == 1; }),
            retiredSnapshots_.end());
    }
    // Retain before exchanging. A reader dropping its reference must never
    // be the thread that destroys a snapshot, even during continuous edits.
    void replace(const std::shared_ptr<RoutingSnapshot>& current, std::shared_ptr<RoutingSnapshot> next)
    {
        collectRetiredOnControlThread();
        retiredSnapshots_.push_back(current);
        (void)std::atomic_exchange_explicit(&snapshot_, std::move(next), std::memory_order_acq_rel);
    }
    uint64_t nextVersion_ = 1;
};

} // namespace DAW
