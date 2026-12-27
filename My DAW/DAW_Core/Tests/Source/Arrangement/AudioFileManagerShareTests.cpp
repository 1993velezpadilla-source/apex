#include <JuceHeader.h>
#include "VocalTuneInteractionTests.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ArrangementUndoCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ArrangementViewCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneIntegrationCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipGlueStaticDspCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipWaveformCacheCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipGlueHistoryCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipGlueStaticJobCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipCheckedDeleteCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipCheckedCopyCore.h"
#include "../../../Source/AudioEngineCore/AudioFileManager.h"
#include "../../../Source/ClipCore/Clip.h"
#include "../../../Source/TrackCore/TrackPlaylistCompCore.h"
#include "../../../Source/UICore/TrackPlaylistInlineLayoutCore.h"
#include "../../../Source/CommandCore/GeneralCommands.h"
#include "../../../Source/UtilityCore/Types.h"
#include <cmath>
#include <vector>

using namespace DAW;

class PlaylistManagementHistoryTests final : public juce::UnitTest
{
public:
    PlaylistManagementHistoryTests(): UnitTest("playlist.management.history.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::AudioFileManager files;
        auto* track=tracks.createTrack("Lead");
        if(!track) {expect(false);return;}
        const auto trackId=track->getID(), laneA=track->createPlaylist(), laneB=track->createPlaylist();
        track->showPlaylistAsMain("main");
        track->setTargetPlaylist("main");
        auto guard=[]{return true;};
        using Rename=ArrangementEditor::ClipCheckedRenamePlaylist;
        using Remove=ArrangementEditor::ClipCheckedRemovePlaylist;
        using Delete=ArrangementEditor::ClipCheckedDelete;
        const auto name=track->getPlaylists()[1].name;
        beginTest("Rename preserves Main and Target and refuses duplicate or stale names");
        Rename rename(tracks,trackId,laneA,name,"Lead best take",guard);
        for(int cycle=0;cycle<32;++cycle)
        {
            expect(rename.tryExecute());
            expectEquals(track->getPlaylists()[1].name,juce::String("Lead best take"));
            expectEquals(track->getMainPlaylistId(),juce::String("main"));
            expectEquals(track->getTargetPlaylistId(),juce::String("main"));
            expect(rename.tryUndo());
            expectEquals(track->getPlaylists()[1].name,name);
        }
        Rename duplicate(tracks,trackId,laneA,name,track->getPlaylists()[2].name,guard);
        expect(!duplicate.tryExecute());
        std::vector<DAW::ClipID> ids;
        for(const auto& lane:{laneA,laneB})
        {
            auto* clip=clips.createAudioClip("Vocal take",juce::File());
            if(!clip) {expect(false);return;}
            clip->setTrackID(trackId);
            clip->setPlaylistId(lane);
            clip->setLength(100);
            clip->setSourceStartSample(0);
            clip->setSourceEndSample(100);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000.0;
            pcm->buffer.setSize(1,100);
            pcm->buffer.clear();
            files.shareSnapshotForClip(pcm,clip->getID());
            ids.push_back(clip->getID());
        }
        auto snapshots=ArrangementEditor::GlueRender::ClipGlueTransaction::capture(clips,files,ids);
        if(snapshots.size()!=2) {expect(false);return;}
        const auto survivingLane=track->createPlaylist();
        track->showPlaylistAsMain("main"); track->setTargetPlaylist("main");
        const auto before=track->getPlaylistState();
        auto after=before.createCopy();
        for(int i=after.getNumChildren()-1;i>=0;--i)
            if(juce::StringArray{laneA,laneB}.contains(after.getChild(i).getProperty("id").toString()))
                after.removeChild(i,nullptr);
        auto deletion=std::make_unique<Delete>(clips,files,snapshots,"Delete alternate clips",
            guard,[](const DAW::ClipID&){return true;});
        Remove remove(tracks,clips,trackId,before,after,{laneA,laneB},
            std::set<DAW::ClipID>(ids.begin(),ids.end()),std::move(deletion),guard);
        beginTest("Batch removal and Undo preserve exact take IDs and PCM for 32 cycles");
        for(int cycle=0;cycle<32;++cycle)
        {
            if(!remove.tryExecute()) {expect(false);return;}
            expectEquals((int)track->getPlaylists().size(),2);
            for(const auto& id:ids) expect(!clips.getClip(id) && !files.getCachedAudioSnapshot(id));
            if(!remove.tryUndo()) {expect(false);return;}
            expect(track->getPlaylistState().isEquivalentTo(before));
            for(const auto& saved:snapshots)
            {
                auto* live=clips.getClip(saved.id);
                auto pcm=files.getCachedAudioSnapshot(saved.id);
                expect(live && live->getState().isEquivalentTo(saved.state));
                expect(pcm && &pcm->getBufferRef()==&saved.audio->getBufferRef());
            }
        }
        beginTest("Removal history preserves later surviving Main/Target/audition navigation");
        expect(remove.tryExecute());
        expect(track->showPlaylistAsMain(survivingLane));
        expect(track->setTargetPlaylist(survivingLane));
        expect(track->soloPlaylistLane(survivingLane));
        for(int cycle=0;cycle<8;++cycle)
        {
            expect(remove.tryUndo());
            expectEquals(track->getMainPlaylistId(),survivingLane);
            expectEquals(track->getTargetPlaylistId(),survivingLane);
            expectEquals(track->getAuditionPlaylistId(),survivingLane);
            expect(remove.tryExecute());
            expectEquals(track->getMainPlaylistId(),survivingLane);
            expectEquals(track->getTargetPlaylistId(),survivingLane);
            expectEquals(track->getAuditionPlaylistId(),survivingLane);
        }
        expect(remove.tryUndo());
        expect(track->soloPlaylistLane(laneA));
        expect(!remove.tryExecute()); // Never remove the currently auditioned lane.
        expect(track->soloPlaylistLane({}));
        expect(track->showPlaylistAsMain(laneA));
        expect(!remove.tryExecute()); // Main remains protected after Undo.
        expect(track->showPlaylistAsMain(survivingLane));
        expect(track->setTargetPlaylist(laneA));
        expect(!remove.tryExecute()); // So does an explicitly changed Comp Target.
        expect(track->setTargetPlaylist(survivingLane));
        beginTest("New material prevents stale lane deletion; protected Main cannot be deleted");
        auto* late=clips.createAudioClip("New take",juce::File());
        if(!late) {expect(false);return;}
        late->setTrackID(trackId);
        late->setPlaylistId(laneB);
        expect(!remove.tryExecute());
        expect(clips.getClip(late->getID())==late);
        Remove protect(tracks,clips,trackId,before,after,{"main"},{},nullptr,guard);
        expect(!protect.tryExecute());
    }
};
static PlaylistManagementHistoryTests playlistManagementHistoryTests;

class PlaylistTouchGestureTests final : public juce::UnitTest
{
public:
    PlaylistTouchGestureTests():UnitTest("playlist.touch.gesture.v1","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Take controls commit only on a stationary same-lane same-control release");
        DAW::TrackPlaylistTouchTap tap;
        for(int cycle=0;cycle<32;++cycle)
        {
            tap.begin("take-a",3,0);
            expect(tap.release("take-a",3,0,0,0));
            tap.begin("take-a",3,0);
            expect(!tap.release("take-b",3,0,0,0));
            tap.begin("take-a",3,0);
            expect(!tap.release("take-a",2,0,0,0));
            tap.begin("take-a",3,0);
            tap.move(0,0,40);
            expect(!tap.release("take-a",3,0,0,0));
            tap.begin("take-a",3,0);
            tap.begin("take-a",3,1);
            expect(!tap.release("take-a",3,1,0,0));
            expect(!tap.release("take-a",3,0,0,0));
            tap.begin("take-a",3,0);
            tap.cancel();
            expect(!tap.release("take-a",3,0,0,0));
            expect(!tap.active());
        }
    }
};
static PlaylistTouchGestureTests playlistTouchGestureTests;

class PlaylistSessionRoundtripTests final : public juce::UnitTest
{
public:
    PlaylistSessionRoundtripTests()
        : UnitTest("playlist.session.roundtrip.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::AutomationManagerCore automation;
        DAW::ClipRegionPluginCore fx;
        juce::AudioPluginFormatManager formats;
        fx.prepare(48000.0,256);
        auto* track=tracks.createTrack("Lead vocal");
        if(!track) {expect(false); return;}
        const auto trackId=track->getID();
        const auto alternate=track->createPlaylist();
        const auto target=track->createPlaylist();
        track->renamePlaylist("main","Original vocal");
        track->renamePlaylist(alternate,"Take 02");
        track->renamePlaylist(target,"Final comp");
        track->showPlaylistAsMain(alternate);
        track->setTargetPlaylist(target);
        track->soloPlaylistLane("main");
        std::vector<DAW::ClipID> ids;
        const std::vector<juce::String> lanes{"main",alternate,target,"missing-lane"};
        for(size_t i=0;i<lanes.size();++i)
        {
            auto* clip=clips.createAudioClip("Phrase "+juce::String((int)i),juce::File());
            if(!clip) {expect(false); return;}
            clip->setTrackID(trackId);
            clip->setPlaylistId(lanes[i]);
            clip->setStartPosition(1000);
            clip->setLength(100);
            clip->setSourceOffset(20);
            clip->setSourceStartSample(20);
            clip->setSourceEndSample(120);
            ids.push_back(clip->getID());
        }
        beginTest("Export preflight rejects audition and ignores hidden alternate duration");
        auto* hidden=clips.getClip(ids[2]);
        if(!hidden) {expect(false); return;}
        hidden->setStartPosition(960000);
        expect(DAW::TrackPlaylistCompCore::hasActiveAudition(tracks));
        expect(track->soloPlaylistLane({}));
        expect(!DAW::TrackPlaylistCompCore::hasActiveAudition(tracks));
        DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);
        expect(DAW::TrackPlaylistCompCore::audibleProjectEnd(clips)==1100);
        expectEquals(track->getMainPlaylistId(),alternate);
        expectEquals(track->getTargetPlaylistId(),target);
        expect(track->soloPlaylistLane(target));
        DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);
        expect(DAW::TrackPlaylistCompCore::hasActiveAudition(tracks));
        expect(DAW::TrackPlaylistCompCore::audibleProjectEnd(clips)==960100);
        hidden->setStartPosition(1000);
        expect(track->soloPlaylistLane("main"));
        beginTest("Audition changes playback only, preserving Main, Comp Target and clip state");
        const auto persistentPlaylist=track->getPlaylistState();
        std::vector<juce::ValueTree> clipStates;
        for(const auto& id:ids) clipStates.push_back(clips.getClip(id)->getState().createCopy());
        auto expectAudible=[&](size_t expected)
        {
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);
            for(size_t i=0;i<ids.size();++i)
            {
                auto* live=clips.getClip(ids[i]);
                expect(live && live->isPlaylistAudible()==(i==expected));
                if(live) expect(live->getState().isEquivalentTo(clipStates[i]));
            }
            expect(track->getPlaylistState().isEquivalentTo(persistentPlaylist));
            expectEquals(track->getMainPlaylistId(),alternate);
            expectEquals(track->getTargetPlaylistId(),target);
        };
        for(int cycle=0;cycle<32;++cycle)
        {
            expectAudible(0);
            expect(track->soloPlaylistLane(target));
            expectAudible(2);
            expect(track->soloPlaylistLane(target));
            expectAudible(1);
            expect(!track->soloPlaylistLane("invalid-audition-lane"));
            expectAudible(1);
            expect(track->soloPlaylistLane("main"));
        }
        expectAudible(0);
        auto& lane=automation.getOrCreateLane(trackId,DAW::AutomationLaneCore::makeClipGainParameterId(ids[3]));
        lane.addPoint(1000,0.4f);
        lane.addPoint(1099,0.8f);
        automation.publishSnapshot();
        const auto automationBefore=automation.captureClipAutomationState(ids[3]);
        DAW::ClipRegionPluginCore::EntryStateSnapshot slot;
        slot.instanceId="session-fx-original";
        slot.description.name="Unavailable processor";
        slot.description.pluginFormatName="Unavailable";
        slot.description.fileOrIdentifier="fixture";
        slot.unresolved=true;
        slot.bypassed=true;
        const unsigned char bytes[]{7,11,23,99};
        slot.state=juce::MemoryBlock(bytes,sizeof(bytes));
        if(!fx.restoreClipState(ids[3],{slot},formats)) {expect(false); return;}
        using Serializer=apex::vocaltune::ApexTuneProjectStateCore;
        apex::vocaltune::ApexTuneClipState tune;
        tune.clipId=ids[3];
        tune.analyzed=true;
        tune.renderVersion=7;
        apex::vocaltune::ApexTuneNote note;
        note.noteId="session-note";
        note.startSample=20;
        note.endSample=120;
        note.targetMidi=65.5f;
        tune.notes.push_back(note);
        juce::ValueTree project("DAWProject");
        project.addChild(tracks.getState(),-1,nullptr);
        auto clipTree=clips.getState();
        for(int i=0;i<clipTree.getNumChildren();++i)
            if(clipTree.getChild(i).getProperty("id").toString()==ids[3])
                clipTree.getChild(i).addChild(Serializer::toValueTree(tune),-1,nullptr);
        project.addChild(clipTree,-1,nullptr);
        project.addChild(automation.getStateFilteredByClipExistence([&](const juce::String& id)
            {return clips.getClip(id)!=nullptr;}),-1,nullptr);
        juce::ValueTree fxState;
        juce::String diagnostic;
        if(!fx.captureProjectState(fxState,diagnostic)) {expect(false,diagnostic); return;}
        project.addChild(fxState,-1,nullptr);
        beginTest("Duplicate playlist is one reversible manifest and audio transaction");
        {
            using Copy=ArrangementEditor::ClipCheckedCopy;
            using Create=ArrangementEditor::ClipCheckedCreatePlaylist;
            DAW::AudioFileManager files;
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000.0;
            pcm->buffer.setSize(1,200);
            pcm->buffer.clear();
            files.shareSnapshotForClip(pcm,ids[3]);
            auto sources=ArrangementEditor::GlueRender::ClipGlueTransaction::capture(clips,files,{ids[3]});
            if(sources.size()!=1) {expect(false); return;}
            sources[0].fx=std::make_shared<const DAW::ClipRegionPluginCore::ClipStateSnapshot>(
                fx.captureClipState(ids[3]));
            sources[0].automation=automationBefore;
            ArrangementEditor::CheckedClipFx attachments{&fx,&formats,&automation,nullptr};
            const juce::String newLane="duplicated-lane",newClip="duplicated-clip";
            auto before=track->getPlaylistState();
            auto after=before.createCopy();
            juce::ValueTree duplicateLane("Playlist");
            duplicateLane.setProperty("id",newLane,nullptr);
            duplicateLane.setProperty("name","Duplicate Take",nullptr);
            after.addChild(duplicateLane,-1,nullptr);
            after.setProperty("main",newLane,nullptr);
            after.setProperty("target",newLane,nullptr);
            bool allowed=true;
            auto guard=[&]{return allowed;};
            auto copy=std::make_unique<Copy>(clips,files,sources,
                std::vector<Copy::Destination>{{newClip,trackId,newLane,1000}},
                "Duplicate clips",guard,Copy::Changed{},attachments);
            Create command(tracks,clips,trackId,before,after,track->getAuditionPlaylistId(),
                newLane,{newClip},std::move(copy),guard,
                [&](bool){DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);},
                "Duplicate Playlist");
            for(int cycle=0;cycle<32;++cycle)
            {
                allowed=false;
                expect(!command.tryExecute());
                expect(track->getPlaylistState().isEquivalentTo(before));
                allowed=true;
                if(!command.tryExecute()) {expect(false); return;}
                expect(track->getPlaylistState().isEquivalentTo(after));
                expect(track->getAuditionPlaylistId().isEmpty());
                const auto* clone=clips.getClip(newClip);
                expect(clone && clone->getPlaylistId()==newLane && clone->isPlaylistAudible());
                const auto cache=files.getCachedAudioSnapshot(newClip);
                expect(cache && &cache->getBufferRef()==&pcm->getBufferRef());
                const auto chain=fx.captureClipState(newClip);
                expectEquals((int)chain.size(),1);
                if(chain.size()==1)
                {
                    expect(chain[0].state==slot.state);
                    expect(chain[0].instanceId!=slot.instanceId);
                }
                auto* late=clips.createAudioClip("Unexpected later take",juce::File());
                if(!late) {expect(false); return;}
                late->setTrackID(trackId);
                late->setPlaylistId(newLane);
                expect(!command.tryUndo());
                expect(clips.getClip(newClip)==clone);
                expect(track->getPlaylistState().isEquivalentTo(after));
                clips.deleteClip(late->getID());
                if(!command.tryUndo()) {expect(false); return;}
                expect(track->getPlaylistState().isEquivalentTo(before));
                expectEquals(track->getAuditionPlaylistId(),juce::String("main"));
                expect(!clips.getClip(newClip) && !files.getCachedAudioSnapshot(newClip)
                    && !fx.hasPluginsForClip(newClip));
                expect(automation.captureClipAutomationState(ids[3]).isEquivalentTo(automationBefore));
            }
        }
        beginTest("32 XML reloads keep Main Target and all take owners with missing lane recovery");
        for(int cycle=0;cycle<32;++cycle)
        {
            auto xml=project.createXml();
            if(!xml) {expect(false); return;}
            auto parsed=juce::XmlDocument::parse(xml->toString());
            if(!parsed) {expect(false); return;}
            const auto saved=juce::ValueTree::fromXml(*parsed);
            DAW::TrackManager loadedTracks;
            DAW::ClipManager loadedClips;
            loadedTracks.restoreState(saved.getChildWithName("Tracks"));
            loadedClips.restoreState(saved.getChildWithName("Clips"));
            auto* restored=loadedTracks.getTrack(trackId);
            if(!restored) {expect(false); return;}
            expectEquals(DAW::TrackPlaylistCompCore::recoverMissingPlaylistLanes(loadedTracks,loadedClips),1);
            expectEquals(DAW::TrackPlaylistCompCore::recoverMissingPlaylistLanes(loadedTracks,loadedClips),0);
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(loadedTracks,loadedClips);
            expectEquals(restored->getMainPlaylistId(),alternate);
            expectEquals(restored->getTargetPlaylistId(),target);
            expect(restored->getAuditionPlaylistId().isEmpty());
            expectEquals((int)restored->getPlaylists().size(),4);
            for(size_t i=0;i<ids.size();++i)
            {
                const auto* c=dynamic_cast<const DAW::AudioClip*>(loadedClips.getClip(ids[i]));
                if(!c) {expect(false); return;}
                expectEquals(c->getPlaylistId(),lanes[i]);
                expectEquals(c->getTrackID(),trackId);
                expect(c->isPlaylistAudible()==(i==1),"Only restored Main may be audible");
                expectEquals((int)c->getSourceStartSample(),20);
                expectEquals((int)c->getSourceEndSample(),120);
            }
            DAW::AutomationManagerCore loadedAutomation;
            loadedAutomation.restoreState(saved.getChildWithName("Automation"),
                [&](const juce::String& id){return loadedClips.getClip(id)!=nullptr;});
            expect(loadedAutomation.captureClipAutomationState(ids[3]).isEquivalentTo(automationBefore));
            DAW::ClipRegionPluginCore loadedFx;
            loadedFx.prepare(48000.0,256);
            expect(loadedFx.restoreProjectState(saved.getChildWithName("ClipRegionPlugins"),formats,
                [&](const DAW::ClipID& id){return loadedClips.getClip(id)!=nullptr;},diagnostic));
            const auto slots=loadedFx.captureClipState(ids[3]);
            expectEquals((int)slots.size(),1);
            if(slots.size()==1)
            {
                expectEquals(slots[0].instanceId,slot.instanceId);
                expect(slots[0].state==slot.state && slots[0].unresolved && slots[0].bypassed);
            }
            const auto all=saved.getChildWithName("Clips");
            bool foundTune=false;
            for(int i=0;i<all.getNumChildren();++i)
                if(all.getChild(i).getProperty("id").toString()==ids[3])
                {
                    apex::vocaltune::ApexTuneClipState restoredTune;
                    foundTune=Serializer::fromValueTree(all.getChild(i).getChildWithName(Serializer::idRoot),restoredTune);
                    if(foundTune)
                    {
                        expectEquals(restoredTune.clipId,ids[3]);
                        expectEquals((int)restoredTune.notes.size(),1);
                        if(restoredTune.notes.size()==1) expectEquals(restoredTune.notes[0].targetMidi,65.5f);
                    }
                }
            expect(foundTune);
        }
    }
};
static PlaylistSessionRoundtripTests playlistSessionRoundtripTests;

