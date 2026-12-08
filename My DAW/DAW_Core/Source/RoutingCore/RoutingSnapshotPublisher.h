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
                [](const auto& snapshot) { return snapshot.use_count() == 1; }),
            retiredSnapshots_.end());
    }
    uint64_t nextVersion_ = 1;
};

} // namespace DAW
