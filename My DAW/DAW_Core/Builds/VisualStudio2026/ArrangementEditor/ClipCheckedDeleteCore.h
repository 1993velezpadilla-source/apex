#pragma once
#include "ClipGlueTransactionCore.h"
#include "../../../Source/CommandCore/Command.h"
#include <functional>

namespace ArrangementEditor
{
    // Shared attachment checks for checked copy/delete; automation and tuning
    // are still rejected by caller until their full remapping is available.
    struct CheckedClipFx
    {
        using Snapshot = GlueRender::ClipGlueTransaction::Original;
        DAW::ClipRegionPluginCore* plugins = nullptr;
        juce::AudioPluginFormatManager* formats = nullptr;

        bool matches(const Snapshot& s) const
        {
            if (!plugins) return !s.fx || s.fx->empty();
            try
            {
                const auto current = plugins->captureClipState(s.id);
                if (!s.fx) return current.empty();
                if (current.size() != s.fx->size()) return false;
                for (size_t i=0;i<current.size();++i)
                {
                    const auto& a=current[i];
                    const auto& b=(*s.fx)[i];
                    if (a.instanceId!=b.instanceId || a.bypassed!=b.bypassed
                        || a.unresolved!=b.unresolved || a.state!=b.state
                        || a.description.createIdentifierString()!=b.description.createIdentifierString())
                        return false;
                }
                return true;
            }
            catch (...) { return false; }
        }
        bool restore(const Snapshot& s) const
        {
            if (!s.fx || s.fx->empty()) return true;
            return plugins && formats && plugins->restoreClipState(s.id,*s.fx,*formats);
        }
        void remove(const DAW::ClipID& id) const
        {
            if (plugins) plugins->removeAllEntriesForClip(id);
        }
    };

    // Used for loaded audio with detached clip FX state.
    // A guard must validate project lifetime and transport before every step.
    // Captured engine IDs and cache handles survive Cut/Delete -> Undo -> Glue.
    class ClipCheckedDelete final : public DAW::Command
    {
    public:
        using Snapshot = GlueRender::ClipGlueTransaction::Original;
        using Guard = std::function<bool()>;
        using Validate = std::function<bool(const DAW::ClipID&)>;
        using Changed = std::function<void(bool)>;

        ClipCheckedDelete(DAW::ClipManager& clips, DAW::AudioFileManager& files,
            std::vector<Snapshot> snapshots, juce::String label, Guard guard,
            Validate validate, Changed changed = {}, CheckedClipFx fx = {})
            : clips_(clips), files_(files), snapshots_(std::move(snapshots)),
              label_(std::move(label)), guard_(std::move(guard)),
              validate_(std::move(validate)), changed_(std::move(changed)), fx_(fx) {}

        juce::String getDescription() const override { return label_; }
        juce::String getCategory() const override { return "Clip"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }

        bool tryExecute() override
        {
            if (deleted_ || snapshots_.empty() || !guard_ || !guard_() || !validate_) return false;
            std::set<DAW::ClipID> seen;
            for (const auto& s : snapshots_)
            {
                auto* clip = clips_.getClip(s.id);
                auto audio = files_.getCachedAudioSnapshot(s.id);
                if (!clip || !audio || !s.audio || !seen.insert(s.id).second
                    || !validate_(s.id) || !fx_.matches(s) || &audio->getBufferRef() != &s.audio->getBufferRef())
                    return false;
                auto now = clip->getState().createCopy();
                auto before = s.state.createCopy();
                now.removeProperty("selected", nullptr);
                before.removeProperty("selected", nullptr);
                if (!now.isEquivalentTo(before)) return false;
            }
            std::size_t count = 0;
            for (const auto& s : snapshots_)
            {
                if (!remove(s.id))
                {
                    while (count > 0) { --count; (void)restore(snapshots_[count]); }
                    return false;
                }
                ++count;
            }
            deleted_ = true;
            if (changed_) changed_(true);
            return true;
        }

        bool tryUndo() override
        {
            if (!deleted_ || !guard_ || !guard_()) return false;
            for (const auto& s : snapshots_)
                if (clips_.getClip(s.id) || !s.audio) return false;
            std::size_t count = 0;
            for (const auto& s : snapshots_)
            {
                if (!restore(s))
                {
                    while (count > 0) { --count; (void)remove(snapshots_[count].id); }
                    return false;
                }
                ++count;
            }
            deleted_ = false;
            if (changed_) changed_(false);
            return true;
        }
    private:
        bool remove(const DAW::ClipID& id)
        {
            if (!clips_.deleteClip(id)) return false;
            fx_.remove(id);
            if (files_.getCachedAudioSnapshot(id)) files_.unloadClip(id);
            return true;
        }
        bool restore(const Snapshot& s)
        {
            auto* clip = clips_.recreateClipFromStateWithId(s.state,s.id);
            if (!clip) return false;
            files_.shareSnapshotForClip(s.audio,s.id);
            if (!files_.getCachedAudioSnapshot(s.id))
            {
                (void)remove(s.id);
                return false;
            }
            if (!fx_.restore(s)) { (void)remove(s.id); return false; }
            clip->notifyStateRestored();
            return true;
        }
        DAW::ClipManager& clips_;
        DAW::AudioFileManager& files_;
        std::vector<Snapshot> snapshots_;
        juce::String label_;
        Guard guard_;
        Validate validate_;
        Changed changed_;
        CheckedClipFx fx_;
        bool deleted_ = false;
    };
}