class AudioFileManagerShareTests final : public juce::UnitTest
{
public:
    AudioFileManagerShareTests() : juce::UnitTest ("audio-cache.shared-source-chain.v1", "APEX.Arrangement") {}

    void runTest() override
    {
        beginTest("Playlist overlap uses processed timeline length and half-open boundaries");
        {
            DAW::ClipManager clips;
            auto* blocker=clips.createAudioClip("Stretched take",juce::File());
            if(!blocker) {expect(false); return;}
            blocker->setTrackID("playlist-track");
            blocker->setPlaylistId("target");
            blocker->setStartPosition(100);
            blocker->setLength(100);
            blocker->setTimeStretch(2.f);
            int64_t first=0,last=0;
            expect(ArrangementEditor::playlistClipSpan(*blocker,first,last));
            expectEquals((int)first,100);
            expectEquals((int)last,300);
            auto* source=clips.createAudioClip("Source",juce::File());
            if(!source) {expect(false); return;}
            source->setTrackID("playlist-track");
            source->setPlaylistId("source");
            source->setStartPosition(250);
            source->setLength(25);
            ArrangementEditor::ClipCheckedPlaylistMove move(clips,source->getID(),
                "playlist-track","source","target",[]{return true;},
                [](const DAW::TrackID&,const juce::String&){return true;});
            expect(!move.tryExecute());
            expectEquals(source->getPlaylistId(),juce::String("source"));
            source->setStartPosition(300);
            expect(move.tryExecute());
            expectEquals(source->getPlaylistId(),juce::String("target"));
            expect(move.tryUndo());
        }

        beginTest ("shared cache chain A->B->C exposes equal nonzero frame counts and identical samples");
        {
            AudioFileManager mgr;

            const int numChannels = 2;
            const int numSamples = 4096;
            const double sr = 44100.0;

            juce::AudioBuffer<float> original (numChannels, numSamples);
            for (int ch = 0; ch < numChannels; ++ch)
                for (int s = 0; s < numSamples; ++s)
                    original.setSample (ch, s, (float) std::sin (2.0 * 3.14159265 * 440.0 * s / sr));

            ClipID clipA = "clip-a";
            {
                auto cached = std::make_shared<AudioFileManager::CachedAudio>();
                cached->sampleRate = sr;
                cached->buffer.setSize (numChannels, numSamples);
                for (int ch = 0; ch < numChannels; ++ch)
                    for (int s = 0; s < numSamples; ++s)
                        cached->buffer.setSample (ch, s, original.getSample (ch, s));
                cached->rawMin.resize (100, 0.1f);
                cached->rawMax.resize (100, 0.9f);

                mgr.shareSnapshotForClip (cached, clipA);
            }

            ClipID clipB = "clip-b";
            auto snapA = mgr.getCachedAudioSnapshot (clipA);
            expect (snapA != nullptr, "clip A should have cached audio");
            mgr.shareSnapshotForClip (snapA, clipB);

            ClipID clipC = "clip-c";
            auto snapB = mgr.getCachedAudioSnapshot (clipB);
            expect (snapB != nullptr, "clip B should have cached audio");
            mgr.shareSnapshotForClip (snapB, clipC);

            auto snapC = mgr.getCachedAudioSnapshot (clipC);
            expect (snapC != nullptr, "clip C should have cached audio");

            const int countA = snapA->getBufferRef().getNumSamples();
            const int countB = snapB->getBufferRef().getNumSamples();
            const int countC = snapC->getBufferRef().getNumSamples();

            expectEquals (countA, numSamples);
            expectEquals (countB, numSamples);
            expectEquals (countC, numSamples);

            bool identical = true;
            for (int ch = 0; ch < numChannels && identical; ++ch)
                for (int s = 0; s < numSamples && identical; ++s)
                    if (std::abs (snapC->getBufferRef().getSample (ch, s) - original.getSample (ch, s)) > 1e-6f)
                        identical = false;

            expect (identical, "clip C buffer must match original source data");
        }

        beginTest("Normalize -> Split/Copy -> Revert preserves exact dry audio without altering siblings");
        for (double rate : {44100.0,48000.0,96000.0})
        {
            AudioFileManager mgr;
            auto dry = std::make_shared<AudioFileManager::CachedAudio>();
            dry->sampleRate=rate;
            dry->buffer.setSize(2,512);
            for(int ch=0;ch<2;++ch)
                for(int s=0;s<512;++s) dry->buffer.setSample(ch,s,float((s+ch)%31-15)/64.f);
            mgr.shareSnapshotForClip(dry,"normalize-original");
            expect(mgr.normalizePeak("normalize-original",31,480,-1.f)==AudioFileManager::NormalizeResult::Applied);
            auto normalized=mgr.getCachedAudioSnapshot("normalize-original");
            expect(normalized && normalized->hasReversibleNormalization());
            if(!normalized) continue;
            expect(&normalized->getPreNormalizeBufferRef()==&dry->buffer,
                   "Normalize must retain the original dry PCM without a second allocation");
            expect(&normalized->getBufferRef()!=&dry->buffer && normalized->preNormalizeBuffer.getNumSamples()==0);
            expect(normalized->getRawMaxRef().size()==AudioFileManager::CachedAudio::kOverviewCols);
            expect(mgr.normalizePeak("normalize-original",31,480,-1.f)==AudioFileManager::NormalizeResult::Applied);
            auto repeated=mgr.getCachedAudioSnapshot("normalize-original");
            expect(repeated && &repeated->getPreNormalizeBufferRef()==&dry->buffer);
            if(!repeated) continue;
            expect(repeated->getRawMinRef()==normalized->getRawMinRef()
                   && repeated->getRawMaxRef()==normalized->getRawMaxRef());
            bool equal=true;
            for(int ch=0;ch<2;++ch)
                for(int s=0;s<512;++s) equal=equal && repeated->getBufferRef().getSample(ch,s)==normalized->getBufferRef().getSample(ch,s);
            expect(equal,"Repeated Normalize must not compound gains");
            auto previous=repeated;
            for(int i=0;i<128;++i)
            {
                mgr.shareSnapshotForClip(previous,"normalize-copy");
                previous=mgr.getCachedAudioSnapshot("normalize-copy");
                expect(previous && previous->source_ && !previous->source_->source_);
                expect(previous->hasReversibleNormalization());
            }
            expect(mgr.togglePeakNormalize("normalize-copy")==AudioFileManager::NormalizeResult::Applied);
            auto reverted=mgr.getCachedAudioSnapshot("normalize-copy");
            expect(reverted && !reverted->normalizeActive);
            expect(mgr.isPeakNormalized("normalize-original"));
            bool dryExact=reverted && reverted->getBufferRef().getNumSamples()==512;
            if(dryExact)
                for(int ch=0;ch<2;++ch)
                    for(int s=0;s<512;++s) dryExact=dryExact && reverted->getBufferRef().getSample(ch,s)==dry->buffer.getSample(ch,s);
            expect(dryExact,"Copied normalized clip reverts to its exact dry source");
            expect(reverted && &reverted->getBufferRef()==&dry->buffer,
                   "Revert must reuse dry PCM without another full-file allocation");
            expect(mgr.togglePeakNormalize("normalize-copy",31,480,-1.f)==AudioFileManager::NormalizeResult::Applied);
            auto reader=mgr.getCachedAudioSnapshot("normalize-copy");
            expect(reader && &reader->getPreNormalizeBufferRef()==&dry->buffer);
            std::weak_ptr<const AudioFileManager::CachedAudio> retired=reader;
            expect(mgr.togglePeakNormalize("normalize-copy")==AudioFileManager::NormalizeResult::Applied);
            reader.reset();
            expect(!retired.expired(),"Playback cannot free a retired wet buffer");
            mgr.collectRetiredAudioOnControlThread();
            expect(retired.expired(),"Reverted dry clips must not pin old wet buffers");
        }

        beginTest("Retained Clip FX runtime chains reject collisions and engine reconfiguration");
        {
            ClipRegionPluginCore host;
            juce::AudioPluginFormatManager formats;
            host.prepare(48000.0,256);
            ClipRegionPluginCore::EntryStateSnapshot missing;
            missing.instanceId="retained-fx";
            missing.description.name="Missing fixture";
            missing.description.pluginFormatName="Unavailable";
            missing.description.fileOrIdentifier="fixture";
            missing.unresolved=true;
            expect(host.restoreClipState("owner",{missing},formats));
            auto held=host.retainEditChain("owner");
            expectEquals(int(held.entries.size()),1);
            expect(!host.canRestoreRetainedEditChain(held));
            host.removeAllEntriesForClip("owner");
            expect(host.canRestoreRetainedEditChain(held));
            expect(host.restoreRetainedEditChain(held));
            expect(host.retainEditChain("owner").entries==held.entries);
            expect(!host.restoreRetainedEditChain(held));
            host.removeAllEntriesForClip("owner");
            host.prepare(48000.0,256);
            expect(!host.canRestoreRetainedEditChain(held));
            expect(!host.restoreRetainedEditChain(held));
            expect(!host.hasPluginsForClip("owner"));
            expect(host.restoreClipState("owner",{missing},formats));
            expect(host.retainEditChain("owner").entries!=held.entries);
        }

        beginTest("Clip FX restore and clone preserve historical identities and unresolved state on failure");
        {
            ClipRegionPluginCore plugins;
            juce::AudioPluginFormatManager formats;
            plugins.prepare(48000.0,256);
            ClipRegionPluginCore::EntryStateSnapshot missing;
            missing.instanceId="legacy-instance-id";
            missing.description.name="Unavailable test processor";
            missing.description.pluginFormatName="Unavailable";
            missing.description.fileOrIdentifier="fixture";
            const unsigned char bytes[]{1,7,23,99,0,255};
            missing.state=juce::MemoryBlock(bytes,sizeof(bytes));
            missing.bypassed=true;
            missing.unresolved=true;
            expect(plugins.restoreClipState("left",{missing},formats));
            for(int cycle=0;cycle<32;++cycle)
            {
                expect(plugins.cloneClipState("left","right",formats));
                auto right=plugins.captureClipState("right");
                expectEquals((int)right.size(),1);
                if(right.size()!=1) break;
                expectEquals(right[0].instanceId,juce::String("right_clipfx_clone_legacy-instance-id"));
                expect(right[0].unresolved && right[0].bypassed && right[0].state==missing.state);
                auto invalid=missing;
                invalid.instanceId.clear();
                expect(!plugins.restoreClipState("right",{missing,invalid},formats));
                auto after=plugins.captureClipState("right");
                expectEquals((int)after.size(),1);
                if(after.size()!=1) break;
                expect(after[0].instanceId==right[0].instanceId && after[0].state==right[0].state);
                plugins.removeAllEntriesForClip("right");
                expect(plugins.restoreClipState("left",{missing},formats));
                auto left=plugins.captureClipState("left");
                expect(left.size()==1 && left[0].instanceId==missing.instanceId && left[0].state==missing.state);
            }
        }

        beginTest("Automation copy shifts absolute samples, keeps local curves and isolates plugin targets");
        {
            DAW::AutomationManagerCore automation;
            const juce::String own="clip.source.gain";
            const juce::String foreign="clip.source-other.gain";
            const juce::String fx="plugin.source_clipfx_1.gain";
            const juce::String newFx="plugin.target_clipfx_1.gain";
            automation.addPoint("old-track",own,100,0.5f);
            automation.addPoint("old-track",foreign,100,0.8f);
            automation.addPoint("old-track",fx,120,0.4f);
            auto snapshot=automation.captureClipAutomationState("source",{"source_clipfx_1"});
            expectEquals(snapshot.getNumChildren(),2);
            juce::ValueTree region("AutomationClipRegion");
            region.setProperty("regionId",juce::Uuid().toString(),nullptr);
            region.setProperty("trackId","old-track",nullptr);
            region.setProperty("parameterId",own,nullptr);
            region.setProperty("startSample",(juce::int64)100,nullptr);
            region.setProperty("lengthSamples",(juce::int64)60,nullptr);
            juce::ValueTree point("Point");
            point.setProperty("timeSamples",(juce::int64)17,nullptr);
            point.setProperty("value",0.75f,nullptr);
            point.setProperty("curveToNext",0,nullptr);
            point.setProperty("tensionToNext",0.25f,nullptr);
            region.addChild(point,-1,nullptr);
            snapshot.addChild(region,-1,nullptr);
            auto mapped=ArrangementEditor::remapClipAutomation(snapshot,"source","target",
                "old-track","new-track",500,{{"source_clipfx_1","target_clipfx_1"}});
            expect(mapped.isValid());
            if(mapped.isValid())
            {
                auto copiedRegion=mapped.getChild(2);
                expectEquals((juce::int64)copiedRegion.getProperty("startSample"),(juce::int64)600);
                expect(copiedRegion.getChild(0).isEquivalentTo(point));
                expect(copiedRegion.getProperty("regionId")!=region.getProperty("regionId"));
                for(int cycle=0;cycle<32;++cycle)
                {
                    expect(automation.restoreClipAutomationState(mapped,{"target"},{"target_clipfx_1"}));
                    auto restored=automation.captureClipAutomationState("target",{"target_clipfx_1"});
                    expectEquals(restored.getNumChildren(),3);
                    expect(automation.findLane("new-track","clip.target.gain")!=nullptr);
                    expect(automation.findLane("new-track",newFx)!=nullptr);
                    expect(automation.findLane("old-track",foreign)!=nullptr);
                    automation.removeClipAutomationForIds({"target"},true,{"target_clipfx_1"});
                    expectEquals(automation.captureClipAutomationState("target",{"target_clipfx_1"}).getNumChildren(),0);
                    expectEquals(automation.captureClipAutomationState("source",{"source_clipfx_1"}).getNumChildren(),2);
                }
            }
            expect(!ArrangementEditor::remapClipAutomation(snapshot,"source","target","old-track",
                "new-track",-101,{{"source_clipfx_1","target_clipfx_1"}}).isValid());
        }

        beginTest("Vocal Tune full-source snapshots preserve sample rate, notes and render through deletion and copy");
        {
            using namespace apex::vocaltune;
            struct Adapter final : IApexTuneEngineAdapter
            {
                std::vector<std::function<void()>> workers, messages;
                int errors=0;
                ApexTuneAudioPayload loadClipMonoAudio(const juce::String&) override { return {}; }
                void scheduleBackgroundJob(std::function<void()> j) override { workers.push_back(std::move(j)); }
                void postToMessageThread(std::function<void()> j) override { messages.push_back(std::move(j)); }
                void showEditorWindow(std::unique_ptr<juce::Component>,const juce::String&) override {}
                void markProjectDirty() override {}
                void showError(const juce::String&,const juce::String&) override { ++errors; }
            } adapter;
            ApexTuneIntegrationCore tune(adapter);
            for(double rate:{44100.0,48000.0,96000.0})
            {
                ApexTuneIntegrationCore::EditSnapshot original;
                original.state.clipId="original";
                original.state.analyzed=true;
                original.state.renderVersion=7;
                ApexTuneNote note;
                note.noteId="n0"; note.startSample=17; note.endSample=91;
                note.targetMidi=63.5f; note.formantShift=-0.5f;
                original.state.notes.push_back(note);
                original.render={std::make_shared<const std::vector<float>>(128,0.125f),rate};
                original.cachedRenderVersion=7;
                for(int i=0;i<32;++i)
                {
                    expect(tune.restoreEditSnapshot("original",original));
                    ApexTuneIntegrationCore::EditSnapshot captured;
                    expect(tune.captureEditSnapshot("original",captured));
                    tune.onClipDeleted("original");
                    expect(!tune.readTunedAudio("original").valid());
                    expect(tune.restoreEditSnapshot("copy",captured));
                    auto audio=tune.readTunedAudio("copy");
                    expect(audio.valid() && audio.audio==original.render.audio && audio.sampleRate==rate);
                    ApexTuneIntegrationCore::EditSnapshot cloned;
                    expect(tune.captureEditSnapshot("copy",cloned));
                    expect(cloned.state.clipId=="copy" && cloned.state.notes.size()==1);
                    if(cloned.state.notes.size()==1)
                    {
                        const auto& n=cloned.state.notes.front();
                        expect(n.startSample==17 && n.endSample==91 && n.targetMidi==63.5f && n.formantShift==-0.5f);
                    }
                    tune.onClipDeleted("copy");
                }
                auto stale=original; stale.cachedRenderVersion=6;
                expect(!tune.restoreEditSnapshot("stale",stale));
                tune.openEditorForClip("pending");
                tune.openEditorForClip("pending");
                expectEquals((int)adapter.workers.size(),1);
                expect(tune.hasEditingState("pending"));
                tune.onClipDeleted("pending");
                expect(tune.restoreEditSnapshot("pending",original));
                for(auto& work:adapter.workers) work();
                adapter.workers.clear();
                for(auto& message:adapter.messages) message();
                adapter.messages.clear();
                expectEquals(adapter.errors,0);
                expect(tune.readTunedAudio("pending").audio==original.render.audio);
                tune.onClipDeleted("pending");
            }
            beginTest("Rendered Vocal Tune source presence survives bypass without exposing tuned PCM");
            {
                ApexTuneIntegrationCore::EditSnapshot committed;
                committed.state.clipId = "gain-policy";
                committed.state.analyzed = true;
                committed.state.renderVersion = 1;
                committed.render = {std::make_shared<const std::vector<float>>(64, 0.25f), 48000.0};
                committed.cachedRenderVersion = 1;
                expect(tune.restoreEditSnapshot("gain-policy", committed));
                auto active = tune.readTunedAudio("gain-policy");
                expect(active.valid() && active.hasRenderedSource);
                tune.setBypassedForClip("gain-policy", true);
                auto bypass = tune.readTunedAudio("gain-policy");
                expect(!bypass.valid() && !bypass.audio && bypass.hasRenderedSource);
                tune.setBypassedForClip("gain-policy", false);
                expect(tune.readTunedAudio("gain-policy").audio == committed.render.audio);
                tune.onClipDeleted("gain-policy");
                expect(!tune.readTunedAudio("gain-policy").hasRenderedSource);
            }

            beginTest("Tuned Split clone preserves exact PCM, independent notes, and refuses stale or occupied IDs");
            for (double rate : {44100.0, 48000.0, 96000.0})
            {
                ApexTuneIntegrationCore::EditSnapshot original;
                original.state.clipId = "split-left";
                original.state.analyzed = true;
                original.state.renderVersion = 11;
                ApexTuneNote note;
                note.noteId = "cross-boundary"; note.startSample = 17; note.endSample = 110;
                note.targetMidi = 67.5f; note.formantShift = -1.25f;
                original.state.notes.push_back(note);
                std::vector<float> samples(128);
                for (int i = 0; i < 128; ++i) samples[i] = float((i % 31) - 15) / 32.f;
                original.render = {std::make_shared<const std::vector<float>>(samples), rate};
                original.cachedRenderVersion = 11;
                expect(tune.restoreEditSnapshot("split-left", original));
                for (int cycle = 0; cycle < 32; ++cycle)
                {
                    auto stale = original;
                    stale.state.notes.front().targetMidi += 1.f;
                    expect(!tune.cloneEditSnapshotForSplit("split-left", "split-right", stale));
                    expect(!tune.hasEditingState("split-right"));
                    expect(tune.cloneEditSnapshotForSplit("split-left", "split-right", original));
                    expect(!tune.cloneEditSnapshotForSplit("split-left", "split-right", original));
                    expect(tune.matchesEditSnapshot("split-left", original));
                    expect(tune.matchesEditSnapshot("split-right", original));
                    const auto left = tune.readTunedAudio("split-left");
                    const auto right = tune.readTunedAudio("split-right");
                    expect(left.audio == original.render.audio && right.audio == original.render.audio);
                    if (left.valid() && right.valid())
                    {
                        const int cut = 18 + cycle;
                        bool same = true;
                        for (int i = 0; i < 128; ++i)
                            same = same && (i < cut ? (*left.audio)[i] : (*right.audio)[i]) == samples[i];
                        expect(same, "Full-source PCM is unchanged across the cut");
                    }
                    auto edited = original;
                    edited.state.notes.front().formantShift = 2.0f;
                    expect(tune.restoreEditSnapshot("split-right", edited));
                    expect(!tune.matchesEditSnapshot("split-right", original));
                    expect(tune.matchesEditSnapshot("split-left", original));
                    tune.onClipDeleted("split-right");
                    expect(!tune.hasEditingState("split-right"));
                    expect(tune.matchesEditSnapshot("split-left", original));
                }
                tune.onClipDeleted("split-left");
            }
            beginTest("Checked Cut/Paste of tuned audio retains full-source render and original identity");
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            clips.onClipRemoved=[&](const DAW::ClipID& id){ files.unloadClip(id); tune.onClipDeleted(id); };
            auto* source=clips.createAudioClip("Tuned source",juce::File());
            expect(source!=nullptr);
            if(source)
            {
                const auto id=source->getID();
                source->setTrackID("vocal-track");
                source->setStartPosition(100);
                source->setLength(64);
                auto audio=std::make_shared<DAW::AudioFileManager::CachedAudio>();
                audio->sampleRate=48000;
                audio->buffer.setSize(1,128);
                audio->buffer.clear();
                files.shareSnapshotForClip(audio,id);
                ApexTuneIntegrationCore::EditSnapshot tuned;
                tuned.state.clipId=id;
                tuned.state.analyzed=true;
                tuned.state.renderVersion=2;
                ApexTuneNote note;
                note.noteId="note"; note.startSample=5; note.endSample=80;
                tuned.state.notes.push_back(note);
                tuned.render={std::make_shared<const std::vector<float>>(128,0.25f),48000};
                tuned.cachedRenderVersion=2;
                expect(tune.restoreEditSnapshot(id,tuned));
                auto saved=ArrangementEditor::GlueRender::ClipGlueTransaction::capture(clips,files,{id});
                expectEquals((int)saved.size(),1);
                if(saved.size()==1)
                {
                    saved[0].tuning=std::make_shared<const ApexTuneIntegrationCore::EditSnapshot>(tuned);
                    ArrangementEditor::CheckedClipFx attachments{nullptr,nullptr,nullptr,&tune};
                    ArrangementEditor::ClipCheckedDelete cut(clips,files,saved,"Cut",[]{return true;},
                        [](const DAW::ClipID&){return true;},{},attachments);
                    using Copy=ArrangementEditor::ClipCheckedCopy;
                    const juce::String target="tuned-copy";
                    Copy paste(clips,files,saved,{{target,"vocal-track","main",512}},
                        "Paste",[]{return true;},{},attachments);
                    for(int cycle=0;cycle<32;++cycle)
                    {
                        expect(cut.tryExecute());
                        expect(!tune.hasEditingState(id));
                        expect(paste.tryExecute());
                        expect(tune.readTunedAudio(target).audio==tuned.render.audio);
                        expect(paste.tryUndo());
                        expect(!tune.hasEditingState(target));
                        expect(cut.tryUndo());
                        expect(tune.readTunedAudio(id).audio==tuned.render.audio);
                    }
                }
                clips.deleteClip(id);
            }
        }

        beginTest ("change generation bumps on share, unload, and clear");
        {
            // The audio thread validates its per-clip resolution cache against
            // this generation (resolveClipAudio); every mutation must bump it.
            AudioFileManager mgr;
            expectEquals (mgr.getChangeGeneration(), (std::uint64_t) 0);

            auto cached = std::make_shared<AudioFileManager::CachedAudio>();
            cached->sampleRate = 44100.0;
            cached->buffer.setSize (1, 64);

            mgr.shareSnapshotForClip (cached, "clip-g1");
            const auto g1 = mgr.getChangeGeneration();
            expect (g1 > (std::uint64_t) 0);

            mgr.shareSnapshotForClip (cached, "clip-g2");
            const auto g2 = mgr.getChangeGeneration();
            expect (g2 > g1);

            mgr.unloadClip ("clip-g1");
            const auto g3 = mgr.getChangeGeneration();
            expect (g3 > g2);

            mgr.clearAll();
            expect (mgr.getChangeGeneration() > g3);
            expect (mgr.getCachedAudioSnapshot ("clip-g2") == nullptr);
        }

        beginTest ("prepared decode builds peaks before bounded clip-cache publication");
        {
            const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                .getChildFile ("apex_prepared_audio_" + juce::Uuid().toString());
            expect (tempDir.createDirectory());
            const auto sourceFile = tempDir.getChildFile ("prepared.wav");

            std::unique_ptr<juce::OutputStream> stream (sourceFile.createOutputStream());
            juce::WavAudioFormat wav;
            auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                wav.createWriterFor (stream,
                    juce::AudioFormatWriterOptions()
                        .withSampleRate (48000.0)
                        .withNumChannels (1)
                        .withBitsPerSample (16)));
            expect (writer != nullptr);
            if (writer != nullptr)
            {
                juce::AudioBuffer<float> fixture (1, 2048);
                for (int sample = 0; sample < fixture.getNumSamples(); ++sample)
                    fixture.setSample (0, sample, std::sin ((float) sample * 0.05f));
                expect (writer->writeFromAudioSampleBuffer (fixture, 0, fixture.getNumSamples()));
                writer.reset();
            }

            AudioFileManager mgr;
            const auto beforePrepare = mgr.getChangeGeneration();
            auto prepared = mgr.prepareAudioFile (sourceFile, true);
            expect (prepared.result.success);
            expectEquals (prepared.result.numSamples, (SamplePosition) 2048);
            expectEquals (prepared.result.numChannels, 1);
            expect (prepared.decodedSource != nullptr);
            if (prepared.decodedSource != nullptr)
                expect (! prepared.decodedSource->getRawMinRef().empty(),
                        "peak extraction must finish off the message thread before publication");
            expectEquals (mgr.getChangeGeneration(), beforePrepare,
                          "preparation must not publish a realtime-visible clip cache generation");
            expect (mgr.getCachedAudioSnapshot ("prepared-clip") == nullptr);

            const auto result = mgr.publishPreparedForClip ("prepared-clip", prepared);
            expect (result.success);
            expect (mgr.getChangeGeneration() > beforePrepare);
            auto published = mgr.getCachedAudioSnapshot ("prepared-clip");
            expect (published != nullptr);
            if (published != nullptr)
            {
                expectEquals (published->getBufferRef().getNumSamples(), 2048);
                expect (! published->getRawMinRef().empty());
            }

            beginTest ("project reset releases decoded sources without invalidating retained playback");
            std::weak_ptr<AudioFileManager::CachedAudio> previousSource = prepared.decodedSource;
            expect (mgr.prepareAudioFile (sourceFile, true).decodedSource == prepared.decodedSource);
            prepared.decodedSource.reset();
            const auto beforeReset = mgr.getChangeGeneration();
            mgr.clearAll();
            expect (mgr.getChangeGeneration() > beforeReset);
            expect (mgr.getCachedAudioSnapshot ("prepared-clip") == nullptr);
            expect (! previousSource.expired());
            if (published != nullptr)
                expectEquals (published->getBufferRef().getNumSamples(), 2048);

            const auto reopened = mgr.prepareAudioFile (sourceFile, true);
            expect (reopened.result.success);
            expect (reopened.decodedSource != previousSource.lock(),
                    "a new project must not reuse the retired source cache");
            published.reset();
            mgr.collectRetiredAudioOnControlThread();
            expect (previousSource.expired(), "the old PCM must be reclaimable after the reader drains");

            std::weak_ptr<AudioFileManager::CachedAudio> unreferenced;
            {
                AudioFileManager directImport;
                unreferenced = directImport.prepareAudioFile (sourceFile, true).decodedSource;
                expect (! unreferenced.expired());
                directImport.clearAll();
                expect (unreferenced.expired(), "an unpublished decode must not survive a project reset");
            }
            tempDir.deleteRecursively();
        }

