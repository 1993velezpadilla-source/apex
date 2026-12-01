#pragma once
#include "ClipGlueTransactionCore.h"
#include "../../../Source/CommandCore/CommandManager.h"
#include <functional>

namespace ArrangementEditor::GlueRender
{
    // All mutation and history replay happen on the message thread.
    // The host guard must reject playback/recording and stale project scope.
    class GlueHistoryCommand final : public DAW::Command
    {
    public:
        using Guard = std::function<bool()>;
        using Changed = std::function<void(bool, const DAW::ClipID&)>;

        GlueHistoryCommand(std::unique_ptr<ClipGlueTransaction> transaction,
                           Guard canPublish, Changed changed = {})
            : transaction_(std::move(transaction)), canPublish_(std::move(canPublish)),
              changed_(std::move(changed)) {}

        juce::String getDescription() const override { return "Glue Clips"; }
        juce::String getCategory() const override { return "Arrangement"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }

        bool tryExecute() override
        {
            if (!transaction_ || !canPublish_ || !canPublish_() || !transaction_->apply())
                return false;
            if (changed_) changed_(true, transaction_->mergedId());
            return true;
        }

        bool tryUndo() override
        {
            if (!transaction_ || !canPublish_ || !canPublish_() || !transaction_->undo())
                return false;
            if (changed_) changed_(false, transaction_->mergedId());
            return true;
        }

    private:
        std::unique_ptr<ClipGlueTransaction> transaction_;
        Guard canPublish_;
        Changed changed_;
    };
}
