#pragma once
#include "ClipCheckedDeleteCore.h"
#include "ClipAutomationCopyCore.h"
#include "../../../Source/TrackCore/Track.h"
#include "../../../Source/SoundEngineCore/ApexIdentityFallbackReadPlanCore.h"
#include <cmath>
#include <limits>

namespace ArrangementEditor
{
    // Use the same float stretch and rounding as AudioClip's processed
    // timeline contract, with a range check BEFORE llround. Saved snapshots
    // and live clips must describe the same footprint during Undo/Redo.
    inline int64_t playlistProcessedLength(int64_t dryLength,double stretch) noexcept
    {
        if (dryLength<=0 || !std::isfinite(stretch) || stretch<=0.0)
            return 0;
        const double processed=static_cast<double>(dryLength)*std::max(0.01,stretch);
        if (!std::isfinite(processed)
            || processed>=static_cast<double>(std::numeric_limits<int64_t>::max()))
            return 0;
        return std::max<int64_t>(1,std::llround(processed));
    }

    inline int64_t playlistSnapshotLength(const juce::ValueTree& state) noexcept
    {
        const auto dry=static_cast<int64_t>(static_cast<juce::int64>(state.getProperty("length",0)));
        if (dry<=0 || !state.isValid()) return 0;
        return state.hasType("AudioClip")
            ? playlistProcessedLength(dry,static_cast<float>(state.getProperty("timeStretch",1.0f)))
            : dry;
    }

    // Treat stretched playback as its actual timeline footprint, not the dry
    // clip length. Malformed intervals fail closed instead of wrapping.
    inline bool playlistClipSpan(const DAW::Clip& clip,int64_t& start,int64_t& end)
    {
        start=clip.getStartPosition();
        const auto* audio=dynamic_cast<const DAW::AudioClip*>(&clip);
        const int64_t length=audio?playlistProcessedLength(audio->getLength(),audio->getTimeStretch()):clip.getLength();
        if (start<0 || length<=0 || start>std::numeric_limits<int64_t>::max()-length)
            return false;
        end=start+length;
        return true;
    }

    // Move changes membership only, preserving the engine ID, audio cache,
    // clip FX, automation and Vocal Tune state. It never deletes/recreates PCM.
    class ClipCheckedPlaylistMove final : public DAW::Command
    {
    public:
        using Guard = std::function<bool()>;
        using PlaylistExists = std::function<bool(const DAW::TrackID&,const juce::String&)>;
        using Changed = std::function<void(bool)>;
        ClipCheckedPlaylistMove(DAW::ClipManager& clips, DAW::ClipID id,
            DAW::TrackID track, juce::String from, juce::String to,
            Guard guard, PlaylistExists exists, Changed changed = {})
            : clips_(clips), id_(std::move(id)), track_(std::move(track)),
              from_(std::move(from)), to_(std::move(to)), guard_(std::move(guard)),
              exists_(std::move(exists)), changed_(std::move(changed)) {}
        juce::String getDescription() const override { return "Move to Playlist"; }
        juce::String getCategory() const override { return "Clip"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }
        bool tryExecute() override { return !applied_ && transfer(from_,to_,true); }
        bool tryUndo() override { return applied_ && transfer(to_,from_,false); }
    private:
        bool transfer(const juce::String& from,const juce::String& to,bool apply)
        {
            if (!guard_ || !guard_() || !exists_ || from==to || from.isEmpty() || to.isEmpty()
                || !exists_(track_,from) || !exists_(track_,to)) return false;
            auto* clip=dynamic_cast<DAW::AudioClip*>(clips_.getClip(id_));
            if (!clip || clip->getTrackID()!=track_ || clip->getPlaylistId()!=from) return false;
            int64_t start=0,end=0;
            if (!playlistClipSpan(*clip,start,end)) return false;
            for (auto* other:clips_.getClipsOnTrack(track_))
            {
                if (!other || other->getID()==id_ || other->getPlaylistId()!=to) continue;
                int64_t first=0,last=0;
                if (!playlistClipSpan(*other,first,last)
                    || (first<end && last>start)) return false;
            }
            clip->setPlaylistId(to);
            applied_=apply;
            if (changed_) changed_(apply);
            return true;
        }
        DAW::ClipManager& clips_;
        DAW::ClipID id_;
        DAW::TrackID track_;
        juce::String from_,to_;
        Guard guard_;
        PlaylistExists exists_;
        Changed changed_;
        bool applied_=false;
    };