        beginTest ("audio clip peak Normalize state survives ValueTree save and restore");
        {
            AudioClip clip ("normalize-persist-clip", "Normalize Persistence");
            clip.setPeakNormalizeState (true, 128, 3072, -0.5f);

            const auto savedState = clip.getState();
            AudioClip restored ("normalize-persist-clip", "Restored");
            restored.restoreState (savedState);

            expect (restored.isPeakNormalizeActive(),
                    "the project must remember that Normalize was enabled");
            expectEquals (restored.getPeakNormalizeStartSample(), (SamplePosition) 128);
            expectEquals (restored.getPeakNormalizeEndSample(), (SamplePosition) 3072);
            expect (std::abs (restored.getPeakNormalizeTargetDb() - (-0.5f)) < 0.0001f,
                    "the normalization target must survive project serialization");

            restored.setPeakNormalizeState (false);
            AudioClip reverted ("normalize-persist-clip", "Reverted");
            reverted.restoreState (restored.getState());
            expect (! reverted.isPeakNormalizeActive(),
                    "turning Normalize off must persist the disabled state");
        }

        beginTest ("persisted Normalize metadata reapplies the same gain to a freshly decoded cache");
        {
            const ClipID clipId = "normalize-cache-reload";
            constexpr int sampleCount = 4096;
            constexpr SamplePosition rangeStart = 128;
            constexpr SamplePosition rangeEnd = 3072;
            constexpr float targetDb = -0.5f;

            auto decodedSource = std::make_shared<AudioFileManager::CachedAudio>();
            decodedSource->sampleRate = 48000.0;
            decodedSource->buffer.setSize (1, sampleCount);
            decodedSource->buffer.clear();
            for (int sample = 0; sample < sampleCount; ++sample)
                decodedSource->buffer.setSample (0, sample, 0.25f);
            decodedSource->buffer.setSample (0, 512, 0.5f);

            AudioFileManager manager;
            manager.shareSnapshotForClip (decodedSource, clipId);
            expect (manager.togglePeakNormalize (clipId, rangeStart, rangeEnd, targetDb)
                        == AudioFileManager::NormalizeResult::Applied);

            AudioClip clip (clipId, "Normalize Reload");
            clip.setPeakNormalizeState (true, rangeStart, rangeEnd, targetDb);
            AudioClip restored (clipId, "Restored");
            restored.restoreState (clip.getState());

            // A new project load starts with decoded source audio, not the
            // normalized cache snapshot that existed before saving.
            manager.clearAll();
            manager.shareSnapshotForClip (decodedSource, clipId);
            if (restored.isPeakNormalizeActive())
            {
                manager.togglePeakNormalize (clipId,
                    restored.getPeakNormalizeStartSample(),
                    restored.getPeakNormalizeEndSample(),
                    restored.getPeakNormalizeTargetDb());
            }

            const auto* reloaded = manager.getBuffer (clipId);
            expect (reloaded != nullptr, "reloaded source audio should be available");
            expect (manager.isPeakNormalized (clipId),
                    "the restored clip state must reactivate Normalize");
            if (reloaded != nullptr)
            {
                const float expectedPeak = juce::Decibels::decibelsToGain (targetDb);
                const float actualPeak = reloaded->getMagnitude (
                    0, (int)rangeStart, (int)(rangeEnd - rangeStart));
                expect (std::abs (actualPeak - expectedPeak) < 0.002f,
                        "the same persisted source range and target must be normalized after reload");
                expect (std::abs (reloaded->getSample (0, 0) - 0.25f) < 0.0001f,
                        "samples outside the persisted range must remain unchanged");
            }
        }
    }
};

static AudioFileManagerShareTests audioFileManagerShareTests;


