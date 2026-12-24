#pragma once
#include "BubblegumV2System.h"
#include "../CommandCore/Command.h"

namespace DAW
{
// The drag already published the final gain. Do not serialize or restore
// tracks, clips, plugins or unrelated routing to undo a single scalar edit.
class BubblegumSendLevelCommand final : public Command
{
public:
    BubblegumSendLevelCommand(BubblegumV2System& system, BubblegumV2System::LevelEdit edit,
                              juce::String description)
        : system_(system), edit_(std::move(edit)), description_(std::move(description)) {}

    juce::String getCategory() const override { return "Routing"; }
    juce::String getDescription() const override { return description_; }
    void execute() override { (void) tryExecute(); }
    void undo() override { (void) tryUndo(); }
    bool tryExecute() override
    {
        if (std::exchange(alreadyApplied_, false)) return true;
        return system_.restoreLevel(edit_, edit_.after);
    }
    bool tryUndo() override { return system_.restoreLevel(edit_, edit_.before); }

private:
    BubblegumV2System& system_;
    BubblegumV2System::LevelEdit edit_;
    juce::String description_;
    bool alreadyApplied_ = true;
};
}
