#pragma once

namespace DAW {

// Production activation requires a separately reviewed integration change.
// No environment variable, UI setting or test flag can bypass this gate.
struct PlaylistCallbackSafetyCore final
{
    static constexpr bool productionEnabled = false;

    // Candidate admission contract, evaluated before any stateful segmented
    // stage. Unknown eligibility defaults to legacy. This does not replace
    // the outer device callback guards, recorder scope, or final preflight.
    struct AdmissionFacts
    {
        bool realtimePathAllowed = false;
        bool pluginProcessingAllowed = false;
        bool routingAvailable = false;
        bool playbackOnly = false;
        bool recordingInactive = false;
        bool hardwareInputInactive = false;
        bool countInInactive = false;
        bool stereoRangeValid = false;
        bool capacitiesPrepared = false;
        bool graphAndTransportPinned = false;
        bool loopPlanSupported = false;
    };

    enum class Admission { OuterSilence, LegacyOnly, SegmentedCandidate };

    static constexpr Admission classifyCandidate(const AdmissionFacts& f) noexcept
    {
        if (!f.realtimePathAllowed || !f.pluginProcessingAllowed || !f.routingAvailable)
            return Admission::OuterSilence;
        if (!f.playbackOnly || !f.recordingInactive || !f.hardwareInputInactive ||
            !f.countInInactive || !f.stereoRangeValid || !f.capacitiesPrepared ||
            !f.graphAndTransportPinned || !f.loopPlanSupported)
            return Admission::LegacyOnly;
        return Admission::SegmentedCandidate;
    }

    static constexpr Admission productionAdmission(const AdmissionFacts& f) noexcept
    {
        const auto candidate = classifyCandidate(f);
        return !productionEnabled && candidate == Admission::SegmentedCandidate
            ? Admission::LegacyOnly : candidate;
    }

    enum class Outcome { RejectedBeforeDispatch, InterruptedAfterDispatch, Completed };
    enum class Action { UseLegacyOnce, SilenceWithoutReplay, AcceptOutput };

    static constexpr Action actionFor(Outcome outcome) noexcept
    {
        switch (outcome)
        {
            case Outcome::RejectedBeforeDispatch: return Action::UseLegacyOnce;
            case Outcome::Completed: return Action::AcceptOutput;
            case Outcome::InterruptedAfterDispatch: return Action::SilenceWithoutReplay;
        }
        return Action::SilenceWithoutReplay;
    }

    // Mark immediately before the first potentially stateful stage, including
    // click generation. Never downgrade an interrupted dispatch to rejection.
    class DispatchAudit final
    {
    public:
        void markStarted() noexcept { started_ = true; }
        Outcome failure() const noexcept
        {
            return started_ ? Outcome::InterruptedAfterDispatch : Outcome::RejectedBeforeDispatch;
        }
    private:
        bool started_ = false;
    };
};

} // namespace DAW