// Exercise the same engine command used by the Eraser tool, not a copy of it.
class DeleteClipHistoryAudioTests final : public juce::UnitTest
{
public:
    DeleteClipHistoryAudioTests() : juce::UnitTest("delete-clip.history-audio.v1", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Repeated deletion undo restores exact clip identity, state and source samples");
        DAW::AudioFileManager files;
        DAW::ClipManager clips;
        clips.onClipRemoved = [&files](const DAW::ClipID& id) { files.unloadClip(id); };
        auto* clip = clips.createAudioClip("Eraser fixture", juce::File());
        expect(clip != nullptr);
        if (!clip) return;
        const auto id = clip->getID();
        clip->setStartPosition(2048);
        clip->setLength(1024);
        clip->setSourceOffset(128);
        clip->setGain(0.37f);
        clip->setMuted(true);
        clip->setFadeInLength(17);
        clip->setFadeOutLength(31);
        const auto original = clip->getState().createCopy();
        auto audio = std::make_shared<DAW::AudioFileManager::CachedAudio>();
        audio->sampleRate = 48000.0;
        audio->buffer.setSize(2, 2048);
        for (int c=0; c<2; ++c)
            for (int i=0; i<2048; ++i)
                audio->buffer.setSample(c,i,std::sin((float)i*0.025f + c*0.6f)*0.5f);
        files.shareSnapshotForClip(audio,id);
        DAW::DeleteClipCommand command(clips,id,&files);
        for (int iteration=0; iteration<32; ++iteration)
        {
            command.execute();
            expect(clips.getClip(id)==nullptr);
            expect(files.getCachedAudioSnapshot(id)==nullptr);
            command.undo();
            auto* restored = clips.getClip(id);
            expect(restored != nullptr);
            if (!restored) break;
            expect(original.isEquivalentTo(restored->getState()),"Restored clip state must equal original");
            const auto cache = files.getCachedAudioSnapshot(id);
            expect(cache != nullptr);
            if (!cache) break;
            const auto& buffer = cache->getBufferRef();
            expectEquals(buffer.getNumChannels(),2);
            expectEquals(buffer.getNumSamples(),2048);
            bool identical = buffer.getNumChannels()==2 && buffer.getNumSamples()==2048;
            if (identical)
                for (int c=0;c<2 && identical;++c)
                    for (int i=0;i<2048 && identical;++i)
                        identical = buffer.getSample(c,i)==audio->buffer.getSample(c,i);
            expect(identical,"Undo must restore identical source samples");
        }
        beginTest("Bulk delete restores the same original IDs");
        auto* second = clips.createAudioClip("Second fixture",juce::File());
        expect(second != nullptr);
        if (!second) return;
        const auto secondId=second->getID();
        DAW::MultiDeleteClipCommand bulk(clips,{id,secondId},&files);
        bulk.execute();
        expect(clips.getClip(id)==nullptr && clips.getClip(secondId)==nullptr);
        bulk.undo();
        expect(clips.getClip(id)!=nullptr && clips.getClip(secondId)!=nullptr);
        bulk.execute();
        expect(clips.getClip(id)==nullptr && clips.getClip(secondId)==nullptr);
        bulk.undo();
        expect(clips.getClip(id)!=nullptr && clips.getClip(secondId)!=nullptr);
    }
};
static DeleteClipHistoryAudioTests deleteClipHistoryAudioTests;

class GlueOfflineAudioTests final : public juce::UnitTest
{
public:
    GlueOfflineAudioTests() : juce::UnitTest("glue.offline.wav.v1", "APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor::GlueRender;
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex-glue-test-" + juce::Uuid().toString());
        struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup{dir};
        for (double rate : {44100.0, 48000.0, 96000.0})
        {
            beginTest("Trimmed mono/stereo sources, gaps, and cross-block readback at " + juce::String(rate));
            auto mono = std::make_shared<DAW::AudioFileManager::CachedAudio>();
            mono->sampleRate = rate;
            mono->buffer.setSize(1, 5000);
            auto stereo = std::make_shared<DAW::AudioFileManager::CachedAudio>();
            stereo->sampleRate = rate;
            stereo->buffer.setSize(2, 5000);
            for (int s = 0; s < 5000; ++s)
            {
                mono->buffer.setSample(0, s, float(s % 97 - 48) / 128.0f);
                stereo->buffer.setSample(0, s, float(s % 31 - 15) / 32.0f);
                stereo->buffer.setSample(1, s, float(s % 53 - 26) / 64.0f);
            }
            std::vector<AudioSlice> input{
                {{19000, 250, 1, false}, stereo, 87, false},
                {{10000, 4200, 1, false}, mono, 123, false},
                {{16000, 31, 1, false}, stereo, 0, true}};
            const auto out = dir.getChildFile("merge-" + juce::String(rate) + ".wav");
            const auto result = stageAudio(input, rate, out);
            expect(result.success, result.error);
            if (!result.success) continue;
            expectEquals(result.plan.start, std::int64_t(10000));
            expectEquals(result.plan.length, std::int64_t(9250));
            juce::WavAudioFormat wav;
            auto stream = out.createInputStream();
            expect(stream != nullptr);
            if (!stream) continue;
            auto reader = std::unique_ptr<juce::AudioFormatReader>(wav.createReaderFor(stream.release(), true));
            expect(reader != nullptr);
            if (!reader) continue;
            juce::AudioBuffer<float> decoded(2, 9250);
            expect(reader->read(&decoded, 0, 9250, 0, true, true));
            bool equal = true;
            for (int ch = 0; ch < 2; ++ch)
                for (int s = 0; s < 9250; ++s)
                {
                    const float expected = s < 4200 ? mono->buffer.getSample(0, s + 123)
                        : s >= 9000 ? stereo->buffer.getSample(ch, s - 9000 + 87) : 0.0f;
                    equal = equal && decoded.getSample(ch, s) == expected;
                }
            expect(equal, "Timeline offsets, trim, stereo and digital silence must round-trip exactly");
            reader.reset();
            beginTest("Reject invalid source ranges and existing destination without changing any file");
            expect(!stageAudio(input, rate, out).success);
            auto invalid = input;
            invalid[0].firstSample = 4999;
            const auto refused = dir.getChildFile("refused-" + juce::String(rate) + ".wav");
            expect(!stageAudio(invalid, rate, refused).success);
            expect(!refused.exists());
            expect(out.existsAsFile());
            expect(!stageAudio(input, rate + 1.0, refused).success);
            expect(!refused.exists());
        }
    }
};
static GlueOfflineAudioTests glueOfflineAudioTests;

