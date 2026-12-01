#pragma once
#include "ClipGlueTransactionCore.h"
#include "../../../Source/CommandCore/Command.h"
#include "../../../Source/AutomationCore/AutomationManagerCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneProjectStateCore.h"
#include <functional>
#include <map>

namespace ArrangementEditor
{
    // Shared attachment checks for checked copy/delete.
    struct CheckedClipFx
    {
        using Snapshot = GlueRender::ClipGlueTransaction::Original;
        DAW::ClipRegionPluginCore* plugins = nullptr;
        juce::AudioPluginFormatManager* formats = nullptr;
        DAW::AutomationManagerCore* automation = nullptr;
        apex::vocaltune::ApexTuneIntegrationCore* tuning = nullptr;

        static std::vector<juce::String> pluginIds(const Snapshot& s)
        {
            std::vector<juce::String> result;
            if (s.fx) for(const auto& e:*s.fx) result.push_back(e.instanceId);
            return result;
        }
        bool matches(const Snapshot& s) const
        {
            try
            {
                if (!plugins && s.fx && !s.fx->empty()) return false;
                if (plugins)
                {
                    const auto current=plugins->captureClipState(s.id);
                    if (current.size()!=(s.fx?s.fx->size():0)) return false;
                    for(size_t i=0;i<current.size();++i)
                    {
                        const auto& a=current[i];
                        const auto& b=(*s.fx)[i];
                        if(a.instanceId!=b.instanceId || a.bypassed!=b.bypassed
                            || a.unresolved!=b.unresolved || a.state!=b.state
                            || a.description.createIdentifierString()!=b.description.createIdentifierString())
                            return false;
                    }
                }
                if (s.tuning)
                {
                    if (!tuning) return false;
                    apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot current;
                    if (!tuning->captureEditSnapshot(s.id,current)) return false;
                    auto expected=s.tuning->state;
                    expected.clipId=s.id;
                    using Serializer=apex::vocaltune::ApexTuneProjectStateCore;
                    if (!Serializer::toValueTree(current.state).isEquivalentTo(Serializer::toValueTree(expected))
                        || current.render.audio!=s.tuning->render.audio
                        || current.render.sampleRate!=s.tuning->render.sampleRate
                        || current.cachedRenderVersion!=s.tuning->cachedRenderVersion) return false;
                }
                else if (tuning && tuning->hasEditingState(s.id)) return false;
                if (!automation) return !s.automation.isValid() || s.automation.getNumChildren()==0;
                const auto current=automation->captureClipAutomationState(s.id,pluginIds(s));
                return s.automation.isValid() ? current.isEquivalentTo(s.automation)
                    : current.getNumChildren()==0;
            }
            catch (...) { return false; }
        }
        // A missing engine clip is not sufficient to prove its ID is vacant.
        // Never overwrite orphaned attachments left by a delayed worker.
        bool vacant(const Snapshot& s) const
        {
            if (tuning && tuning->hasEditingState(s.id)) return false;
            if (plugins && plugins->hasPluginsForClip(s.id)) return false;
            return !automation || automation->captureClipAutomationState(s.id,pluginIds(s)).getNumChildren()==0;
        }
        bool restore(const Snapshot& s,
            const DAW::ClipRegionPluginCore::RetainedEditChain* retained=nullptr) const
        {
            if (s.fx && !s.fx->empty())
            {
                if (!plugins) return false;
                if (retained && plugins->canRestoreRetainedEditChain(*retained))
                {
                    if (!plugins->restoreRetainedEditChain(*retained)) return false;
                }
                else if (!formats || !plugins->restoreClipState(s.id,*s.fx,*formats)) return false;
            }
            if (s.automation.isValid() && s.automation.getNumChildren()>0
                && (!automation || !automation->restoreClipAutomationState(s.automation,{s.id},pluginIds(s))))
                return false;
            if (s.tuning && (!tuning || !tuning->restoreEditSnapshot(s.id,*s.tuning))) return false;
            return true;
        }
        void remove(const Snapshot& s) const
        {
            if (automation) automation->removeClipAutomationForIds({s.id},true,pluginIds(s));
            if (plugins) plugins->removeAllEntriesForClip(s.id);
            if (tuning) tuning->onClipDeleted(s.id);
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
            Validate validate, Changed changed = {}, CheckedClipFx fx = {},
            bool retainRuntimeFx = false)
            : clips_(clips), files_(files), snapshots_(std::move(snapshots)),
              label_(std::move(label)), guard_(std::move(guard)),
              validate_(std::move(validate)), changed_(std::move(changed)), fx_(fx),
              retainRuntimeFx_(retainRuntimeFx) {}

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
                    || !validate_(s.id) || !fx_.matches(s) || &audio->getBufferRef() != &s.audio->getBufferRef()
                    || audio->sampleRate != s.audio->sampleRate)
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
                if (!remove(s))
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
                if (clips_.getClip(s.id) || !s.audio || files_.getCachedAudioSnapshot(s.id)
                    || !fx_.vacant(s)) return false;
            std::size_t count = 0;
            for (const auto& s : snapshots_)
            {
                if (!restore(s))
                {
                    while (count > 0) { --count; (void)remove(snapshots_[count]); }
                    return false;
                }
                ++count;
            }
            deleted_ = false;
            if (changed_) changed_(false);
            return true;
        }
    private:
        bool remove(const Snapshot& s)
        {
            const auto& id=s.id;
            if (retainRuntimeFx_ && fx_.plugins && s.fx && !s.fx->empty())
            {
                auto chain=fx_.plugins->retainEditChain(id);
                if (chain.entries.size()!=s.fx->size()) return false;
                retainedFx_[id]=std::move(chain);
            }
            if (!clips_.deleteClip(id)) { retainedFx_.erase(id); return false; }
            fx_.remove(s);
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
                (void)clips_.deleteClip(s.id);
                fx_.remove(s);
                return false;
            }
            const auto retained=retainedFx_.find(s.id);
            if (!fx_.restore(s,retained==retainedFx_.end()?nullptr:&retained->second))
            {
                // Keep the detached original chain available for retry;
                // cleanup must not replace it with a failed partial restore.
                (void)clips_.deleteClip(s.id);
                fx_.remove(s);
                if (files_.getCachedAudioSnapshot(s.id)) files_.unloadClip(s.id);
                return false;
            }
            retainedFx_.erase(s.id);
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
        bool retainRuntimeFx_ = false;
        std::map<DAW::ClipID,DAW::ClipRegionPluginCore::RetainedEditChain> retainedFx_;
        bool deleted_ = false;
    };
}
