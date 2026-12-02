#pragma once

namespace DAW {

// Production activation requires a separately reviewed integration change.
// No environment variable, UI setting or test flag can bypass this gate.
struct PlaylistCallbackSafetyCore final
{
    static constexpr bool productionEnabled = false;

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