class GlueTransactionTests final : public juce::UnitTest
{
public:
    GlueTransactionTests() : juce::UnitTest("glue.transaction.engine.v1", "APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor::GlueRender;
        beginTest("Real engine clips, stable IDs, exact undo/redo and stale selection refusal");
        DAW::AudioFileManager files;
        DAW::ClipManager clips;
        clips.onClipRemoved = [&files](const DAW::ClipID& id) { files.unloadClip(id); };
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex-glue-transaction-" + juce::Uuid().toString());
        struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup{dir};

        std::vector<AudioSlice> input;
        std::vector<DAW::ClipID> ids;
        for (int i = 0; i < 4; ++i)
        {
            auto* clip = clips.createAudioClip("Vocal take " + juce::String(i), juce::File());
            expect(clip != nullptr);
            if (!clip) return;
            clip->setTrackID("vocal-track");
            clip->setStartPosition(1000 + i * 250);
            clip->setLength(100);
            clip->setSourceOffset(25 + i);
            clip->setSourceStartSample(25 + i);
            clip->setSourceEndSample(125 + i);
            clip->setSelected(true);
            auto audio = std::make_shared<DAW::AudioFileManager::CachedAudio>();
            audio->sampleRate = 48000.0;
            audio->buffer.setSize(1, 200);
            for (int s = 0; s < 200; ++s)
                audio->buffer.setSample(0, s, float((s + i) % 64 - 32) / 64.0f);
            const auto id = clip->getID();
            ids.push_back(id);
            files.shareSnapshotForClip(audio, id);
            input.push_back({{1000 + i * 250, 100, 0, false},
                files.getCachedAudioSnapshot(id), 25 + i, false});
        }
        beginTest("Glue preflight protects locked, tuned, cross-playlist and unselected regions");
        DAW::AutomationManagerCore automation;
        DAW::ClipRegionPluginCore plugins;
        auto clear = [](const DAW::ClipID&) { return false; };
        auto locked = [&](const DAW::ClipID& id) { return id == ids[1]; };
        auto preflight = [&]()
        {
            return preflightSelection(clips, files, ids, clear, clear, &automation, &plugins, 100000);
        };
        expect(preflight().valid());
        expect(!preflightSelection(clips, files, ids, locked, clear, &automation, &plugins, 100000).valid());
        expect(!preflightSelection(clips, files, ids, clear, locked, &automation, &plugins, 100000).valid());
        expect(!preflightSelection(clips, files, ids, clear, clear, nullptr, &plugins, 100000).valid());
        auto* changedClip = clips.getClip(ids[1]);
        changedClip->setPlaylistId("alternate");
        expect(!preflight().valid());
        changedClip->setPlaylistId("main");
        auto* unrelated = clips.createAudioClip("Unselected", juce::File());
        expect(unrelated != nullptr);
        if (!unrelated) return;
        unrelated->setTrackID("vocal-track");
        unrelated->setStartPosition(1150);
        unrelated->setLength(25);
        expect(!preflight().valid(), "An unselected clip inside a gap must remain unaffected");
        clips.deleteClip(unrelated->getID());
        expect(preflight().valid());
        beginTest("Selected-clip worker produces a verified stereo WAV with exact timeline gaps");
        const auto jobFile = dir.getChildFile("worker.wav");
        auto job = renderStaticSelection(preflight(), 48000.0, jobFile);
        expect(job.valid(), job.error);
        if (job.valid())
        {
            const auto& samples = job.prepared.decodedSource->getBufferRef();
            expectEquals(samples.getNumChannels(), 2);
            expectEquals(samples.getNumSamples(), 850);
            float left=0.f,right=0.f;
            DAW::SoundEngine::ApexClipGainFadeCore::panGains(0.f,false,left,right);
            bool correct=true;
            for(int s=0;s<850;++s)
            {
                const int i=s/250, local=s%250;
                const float src=local<100?input[static_cast<std::size_t>(i)].audio->getBufferRef().getSample(0,25+i+local):0.f;
                correct=correct && samples.getSample(0,s)==src*left && samples.getSample(1,s)==src*right;
            }
            expect(correct,"Rendered selection must preserve relative positions and silent gaps");
            const auto verifyWaveform = [this](const DAW::AudioFileManager::CachedAudioHandle& audio)
            {
                ArrangementEditor::ClipWaveformCacheCore cache;
                const bool adopted = cache.setPeaksFromCachedOverview(audio);
                expect(adopted, "Glue must supply waveform peaks without file fallback");
                const auto peaks = cache.getPeaksSnapshot();
                expect(peaks && peaks->valid);
                if (!peaks || !peaks->valid) return;
                expectEquals(static_cast<int>(peaks->totalSamples), 850);
                expectEquals(peaks->sourceSampleRate, 48000.0);
                const auto& lo = peaks->minimums();
                const auto& hi = peaks->maximums();
                expect(!lo.empty() && lo.size()==hi.size());
                bool hasSignal=false;
                for (std::size_t i=0;i<lo.size() && i<hi.size();++i)
                    hasSignal = hasSignal || lo[i]!=0.f || hi[i]!=0.f;
                expect(hasSignal, "Audible Glue output must have visible nonzero peaks");
            };
            verifyWaveform(job.prepared.decodedSource);
            beginTest("Glue publishes loaded audio before clipAdded and replaces fragments; moved result is deletable");
            struct PublishProbe : DAW::ClipManager::Listener
            {
                DAW::AudioFileManager& files;
                DAW::ClipID target;
                bool sawLoaded = false;
                explicit PublishProbe(DAW::AudioFileManager& f) : files(f) {}
                void clipAdded(DAW::Clip* c) override
                {
                    if (c && c->getID()==target)
                    {
                        const auto pcm=files.getCachedAudioSnapshot(target);
                        sawLoaded=pcm && pcm->getBufferRef().getNumSamples()==850;
                    }
                }
            } probe(files);
            clips.addListener(&probe);
            for(int cycle=0;cycle<32;++cycle)
            {
                const auto selection=preflight();
                expect(selection.valid());
                ClipGlueTransaction transaction(clips,files,selection.originals,job.staged,job.prepared);
                probe.target=transaction.mergedId(); probe.sawLoaded=false;
                expect(transaction.ready());
                if(!transaction.apply()) { expect(false,"Glue apply failed"); break; }
                expect(probe.sawLoaded,"Merged clip must have PCM at clipAdded");
                auto* merged=clips.getClip(probe.target);
                auto mergedPcm=files.getCachedAudioSnapshot(probe.target);
                expect(merged!=nullptr && mergedPcm!=nullptr);
                if(!merged || !mergedPcm)break;
                verifyWaveform(mergedPcm);
                const auto state=merged->getState().createCopy();
                merged->setTrackID("other-lane");
                merged->setStartPosition(5000);
                for(const auto& id:ids)
                    expect(!clips.getClip(id) && !files.getCachedAudioSnapshot(id),
                        "Moving merged clip must not reveal original fragments");
                bool nonzero=false, exact=true;
                const auto& pcm=mergedPcm->getBufferRef();
                for(int ch=0;ch<pcm.getNumChannels();++ch)
                    for(int i=0;i<pcm.getNumSamples();++i)
                    {
                        nonzero=nonzero || pcm.getSample(ch,i)!=0.f;
                        exact=exact && pcm.getSample(ch,i)==samples.getSample(ch,i);
                    }
                expect(nonzero && exact,"Moved merged clip must contain verified nonzero PCM");
                auto captured=ClipGlueTransaction::capture(clips,files,{probe.target});
                ArrangementEditor::ClipCheckedDelete erase(clips,files,captured,"Erase Clip",
                    []{return true;},[](const DAW::ClipID&){return true;});
                expect(erase.tryExecute());
                expect(!clips.getClip(probe.target));
                expect(erase.tryUndo());
                auto* restored=clips.getClip(probe.target);
                expect(restored!=nullptr);
                if(!restored)break;
                verifyWaveform(files.getCachedAudioSnapshot(probe.target));
                restored->restoreState(state);
                restored->notifyStateRestored();
                expect(transaction.undo());
                for(const auto& id:ids) expect(clips.getClip(id)!=nullptr);
            }
            clips.removeListener(&probe);
        }
        beginTest("Tuned Glue renders committed PCM, silent gaps, and exact original snapshots through history");
        {
            using namespace apex::vocaltune;
            struct Adapter final : IApexTuneEngineAdapter
            {
                ApexTuneAudioPayload loadClipMonoAudio(const juce::String&) override { return {}; }
                void scheduleBackgroundJob(std::function<void()>) override {}
                void postToMessageThread(std::function<void()>) override {}
                void showEditorWindow(std::unique_ptr<juce::Component>,const juce::String&) override {}
                void markProjectDirty() override {}
                void showError(const juce::String&,const juce::String&) override {}
            } adapter;
            ApexTuneIntegrationCore tuning(adapter);
            std::vector<ApexTuneIntegrationCore::EditSnapshot> snapshots;
            for (std::size_t i=0;i<ids.size();++i)
            {
                ApexTuneIntegrationCore::EditSnapshot snapshot;
                snapshot.state.clipId=ids[i]; snapshot.state.analyzed=true;
                snapshot.state.renderVersion=9;
                snapshot.state.sourceFile=dynamic_cast<DAW::AudioClip*>(clips.getClip(ids[i]))->getSourceFile();
                ApexTuneNote note;
                note.noteId="note"; note.startSample=17; note.endSample=133;
                note.targetMidi=62.5f+float(i); note.formantShift=-0.5f;
                snapshot.state.notes.push_back(note);
                snapshot.render={std::make_shared<const std::vector<float>>(200,0.0625f*float(i+1)),48000.0};
                snapshot.cachedRenderVersion=9;
                expect(tuning.restoreEditSnapshot(ids[i],snapshot));
                snapshots.push_back(snapshot);
            }
            auto hasTune=[&](const DAW::ClipID& id){ return tuning.hasEditingState(id); };
            auto tunedPreflight=[&] { return preflightSelection(clips,files,ids,clear,hasTune,
                &automation,&plugins,100000,&tuning); };
            tuning.setBypassedForClip(ids[0],true);
            expect(!tunedPreflight().valid());
            tuning.setBypassedForClip(ids[0],false);
            auto selection=tunedPreflight();
            expect(selection.valid(),selection.error);
            const auto tunedFile=dir.getChildFile("tuned-worker.wav");
            auto tunedJob=renderStaticSelection(selection,48000.0,tunedFile);
            expect(tunedJob.valid(),tunedJob.error);
            if (tunedJob.valid())
            {
                const auto& rendered=tunedJob.prepared.decodedSource->getBufferRef();
                float left=0.f,right=0.f;
                DAW::SoundEngine::ApexClipGainFadeCore::panGains(0.f,false,left,right);
                bool correct=rendered.getNumSamples()==850 && rendered.getNumChannels()==2;
                if(correct)
                    for(int sample=0;sample<850;++sample)
                    {
                        const auto i=sample/250;
                        const float expected=sample%250<100?0.0625f*float(i+1):0.f;
                        correct=correct && rendered.getSample(0,sample)==expected*left
                            && rendered.getSample(1,sample)==expected*right;
                    }
                expect(correct,"Committed PCM must replace dry PCM without shifting gaps");
                ClipGlueTransaction transaction(clips,files,selection.originals,tunedJob.staged,
                    tunedJob.prepared,&tuning);
                expect(transaction.ready());
                auto changed=snapshots[0];
                changed.state.notes.front().targetMidi+=1.f;
                expect(tuning.restoreEditSnapshot(ids[0],changed));
                expect(!transaction.apply());
                expect(tuning.restoreEditSnapshot(ids[0],snapshots[0]));
                for(int cycle=0;cycle<32;++cycle)
                {
                    expect(transaction.apply());
                    for(const auto& id:ids) expect(!tuning.hasEditingState(id));
                    expect(!tuning.hasEditingState(transaction.mergedId()));
                    expect(tuning.restoreEditSnapshot(transaction.mergedId(),snapshots[0]));
                    expect(!transaction.undo());
                    tuning.onClipDeleted(transaction.mergedId());
                    expect(transaction.undo());
                    for(std::size_t i=0;i<ids.size();++i)
                    {
                        expect(clips.getClip(ids[i])!=nullptr);
                        expect(tuning.matchesEditSnapshot(ids[i],snapshots[i]));
                    }
                }

                beginTest("Move to Playlist preserves one engine identity, PCM and tuning through undo and redo");
                {
                    auto* original=clips.getClip(ids[0]);
                    if (!original) return;
                    const auto from=original->getPlaylistId();
                    const juce::String to="alternate-move";
                    const auto before=original->getState().createCopy();
                    const auto pcm=files.getCachedAudioSnapshot(ids[0]);
                    bool allowed=true, exists=true;
                    ArrangementEditor::ClipCheckedPlaylistMove move(clips,ids[0],original->getTrackID(),from,to,
                        [&]{return allowed;},[&](const DAW::TrackID&,const juce::String& p)
                        {return p==from || (exists && p==to);});
                    for(int cycle=0;cycle<32;++cycle)
                    {
                        exists=false;
                        expect(!move.tryExecute());
                        exists=true;
                        expect(move.tryExecute());
                        expect(clips.getClip(ids[0])==original);
                        expect(original->getPlaylistId()==to);
                        expect(files.getCachedAudioSnapshot(ids[0])==pcm);
                        expect(tuning.matchesEditSnapshot(ids[0],snapshots[0]));
                        auto moved=original->getState().createCopy();
                        moved.setProperty("playlistId",from,nullptr);
                        expect(moved.isEquivalentTo(before));
                        allowed=false;
                        expect(!move.tryUndo());
                        allowed=true;
                        expect(move.tryUndo());
                        expect(original->getState().isEquivalentTo(before));
                    }
                    auto* blocker=clips.createAudioClip("Playlist collision",juce::File());
                    expect(blocker!=nullptr);
                    if (blocker)
                    {
                        blocker->setTrackID(original->getTrackID());
                        blocker->setPlaylistId(to);
                        blocker->setStartPosition(original->getStartPosition());
                        blocker->setLength(original->getLength());
                        expect(!move.tryExecute());
                        expect(original->getPlaylistId()==from);
                        clips.deleteClip(blocker->getID());
                    }
                }
                beginTest("Copy to Playlist copies tuned source at exact sample position without replacing Main");
                {
                    using Copy = ArrangementEditor::ClipCheckedCopy;
                    const juce::String target = "playlist-copy-test";
                    auto source = selection.originals[0];
                    const auto sourceStart = (int64_t)(juce::int64)source.state.getProperty("startPosition");
                    const auto originalPlaylist = clips.getClip(ids[0])->getPlaylistId();
                    bool allowed=true;
                    Copy command(clips,files,{source},{{target,"vocal-track","alternate",sourceStart}},
                        "Add to Playlist",[&]{return allowed;},Copy::Changed{},
                        ArrangementEditor::CheckedClipFx{nullptr,nullptr,nullptr,&tuning});
                    for(int cycle=0;cycle<32;++cycle)
                    {
                        expect(command.tryExecute());
                        auto* clone=clips.getClip(target);
                        auto* original=clips.getClip(ids[0]);
                        expect(clone && original);
                        if(!clone || !original) break;
                        expect(clone->getPlaylistId()=="alternate");
                        expect(original->getPlaylistId()==originalPlaylist);
                        expect(clone->getStartPosition()==sourceStart);
                        expect(clone->getLength()==original->getLength());
                        auto cached=files.getCachedAudioSnapshot(target);
                        expect(cached && &cached->getBufferRef()==&source.audio->getBufferRef());
                        expect(tuning.matchesEditSnapshot(target,snapshots[0]));
                        expect(tuning.matchesEditSnapshot(ids[0],snapshots[0]));
                        expect(command.tryUndo());
                        expect(!clips.getClip(target) && !files.getCachedAudioSnapshot(target));
                        expect(!tuning.hasEditingState(target));
                        allowed=false;
                        expect(!command.tryExecute());
                        allowed=true;
                        expect(clips.getClip(ids[0])!=nullptr);
                    }
                }
                beginTest("Partial playlist replacement retains exact source edges, including reverse");
                {
                    using Copy=ArrangementEditor::ClipCheckedCopy;
                    auto original=selection.originals[0];
                    original.tuning.reset();
                    original.fx.reset();
                    original.automation={};
                    auto state=original.state.createCopy();
                    original.state=state;
                    state.setProperty("startPosition",(juce::int64)1000,nullptr);
                    state.setProperty("length",(juce::int64)100,nullptr);
                    state.setProperty("sourceOffset",(juce::int64)20,nullptr);
                    state.setProperty("sourceStartSample",(juce::int64)20,nullptr);
                    state.setProperty("sourceEndSample",(juce::int64)120,nullptr);
                    state.setProperty("fadeInLength",(juce::int64)5,nullptr);
                    state.setProperty("fadeOutLength",(juce::int64)7,nullptr);
                    state.setProperty("pitch",0.f,nullptr);
                    state.setProperty("fineTuneCents",0.f,nullptr);
                    state.setProperty("formantSemitones",0.f,nullptr);
                    state.setProperty("timeStretch",1.f,nullptr);
                    state.setProperty("timePitchMode",DAW::TimePitchModeIds::PitchOnly,nullptr);
                    state.setProperty("peakNormalizeActive",false,nullptr);
                    for (bool reverse:{false,true})
                    {
                        state.setProperty("reversed",reverse,nullptr);
                        std::vector<Copy::Snapshot> pieces;
                        std::vector<Copy::Destination> positions;
                        expect(ArrangementEditor::planPlaylistReplacementTails(original,1030,1070,
                            original.audio->sampleRate,pieces,positions));
                        expectEquals(int(pieces.size()),2);
                        if(pieces.size()!=2) continue;
                        expectEquals((int)positions[0].start,1000);
                        expectEquals((int)positions[1].start,1070);
                        expectEquals((int)pieces[0].state.getProperty("sourceStartSample"),reverse?90:20);
                        expectEquals((int)pieces[1].state.getProperty("sourceStartSample"),reverse?20:90);
                        expectEquals((int)pieces[0].state.getProperty("length"),30);
                        expectEquals((int)pieces[1].state.getProperty("length"),30);
                        expectEquals((int)pieces[0].state.getProperty("fadeInLength"),5);
                        expectEquals((int)pieces[0].state.getProperty("fadeOutLength"),0);
                        expectEquals((int)pieces[1].state.getProperty("fadeInLength"),0);
                        expectEquals((int)pieces[1].state.getProperty("fadeOutLength"),7);
                        expect(pieces[0].audio==original.audio && pieces[1].audio==original.audio);
                        expect(!ArrangementEditor::planPlaylistReplacementTails(original,1002,1070,
                            original.audio->sampleRate,pieces,positions));
                        expectEquals(int(pieces.size()),2);
                        expectEquals(int(positions.size()),2);
                        expect(!ArrangementEditor::planPlaylistReplacementTails(original,1030,1070,
                            original.audio->sampleRate*2,pieces,positions));
                        // Range promotion uses the intersection rather than the exterior.
                        std::vector<Copy::Snapshot> promoted;
                        std::vector<Copy::Destination> promotedDest;
                        expect(ArrangementEditor::planPlaylistReplacementTails(original,1020,1060,
                            original.audio->sampleRate,promoted,promotedDest,true));
                        expectEquals(int(promoted.size()),1);
                        if(promoted.size()==1 && promotedDest.size()==1)
                        {
                            expectEquals((int)promotedDest[0].start,1020);
                            expectEquals((int)promoted[0].state.getProperty("sourceStartSample"),reverse?60:40);
                            expectEquals((int)promoted[0].state.getProperty("sourceEndSample"),reverse?100:80);
                            expectEquals((int)promoted[0].state.getProperty("length"),40);
                            expectEquals((int)promoted[0].state.getProperty("fadeInLength"),0);
                            expectEquals((int)promoted[0].state.getProperty("fadeOutLength"),0);
                        }
                        expect(!ArrangementEditor::planPlaylistReplacementTails(original,1002,1060,
                            original.audio->sampleRate,promoted,promotedDest,true));
                        expectEquals(int(promoted.size()),1);
                        expect(ArrangementEditor::planPlaylistReplacementTails(original,900,1200,
                            original.audio->sampleRate,promoted,promotedDest,true));
                        expectEquals(int(promoted.size()),2);
                        if(promoted.size()==2) expect(promoted[1].state.isEquivalentTo(original.state));
                        // 48 kHz source into 24 kHz project: exact two-sample stride.
                        auto halfRate=original;
                        halfRate.state=state.createCopy();
                        halfRate.state.setProperty("length",(juce::int64)50,nullptr);
                        std::vector<Copy::Snapshot> halfPieces;
                        std::vector<Copy::Destination> halfDest;
                        expect(ArrangementEditor::planPlaylistReplacementTails(halfRate,1015,1035,
                            original.audio->sampleRate/2,halfPieces,halfDest));
                        expectEquals(int(halfPieces.size()),2);
                        if(halfPieces.size()==2)
                        {
                            expectEquals((int)halfPieces[0].state.getProperty("sourceStartSample"),reverse?90:20);
                            expectEquals((int)halfPieces[1].state.getProperty("sourceStartSample"),reverse?20:90);
                            expectEquals((int)halfPieces[0].state.getProperty("length"),15);
                            expectEquals((int)halfPieces[1].state.getProperty("length"),15);
                        }
                    }
                }
                beginTest("Partial playlist replacement preserves missing FX preset and parameter ownership");
                {
                    using Copy=ArrangementEditor::ClipCheckedCopy;
                    using Delete=ArrangementEditor::ClipCheckedDelete;
                    using Replace=ArrangementEditor::ClipCheckedPlaylistReplace;
                    auto original=selection.originals[0];
                    original.tuning.reset();
                    original.state=original.state.createCopy();
                    auto st=original.state;
                    st.setProperty("startPosition",(juce::int64)1000,nullptr);
                    st.setProperty("length",(juce::int64)100,nullptr);
                    st.setProperty("sourceOffset",(juce::int64)20,nullptr);
                    st.setProperty("sourceStartSample",(juce::int64)20,nullptr);
                    st.setProperty("sourceEndSample",(juce::int64)120,nullptr);
                    st.setProperty("fadeInLength",(juce::int64)0,nullptr);
                    st.setProperty("fadeOutLength",(juce::int64)0,nullptr);
                    st.setProperty("pitch",0.f,nullptr);
                    st.setProperty("fineTuneCents",0.f,nullptr);
                    st.setProperty("formantSemitones",0.f,nullptr);
                    st.setProperty("preserveFormants",false,nullptr);
                    st.setProperty("timeStretch",1.f,nullptr);
                    st.setProperty("timePitchMode",DAW::TimePitchModeIds::PitchOnly,nullptr);
                    st.setProperty("peakNormalizeActive",false,nullptr);
                    st.setProperty("reversed",false,nullptr);
                    DAW::ClipRegionPluginCore::EntryStateSnapshot missing;
                    missing.instanceId="playlist-missing-fx";
                    missing.description.name="Missing processor fixture";
                    missing.description.pluginFormatName="Unavailable";
                    missing.description.fileOrIdentifier="fixture";
                    const unsigned char bytes[]{1,7,23,99,0,255};
                    missing.state=juce::MemoryBlock(bytes,sizeof(bytes));
                    missing.unresolved=true;
                    auto chain=std::make_shared<DAW::ClipRegionPluginCore::ClipStateSnapshot>();
                    chain->push_back(missing);
                    original.fx=chain;
                    juce::ValueTree automationState("ClipAutomationSnapshot");
                    automationState.setProperty("clipId",original.id,nullptr);
                    DAW::AutomationLaneCore lane("vocal-track","plugin."+missing.instanceId+".0");
                    lane.addPoint(1000,0.2f);
                    lane.addPoint(1100,0.8f);
                    auto laneState=lane.getState();
                    laneState.setProperty("trackId","vocal-track",nullptr);
                    laneState.setProperty("parameterId",lane.parameterId,nullptr);
                    automationState.addChild(laneState,-1,nullptr);
                    original.automation=automationState;
                    DAW::AutomationManagerCore clipAutomation;
                    DAW::ClipRegionPluginCore pluginHost;
                    juce::AudioPluginFormatManager formats;
                    pluginHost.prepare(48000.0,256);
                    ArrangementEditor::CheckedClipFx fx{&pluginHost,&formats,&clipAutomation,nullptr};
                    auto allow=[] {return true;};
                    auto validate=[](const DAW::ClipID&) {return true;};
                    const juce::String oldId="partial-fx-original";
                    Copy seed(clips,files,{original},{{oldId,"vocal-track","partial-fx",1000}},
                        "Seed FX target",allow,Copy::Changed{},fx);
                    if(!seed.tryExecute()) {expect(false); return;}
                    auto saved=ClipGlueTransaction::capture(clips,files,{oldId});
                    if(saved.size()!=1) {expect(false); return;}
                    saved[0].fx=std::make_shared<const DAW::ClipRegionPluginCore::ClipStateSnapshot>(
                        pluginHost.captureClipState(oldId));
                    saved[0].automation=clipAutomation.captureClipAutomationState(oldId,
                        ArrangementEditor::CheckedClipFx::pluginIds(saved[0]));
                    expectEquals(saved[0].automation.getNumChildren(),1);
                    std::vector<Copy::Snapshot> tails;
                    std::vector<Copy::Destination> dest;
                    const auto rate=original.audio->sampleRate;
                    auto active=saved[0];
                    auto activeChain=std::make_shared<DAW::ClipRegionPluginCore::ClipStateSnapshot>(*active.fx);
                    activeChain->front().unresolved=false;
                    activeChain->front().bypassed=false;
                    active.fx=activeChain;
                    expect(!ArrangementEditor::planPlaylistReplacementTails(active,1030,1070,rate,tails,dest));
                    expect(tails.empty() && dest.empty());
                    if(!ArrangementEditor::planPlaylistReplacementTails(saved[0],1030,1070,rate,tails,dest))
                        {expect(false); return;}
                    expectEquals(int(dest.size()),2);
                    const auto retainedOriginal=pluginHost.retainEditChain(oldId);
                    expectEquals(int(retainedOriginal.entries.size()),1);
                    auto remove=std::make_unique<Delete>(clips,files,saved,"Remove FX target",
                        allow,validate,Delete::Changed{},fx,true);
                    auto retain=std::make_unique<Copy>(clips,files,tails,dest,
                        "Retain FX edges",allow,Copy::Changed{},fx);
                    Replace replace(std::move(remove),std::move(retain),"Retain FX edges");
                    for(int cycle=0;cycle<32;++cycle)
                    {
                        if(!replace.tryExecute()) {expect(false); return;}
                        expect(!pluginHost.hasPluginsForClip(oldId));
                        for(const auto& d:dest)
                        {
                            const auto entries=pluginHost.captureClipState(d.id);
                            expectEquals(int(entries.size()),1);
                            if(entries.size()==1)
                            {
                                expect(entries[0].unresolved && entries[0].state==missing.state);
                                expectEquals(entries[0].instanceId,d.id+"_clipfx_clone_"+saved[0].fx->front().instanceId);
                                const auto retained=clipAutomation.captureClipAutomationState(d.id,{entries[0].instanceId});
                                expectEquals(retained.getNumChildren(),1);
                                if(retained.getNumChildren()==1)
                                {
                                    const auto node=retained.getChild(0);
                                    expectEquals(node.getProperty("parameterId").toString(),
                                        "plugin."+entries[0].instanceId+".0");
                                    DAW::AutomationLaneCore envelope("vocal-track",node.getProperty("parameterId").toString());
                                    envelope.restoreState(node);
                                    expectEquals(envelope.getValueAtSample(d.start,0.f),lane.getValueAtSample(d.start,0.f));
                                }
                            }
                        }
                        if(!replace.tryUndo()) {expect(false); return;}
                        expect(fx.matches(saved[0]));
                        const auto restored=pluginHost.retainEditChain(oldId);
                        expect(restored.entries==retainedOriginal.entries,
                            "Undo must restore the same prepared runtime objects, not reload presets");
                        for(const auto& d:dest) expect(!pluginHost.hasPluginsForClip(d.id));
                    }
                    expect(seed.tryUndo());
                }
                beginTest("Playlist tail automation retains curved gain and pan without shifting points");
                {
                    const auto id=ids[0];
                    const juce::String track="vocal-track";
                    juce::ValueTree snapshot("ClipAutomationSnapshot");
                    snapshot.setProperty("clipId",id,nullptr);
                    for (const auto& parameter:{DAW::AutomationLaneCore::makeClipGainParameterId(id),
                        DAW::AutomationLaneCore::makeClipPanParameterId(id)})
                    {
                        DAW::AutomationLaneCore lane(track,parameter);
                        lane.addPoint(1000,0.2f);
                        lane.addPoint(1050,0.8f);
                        lane.addPoint(1100,0.4f);
                        lane.setCurveToNext(0,DAW::AutomationCurveType::Smooth);
                        lane.setTensionToNext(0,0.73f);
                        lane.setCurveToNext(1,DAW::AutomationCurveType::Wave);
                        lane.setTensionToNext(1,-0.45f);
                        auto state=lane.getState();
                        state.setProperty("trackId",track,nullptr);
                        state.setProperty("parameterId",parameter,nullptr);
                        snapshot.addChild(state,-1,nullptr);
                    }
                    for (const auto lo:{1000,1070})
                    {
                        const auto hi=lo+30;
                        juce::ValueTree retained;
                        expect(ArrangementEditor::retainPlaylistAutomation(snapshot,id,lo,hi,retained));
                        expect(retained.isEquivalentTo(snapshot));
                        const auto copy=ArrangementEditor::remapClipAutomation(retained,id,
                            "automation-tail",track,track,0,{});
                        expect(copy.isValid());
                        expectEquals(copy.getNumChildren(),2);
                        if(copy.getNumChildren()!=2) continue;
                        for(int i=0;i<2;++i)
                        {
                            auto a=snapshot.getChild(i), b=copy.getChild(i);
                            DAW::AutomationLaneCore source(track,a.getProperty("parameterId").toString());
                            DAW::AutomationLaneCore dest(track,b.getProperty("parameterId").toString());
                            source.restoreState(a); dest.restoreState(b);
                            for(int sample=lo;sample<hi;++sample)
                                expectEquals(dest.getValueAtSample(sample,0.f),source.getValueAtSample(sample,0.f));
                        }
                    }
                    auto unsafe=snapshot.createCopy();
                    unsafe.getChild(0).setProperty("parameterId",
                        DAW::AutomationLaneCore::makeClipStretchParameterId(id),nullptr);
                    juce::ValueTree rejected;
                    expect(!ArrangementEditor::retainPlaylistAutomation(unsafe,id,1000,1030,rejected));
                }
                beginTest("Tuned partial replacement keeps editable render on both retained edges");
                {
                    using Copy=ArrangementEditor::ClipCheckedCopy;
                    using Delete=ArrangementEditor::ClipCheckedDelete;
                    using Replace=ArrangementEditor::ClipCheckedPlaylistReplace;
                    auto original=selection.originals[0];
                    auto st=original.state.createCopy();
                    original.state=st;
                    st.setProperty("startPosition",(juce::int64)1000,nullptr);
                    st.setProperty("length",(juce::int64)100,nullptr);
                    st.setProperty("sourceOffset",(juce::int64)0,nullptr);
                    st.setProperty("sourceStartSample",(juce::int64)0,nullptr);
                    st.setProperty("sourceEndSample",(juce::int64)100,nullptr);
                    st.setProperty("fadeInLength",(juce::int64)0,nullptr);
                    st.setProperty("fadeOutLength",(juce::int64)0,nullptr);
                    st.setProperty("pitch",0.f,nullptr);
                    st.setProperty("fineTuneCents",0.f,nullptr);
                    st.setProperty("formantSemitones",0.f,nullptr);
                    st.setProperty("preserveFormants",false,nullptr);
                    st.setProperty("timeStretch",1.f,nullptr);
                    st.setProperty("timePitchMode",DAW::TimePitchModeIds::PitchOnly,nullptr);
                    st.setProperty("peakNormalizeActive",false,nullptr);
                    st.setProperty("bakedStereoMix",false,nullptr);
                    st.setProperty("gain",1.f,nullptr);
                    st.setProperty("clipPan",0.f,nullptr);
                    st.setProperty("reversed",false,nullptr);
                    const juce::String oldId="partial-tuned-original";
                    ArrangementEditor::CheckedClipFx fx{nullptr,nullptr,nullptr,&tuning};
                    auto allow=[] {return true;};
                    auto validate=[](const DAW::ClipID&) {return true;};
                    Copy seed(clips,files,{original},{{oldId,"vocal-track","partial-tuned",1000}},
                        "Seed tuned target",allow,Copy::Changed{},fx);
                    if (!seed.tryExecute()) {expect(false); return;}
                    auto saved=ClipGlueTransaction::capture(clips,files,{oldId});
                    if(saved.size()!=1) {expect(false); return;}
                    auto tune=std::make_shared<apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot>();
                    if (!tuning.captureEditSnapshot(oldId,*tune)) {expect(false); return;}
                    saved[0].tuning=tune;
                    std::vector<Copy::Snapshot> tails;
                    std::vector<Copy::Destination> dest;
                    const auto rate=saved[0].audio->sampleRate;
                    if (!ArrangementEditor::planPlaylistReplacementTails(saved[0],1030,1070,
                        rate,tails,dest)) {expect(false); return;}
                    expectEquals(int(tails.size()),2);
                    expectEquals(int(dest.size()),2);
                    if (tails.size()!=2 || dest.size()!=2) return;
                    expect(tails[0].tuning==tune && tails[1].tuning==tune);
                    auto stale=saved[0];
                    auto outdated=std::make_shared<apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot>(*tune);
                    --outdated->cachedRenderVersion;
                    stale.tuning=outdated;
                    expect(!ArrangementEditor::planPlaylistReplacementTails(stale,1030,1070,
                        rate,tails,dest));
                    auto remove=std::make_unique<Delete>(clips,files,saved,"Remove target",
                        allow,validate,Delete::Changed{},fx);
                    auto retain=std::make_unique<Copy>(clips,files,tails,dest,
                        "Retain tuned edges",allow,Copy::Changed{},fx);
                    Replace replace(std::move(remove),std::move(retain),"Retain tuned edges");
                    for(int cycle=0;cycle<32;++cycle)
                    {
                        if (!replace.tryExecute()) {expect(false); return;}
                        expect(!clips.getClip(oldId));
                        for (const auto& d:dest)
                        {
                            expect(clips.getClip(d.id)!=nullptr);
                            expect(tuning.matchesEditSnapshot(d.id,*tune));
                            auto pcm=files.getCachedAudioSnapshot(d.id);
                            expect(pcm && &pcm->getBufferRef()==&saved[0].audio->getBufferRef());
                        }
                        if (!replace.tryUndo()) {expect(false); return;}
                        expect(tuning.matchesEditSnapshot(oldId,*tune));
                        expect(clips.getClip(oldId)!=nullptr);
                        for (const auto& d:dest)
                            expect(!clips.getClip(d.id) && !tuning.hasEditingState(d.id));
                    }
                    expect(seed.tryUndo());
                }
                beginTest("Covered playlist replacement preserves both tuned takes and one undo step");
                {
                    using Copy = ArrangementEditor::ClipCheckedCopy;
                    using Delete = ArrangementEditor::ClipCheckedDelete;
                    using Replace = ArrangementEditor::ClipCheckedPlaylistReplace;
                    auto source=selection.originals[0];
                    const auto at=(int64_t)(juce::int64)source.state.getProperty("startPosition");
                    const juce::String oldId="covered-original", newId="covered-replacement";
                    ArrangementEditor::CheckedClipFx fx{nullptr,nullptr,nullptr,&tuning};
                    auto allow=[] { return true; };
                    auto validate=[](const DAW::ClipID&) { return true; };
                    Copy seed(clips,files,{source},{{oldId,"vocal-track","covered-take",at}},
                        "Seed target",allow,Copy::Changed{},fx);
                    expect(seed.tryExecute());
                    auto saved=ClipGlueTransaction::capture(clips,files,{oldId});
                    if(saved.size()!=1) { expect(false); return; }
                    auto tune=std::make_shared<apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot>();
                    expect(tuning.captureEditSnapshot(oldId,*tune));
                    saved[0].tuning=tune;
                    bool transferAllowed=true, removalAllowed=true;
                    auto remove=std::make_unique<Delete>(clips,files,saved,"Remove covered",
                        [&]{return removalAllowed;},validate,Delete::Changed{},fx);
                    auto copy=std::make_unique<Copy>(clips,files,
                        std::vector<Copy::Snapshot>{source},
                        std::vector<Copy::Destination>{{newId,"vocal-track","covered-take",at}},
                        "Copy to Playlist",[&]{return transferAllowed;},Copy::Changed{},fx);
                    const auto preflight=ArrangementEditor::playlistReplacementPreflight(clips,
                        ArrangementEditor::playlistOriginalSpans(saved),
                        ArrangementEditor::playlistCopySpans({source},{{newId,"vocal-track","covered-take",at}}),allow);
                    auto replacement=std::make_unique<Replace>(std::move(remove),std::move(copy),
                        "Copy to Playlist",Replace::Changed{},preflight);
                    auto* blocker=clips.createAudioClip("Unrelated late clip",juce::File());
                    if(!blocker) {expect(false); return;}
                    blocker->setTrackID("vocal-track");
                    blocker->setPlaylistId("covered-take");
                    blocker->setStartPosition(at+1);
                    blocker->setLength(1);
                    const auto blockerId=blocker->getID();
                    const auto* oldObject=clips.getClip(oldId);
                    expect(!replacement->tryExecute());
                    expect(clips.getClip(oldId)==oldObject && !clips.getClip(newId));
                    expect(tuning.matchesEditSnapshot(oldId,*tune));
                    expect(clips.getClip(blockerId)==blocker);
                    expect(clips.deleteClip(blockerId));
                    auto& h=DAW::CommandManager::getInstance();
                    h.clearHistory();
                    transferAllowed=false;
                    expect(!replacement->tryExecute());
                    expect(clips.getClip(oldId)!=nullptr && !clips.getClip(newId));
                    expect(tuning.matchesEditSnapshot(oldId,*tune));
                    transferAllowed=true;
                    expect(h.executeChecked(std::move(replacement)));
                    auto* late=clips.createAudioClip("Late undo collision",juce::File());
                    if(!late) {expect(false); return;}
                    late->setTrackID("vocal-track");
                    late->setPlaylistId("covered-take");
                    late->setStartPosition(at+1);
                    late->setLength(1);
                    const auto lateId=late->getID();
                    const auto* newObject=clips.getClip(newId);
                    expect(!h.undo());
                    expectEquals(h.getUndoCount(),1);
                    expect(clips.getClip(newId)==newObject && !clips.getClip(oldId));
                    expect(tuning.matchesEditSnapshot(newId,snapshots[0]));
                    expect(clips.deleteClip(lateId));
                    // Fail the second half of Undo after the new take was
                    // removed. Rollback must recreate it and retain history.
                    const auto appliedState=clips.getClip(newId)->getState().createCopy();
                    const auto appliedPcm=files.getCachedAudioSnapshot(newId);
                    const auto sourcePcm=files.getCachedAudioSnapshot(ids[0]);
                    if(!appliedPcm || !sourcePcm) {expect(false);return;}
                    removalAllowed=false;
                    expect(!h.undo());
                    expectEquals(h.getUndoCount(),1);
                    auto* rolledBack=clips.getClip(newId);
                    auto rolledPcm=files.getCachedAudioSnapshot(newId);
                    expect(rolledBack && rolledBack->getState().isEquivalentTo(appliedState));
                    expect(rolledPcm && &rolledPcm->getBufferRef()==&appliedPcm->getBufferRef());
                    expect(!clips.getClip(oldId));
                    expect(tuning.matchesEditSnapshot(newId,snapshots[0]));
                    expect(tuning.matchesEditSnapshot(ids[0],snapshots[0]));
                    auto untouchedPcm=files.getCachedAudioSnapshot(ids[0]);
                    expect(untouchedPcm && &untouchedPcm->getBufferRef()==&sourcePcm->getBufferRef());
                    removalAllowed=true;
                    for(int cycle=0;cycle<32;++cycle)
                    {
                        expectEquals(h.getUndoCount(),1);
                        expect(!clips.getClip(oldId) && clips.getClip(newId)!=nullptr);
                        expect(tuning.matchesEditSnapshot(newId,snapshots[0]));
                        expect(tuning.matchesEditSnapshot(ids[0],snapshots[0]));
                        expect(h.undo());
                        expectEquals(h.getUndoCount(),0);
                        auto* restored=clips.getClip(oldId);
                        expect(restored && restored->getState().isEquivalentTo(saved[0].state));
                        expect(!clips.getClip(newId) && !tuning.hasEditingState(newId));
                        expect(tuning.matchesEditSnapshot(oldId,*tune));
                        auto pcm=files.getCachedAudioSnapshot(oldId);
                        expect(pcm && &pcm->getBufferRef()==&saved[0].audio->getBufferRef());
                        expect(h.redo());
                    }
                    expect(h.undo());
                    h.clearHistory();
                    expect(seed.tryUndo());
                }
                beginTest("Cross-tool tuned Copy Move Promote Cut Paste Eraser Glue and Split share one reversible timeline");
                {
                    using Copy=ArrangementEditor::ClipCheckedCopy;
                    using Delete=ArrangementEditor::ClipCheckedDelete;
                    using Move=ArrangementEditor::ClipCheckedPlaylistMove;
                    using Replace=ArrangementEditor::ClipCheckedPlaylistReplace;
                    auto& h=DAW::CommandManager::getInstance();
                    h.clearHistory();
                    struct CleanupHistory { DAW::CommandManager& h; ~CleanupHistory(){h.clearHistory();} } cleanupHistory{h};
                    ArrangementEditor::CheckedClipFx fx{nullptr,nullptr,nullptr,&tuning};
                    auto allow=[] {return true;};
                    auto validate=[](const DAW::ClipID&) {return true;};
                    auto exists=[](const DAW::TrackID&,const juce::String&) {return true;};
                    const juce::String track="vocal-track", target="stress-target", alternate="stress-alternate";
                    const juce::String old="stress-old", take="stress-take", duplicate="stress-duplicate", pasted="stress-paste";
                    auto capture=[&](const DAW::ClipID& id)
                    {
                        auto result=ClipGlueTransaction::capture(clips,files,{id});
                        if (result.size()==1)
                        {
                            auto tune=std::make_shared<ApexTuneIntegrationCore::EditSnapshot>();
                            if (!tuning.captureEditSnapshot(id,*tune)) return std::vector<Copy::Snapshot>{};
                            result[0].tuning=tune;
                        }
                        return result;
                    };
                    const auto first=selection.originals[0], second=selection.originals[1];
                    const auto at=(int64_t)(juce::int64)first.state.getProperty("startPosition");
                    if (!h.executeChecked(std::make_unique<Copy>(clips,files,
                        std::vector<Copy::Snapshot>{first},std::vector<Copy::Destination>{{old,track,target,at}},
                        "Copy target",allow,Copy::Changed{},fx))) {expect(false); return;}
                    if (!h.executeChecked(std::make_unique<Copy>(clips,files,
                        std::vector<Copy::Snapshot>{second},std::vector<Copy::Destination>{{take,track,"stress-initial",at}},
                        "Copy alternate",allow,Copy::Changed{},fx))) {expect(false); return;}
                    if (!h.executeChecked(std::make_unique<Move>(clips,take,track,"stress-initial",alternate,
                        allow,exists))) {expect(false); return;}
                    const auto originalTarget=capture(old), originalTake=capture(take);
                    if(originalTarget.size()!=1 || originalTake.size()!=1) {expect(false); return;}
                    std::vector<Copy::Snapshot> pieces;
                    std::vector<Copy::Destination> dest;
                    const auto rate=first.audio->sampleRate;
                    if (!ArrangementEditor::planPlaylistReplacementTails(originalTake[0],at+30,at+70,rate,pieces,dest,true)
                        || dest.size()!=1) {expect(false); return;}
                    dest[0].playlist=target;
                    const auto promoted=dest[0].id;
                    if (!ArrangementEditor::planPlaylistReplacementTails(originalTarget[0],at+30,at+70,rate,pieces,dest)
                        || dest.size()!=3) {expect(false); return;}
                    auto preflight=ArrangementEditor::playlistReplacementPreflight(clips,
                        ArrangementEditor::playlistOriginalSpans(originalTarget),
                        ArrangementEditor::playlistCopySpans(pieces,dest),allow);
                    auto remove=std::make_unique<Delete>(clips,files,originalTarget,"Remove target",
                        allow,validate,Delete::Changed{},fx);
                    auto copy=std::make_unique<Copy>(clips,files,pieces,dest,"Promote selection",allow,Copy::Changed{},fx);
                    if (!h.executeChecked(std::make_unique<Replace>(std::move(remove),std::move(copy),
                        "Promote selection",Replace::Changed{},preflight))) {expect(false); return;}
                    auto phrase=capture(promoted);
                    if(phrase.size()!=1) {expect(false); return;}
                    if (!h.executeChecked(std::make_unique<Copy>(clips,files,phrase,
                        std::vector<Copy::Destination>{{duplicate,track,"stress-edits",at+200}},
                        "Duplicate phrase",allow,Copy::Changed{},fx))) {expect(false); return;}
                    auto cut=capture(duplicate);
                    if(cut.size()!=1) {expect(false); return;}
                    if (!h.executeChecked(std::make_unique<Delete>(clips,files,cut,"Cut",
                        allow,validate,Delete::Changed{},fx))) {expect(false); return;}
                    if (!h.executeChecked(std::make_unique<Copy>(clips,files,cut,
                        std::vector<Copy::Destination>{{pasted,track,"stress-edits",at+400}},
                        "Paste",allow,Copy::Changed{},fx))) {expect(false); return;}
                    auto erase=capture(pasted);
                    if(erase.size()!=1) {expect(false); return;}
                    if (!h.executeChecked(std::make_unique<Delete>(clips,files,erase,"Eraser",
                        allow,validate,Delete::Changed{},fx))) {expect(false); return;}
                    std::vector<DAW::ClipID> compIds;
                    for(const auto& d:dest) compIds.push_back(d.id);
                    auto comp=preflightSelection(clips,files,compIds,
                        [](const DAW::ClipID&){return false;},hasTune,&automation,&plugins,100000,&tuning);
                    if(!comp.valid()) {expect(false,comp.error); return;}
                    auto compJob=renderStaticSelection(comp,rate,dir.getChildFile("playlist-stress-glue.wav"));
                    if(!compJob.valid()) {expect(false,compJob.error); return;}
                    auto tx=std::make_unique<ClipGlueTransaction>(clips,files,comp.originals,
                        compJob.staged,compJob.prepared,&tuning);
                    const auto gluedId=tx->mergedId();
                    if(!h.executeChecked(std::make_unique<GlueHistoryCommand>(std::move(tx),allow)))
                        {expect(false); return;}
                    // Exercise the production Split entry point, not a simulated
                    // pair of copy commands. Its undo adapter shares this stack.
                    juce::ScopedJuceInitialiser_GUI gui;
                    ArrangementEditor::ArrangementViewCore blade;
                    blade.setAudioEngineBridge(&clips,&files,nullptr,rate);
                    blade.glueHasVocalTuneState=hasTune;
                    blade.glueTransportStopped=allow;
                    blade.glueProjectFile=[&]{return dir.getChildFile("stress.apex");};
                    ArrangementEditor::ArrangementClipModel model;
                    model.id=juce::Uuid();
                    auto* liveGlue=dynamic_cast<DAW::AudioClip*>(clips.getClip(gluedId));
                    if(!liveGlue) {expect(false); return;}
                    model.startTime=double(liveGlue->getStartPosition())/rate;
                    model.length=double(liveGlue->getLength())/rate;
                    model.sourceOffset=0.0;
                    model.sourceStartSample=0;
                    model.sourceEndSample=liveGlue->getLength();
                    model.sourceTotalSamples=liveGlue->getLength();
                    model.sourceSampleRate=rate;
                    model.sourcePath=liveGlue->getSourceFile().getFullPathName().toStdString();
                    model.bakedStereoMix=true;
                    // A default-constructed JUCE Uuid is random, not null.
                    // Merely mirroring a clip must never activate audition or
                    // rewrite the canonical Glue result.
                    const auto originalGlueState=liveGlue->getState().createCopy();
                    const bool originallyMuted=liveGlue->isMuted();
                    blade.addOrUpdateEngineClipModel(model,gluedId);
                    expect(!blade.isClipSoloedByEngineId(gluedId));
                    expect(liveGlue->getState().isEquivalentTo(originalGlueState),
                        "Mirroring Glue must not mutate engine state");
                    const auto cutAt=liveGlue->getStartPosition()+50;
                    blade.performSplit(model,double(cutAt)/rate);
                    DAW::ClipID rightId;
                    for(const auto& mapping:blade.m_uuidToEngineId)
                        if(mapping.second!=gluedId) rightId=mapping.second;
                    if(rightId.isEmpty() || h.getUndoCount()!=10) {expect(false,"Production Split failed"); return;}
                    // History retains callbacks into blade; clear before blade is destroyed.
                    struct BladeHistoryGuard { DAW::CommandManager& h; ~BladeHistoryGuard(){h.clearHistory();} } bladeGuard{h};
                    for (int cycle=0;cycle<32;++cycle)
                    {
                        expectEquals(h.getUndoCount(),10);
                        const auto* left=dynamic_cast<const DAW::AudioClip*>(clips.getClip(gluedId));
                        const auto* right=dynamic_cast<const DAW::AudioClip*>(clips.getClip(rightId));
                        if(!left || !right) {expect(false); return;}
                        expectEquals((int)left->getEndPosition(),(int)cutAt);
                        expectEquals((int)right->getStartPosition(),(int)cutAt);
                        expectEquals((int)left->getSourceEndSample(),50);
                        expectEquals((int)right->getSourceStartSample(),50);
                        expectEquals(left->getPlaylistId(),target);
                        expectEquals(right->getPlaylistId(),target);
                        expect(left->isMuted()==originallyMuted && right->isMuted()==originallyMuted,
                            "Split must not introduce phantom audition mute");
                        expect(!blade.isClipSoloedByEngineId(gluedId) && !blade.isClipSoloedByEngineId(rightId));
                        auto lpcm=files.getCachedAudioSnapshot(gluedId);
                        auto rpcm=files.getCachedAudioSnapshot(rightId);
                        expect(lpcm && rpcm && &lpcm->getBufferRef()==&rpcm->getBufferRef());
                        if(!h.undo()) {expect(false,"Split undo failed"); return;}
                        expect(!clips.getClip(rightId) && !files.getCachedAudioSnapshot(rightId));
                        expectEquals(h.getUndoCount(),9);
                        const auto glued=files.getCachedAudioSnapshot(gluedId);
                        expect(glued && clips.getClip(gluedId));
                        if(glued)
                        {
                            const auto& expected=compJob.prepared.decodedSource->getBufferRef();
                            const auto& actual=glued->getBufferRef();
                            expectEquals(actual.getNumSamples(),expected.getNumSamples());
                            if(actual.getNumSamples()==expected.getNumSamples())
                                for(int ch=0;ch<actual.getNumChannels();++ch)
                                    for(int n=0;n<actual.getNumSamples();++n)
                                        expectEquals(actual.getSample(ch,n),expected.getSample(ch,n));
                        }
                        for(const auto& d:dest) expect(!clips.getClip(d.id));
                        if(!h.undo()) {expect(false,"Glue undo failed"); return;}
                        expect(!clips.getClip(gluedId));
                        expectEquals(h.getUndoCount(),8);
                        expect(!clips.getClip(old) && !clips.getClip(duplicate) && !clips.getClip(pasted));
                        expect(fx.matches(originalTake[0]));
                        for(size_t i=0;i<dest.size();++i)
                        {
                            const auto actual=capture(dest[i].id);
                            expectEquals((int)actual.size(),1);
                            if(actual.size()==1)
                            {
                                expect(&actual[0].audio->getBufferRef()==&pieces[i].audio->getBufferRef());
                                expect(actual[0].tuning->render.audio==pieces[i].tuning->render.audio);
                                expectEquals((int)clips.getClip(dest[i].id)->getStartPosition(),(int)dest[i].start);
                            }
                        }
                        for(int i=0;i<8;++i) if(!h.undo()) {expect(false,"Cross-tool undo failed"); return;}
                        expectEquals(h.getUndoCount(),0);
                        expectEquals(h.getRedoCount(),10);
                        for (const auto& d:dest)
                            expect(!clips.getClip(d.id) && !files.getCachedAudioSnapshot(d.id) && !tuning.hasEditingState(d.id));
                        expect(!clips.getClip(old) && !clips.getClip(take));
                        for(size_t i=0;i<ids.size();++i)
                            expect(tuning.matchesEditSnapshot(ids[i],snapshots[i]));
                        if(cycle<31)
                            for(int i=0;i<10;++i) if(!h.redo()) {expect(false,"Cross-tool redo failed"); return;}
                    }
                }
                beginTest("Cross-tool tuned Glue, Duplicate, Eraser, Cut and Paste share checked history");
                using Copy = ArrangementEditor::ClipCheckedCopy;
                using Delete = ArrangementEditor::ClipCheckedDelete;
                auto& history = DAW::CommandManager::getInstance();
                history.clearHistory();
                struct ResetHistory { DAW::CommandManager& h; ~ResetHistory(){h.clearHistory();} } reset{history};
                ArrangementEditor::CheckedClipFx attachments{nullptr,nullptr,nullptr,&tuning};
                auto allow=[] { return true; };
                auto validate=[](const DAW::ClipID&) { return true; };
                const juce::String duplicate="cross-tool-duplicate", pasted="cross-tool-paste";
                for (int cycle=0;cycle<32;++cycle)
                {
                    history.clearHistory();
                    auto merged = std::make_unique<ClipGlueTransaction>(clips,files,selection.originals,
                        tunedJob.staged,tunedJob.prepared,&tuning);
                    const auto mergedId=merged->mergedId();
                    expect(history.executeChecked(std::make_unique<GlueHistoryCommand>(
                        std::move(merged),allow)));
                    auto mergedSnapshot=ClipGlueTransaction::capture(clips,files,{mergedId});
                    expectEquals(int(mergedSnapshot.size()),1);
                    if(mergedSnapshot.size()!=1) return;
                    auto baked=files.getCachedAudioSnapshot(mergedId);
                    expect(baked!=nullptr);
                    expect(history.executeChecked(std::make_unique<Copy>(clips,files,mergedSnapshot,
                        std::vector<Copy::Destination>{{duplicate,"vocal-track","main",2500}},
                        "Duplicate",allow,Copy::Changed{},attachments)));
                    auto dup=ClipGlueTransaction::capture(clips,files,{duplicate});
                    expectEquals(int(dup.size()),1);
                    if(dup.size()!=1) return;
                    expect(history.executeChecked(std::make_unique<Delete>(clips,files,dup,
                        "Eraser",allow,validate,Delete::Changed{},attachments)));
                    expect(history.executeChecked(std::make_unique<Delete>(clips,files,mergedSnapshot,
                        "Cut",allow,validate,Delete::Changed{},attachments)));
                    expect(tuning.restoreEditSnapshot(pasted,snapshots[0]));
                    expect(!history.executeChecked(std::make_unique<Copy>(clips,files,mergedSnapshot,
                        std::vector<Copy::Destination>{{pasted,"vocal-track","main",3500}},
                        "Paste",allow,Copy::Changed{},attachments)));
                    expect(tuning.matchesEditSnapshot(pasted,snapshots[0]));
                    tuning.onClipDeleted(pasted);
                    expect(history.executeChecked(std::make_unique<Copy>(clips,files,mergedSnapshot,
                        std::vector<Copy::Destination>{{pasted,"vocal-track","main",3500}},
                        "Paste",allow,Copy::Changed{},attachments)));
                    expectEquals(history.getUndoCount(),5);
                    expect(history.undo()); // paste
                    expect(tuning.restoreEditSnapshot(mergedId,snapshots[0]));
                    expect(!history.undo()); // cut: orphaned tuning must survive
                    expectEquals(history.getUndoCount(),4);
                    expect(tuning.matchesEditSnapshot(mergedId,snapshots[0]));
                    tuning.onClipDeleted(mergedId);
                    expect(history.undo()); // cut
                    expect(history.undo()); // eraser
                    expect(history.undo()); // duplicate
                    expect(history.undo()); // glue
                    expectEquals(history.getRedoCount(),5);
                    for(std::size_t i=0;i<ids.size();++i)
                        expect(tuning.matchesEditSnapshot(ids[i],snapshots[i]));
                    auto* blocker=clips.createAudioClip("Gap blocker",juce::File());
                    expect(blocker!=nullptr);
                    if(!blocker) return;
                    blocker->setTrackID("vocal-track");
                    blocker->setPlaylistId("main");
                    blocker->setStartPosition(1150);
                    blocker->setLength(20);
                    const auto blockerId=blocker->getID();
                    expect(!history.redo());
                    expectEquals(history.getRedoCount(),5);
                    clips.deleteClip(blockerId);
                    for(int i=0;i<5;++i) expect(history.redo());
                    auto finalAudio=files.getCachedAudioSnapshot(pasted);
                    expect(finalAudio && baked && &finalAudio->getBufferRef()==&baked->getBufferRef());
                    for(int i=0;i<5;++i) expect(history.undo());
                    expectEquals(history.getUndoCount(),0);
                    for(std::size_t i=0;i<ids.size();++i)
                    {
                        expect(clips.getClip(ids[i])!=nullptr);
                        expect(tuning.matchesEditSnapshot(ids[i],snapshots[i]));
                    }
                }
                history.clearHistory();
            }
        }
        auto* pitchClip = dynamic_cast<DAW::AudioClip*>(clips.getClip(ids[0]));
        expect(pitchClip != nullptr);
        if (!pitchClip) return;
        pitchClip->setPitchTargetSemitones(3.f);
        const auto refusedJob = dir.getChildFile("unsupported.wav");
        expect(!renderStaticSelection(preflight(),48000.0,refusedJob).valid());
        expect(!refusedJob.exists());
        pitchClip->setPitchTargetSemitones(0.f);
        beginTest("Real engine clips, stable IDs and exact undo/redo");
        const auto original = ClipGlueTransaction::capture(clips, files, ids);
        expectEquals(static_cast<int>(original.size()), 4);
        if (original.size() != 4) return;

        beginTest("Checked Cut/Delete -> Undo preserves Glue source identities and cached audio");
        bool permitted = true;
        bool protectedClip = false;
        ArrangementEditor::ClipCheckedDelete deletion(clips,files,original,"Cut Clips",
            [&]{ return permitted; }, [&](const DAW::ClipID& id){ return !protectedClip || id != ids[1]; });
        protectedClip = true;
        expect(!deletion.tryExecute());
        for (const auto& id : ids) expect(clips.getClip(id) != nullptr);
        protectedClip = false;
        for (int cycle=0;cycle<32;++cycle)
        {
            expect(deletion.tryExecute());
            for (const auto& id : ids)
            {
                expect(clips.getClip(id) == nullptr);
                expect(!files.getCachedAudioSnapshot(id));
            }
            permitted = false;
            expect(!deletion.tryUndo());
            permitted = true;
            expect(deletion.tryUndo());
            for (const auto& entry : original)
            {
                auto* restored = clips.getClip(entry.id);
                auto cache = files.getCachedAudioSnapshot(entry.id);
                expect(restored != nullptr && cache != nullptr);
                if (restored && cache)
                {
                    expect(restored->getState().isEquivalentTo(entry.state));
                    expect(&cache->getBufferRef() == &entry.audio->getBufferRef());
                }
            }
        }
        expect(preflight().valid(), "Restored selection remains eligible for Glue");

        beginTest("Checked FX Cut/Undo and Copy/Undo preserve chain identity and opaque state");
        {
            juce::AudioPluginFormatManager formats;
            plugins.prepare(48000.0,256);
            DAW::ClipRegionPluginCore::EntryStateSnapshot fx;
            fx.instanceId=ids[0]+"_clipfx_fixture";
            fx.description.name="Unavailable fixture";
            fx.description.pluginFormatName="Unavailable";
            fx.description.fileOrIdentifier="fixture";
            fx.unresolved=true;
            fx.bypassed=true;
            const unsigned char bytes[]{3,1,4,1,5,9};
            fx.state=juce::MemoryBlock(bytes,sizeof(bytes));
            expect(plugins.restoreClipState(ids[0],{fx},formats));
            auto attached=original;
            attached[0].fx=std::make_shared<const DAW::ClipRegionPluginCore::ClipStateSnapshot>(
                plugins.captureClipState(ids[0]));
            ArrangementEditor::CheckedClipFx fxAccess{&plugins,&formats};
            ArrangementEditor::ClipCheckedDelete cutFx(clips,files,attached,"Cut Clips",
                []{return true;},[](const DAW::ClipID&){return true;},{},fxAccess);
            using FxCopy=ArrangementEditor::ClipCheckedCopy;
            std::vector<FxCopy::Destination> targets;
            for(size_t i=0;i<attached.size();++i)
                targets.push_back({juce::Uuid().toString(),"vocal-track","main",6000+static_cast<int64_t>(i)*250});
            FxCopy pasteFx(clips,files,attached,targets,"Paste Clips",[]{return true;},{},fxAccess);
            for(int cycle=0;cycle<16;++cycle)
            {
                expect(cutFx.tryExecute());
                expect(!plugins.hasPluginsForClip(ids[0]));
                expect(pasteFx.tryExecute());
                auto cloned=plugins.captureClipState(targets[0].id);
                expect(cloned.size()==1);
                if(cloned.size()==1)
                {
                    expect(cloned[0].instanceId!=fx.instanceId);
                    expect(cloned[0].state==fx.state && cloned[0].bypassed && cloned[0].unresolved);
                }
                expect(pasteFx.tryUndo());
                expect(!plugins.hasPluginsForClip(targets[0].id));
                expect(cutFx.tryUndo());
                auto restored=plugins.captureClipState(ids[0]);
                expect(restored.size()==1 && restored[0].instanceId==fx.instanceId
                    && restored[0].state==fx.state);
            }
            plugins.removeAllEntriesForClip(ids[0]);
        }


        beginTest("Clipboard snapshot -> paste -> undo/redo preserves exact source state and cache");
        using Copy = ArrangementEditor::ClipCheckedCopy;
        std::vector<Copy::Destination> destinations;
        for (size_t i=0;i<original.size();++i)
            destinations.push_back({juce::Uuid().toString(),"vocal-track","main",
                4000+static_cast<int64_t>(i)*250});
        Copy copy(clips,files,original,destinations,"Paste Clips",[&]{return permitted;});
        for(int cycle=0;cycle<32;++cycle)
        {
            permitted=false;
            expect(!copy.tryExecute());
            permitted=true;
            expect(copy.tryExecute());
            for(size_t i=0;i<destinations.size();++i)
            {
                auto* pasted=clips.getClip(destinations[i].id);
                auto cache=files.getCachedAudioSnapshot(destinations[i].id);
                expect(pasted!=nullptr && cache!=nullptr);
                if(pasted && cache)
                {
                    auto expected=original[i].state.createCopy();
                    expected.setProperty("id",destinations[i].id,nullptr);
                    expected.setProperty("trackID",destinations[i].track,nullptr);
                    expected.setProperty("playlistId",destinations[i].playlist,nullptr);
                    expected.setProperty("startPosition",(juce::int64)destinations[i].start,nullptr);
                    expected.setProperty("selected",true,nullptr);
                    expect(pasted->getState().isEquivalentTo(expected));
                    expect(&cache->getBufferRef()==&original[i].audio->getBufferRef());
                }
            }
            expect(copy.tryUndo());
            for(const auto& d:destinations)
            {
                expect(clips.getClip(d.id)==nullptr);
                expect(!files.getCachedAudioSnapshot(d.id));
            }
        }
        expect(preflight().valid());


        const auto staged = stageAudio(input, 48000.0, dir.getChildFile("consolidated.wav"));
        expect(staged.success, staged.error);
        if (!staged.success) return;
        auto prepared = files.prepareAudioFile(staged.file);
        expect(prepared.result.success);
        if (!prepared.result.success) return;

        beginTest("Dry Glue rejects captured Vocal Tune even when a caller bypasses preflight");
        auto tuneSelection = preflight();
        expect(tuneSelection.valid());
        if (!tuneSelection.valid()) return;
        using Tune = apex::vocaltune::ApexTuneIntegrationCore;
        auto tune = std::make_shared<Tune::EditSnapshot>();
        tune->state.clipId = ids[1];
        tune->state.analyzed = true;
        tune->state.renderVersion = 1;
        tune->render = {std::make_shared<const std::vector<float>>(200, 0.5f), 48000.0};
        tune->cachedRenderVersion = 1;
        tuneSelection.originals[1].tuning = tune;
        const auto protectedFile = dir.getChildFile("must-not-render-tune.wav");
        for (int attempt = 0; attempt < 32; ++attempt)
        {
            expect(!renderStaticSelection(tuneSelection, 48000.0, protectedFile).valid());
            expect(!protectedFile.exists());
            ClipGlueTransaction rejected(clips, files, tuneSelection.originals, staged, prepared);
            expect(!rejected.ready());
            expect(!rejected.apply());
            expect(!rejected.undo());
            expect(clips.getClip(rejected.mergedId()) == nullptr);
            for (const auto& saved : original)
            {
                const auto* current = clips.getClip(saved.id);
                expect(current != nullptr && current->getState().isEquivalentTo(saved.state));
                auto cached = files.getCachedAudioSnapshot(saved.id);
                expect(cached && &cached->getBufferRef() == &saved.audio->getBufferRef());
            }
        }

        ClipGlueTransaction tx(clips, files, original, staged, prepared);
        expect(tx.ready());
        if (!tx.ready()) return;
        auto* edited = clips.getClip(ids[1]);
        edited->setStartPosition(9999);
        expect(!tx.apply(), "A stale offline render may not delete edited clips");
        expect(clips.getClip(tx.mergedId()) == nullptr);
        for (const auto& id : ids) expect(clips.getClip(id) != nullptr);
        edited->setStartPosition(1250);

        for (int cycle = 0; cycle < 32; ++cycle)
        {
            expect(tx.apply());
            if (!tx.isApplied()) return;
            auto* merged = dynamic_cast<DAW::AudioClip*>(clips.getClip(tx.mergedId()));
            expect(merged != nullptr);
            if (!merged) return;
            expect(merged->getStartPosition() == 1000 && merged->getLength() == 850);
            expect(merged->hasBakedStereoMix());
            DAW::AudioClip reloaded("reload", "Reload");
            reloaded.restoreState(merged->getState());
            expect(reloaded.hasBakedStereoMix(), "Baked playback survives project reload");
            auto legacy = merged->getState().createCopy();
            legacy.removeProperty("bakedStereoMix", nullptr);
            reloaded.restoreState(legacy);
            expect(!reloaded.hasBakedStereoMix(), "Old projects retain ordinary pan law");
            expect(merged->getSourceOffset() == 0 && merged->getSourceEndSample() == 850);
            expectEquals(merged->getTrackID(), juce::String("vocal-track"));
            for (const auto& id : ids)
            {
                expect(clips.getClip(id) == nullptr);
                expect(!files.getCachedAudioSnapshot(id));
            }
            auto mergedAudio = files.getCachedAudioSnapshot(tx.mergedId());
            expect(mergedAudio != nullptr);
            if (!mergedAudio) return;
            bool audioCorrect = true;
            const auto& buf = mergedAudio->getBufferRef();
            for (int s = 0; s < 850; ++s)
            {
                const int i = s / 250, local = s % 250;
                const float expected = local < 100
                    ? original[static_cast<std::size_t>(i)].audio->getBufferRef().getSample(0, 25 + i + local)
                    : 0.0f;
                audioCorrect = audioCorrect && buf.getSample(0, s) == expected;
            }
            expect(audioCorrect);
            expect(tx.undo());
            expect(!tx.isApplied());
            if (tx.isApplied()) return;
            expect(clips.getClip(tx.mergedId()) == nullptr);
            expect(!files.getCachedAudioSnapshot(tx.mergedId()));
            for (const auto& o : original)
            {
                auto* restored = clips.getClip(o.id);
                expect(restored != nullptr);
                if (!restored) return;
                expect(restored->getState().isEquivalentTo(o.state));
                auto cache = files.getCachedAudioSnapshot(o.id);
                expect(cache && &cache->getBufferRef() == &o.audio->getBufferRef());
            }
        }
        expect(staged.file.existsAsFile(), "Redo must retain its verified render on disk");

        beginTest("Unified history rejects blocked Glue and retains failed undo/redo entries");
        auto& history = DAW::CommandManager::getInstance();
        history.clearHistory();
        struct HistoryCleanup { DAW::CommandManager& h; ~HistoryCleanup() { h.clearHistory(); } } historyCleanup{history};
        bool allow = false;
        int notifications = 0;
        auto makeCommand = [&]()
        {
            auto transaction = std::make_unique<ClipGlueTransaction>(clips, files, original, staged, prepared);
            return std::make_unique<GlueHistoryCommand>(std::move(transaction),
                [&] { return allow; }, [&](bool, const DAW::ClipID&) { ++notifications; });
        };
        expect(!history.executeChecked(makeCommand()));
        expectEquals(history.getUndoCount(), 0);
        expectEquals(history.getRedoCount(), 0);
        expectEquals(notifications, 0);
        allow = true;
        expect(history.executeChecked(makeCommand()));
        expectEquals(history.getUndoCount(), 1);
        expectEquals(notifications, 1);
        allow = false;
        expect(!history.undo());
        expectEquals(history.getUndoCount(), 1);
        expectEquals(history.getRedoCount(), 0);
        expectEquals(notifications, 1);
        allow = true;
        expect(history.undo());
        expectEquals(history.getRedoCount(), 1);
        allow = false;
        expect(!history.redo());
        expectEquals(history.getUndoCount(), 0);
        expectEquals(history.getRedoCount(), 1);
        allow = true;
        expect(history.redo());
        expect(history.undo());
        expectEquals(notifications, 4);
        for (const auto& id : ids) expect(clips.getClip(id) != nullptr);

        beginTest("Checked arrangement Split history retains entries while a fragment is protected");
        history.clearHistory();
        ArrangementEditor::ArrangementUndoCore arrangementHistory;
        bool protectedFragment = false;
        bool splitApplied = true;
        int appliedCount = 0, undoneCount = 0;
        arrangementHistory.executeCommand(
            std::make_unique<ArrangementEditor::CheckedLambdaArrangementCommand>("Split Clip",
                [&] { if (protectedFragment || splitApplied) return false;
                      splitApplied = true; ++appliedCount; return true; },
                [&] { if (protectedFragment || !splitApplied) return false;
                      splitApplied = false; ++undoneCount; return true; }, true));
        expectEquals(history.getUndoCount(), 1);
        expectEquals(appliedCount, 0);
        for (int cycle = 0; cycle < 32; ++cycle)
        {
            protectedFragment = true;
            expect(!arrangementHistory.undo());
            expect(splitApplied);
            expectEquals(history.getUndoCount(), 1);
            expectEquals(history.getRedoCount(), 0);
            protectedFragment = false;
            expect(arrangementHistory.undo());
            expect(!splitApplied);
            protectedFragment = true;
            expect(!arrangementHistory.redo());
            expect(!splitApplied);
            expectEquals(history.getUndoCount(), 0);
            expectEquals(history.getRedoCount(), 1);
            protectedFragment = false;
            expect(arrangementHistory.redo());
            expect(splitApplied);
        }
        expectEquals(appliedCount, 32);
        expectEquals(undoneCount, 32);
        history.clearHistory();

    }
};
static GlueTransactionTests glueTransactionTests;

