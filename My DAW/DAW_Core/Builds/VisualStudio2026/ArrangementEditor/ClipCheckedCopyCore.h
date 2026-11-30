#pragma once
#include "ClipCheckedDeleteCore.h"

namespace ArrangementEditor
{
    // A clipboard owns immutable engine state and pinned audio, not a visual
    // model or a pointer to a live region that might subsequently be deleted.
    class ClipCheckedCopy final : public DAW::Command
    {
    public:
        using Snapshot = ClipCheckedDelete::Snapshot;
        using Guard = ClipCheckedDelete::Guard;
        using Changed = ClipCheckedDelete::Changed;
        struct Destination { DAW::ClipID id; DAW::TrackID track; juce::String playlist; int64_t start = 0; };

        ClipCheckedCopy(DAW::ClipManager& clips, DAW::AudioFileManager& files,
            const std::vector<Snapshot>& source, const std::vector<Destination>& dest,
            juce::String label, Guard guard, Changed changed = {}, CheckedClipFx fx = {})
            : clips_(clips), files_(files), label_(std::move(label)),
              guard_(std::move(guard)), changed_(std::move(changed)), fx_(fx)
        {
            if (source.empty() || source.size() != dest.size()) return;
            std::set<DAW::ClipID> ids;
            for (size_t i=0;i<source.size();++i)
            {
                const auto& d = dest[i];
                if (!source[i].state.isValid() || !source[i].audio || d.id.isEmpty()
                    || d.track.isEmpty() || d.playlist.isEmpty() || d.start<0
                    || !ids.insert(d.id).second)
                { copies_.clear(); return; }
                auto state = source[i].state.createCopy();
                state.setProperty("id", d.id, nullptr);
                state.setProperty("trackID", d.track, nullptr);
                state.setProperty("playlistId", d.playlist, nullptr);
                state.setProperty("startPosition", (juce::int64)d.start, nullptr);
                state.setProperty("selected", true, nullptr);
                auto chain = source[i].fx
                    ? std::make_shared<DAW::ClipRegionPluginCore::ClipStateSnapshot>(*source[i].fx)
                    : nullptr;
                if (chain)
                    for (auto& entry : *chain)
                        entry.instanceId = d.id + "_clipfx_clone_" + entry.instanceId;
                copies_.push_back({d.id,std::move(state),source[i].audio,std::move(chain)});
            }
        }

        juce::String getDescription() const override { return label_; }
        juce::String getCategory() const override { return "Clip"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }
        bool tryExecute() override
        {
            if (applied_ || copies_.empty() || !guard_ || !guard_()) return false;
            for (const auto& c:copies_) if (clips_.getClip(c.id)) return false;
            size_t count=0;
            for (const auto& c:copies_)
            {
                if (!restore(c))
                {
                    while (count>0) { --count; (void)remove(copies_[count].id); }
                    return false;
                }
                ++count;
            }
            applied_=true;
            if(changed_) changed_(true);
            return true;
        }
        bool tryUndo() override
        {
            if (!applied_ || !guard_ || !guard_()) return false;
            for (const auto& c:copies_)
            {
                auto* clip=clips_.getClip(c.id);
                auto cache=files_.getCachedAudioSnapshot(c.id);
                if(!clip || !cache || !fx_.matches(c) || &cache->getBufferRef()!=&c.audio->getBufferRef()) return false;
                auto actual=clip->getState().createCopy();
                auto expected=c.state.createCopy();
                actual.removeProperty("selected",nullptr);
                expected.removeProperty("selected",nullptr);
                if(!actual.isEquivalentTo(expected)) return false;
            }
            size_t count=0;
            for (const auto& c:copies_)
            {
                if(!remove(c.id))
                {
                    while(count>0) { --count; (void)restore(copies_[count]); }
                    return false;
                }
                ++count;
            }
            applied_=false;
            if(changed_) changed_(false);
            return true;
        }
    private:
        bool remove(const DAW::ClipID& id)
        {
            if(!clips_.deleteClip(id)) return false;
            fx_.remove(id);
            if(files_.getCachedAudioSnapshot(id)) files_.unloadClip(id);
            return true;
        }
        bool restore(const Snapshot& s)
        {
            auto* clip=clips_.recreateClipFromStateWithId(s.state,s.id);
            if(!clip) return false;
            files_.shareSnapshotForClip(s.audio,s.id);
            if(!files_.getCachedAudioSnapshot(s.id)) { (void)remove(s.id); return false; }
            if (!fx_.restore(s)) { (void)remove(s.id); return false; }
            clip->notifyStateRestored();
            return true;
        }
        DAW::ClipManager& clips_;
        DAW::AudioFileManager& files_;
        std::vector<Snapshot> copies_;
        juce::String label_;
        Guard guard_;
        Changed changed_;
        CheckedClipFx fx_;
        bool applied_=false;
    };
}
