#pragma once

namespace DAW
{
// Resolve a deliberate second activation against the owner's current state.
// Ordinary setters used for restoration and keyboard shortcuts stay idempotent.
struct ApexRadialSelection
{
    template <typename Mode>
    static constexpr Mode toggle(Mode active, Mode requested, Mode idle) noexcept
    {
        return active == requested ? idle : requested;
    }

    // The track always retains a valid last parameter. A hidden lane has no
    // selection in either wheel. Deselecting it must not clear its envelope.
    template <typename Track>
    static auto visibleTarget(const Track& track)
    {
        using Key = decltype(track.getActiveAutomationParameterId());
        return track.isAutomationVisible() ? track.getActiveAutomationParameterId() : Key{};
    }

    template <typename Track, typename Key>
    static void toggleTarget(Track& track, const Key& requested)
    {
        if (track.isAutomationVisible() && track.getActiveAutomationParameterId() == requested)
        {
            track.setAutomationVisible(false);
            return;
        }
        track.setActiveAutomationParameterId(requested);
        if (!track.isAutomationVisible()) track.setAutomationVisible(true);
    }
};
}