    // Position-only move: preserve the live clip identity and its pinned PCM.
    // The host gates attachments requiring timeline remapping.
    class ClipCheckedPlaylistTimelineMove final : public DAW::Command
    {
    public:
        using Snapshot=ClipCheckedDelete::Snapshot;
        using Guard=ClipCheckedDelete::Guard;
        using Changed=ClipCheckedDelete::Changed;
        ClipCheckedPlaylistTimelineMove(DAW::ClipManager& clips,DAW::AudioFileManager& files,
            Snapshot original,int64_t destination,Guard guard,Changed changed,CheckedClipFx fx,
            juce::String destinationLane={})
            : clips_(clips),files_(files),original_(std::move(original)),destination_(destination),
              guard_(std::move(guard)),changed_(std::move(changed)),fx_(fx)
        {
            start_=static_cast<juce::int64>(original_.state.getProperty("startPosition",-1));
            length_=playlistSnapshotLength(original_.state);
            sourceLane_=original_.state.getProperty("playlistId").toString();
            destinationLane_=destinationLane.isEmpty()?sourceLane_:std::move(destinationLane);
        }
        juce::String getDescription() const override {return "Move Alternate Clip";}
        juce::String getCategory() const override {return "Clip";}
        void execute() override {(void)tryExecute();}
        void undo() override {(void)tryUndo();}
        bool tryExecute() override {return !applied_ && transfer(start_,destination_,sourceLane_,destinationLane_,true);}
        bool tryUndo() override {return applied_ && transfer(destination_,start_,destinationLane_,sourceLane_,false);}
    private:
        bool transfer(int64_t from,int64_t to,const juce::String& fromLane,const juce::String& toLane,bool applied)
        {
            if (!guard_ || !guard_() || (from==to && fromLane==toLane)
                || fromLane.isEmpty() || toLane.isEmpty() || from<0 || to<0 || length_<=0
                || from>std::numeric_limits<int64_t>::max()-length_
                || to>std::numeric_limits<int64_t>::max()-length_) return false;
            auto* clip=dynamic_cast<DAW::AudioClip*>(clips_.getClip(original_.id));
            auto cache=files_.getCachedAudioSnapshot(original_.id);
            if (!clip || !cache || !original_.audio || !fx_.matches(original_)
                || &cache->getBufferRef()!=&original_.audio->getBufferRef()
                || cache->sampleRate!=original_.audio->sampleRate
                || clip->getAutoCrossfadeState().hasAnyRange()) return false;
            auto expected=original_.state.createCopy();
            expected.setProperty("startPosition",static_cast<juce::int64>(from),nullptr);
            expected.setProperty("playlistId",fromLane,nullptr);
            auto actual=clip->getState().createCopy();
            expected.removeProperty("selected",nullptr);actual.removeProperty("selected",nullptr);
            if (!actual.isEquivalentTo(expected)) return false;
            for (auto* other:clips_.getClipsOnTrack(clip->getTrackID()))
            {
                if (!other || other->getID()==clip->getID()) continue;
                const auto lane=other->getPlaylistId();
                if(lane!=fromLane && lane!=toLane)continue;
                int64_t a=0,b=0;
                if (!playlistClipSpan(*other,a,b)
                    || (lane==toLane && a<to+length_ && b>to)
                    || (lane==fromLane && a<from+length_ && b>from)) return false;
            }
            // Both source and destination are hidden alternate lanes; the
            // stopped transport guard excludes live rendering during mutation.
            clip->setStartPosition(to);
            if(fromLane!=toLane)clip->setPlaylistId(toLane);
            applied_=applied;
            if(changed_)changed_(applied);
            return true;
        }
        DAW::ClipManager& clips_;DAW::AudioFileManager& files_;
        Snapshot original_;
        int64_t start_=0,length_=0,destination_=0;
        juce::String sourceLane_,destinationLane_;
        Guard guard_;Changed changed_;CheckedClipFx fx_;
        bool applied_=false;
    };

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
                juce::ValueTree automation;
                if (source[i].automation.isValid())
                {
                    std::vector<std::pair<juce::String,juce::String>> map;
                    if(chain)
                        for(size_t j=0;j<chain->size();++j)
                            map.emplace_back((*source[i].fx)[j].instanceId,(*chain)[j].instanceId);
                    const auto oldStart=(int64_t)(juce::int64)source[i].state.getProperty("startPosition");
                    if(oldStart<0) { copies_.clear(); return; }
                    automation=remapClipAutomation(source[i].automation,source[i].id,d.id,
                        source[i].state.getProperty("trackID").toString(),d.track,d.start-oldStart,map);
                    if(!automation.isValid()) { copies_.clear(); return; }
                }
                copies_.push_back({d.id,std::move(state),source[i].audio,std::move(chain),std::move(automation),source[i].tuning});
            }
        }

        juce::String getDescription() const override { return label_; }
        juce::String getCategory() const override { return "Clip"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }
        bool tryExecute() override
        {
            if (applied_ || copies_.empty() || !guard_ || !guard_()) return false;
            for (const auto& c:copies_)
                if (clips_.getClip(c.id) || files_.getCachedAudioSnapshot(c.id)
                    || !fx_.vacant(c)) return false;
            size_t count=0;
            for (const auto& c:copies_)
            {
                if (!restore(c))
                {
                    while (count>0) { --count; (void)remove(copies_[count]); }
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
                if(!clip || !cache || !fx_.matches(c) || &cache->getBufferRef()!=&c.audio->getBufferRef()
                    || cache->sampleRate != c.audio->sampleRate) return false;
                auto actual=clip->getState().createCopy();
                auto expected=c.state.createCopy();
                actual.removeProperty("selected",nullptr);
                expected.removeProperty("selected",nullptr);
                if(!actual.isEquivalentTo(expected)) return false;
            }
            size_t count=0;
            for (const auto& c:copies_)
            {
                if(!remove(c))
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
        bool remove(const Snapshot& s)
        {
            const auto& id=s.id;
            if(!clips_.deleteClip(id)) return false;
            fx_.remove(s);
            if(files_.getCachedAudioSnapshot(id)) files_.unloadClip(id);
            return true;
        }
        bool restore(const Snapshot& s)
        {
            auto* clip=clips_.recreateClipFromStateWithId(s.state,s.id);
            if(!clip) return false;
            files_.shareSnapshotForClip(s.audio,s.id);
            if(!files_.getCachedAudioSnapshot(s.id)) { (void)remove(s); return false; }
            if (!fx_.restore(s)) { (void)remove(s); return false; }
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

    // Main/Target are navigation roles, not playlist membership. Changing
    // those roles must not strand a valid structural edit in Undo history.
    // Every other root property and all ordered lane metadata remain guarded.
    inline bool playlistMetadataMatches(const juce::ValueTree& actual,const juce::ValueTree& expected)
    {
        if (!actual.isValid() || !expected.isValid() || actual.getType()!=expected.getType()
            || actual.getNumChildren()!=expected.getNumChildren()) return false;
        for (const auto& root : {actual,expected})
            for (int i=0;i<root.getNumProperties();++i)
            {
                const auto key=root.getPropertyName(i);
                if (key!=juce::Identifier("main") && key!=juce::Identifier("target") && actual.getProperty(key)!=expected.getProperty(key))
                    return false;
            }
        for (int i=0;i<actual.getNumChildren();++i)
            if (!actual.getChild(i).isEquivalentTo(expected.getChild(i))) return false;
        return true;
    }

    inline void restorePlaylistStateWithNavigation(DAW::Track& track,const juce::ValueTree& expected,
        const juce::ValueTree& desired,const juce::String& expectedAudition,const juce::String& desiredAudition)
    {
        auto next=desired.createCopy();
        const auto current=track.getPlaylistState();
        auto exists=[&](const juce::String& id)
        {
            for (int i=0;i<next.getNumChildren();++i)
                if(next.getChild(i).getProperty("id").toString()==id) return true;
            return false;
        };
        for (const char* key : {"main","target"})
        {
            const auto id=current.getProperty(key).toString();
            // Retain a later explicit role selection if its lane survives.
            // Otherwise restore this command's corresponding prior role.
            if(id!=expected.getProperty(key).toString() && exists(id))
                next.setProperty(key,id,nullptr);
        }
        auto audition=track.getAuditionPlaylistId();
        if(audition==expectedAudition || (audition.isNotEmpty() && !exists(audition)))
            audition=desiredAudition;
        if(audition.isNotEmpty() && !exists(audition)) audition.clear();
        // Publish once, after both membership and audible-lane state exist.
        track.restorePlaylistState(next,false);
        track.soloPlaylistLane(audition);
    }

    // New/Duplicate Playlist is one history step. Do not publish a new Main
    // until all copied audio and edit attachments have been restored.
    class ClipCheckedCreatePlaylist final : public DAW::Command
    {
    public:
        using Guard=ClipCheckedDelete::Guard;
        using Changed=ClipCheckedDelete::Changed;
        ClipCheckedCreatePlaylist(DAW::TrackManager& tracks,DAW::ClipManager& clips,
            DAW::TrackID trackId,juce::ValueTree before,juce::ValueTree after,
            juce::String audition,juce::String newId,std::set<DAW::ClipID> expectedClips,
            std::unique_ptr<DAW::Command> copy,Guard guard,Changed changed,juce::String label)
            : tracks_(tracks),clips_(clips),trackId_(std::move(trackId)),before_(std::move(before)),
              after_(std::move(after)),audition_(std::move(audition)),newId_(std::move(newId)),
              expectedClips_(std::move(expectedClips)),copy_(std::move(copy)),guard_(std::move(guard)),
              changed_(std::move(changed)),label_(std::move(label)) {}
        juce::String getDescription() const override {return label_;}
        juce::String getCategory() const override {return "Comping";}
        void execute() override {(void)tryExecute();}
        void undo() override {(void)tryUndo();}
        bool tryExecute() override
        {
            if(applied_ || !guard_ || !guard_()) return false;
            auto* track=tracks_.getTrack(trackId_);
            if(!track || !playlistMetadataMatches(track->getPlaylistState(),before_)
                || !laneMatches({})) return false;
            if(copy_ && !copy_->tryExecute()) return false;
            restorePlaylistStateWithNavigation(*track,before_,after_,audition_,{});
            applied_=true;
            if(changed_) changed_(true);
            return true;
        }
        bool tryUndo() override
        {
            if(!applied_ || !guard_ || !guard_()) return false;
            auto* track=tracks_.getTrack(trackId_);
            if(!track || !playlistMetadataMatches(track->getPlaylistState(),after_)
                || !laneMatches(expectedClips_)) return false;
            if(copy_ && !copy_->tryUndo()) return false;
            restorePlaylistStateWithNavigation(*track,after_,before_,{},audition_);
            applied_=false;
            if(changed_) changed_(false);
            return true;
        }
    private:
        bool laneMatches(const std::set<DAW::ClipID>& expected) const
        {
            std::set<DAW::ClipID> actual;
            for(auto* clip:clips_.getClipsOnTrack(trackId_))
                if(clip && clip->getPlaylistId()==newId_) actual.insert(clip->getID());
            return actual==expected;
        }
        DAW::TrackManager& tracks_;
        DAW::ClipManager& clips_;
        DAW::TrackID trackId_;
        juce::ValueTree before_,after_;
        juce::String audition_,newId_;
        std::set<DAW::ClipID> expectedClips_;
        std::unique_ptr<DAW::Command> copy_;
        Guard guard_;
        Changed changed_;
        juce::String label_;
        bool applied_=false;
    };

    // Rename changes only the named lane, not Main, Target, or audition.
    class ClipCheckedRenamePlaylist final : public DAW::Command
    {
    public:
        using Guard=ClipCheckedDelete::Guard;
        using Changed=ClipCheckedDelete::Changed;
        ClipCheckedRenamePlaylist(DAW::TrackManager& tracks,DAW::TrackID track,
            juce::String lane,juce::String before,juce::String after,Guard guard,Changed changed={})
            : tracks_(tracks),track_(std::move(track)),lane_(std::move(lane)),
              before_(std::move(before)),after_(std::move(after)),guard_(std::move(guard)),
              changed_(std::move(changed)) {}
        juce::String getDescription() const override {return "Rename Playlist";}
        juce::String getCategory() const override {return "Comping";}
        void execute() override {(void)tryExecute();}
        void undo() override {(void)tryUndo();}
        bool tryExecute() override {return !applied_ && change(false);}
        bool tryUndo() override {return applied_ && change(true);}
    private:
        bool change(bool undo)
        {
            if(!guard_ || !guard_()) return false;
            auto* track=tracks_.getTrack(track_);
            if(!track) return false;
            const auto& from=undo?after_:before_;
            const auto& to=undo?before_:after_;
            bool found=false;
            for(const auto& lane:track->getPlaylists())
                if(lane.id==lane_) found=lane.name==from;
                else if(lane.name.equalsIgnoreCase(to)) return false;
            if(!found || to.trim().isEmpty() || from==to || !track->renamePlaylist(lane_,to))
                return false;
            applied_=!undo;
            if(changed_) changed_(applied_);
            return true;
        }
        DAW::TrackManager& tracks_;
        DAW::TrackID track_;
        juce::String lane_,before_,after_;
        Guard guard_;
        Changed changed_;
        bool applied_=false;
    };

    // Removal is a reversible project edit, never a file deletion.
    // Check the full lane membership before every mutation; a later recording
    // on this lane must not be lost by replaying an old history entry.
    class ClipCheckedRemovePlaylist final : public DAW::Command
    {
    public:
        using Guard=ClipCheckedDelete::Guard;
        using Changed=ClipCheckedDelete::Changed;
        ClipCheckedRemovePlaylist(DAW::TrackManager& tracks,DAW::ClipManager& clips,
            DAW::TrackID track,juce::ValueTree before,juce::ValueTree after,
            juce::StringArray lanes,std::set<DAW::ClipID> expected,
            std::unique_ptr<ClipCheckedDelete> removal,Guard guard,Changed changed={})
            : tracks_(tracks),clips_(clips),track_(std::move(track)),before_(std::move(before)),
              after_(std::move(after)),lanes_(std::move(lanes)),expected_(std::move(expected)),
              removal_(std::move(removal)),guard_(std::move(guard)),changed_(std::move(changed)) {}
        juce::String getDescription() const override {return lanes_.size()==1?"Delete Playlist":"Delete Playlists";}
        juce::String getCategory() const override {return "Comping";}
        void execute() override {(void)tryExecute();}
        void undo() override {(void)tryUndo();}
        bool tryExecute() override
        {
            if(applied_ || !guard_ || !guard_()) return false;
            auto* track=tracks_.getTrack(track_);
            if(!track || !playlistMetadataMatches(track->getPlaylistState(),before_)
                || lanes_.contains(track->getAuditionPlaylistId()) || !laneMatches(expected_)) return false;
            for(const auto& lane:lanes_)
                if(lane=="main" || lane==track->getMainPlaylistId() || lane==track->getTargetPlaylistId()) return false;
            if(removal_ && !removal_->tryExecute()) return false;
            restorePlaylistStateWithNavigation(*track,before_,after_,{},{});
            applied_=true;
            if(changed_) changed_(true);
            return true;
        }
        bool tryUndo() override
        {
            if(!applied_ || !guard_ || !guard_()) return false;
            auto* track=tracks_.getTrack(track_);
            if(!track || !playlistMetadataMatches(track->getPlaylistState(),after_)
                || !laneMatches({})) return false;
            if(removal_ && !removal_->tryUndo()) return false;
            restorePlaylistStateWithNavigation(*track,after_,before_,{},{});
            applied_=false;
            if(changed_) changed_(false);
            return true;
        }
    private:
        bool laneMatches(const std::set<DAW::ClipID>& expected) const
        {
            std::set<DAW::ClipID> actual;
            for(auto* clip:clips_.getClipsOnTrack(track_))
                if(clip && lanes_.contains(clip->getPlaylistId())) actual.insert(clip->getID());
            return actual==expected;
        }
        DAW::TrackManager& tracks_;
        DAW::ClipManager& clips_;
        DAW::TrackID track_;
        juce::ValueTree before_,after_;
        juce::StringArray lanes_;
        std::set<DAW::ClipID> expected_;
        std::unique_ptr<ClipCheckedDelete> removal_;
        Guard guard_;
        Changed changed_;
        bool applied_=false;
    };

    // Retain the absolute gain/pan envelope, including points outside the
    // retained interval. Clipping a curved segment at an arbitrary sample
    // would reparameterize it and change its values inside the audible tail.
    // The clone's parameter ID is remapped by ClipCheckedCopy, with delta=0.
    // Region objects are editable UI metadata; only wholly retained regions
    // can be copied without changing their original curve geometry.
    inline bool retainPlaylistAutomation(const juce::ValueTree& original,
        const DAW::ClipID& id, int64_t lo, int64_t hi, juce::ValueTree& retained,
        const DAW::ClipRegionPluginCore::ClipStateSnapshot* inactiveFx=nullptr)
    {
        retained={};
        if (!original.isValid()) return true;
        if (!original.hasType("ClipAutomationSnapshot")
            || original.getProperty("clipId").toString()!=id || lo<0 || hi<=lo)
            return false;
        retained=original.createCopy();
        for (int i=retained.getNumChildren()-1;i>=0;--i)
        {
            const auto child=retained.getChild(i);
            const auto parameter=child.getProperty("parameterId").toString();
            bool permitted=parameter==DAW::AutomationLaneCore::makeClipGainParameterId(id)
                || parameter==DAW::AutomationLaneCore::makeClipPanParameterId(id);
            if (inactiveFx)
                for (const auto& entry:*inactiveFx)
                    if ((entry.bypassed || entry.unresolved) && entry.instanceId.isNotEmpty()
                        && parameter.contains("."+entry.instanceId+"."))
                        permitted=true;
            if (!permitted) return false;
            if (child.hasType("AutomationLane")) continue;
            if (!child.hasType("AutomationClipRegion")) return false;
            const auto start=(int64_t)(juce::int64)child.getProperty("startSample");
            const auto length=(int64_t)(juce::int64)child.getProperty("lengthSamples");
            if (start<0 || length<=0 || start>std::numeric_limits<int64_t>::max()-length)
                return false;
            const auto end=start+length;
            if (end<=lo || start>=hi) retained.removeChild(i,nullptr);
            else if (start<lo || end>hi) return false;
        }
        return true;
    }

    // Mixed-rate identity slices must keep the exact source indices used by
    // the engine. A rounded boundary alone does not prove phase equivalence.
    // Limit the synchronous proof for fractional strides; integral reads
    // retain their constant-time proof, including long recordings.
    // Exact translation proof for the engine's rounded source index.
    // Dyadic ratios are exactly representable when the largest integer
    // numerator product fits the double mantissa. Odd rational denominators
    // cannot land on half-integer ties; require a conservative error margin
    // for both division and multiplication before using that fact.
    inline bool playlistPhaseTranslationProven(double ratio,int64_t length,int64_t lo) noexcept
    {
        if (lo==0) return true;
        constexpr int64_t exactDoubleInteger=9007199254740992LL;
        for (int64_t q=1;q<=65536;q*=2)
        {
            const double scaled=ratio*static_cast<double>(q);
            if (std::floor(scaled)!=scaled || scaled<1.0) continue;
            const auto p=static_cast<int64_t>(scaled);
            if (p>exactDoubleInteger/length) break;
            return (lo*p)%q==0;
        }
        for (int64_t q=3;q<=511;q+=2)
        {
            const auto p=std::llround(ratio*q);
            if (p<=0 || ratio!=static_cast<double>(p)/q) continue;
            const double error=4.0*std::numeric_limits<double>::epsilon()*ratio*length;
            if (error>=0.5/static_cast<double>(q)) return false;
            return (lo*p)%q==0;
        }
        return false;
    }

    inline bool playlistIdentitySliceBounds(double ratio,int64_t length,
        int64_t sourceStart,int64_t sourceEnd,int64_t sourceTotal,bool reverse,
        int64_t lo,int64_t hi,int64_t& first,int64_t& last) noexcept
    {
        if (!std::isfinite(ratio) || ratio<=0.0 || ratio>16.0
            || length<=0 || length>std::numeric_limits<int>::max()
            || sourceStart<0 || sourceEnd<=sourceStart || sourceEnd>sourceTotal
            || lo<0 || hi<=lo || hi>length) return false;
        const double span=static_cast<double>(length)*ratio;
        if (!std::isfinite(span) || span>=static_cast<double>(std::numeric_limits<int>::max())
            || std::llround(span)!=sourceEnd-sourceStart) return false;
        const auto left=std::llround(static_cast<double>(lo)*ratio);
        const auto right=std::llround(static_cast<double>(hi)*ratio);
        first=reverse?sourceEnd-right:sourceStart+left;
        last=reverse?sourceEnd-left:sourceStart+right;
        if(first<sourceStart || last>sourceEnd || last<=first) return false;
        using Reader=DAW::SoundEngine::ApexIdentityFallbackReadPlanCore;
        const auto sameRead=[&](int64_t i)
        {
            const auto original=Reader::makeReadPlan(lo,static_cast<int>(i),ratio,reverse,
                sourceStart,sourceEnd,sourceTotal);
            const auto retained=Reader::makeReadPlan(0,static_cast<int>(i),ratio,reverse,
                first,last,sourceTotal);
            return original.valid && retained.valid && original.sourceIndex==retained.sourceIndex;
        };
        // Translation plus monotonic source indices makes the endpoint
        // checks sufficient for all interior reads, in either direction.
        if (playlistPhaseTranslationProven(ratio,length,lo))
            return sameRead(0) && sameRead(hi-lo-1);
        constexpr int64_t maxFractionalProofSamples=262144;
        if (hi-lo>maxFractionalProofSamples) return false;
        for (int64_t i=0;i<hi-lo;++i)
            if (!sameRead(i)) return false;
        return true;
    }

    // Whole stretched clips can retain their editable transform and source
    // window without introducing a new processing boundary. Keep additional
    // stateful processors and automation gated until their independent
    // playback-equivalence tests exist.
    inline bool playlistWholeProcessedSnapshotSafe(const ClipCheckedCopy::Snapshot& snapshot)
    {
        if (!snapshot.audio || !snapshot.state.hasType("AudioClip")) return false;
        const auto dry=static_cast<int64_t>(static_cast<juce::int64>(snapshot.state.getProperty("length",0)));
        const auto processed=playlistSnapshotLength(snapshot.state);
        if (dry<=0 || processed<=0) return false;
        if (processed==dry) return true;
        DAW::AudioClip clip(snapshot.id,"Playlist processed source");
        clip.restoreState(snapshot.state);
        return std::isfinite(snapshot.audio->sampleRate) && snapshot.audio->sampleRate>0.0
            && snapshot.audio->getBufferRef().getNumSamples()>0
            && !clip.isPeakNormalizeActive() && !snapshot.tuning
            && (!snapshot.fx || snapshot.fx->empty())
            && snapshot.automation.getNumChildren()==0;
    }

    // Build retained destination pieces in project samples. No mutation occurs
    // until every slice has been proven safe. Complex DSP/automation needs a
    // separate verified slicing contract (never silently discard attachments).
    inline bool planPlaylistReplacementTails(
        const ClipCheckedCopy::Snapshot& original, int64_t begin, int64_t end,
        double projectRate, std::vector<ClipCheckedCopy::Snapshot>& sources,
        std::vector<ClipCheckedCopy::Destination>& destinations,
        bool keepIntersection=false)
    {
        if (!original.audio || !original.state.hasType("AudioClip") || begin<0 || end<=begin)
            return false;
        DAW::AudioClip clip(original.id,"Playlist destination");
        clip.restoreState(original.state);
        const int64_t a=clip.getStartPosition(), length=playlistSnapshotLength(original.state);
        if (!playlistWholeProcessedSnapshotSafe(original)
            || a<0 || length<=0 || a>std::numeric_limits<int64_t>::max()-length) return false;
        const int64_t b=a+length;
        if (b<=begin || a>=end) return false;
        if (begin<=a && end>=b)
        {
            if (keepIntersection)
            {
                sources.push_back(original);
                destinations.push_back({juce::Uuid().toString(),clip.getTrackID(),clip.getPlaylistId(),a});
            }
            return true;
        }
        // Only complete processed clips are transferable. A cut would
        // restart stretch/pitch state at a new source boundary.
        if (length!=clip.getLength()) return false;
        // Same-rate identity reads are exact even at one-sample boundaries.
        // Non-identity reads can reset phase/state at the cut; fail closed.
        // Inactive chains contribute no samples. Preserve the editable preset
        // and parameter lanes; an active processor may need pre-roll/history
        // and is not safe to restart independently at a retained edge.
        if (original.fx)
            for (const auto& entry:*original.fx)
                if ((!entry.bypassed && !entry.unresolved) || entry.instanceId.isEmpty())
                    return false;
        if (!std::isfinite(projectRate) || projectRate<=0.0
            || !std::isfinite(original.audio->sampleRate)
            || clip.isPeakNormalizeActive() || clip.getTimeStretch()!=1.0f
            || clip.getPitch()!=0.0f || clip.getFineTuneCents()!=0.0f
            || clip.getFormantSemitones()!=0.0f || clip.getPreserveFormants()
            || clip.getTimePitchMode()==DAW::TimePitchModeIds::Resample)
            return false;
        const double ratio=original.audio->sampleRate/projectRate;
        if (!std::isfinite(ratio) || ratio<=0.0 || ratio>16.0)
            return false;
        const int64_t offset=clip.getSourceOffset(), sourceStart=clip.getSourceStartSample();
        const int64_t sourceEnd=clip.getSourceEndSample();
        const int64_t total=original.audio->getBufferRef().getNumSamples();
        if (offset<0 || offset!=sourceStart || sourceEnd<=sourceStart
            || sourceEnd>total) return false;
        if (original.tuning)
        {
            // Vocal Tune uses full-source coordinates; cloning a committed
            // render keeps the notes editable and shares immutable PCM.
            const auto& t=*original.tuning;
            if (original.automation.getNumChildren()!=0 || !t.render.valid() || t.cachedRenderVersion!=t.state.renderVersion
                || t.render.sampleRate!=original.audio->sampleRate
                || t.render.audio->size()!=static_cast<size_t>(total)
                || t.state.sourceFile!=clip.getSourceFile()
                || clip.hasBakedStereoMix() || clip.getGain()!=1.0f
                || clip.getClipPan()!=0.0f || clip.getPreserveFormants()
                || original.audio->hasReversibleNormalization()) return false;
        }
        const int64_t fadeIn=clip.getFadeInLength(), fadeOut=clip.getFadeOutLength();
        if (fadeIn<0 || fadeOut<0 || fadeIn>length || fadeOut>length) return false;
        // Do not re-anchor a partially retained fade; that changes its gain.
        auto append=[&](int64_t lo,int64_t hi)
        {
            if (lo>=hi) return true;
            if ((lo>a && lo<a+fadeIn) || (hi<b && hi>b-fadeOut)
                || (lo==a && hi-a<fadeIn) || (hi==b && b-lo<fadeOut))
                return false;
            int64_t first=0,last=0;
            if (!playlistIdentitySliceBounds(ratio,length,sourceStart,sourceEnd,total,
                clip.isReversed(),lo-a,hi-a,first,last)) return false;
            auto piece=original;
            if (!retainPlaylistAutomation(original.automation,original.id,lo,hi,piece.automation,
                original.fx.get()))
                return false;
            piece.state=original.state.createCopy();
            piece.state.setProperty("startPosition",(juce::int64)lo,nullptr);
            piece.state.setProperty("length",(juce::int64)(hi-lo),nullptr);
            piece.state.setProperty("sourceOffset",(juce::int64)first,nullptr);
            piece.state.setProperty("sourceStartSample",(juce::int64)first,nullptr);
            piece.state.setProperty("sourceEndSample",(juce::int64)last,nullptr);
            piece.state.setProperty("fadeInLength",(juce::int64)(lo==a?fadeIn:0),nullptr);
            piece.state.setProperty("fadeOutLength",(juce::int64)(hi==b?fadeOut:0),nullptr);
            sources.push_back(std::move(piece));
            destinations.push_back({juce::Uuid().toString(),clip.getTrackID(),clip.getPlaylistId(),lo});
            return true;
        };
        const auto count=sources.size();
        const auto destCount=destinations.size();
        const bool planned=keepIntersection
            ? append(juce::jmax(a,begin),juce::jmin(b,end))
            : (append(a,juce::jmin(b,begin)) && append(juce::jmax(a,end),b));
        if (!planned)
        {
            sources.resize(count);
            destinations.resize(destCount);
            return false;
        }
        return true;
    }

    // Extend only an identity read whose retained source phase is exact.
    // Integer strides permit a constant-time proof; no re-anchoring fades
    // or position-dependent attachments on the extended boundary.
    inline bool planPlaylistIdentityExtension(const ClipCheckedCopy::Snapshot& original,
        int64_t begin,int64_t end,double projectRate,
        std::vector<ClipCheckedCopy::Snapshot>& sources,
        std::vector<ClipCheckedCopy::Destination>& destinations)
    {
        if (!original.audio || !original.state.hasType("AudioClip") || begin<0 || end<=begin
            || !std::isfinite(projectRate) || projectRate<=0.0 || original.tuning
            || (original.fx && !original.fx->empty()) || original.automation.getNumChildren()!=0
            || original.audio->hasReversibleNormalization()) return false;
        DAW::AudioClip clip(original.id,"Playlist extension");
        clip.restoreState(original.state);
        const int64_t a=clip.getStartPosition(),length=clip.getLength();
        if(a<0 || length<=0 || a>std::numeric_limits<int64_t>::max()-length
            || clip.isPeakNormalizeActive() || clip.getTimeStretch()!=1.0f
            || clip.getPitch()!=0.0f || clip.getFineTuneCents()!=0.0f
            || clip.getFormantSemitones()!=0.0f || clip.getPreserveFormants()
            || clip.getTimePitchMode()==DAW::TimePitchModeIds::Resample) return false;
        const auto b=a+length;
        if (!((begin<a && end==b)||(begin==a && end>b))) return false;
        if ((begin<a && clip.getFadeInLength()!=0)||(end>b && clip.getFadeOutLength()!=0)
            || clip.getFadeInLength()<0 || clip.getFadeOutLength()<0
            || clip.getFadeInLength()>length || clip.getFadeOutLength()>length) return false;
        const double ratio=original.audio->sampleRate/projectRate;
        if(!std::isfinite(ratio) || ratio<1.0 || ratio>16.0 || std::floor(ratio)!=ratio) return false;
        const auto step=static_cast<int64_t>(ratio);
        const int64_t first=clip.getSourceStartSample(),last=clip.getSourceEndSample();
        const int64_t total=original.audio->getBufferRef().getNumSamples();
        if(first<0 || clip.getSourceOffset()!=first || last<=first || last>total
            || length>(last-first)/step || length*step!=last-first) return false;
        const auto left=a-begin,right=end-b;
        const auto low=clip.isReversed()?right:left;
        const auto high=clip.isReversed()?left:right;
        if(low>first/step || high>(total-last)/step || end-begin>std::numeric_limits<int>::max())
            return false;
        const auto newFirst=first-low*step,newLast=last+high*step;
        auto piece=original;
        piece.state=original.state.createCopy();
        piece.state.setProperty("startPosition",static_cast<juce::int64>(begin),nullptr);
        piece.state.setProperty("length",static_cast<juce::int64>(end-begin),nullptr);
        piece.state.setProperty("sourceOffset",static_cast<juce::int64>(newFirst),nullptr);
        piece.state.setProperty("sourceStartSample",static_cast<juce::int64>(newFirst),nullptr);
        piece.state.setProperty("sourceEndSample",static_cast<juce::int64>(newLast),nullptr);
        sources.push_back(std::move(piece));
        destinations.push_back({juce::Uuid().toString(),clip.getTrackID(),clip.getPlaylistId(),begin});
        return true;
    }

    // Tail IDs and spans are fixed for all redo cycles. Reject unrelated
    // material that appeared in a retained interval before replay.
    inline bool playlistTailDestinationsClear(DAW::ClipManager& clips,
        const std::vector<ClipCheckedCopy::Snapshot>& sources,
        const std::vector<ClipCheckedCopy::Destination>& destinations)
    {
        if (sources.size()!=destinations.size()) return false;
        for (size_t i=0;i<destinations.size();++i)
        {
            const auto& d=destinations[i];
            const auto length=playlistSnapshotLength(sources[i].state);
            if (length<=0 || d.start<0 || d.start>std::numeric_limits<int64_t>::max()-length)
                return false;
            if (clips.getClip(d.id)) continue; // undo validates its exact snapshot
            for (auto* other:clips.getClipsOnTrack(d.track))
            {
                if (!other || other->getPlaylistId()!=d.playlist) continue;
                int64_t first=0,last=0;
                if (!playlistClipSpan(*other,first,last)
                    || (first<d.start+length && last>d.start)) return false;
            }
        }
        return true;
    }

    struct PlaylistEditSpan
    {
        DAW::ClipID id;
        DAW::TrackID track;
        juce::String playlist;
        int64_t start=0,length=0;
    };

    // Pure preflight: the outgoing IDs may still be live at this point.
    // All other material must remain untouched, including audio introduced
    // by another editor or an asynchronous completion since the last redo.
    inline bool playlistEditSpansClear(DAW::ClipManager& clips,
        const std::vector<PlaylistEditSpan>& incoming,
        const std::set<DAW::ClipID>& outgoing)
    {
        for (const auto& span:incoming)
        {
            if (span.id.isEmpty() || span.track.isEmpty() || span.playlist.isEmpty()
                || span.start<0 || span.length<=0
                || span.start>std::numeric_limits<int64_t>::max()-span.length)
                return false;
            for (auto* other:clips.getClipsOnTrack(span.track))
            {
                if (!other || other->getPlaylistId()!=span.playlist
                    || outgoing.count(other->getID())) continue;
                int64_t first=0,last=0;
                if (!playlistClipSpan(*other,first,last)
                    || (first<span.start+span.length && last>span.start)) return false;
            }
        }
        return true;
    }

    inline std::vector<PlaylistEditSpan> playlistOriginalSpans(
        const std::vector<ClipCheckedCopy::Snapshot>& snapshots)
    {
        std::vector<PlaylistEditSpan> result;
        for (const auto& item:snapshots)
            result.push_back({item.id,item.state.getProperty("trackID").toString(),
                item.state.getProperty("playlistId").toString(),
                (int64_t)(juce::int64)item.state.getProperty("startPosition"),
                playlistSnapshotLength(item.state)});
        return result;
    }

    inline std::vector<PlaylistEditSpan> playlistCopySpans(
        const std::vector<ClipCheckedCopy::Snapshot>& snapshots,
        const std::vector<ClipCheckedCopy::Destination>& destinations)
    {
        std::vector<PlaylistEditSpan> result;
        if (snapshots.size()!=destinations.size()) return result;
        for(size_t i=0;i<destinations.size();++i)
        {
            const auto& d=destinations[i];
            result.push_back({d.id,d.track,d.playlist,d.start,
                playlistSnapshotLength(snapshots[i].state)});
        }
        return result;
    }

    inline std::function<bool(bool)> playlistReplacementPreflight(DAW::ClipManager& clips,
        std::vector<PlaylistEditSpan> before,std::vector<PlaylistEditSpan> after,
        std::function<bool()> guard)
    {
        return [&clips,before=std::move(before),after=std::move(after),guard=std::move(guard)](bool applying)
        {
            if (!guard || !guard() || after.empty()) return false;
            const auto& outgoing=applying?before:after;
            const auto& incoming=applying?after:before;
            std::set<DAW::ClipID> ids;
            for(const auto& span:outgoing)
            {
                auto* live=clips.getClip(span.id);
                int64_t first=0,last=0;
                if (!live || live->getTrackID()!=span.track || live->getPlaylistId()!=span.playlist
                    || !playlistClipSpan(*live,first,last) || first!=span.start
                    || span.length<=0 || last-first!=span.length || !ids.insert(span.id).second)
                    return false;
            }
            std::set<DAW::ClipID> incomingIds;
            for(const auto& span:incoming)
                if (!incomingIds.insert(span.id).second
                    || (!ids.count(span.id) && clips.getClip(span.id))) return false;
            if (!playlistEditSpansClear(clips,incoming,ids)) return false;
            // The new arrangement must not introduce an internal collision.
            // Undo may restore pre-existing overlapping originals.
            if (applying)
                for(size_t i=0;i<incoming.size();++i)
                    for(size_t j=i+1;j<incoming.size();++j)
                    {
                        const auto& a=incoming[i]; const auto& b=incoming[j];
                        if(a.track==b.track && a.playlist==b.playlist
                            && a.start<b.start+b.length && b.start<a.start+a.length)
                            return false;
                    }
            return true;
        };
    }

    // One history entry for removing covered destination clips and applying
    // a checked Copy/Move. Child operations have no UI completion callbacks;
    // notify only after the entire edit has succeeded.
    class ClipCheckedPlaylistReplace final : public DAW::Command
    {
    public:
        using Changed = ClipCheckedDelete::Changed;
        using Preflight = std::function<bool(bool)>;
        ClipCheckedPlaylistReplace(std::unique_ptr<DAW::Command> remove,
            std::unique_ptr<DAW::Command> transfer, juce::String label, Changed changed = {}, Preflight preflight = {})
            : remove_(std::move(remove)), transfer_(std::move(transfer)),
              label_(std::move(label)), changed_(std::move(changed)), preflight_(std::move(preflight)) {}
        juce::String getDescription() const override { return label_; }
        juce::String getCategory() const override { return "Comping"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }
        bool tryExecute() override
        {
            if (applied_ || !remove_ || !transfer_ || (preflight_ && !preflight_(true))
                || !remove_->tryExecute()) return false;
            if (!transfer_->tryExecute())
            {
                const bool restored = remove_->tryUndo();
                jassert(restored);
                juce::ignoreUnused(restored);
                return false;
            }
            applied_ = true;
            if (changed_) changed_(true);
            return true;
        }
        bool tryUndo() override
        {
            if (!applied_ || (preflight_ && !preflight_(false)) || !transfer_->tryUndo()) return false;
            if (!remove_->tryUndo())
            {
                const bool restored = transfer_->tryExecute();
                jassert(restored);
                juce::ignoreUnused(restored);
                return false;
            }
            applied_ = false;
            if (changed_) changed_(false);
            return true;
        }
    private:
        std::unique_ptr<DAW::Command> remove_, transfer_;
        juce::String label_;
        Changed changed_;
        Preflight preflight_;
        bool applied_ = false;
    };
}