class GlueStaticDspTests final : public juce::UnitTest
{
public:
    GlueStaticDspTests() : juce::UnitTest("glue.static-dsp.v1", "APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor::GlueRender;
        beginTest("Tuned Split to Glue null test with harmonic signal, transients and independent blocks");
        constexpr int frames=2048, first=37;
        for(double rate:{44100.0,48000.0,96000.0})
            for(bool reverse:{false,true})
                for(int cut:{97,255,511,1024,1777})
                    for(int shape:{0,1,2,3})
                    {
                        auto dry=std::make_shared<DAW::AudioFileManager::CachedAudio>();
                        dry->sampleRate=rate;
                        dry->buffer.setSize(2,frames+first+16);
                        dry->buffer.clear();
                        auto signal=std::make_shared<std::vector<float>>(frames+first+16);
                        for(int i=0;i<int(signal->size());++i)
                        {
                            const double t=double(i)/rate;
                            const double phase=2.0*juce::MathConstants<double>::pi*220.0*t+0.2*std::sin(35.0*t);
                            (*signal)[i]=float(0.22*std::sin(phase)+0.11*std::sin(2*phase)
                                +0.05*std::sin(3*phase)+(i%251==0?0.15:0.0));
                        }
                        DAW::AudioClip original("null-whole","Original");
                        original.setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                        original.setPreserveFormants(false);
                        original.setLength(frames);
                        original.setSourceOffset(first);
                        original.setSourceStartSample(first);
                        original.setSourceEndSample(first+frames);
                        original.setReversed(reverse);
                        original.setGain(0.73f);
                        original.setClipPan(0.35f);
                        original.setFadeInLength(64);
                        original.setFadeOutLength(128);
                        original.setFadeInCurve(shape);
                        original.setFadeOutCurve(shape);
                        DAW::AudioClip left("null-left","Left"), right("null-right","Right");
                        left.restoreState(original.getState());
                        right.restoreState(original.getState());
                        left.setLength(cut);
                        right.setLength(frames-cut);
                        left.setFadeOutLength(0);
                        right.setFadeInLength(0);
                        const int boundary=reverse?first+frames-cut:first+cut;
                        left.setSourceOffset(reverse?boundary:first);
                        left.setSourceStartSample(reverse?boundary:first);
                        left.setSourceEndSample(reverse?first+frames:boundary);
                        right.setSourceOffset(reverse?first:boundary);
                        right.setSourceStartSample(reverse?first:boundary);
                        right.setSourceEndSample(reverse?boundary:first+frames);
                        StaticClipDsp whole, a, b;
                        if(!whole.prepare(original,dry,rate,0.73f,signal)
                            || !a.prepare(left,dry,rate,0.73f,signal)
                            || !b.prepare(right,dry,rate,0.73f,signal))
                        { expect(false,"Tuned identity render preparation failed"); continue; }
                        juce::AudioBuffer<float> reference(2,frames), joined(2,frames), block(2,113);
                        if(!whole.renderNext(reference,frames)) {expect(false);continue;}
                        bool rendered=true;
                        for(int pos=0;pos<frames;)
                        {
                            const bool isLeft=pos<cut;
                            const int n=std::min(113,(isLeft?cut:frames)-pos);
                            if(!(isLeft?a:b).renderNext(block,n)){rendered=false;break;}
                            for(int ch=0;ch<2;++ch) joined.copyFrom(ch,pos,block,ch,0,n);
                            pos+=n;
                        }
                        expect(rendered);
                        if(!rendered)continue;
                        double maxNull=0.0,energy=0.0,maxDeltaError=0.0;
                        for(int ch=0;ch<2;++ch)
                            for(int i=0;i<frames;++i)
                            {
                                const double diff=double(joined.getSample(ch,i))-reference.getSample(ch,i);
                                maxNull=std::max(maxNull,std::abs(diff));
                                energy+=diff*diff;
                                if(i>0)
                                {
                                    const double d=double(joined.getSample(ch,i))-joined.getSample(ch,i-1);
                                    const double ref=double(reference.getSample(ch,i))-reference.getSample(ch,i-1);
                                    maxDeltaError=std::max(maxDeltaError,std::abs(d-ref));
                                }
                            }
                        expect(maxNull==0.0,"Split adds no PCM error");
                        expect(energy==0.0,"Null residual is exactly silent");
                        expect(maxDeltaError==0.0,"Split adds no sample-edge discontinuity");
                    }

        for (double rate : {44100.0, 48000.0, 96000.0})
            for (bool reversed : {false,true})
                for (bool muted : {false,true})
                    for (float pan : {-1.0f,0.0f,0.65f,1.0f})
                    {
                        beginTest("Static DSP reference, arbitrary block partition and source bounds");
                        auto source = std::make_shared<DAW::AudioFileManager::CachedAudio>();
                        source->sampleRate = 48000.0;
                        source->buffer.setSize(2, 2048);
                        for (int ch=0;ch<2;++ch)
                            for(int s=0;s<2048;++s)
                                source->buffer.setSample(ch,s,float((s+ch*17)%97-48)/128.0f);
                        DAW::AudioClip clip("glue-dsp","Vocal");
                        clip.setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                        clip.setPreserveFormants(false);
                        clip.setTimeStretch(1.f);
                        clip.setLength(1000);
                        clip.setSourceOffset(70);
                        clip.setSourceStartSample(90);
                        clip.setSourceEndSample(1990);
                        clip.setGain(0.73f);
                        clip.setClipPan(pan);
                        clip.setFadeInLength(111);
                        clip.setFadeOutLength(173);
                        clip.setFadeInCurve(2);
                        clip.setFadeOutCurve(3);
                        clip.setReversed(reversed);
                        clip.setMuted(muted);
                        StaticClipDsp full, chunked;
                        expect(full.prepare(clip,source,rate,0.f));
                        expect(chunked.prepare(clip,source,rate,0.f));
                        juce::AudioBuffer<float> entire(2,1000), block(2,97);
                        if (!full.renderNext(entire,1000)) { expect(false); continue; }
                        bool equal=true;
                        for(int pos=0;pos<1000;pos+=97)
                        {
                            const int n=std::min(97,1000-pos);
                            if(!chunked.renderNext(block,n)) { equal=false; break; }
                            for(int ch=0;ch<2;++ch)
                                for(int s=0;s<n;++s)
                                    equal=equal && block.getSample(ch,s)==entire.getSample(ch,pos+s);
                        }
                        expect(equal,"DSP must not change at block boundaries");
                        const float angle=(pan+1.f)*0.25f*juce::MathConstants<float>::pi;
                        float gain=0.f;
                        const float coeff=float(1.-std::exp(-1./(rate*0.010)));
                        for(int s=0;s<1000;++s)
                        {
                            gain+=(0.73f-gain)*coeff;
                            if(std::abs(gain-0.73f)<0.0001f)gain=0.73f;
                            float fade=1.f;
                            if(s<111){ const float x=float(s)/111.f;fade*=1.f-(1.f-x)*(1.f-x); }
                            if(s>=827){const float x=1.f-float(s-827)/173.f;fade*=x*x*(3.f-2.f*x);}
                            const auto delta=static_cast<int>(std::llround(double(s)*48000.0/rate));
                            const auto index=reversed?1989-delta:90+delta;
                            for(int ch=0;ch<2;++ch)
                            {
                                const float expected=muted?0.f:
                                    (source->buffer.getSample(ch,index)*gain*(ch==0?std::cos(angle):std::sin(angle)))*fade;
                                equal=equal && std::abs(entire.getSample(ch,s)-expected)<1.e-6f;
                            }
                        }
                        expect(equal,"Static gain, fades, pan, reverse and rate mapping match reference");
                        expect(!chunked.renderNext(block,1));
                        // Re-gluing a baked clip must never attenuate its center again.
                        clip.setBakedStereoMix(true);
                        clip.setClipPan(0.f);
                        clip.setGain(1.f);
                        clip.setFadeInLength(0);
                        clip.setFadeOutLength(0);
                        clip.setMuted(false);
                        clip.setReversed(false);
                        expect(full.prepare(clip,source,rate,1.f));
                        expect(full.renderNext(entire,1000));
                        bool unity = true;
                        for (int ch=0;ch<2;++ch)
                            for (int s=0;s<1000;++s)
                                unity = unity && entire.getSample(ch,s)==source->buffer.getSample(ch,
                                    90+static_cast<int>(std::llround(double(s)*48000.0/rate)));
                        expect(unity,"Already rendered stereo at unity must be sample exact");
                        clip.setPitchTargetSemitones(3.f);
                        expect(!full.prepare(clip,source,rate,0.f),"Pitch DSP must not silently use identity renderer");
                    }
    }
};
static GlueStaticDspTests glueStaticDspTests;
