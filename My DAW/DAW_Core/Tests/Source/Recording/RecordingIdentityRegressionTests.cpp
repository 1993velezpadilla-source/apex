#include <JuceHeader.h>
#include "../../../Source/ClipCore/Clip.h"
#include "../../../Source/CommandCore/RecordCommands.h"
#include "../../../Source/RecordingCore/RecordingClipFinalizerCore.h"
#include "../../../Source/RecordingCore/LoopPlaylistTakePlanCore.h"
#include "../../../Source/RecordingCore/LoopPlaylistTakeFinalizerCore.h"
#include <set>

class RecordingIdentityRegressionTests final : public juce::UnitTest
{
public:
    RecordingIdentityRegressionTests()
        : juce::UnitTest ("recording.reload-clip-identity.v1", "APEX.Recording") {}

    void runTest() override
    {
        beginTest ("recording after restore cannot reuse the imported beat ID");

        DAW::ClipManager clips;

        const auto idProbe = DAW::IDGenerator::generateClipID();
        const auto probeSuffix = idProbe.startsWith ("CLIP_")
            ? idProbe.substring (5) : juce::String();
        const auto persistedBeatId = probeSuffix.isNotEmpty()
                                         && probeSuffix.containsOnly ("0123456789")
            ? "CLIP_" + juce::String (probeSuffix.getLargeIntValue() + 1)
            : juce::String ("CLIP_1");

        juce::ValueTree restoredClips ("Clips");
        juce::ValueTree beatState ("AudioClip");
        beatState.setProperty ("id", persistedBeatId, nullptr);
        beatState.setProperty ("name", "Imported Beat", nullptr);
        beatState.setProperty ("type", (int) DAW::ClipType::Audio, nullptr);
        beatState.setProperty ("trackID", "TRK_1", nullptr);
        beatState.setProperty ("startPosition", (juce::int64) 0, nullptr);
        beatState.setProperty ("length", (juce::int64) 48000, nullptr);
        beatState.setProperty ("sourceFile", "beat.wav", nullptr);
        restoredClips.appendChild (beatState, nullptr);
        clips.restoreState (restoredClips);

        auto* importedBeat = dynamic_cast<DAW::AudioClip*> (clips.getClip (persistedBeatId));
        expect (importedBeat != nullptr, "legacy beat must restore as " + persistedBeatId);
        if (importedBeat == nullptr)
            return;

        juce::ValueTree takeState ("AudioClip");
        takeState.setProperty ("name", "Track 3 Take", nullptr);
        takeState.setProperty ("type", (int) DAW::ClipType::Audio, nullptr);
        takeState.setProperty ("trackID", "TRK_3", nullptr);
        takeState.setProperty ("startPosition", (juce::int64) 0, nullptr);
        takeState.setProperty ("length", (juce::int64) 24000, nullptr);
        takeState.setProperty ("sourceFile", "take.wav", nullptr);

        auto* recordedTake = dynamic_cast<DAW::AudioClip*> (
            clips.recreateClipFromState (takeState));
        expect (recordedTake != nullptr, "recorded take must be created");
        if (recordedTake == nullptr)
            return;

        expect (recordedTake->getID().startsWith ("CLIP_"));
        expect (recordedTake->getID() != importedBeat->getID(),
                "recorded take must not reuse the restored beat ID");

        std::set<std::string> ids;
        for (auto* clip : clips.getAllClips())
            ids.insert (clip->getID().toStdString());
        expectEquals ((int) ids.size(), clips.getAllClips().size(),
                      "all live clip IDs must be unique");

        const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("apex_recording_identity_" + juce::Uuid().toString());
        expect (tempDir.createDirectory(), "temporary fixture directory must be created");
        const auto beatFile = tempDir.getChildFile ("beat.wav");
        const auto takeFile = tempDir.getChildFile ("take.wav");

        const auto writeFixture = [] (const juce::File& file, int frames, float value)
        {
            std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
            if (stream == nullptr)
                return false;
            juce::WavAudioFormat format;
            auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                format.createWriterFor (stream,
                    juce::AudioFormatWriterOptions()
                        .withSampleRate (48000.0)
                        .withNumChannels (1)
                        .withBitsPerSample (16)));
            if (writer == nullptr)
                return false;
            juce::AudioBuffer<float> buffer (1, frames);
            for (int i = 0; i < frames; ++i)
                buffer.setSample (0, i, value);
            return writer->writeFromAudioSampleBuffer (buffer, 0, frames);
        };

        expect (writeFixture (beatFile, 128, 0.25f));
        expect (writeFixture (takeFile, 256, -0.25f));
        beginTest("Project media identity never case-folds distinct source paths");
        const auto upper=tempDir.getChildFile("Take.wav");
        const auto lower=tempDir.getChildFile("take.wav");
        expect(DAW::AudioFileManager::sourceIdentityKey(upper)
            !=DAW::AudioFileManager::sourceIdentityKey(lower));
        expect(DAW::AudioFileManager::sourceIdentityKey(lower)
            ==DAW::AudioFileManager::sourceIdentityKey(takeFile));
        // Only create two distinct sources on filesystems that support it.
        if(!upper.existsAsFile())
        {
            expect(writeFixture(upper,64,0.5f));
            DAW::AudioFileManager distinct;
            const auto first=distinct.prepareAudioFile(upper,false);
            const auto second=distinct.prepareAudioFile(lower,false);
            expect(first.result.success && second.result.success);
            expectEquals((int)first.result.numSamples,64);
            expectEquals((int)second.result.numSamples,256);
            expect(first.decodedSource!=second.decodedSource);
        }

        beginTest("Finalized WAV recovers zero counter and rejects invalid loop windows");
        using Finalizer=DAW::RecordingClipFinalizerCore;
        expectEquals(Finalizer::verifiedFrameCount(takeFile,48000.0),256);
        expectEquals(Finalizer::verifiedFrameCount(takeFile,44100.0),0);
        expectEquals(Finalizer::verifiedFrameCount(tempDir.getChildFile("missing.wav"),48000.0),0);
        {
            DAW::ClipManager recovered;
            DAW::AudioFileManager recoveredFiles;
            Finalizer::FinalizeRequest req;
            req.trackId="TRK_RECOVERY";
            req.outputFile=takeFile;
            req.sampleRate=48000.0;
            req.samplesWritten=0;
            req.clipManager=&recovered;
            req.audioFiles=&recoveredFiles;
            auto* whole=Finalizer::finalize(req);
            expect(whole!=nullptr);
            if(whole) expectEquals((int)whole->getLength(),256);
            const auto passes=DAW::LoopPlaylistTakePlanCore::make(0,0,100,256,true);
            expectEquals((int)passes.size(),3);
            for(const auto& pass:passes)
            {
                req.sourceWindowEnabled=true;
                req.sourceStartSample=pass.sourceStart;
                req.sourceEndSample=pass.sourceStart+pass.length;
                req.samplesWritten=(int)pass.length;
                req.startPosition=pass.timelineStart;
                auto* clip=Finalizer::finalize(req);
                expect(clip!=nullptr);
                if(clip)
                {
                    expectEquals((int)clip->getLength(),(int)pass.length);
                    expectEquals((int)clip->getSourceStartSample(),(int)pass.sourceStart);
                    expectEquals((int)clip->getSourceEndSample(),(int)(pass.sourceStart+pass.length));
                }
            }
            const auto count=recovered.getAllClips().size();
            req.sourceStartSample=200;
            req.sourceEndSample=300;
            req.samplesWritten=100;
            expect(Finalizer::finalize(req)==nullptr);
            expectEquals(recovered.getAllClips().size(),count);
            expect(takeFile.existsAsFile());
        }


        beginTest("Loop recording batch preserves full source coverage and rolls back partial publication");
        {
            DAW::TrackManager loopTracks;
            DAW::ClipManager loopClips;
            DAW::AudioFileManager loopFiles;
            auto* track=loopTracks.createTrack("Loop batch");
            expect(track!=nullptr);if(!track)return;
            const auto original=track->getPlaylistState().createCopy();
            const auto main=track->getMainPlaylistId();
            DAW::RecordingClipFinalizerCore::FinalizeRequest req;
            req.trackId=track->getID();req.playlistId=main;
            req.outputFile=takeFile;req.sampleRate=48000.0;req.samplesWritten=256;
            req.startPosition=35;req.loopStart=10;req.loopEnd=100;req.autoLoopPlaylists=true;
            req.trackManager=&loopTracks;req.clipManager=&loopClips;req.audioFiles=&loopFiles;
            using Plan=DAW::LoopPlaylistTakePlanCore;
            using Batch=DAW::LoopPlaylistTakeFinalizerCore;
            const auto passes=Plan::make(35,10,100,256,true);
            expectEquals(static_cast<int>(passes.size()),4);
            auto malformed=passes;
            if(malformed.size()!=4)return;
            malformed[1].sourceStart++;
            expect(Batch::finalize(req,malformed).empty());
            expectEquals(loopClips.getAllClips().size(),0);
            int calls=0;
            DAW::ClipID rolledBackId;
            const auto failed=Batch::finalizeWith(req,passes,[&](const Batch::Request& part)
                -> DAW::AudioClip*
            {
                if(++calls==2)return nullptr;
                auto* clip=DAW::RecordingClipFinalizerCore::finalize(part);
                if(clip)rolledBackId=clip->getID();
                return clip;
            });
            expectEquals(calls,2);expect(failed.empty());
            expectEquals(loopClips.getAllClips().size(),0);
            expectEquals(track->getMainPlaylistId(),main);
            expect(track->getPlaylistState().isEquivalentTo(original));
            expect(rolledBackId.isNotEmpty());
            expect(!loopFiles.hasAudio(rolledBackId));
            expect(takeFile.existsAsFile());

            const auto completed=Batch::finalize(req,passes);
            expectEquals(static_cast<int>(completed.size()),4);
            int64_t cursor=0;
            std::set<std::string> lanes;
            for(std::size_t i=0;i<completed.size();++i)
            {
                auto* clip=completed[i];
                expect(clip->getSourceStartSample()==cursor);
                expect(clip->getSourceEndSample()==cursor+passes[i].length);
                expect(clip->getStartPosition()==passes[i].timelineStart);
                expect(clip->getLength()==passes[i].length);
                expectEquals(clip->getSourceFile().getFullPathName(),takeFile.getFullPathName());
                expect(loopFiles.hasAudio(clip->getID()));
                lanes.insert(clip->getPlaylistId().toStdString());
                cursor+=passes[i].length;
            }
            expect(cursor==256);expectEquals(static_cast<int>(lanes.size()),4);
            if(!completed.empty())expectEquals(track->getMainPlaylistId(),completed.back()->getPlaylistId());
            expectEquals(DAW::RecordingClipFinalizerCore::verifiedFrameCount(takeFile,48000.0),256);
        }

        importedBeat->setSourceFile (beatFile);
        recordedTake->setSourceFile (takeFile);

        DAW::AudioFileManager audioFiles;
        expect (audioFiles.loadForClip (importedBeat->getID(), beatFile, false).success);
        expect (audioFiles.loadForClip (recordedTake->getID(), takeFile, false).success);
        expectEquals (audioFiles.getSourceNumSamples (importedBeat->getID()),
                      (DAW::SamplePosition) 128);
        expectEquals (audioFiles.getSourceNumSamples (recordedTake->getID()),
                      (DAW::SamplePosition) 256,
                      "recorded audio must not replace the beat cache entry");

        DAW::ClipManager roundTrip;
        roundTrip.restoreState (clips.getState());
        auto* roundTripBeat = dynamic_cast<DAW::AudioClip*> (roundTrip.getClip (importedBeat->getID()));
        auto* roundTripTake = dynamic_cast<DAW::AudioClip*> (roundTrip.getClip (recordedTake->getID()));
        expect (roundTripBeat != nullptr && roundTripTake != nullptr,
                "both distinct IDs must survive save-state restoration");
        if (roundTripBeat != nullptr)
            expectEquals (roundTripBeat->getSourceFile().getFullPathName(),
                          beatFile.getFullPathName());
        if (roundTripTake != nullptr)
            expectEquals (roundTripTake->getSourceFile().getFullPathName(),
                          takeFile.getFullPathName());

        DAW::RecordAudioTakeCommand::Take commandTake;
        commandTake.state = recordedTake->getState();
        commandTake.sourceFile = recordedTake->getSourceFile();
        commandTake.currentId = recordedTake->getID();

        const auto recordedId = recordedTake->getID();
        DAW::RecordAudioTakeCommand command (clips, &audioFiles, { commandTake });
        command.execute();
        command.undo();

        expect (clips.getClip (recordedId) == nullptr,
                "undo must remove only the recorded take");
        auto* survivingBeat = clips.getClip (persistedBeatId);
        expect (survivingBeat != nullptr, "undo must preserve the imported beat");
        if (survivingBeat != nullptr)
            expectEquals (survivingBeat->getTrackID(), juce::String ("TRK_1"));

        beginTest("Record Redo preserves stable clip identity and rejects collisions");
        for(int cycle=0;cycle<32;++cycle)
        {
            expect(command.tryExecute());
            expect(clips.getClip(recordedId)!=nullptr);
            expect(audioFiles.hasAudio(recordedId));
            expect(command.tryUndo());
            expect(clips.getClip(recordedId)==nullptr);
            expect(!audioFiles.hasAudio(recordedId));
            expect(takeFile.existsAsFile());
        }
        auto* collision=clips.recreateClipFromStateWithId(beatState,recordedId);
        expect(collision!=nullptr);
        expect(!command.tryExecute());
        expect(clips.getClip(recordedId)==collision);
        clips.deleteClip(recordedId);

        beginTest("Multitrack Redo rejects missing media before changing any lane");
        DAW::TrackManager recordingTracks;
        DAW::ClipManager recordingClips;
        DAW::AudioFileManager recordingFiles;
        auto* lead=recordingTracks.createTrack("Lead");
        auto* backing=recordingTracks.createTrack("Backing");
        if(!lead || !backing) {expect(false);return;}
        std::vector<DAW::RecordAudioTakeCommand::Take> multi;
        std::vector<DAW::RecordAudioTakeCommand::PlaylistChange> changes;
        const auto secondaryFile=tempDir.getChildFile("backing.wav");
        expect(writeFixture(secondaryFile,128,0.125f));
        for(auto* track:{lead,backing})
        {
            const auto before=track->getPlaylistState().createCopy();
            auto state=takeState.createCopy();
            state.setProperty("trackID",track->getID(),nullptr);
            state.setProperty("playlistId",track->createPlaylist(),nullptr);
            const auto file=track==lead?takeFile:secondaryFile;
            state.setProperty("sourceFile",file.getFullPathName(),nullptr);
            state.setProperty("length",juce::int64(128),nullptr);
            auto* clip=recordingClips.recreateClipFromState(state);
            if(!clip) {expect(false);return;}
            expect(recordingFiles.loadForClip(clip->getID(),file,false).success);
            multi.push_back({clip->getState(),file,clip->getID()});
            changes.push_back({track->getID(),before,track->getPlaylistState().createCopy()});
        }
        DAW::RecordAudioTakeCommand pass(recordingClips,&recordingFiles,multi,&recordingTracks,changes);
        expect(pass.tryExecute());
        expect(pass.tryUndo());
        const auto moved=secondaryFile.getSiblingFile("backing-recovery.wav");
        expect(secondaryFile.moveFileTo(moved));
        expect(!pass.tryExecute());
        expectEquals(recordingClips.getAllClips().size(),0);
        expect(lead->getPlaylistState().isEquivalentTo(changes[0].before));
        expect(backing->getPlaylistState().isEquivalentTo(changes[1].before));
        expect(moved.moveFileTo(secondaryFile));
        expect(pass.tryExecute());
        expect(recordingClips.getClip(multi[0].currentId)!=nullptr);
        expect(recordingClips.getClip(multi[1].currentId)!=nullptr);
        expect(pass.tryUndo());

        beginTest ("duplicate persisted IDs are diagnosed before publication");

        const DAW::ClipID duplicateId ("CLIP_DUPLICATE");
        struct DuplicatePublicationListener final : DAW::ClipManager::Listener
        {
            void clipAdded (DAW::Clip* clip) override
            {
                if (clip != nullptr && clip->getID() == observedId)
                    ++publicationCount;
            }

            void clipsRestored() override { ++batchPublicationCount; }

            DAW::ClipID observedId;
            int publicationCount = 0;
            int batchPublicationCount = 0;
        } duplicateListener;

        duplicateListener.observedId = duplicateId;
        DAW::ClipManager duplicateRestore;
        duplicateRestore.addListener (&duplicateListener);
        juce::ValueTree duplicateRoot ("Clips");
        auto firstState = beatState.createCopy();
        auto secondState = takeState.createCopy();
        secondState.setProperty ("id", duplicateId, nullptr);
        firstState.setProperty ("id", duplicateId, nullptr);
        duplicateRoot.appendChild (firstState, nullptr);
        duplicateRoot.appendChild (secondState, nullptr);
        duplicateRestore.restoreState (duplicateRoot);
        duplicateRestore.removeListener (&duplicateListener);

        expectEquals (duplicateRestore.getAllClips().size(), 1,
                      "a duplicate persisted ID must not reach arrangement/cache publication");
        expectEquals (duplicateListener.publicationCount, 0,
                      "restore must suppress per-clip publication churn");
        expectEquals (duplicateListener.batchPublicationCount, 1,
                      "the validated restored generation must be published exactly once");
        auto* retained = duplicateRestore.getClip (duplicateId);
        expect (retained != nullptr);
        if (retained != nullptr)
            expectEquals (retained->getTrackID(), juce::String ("TRK_1"),
                          "the first valid persisted owner is retained");

        beginTest ("middle-track deletion removes its clips, never clips on shifted lanes");
        {
            DAW::ClipManager managed;
            auto* deletedA = managed.createAudioClip ("Deleted voice A", beatFile);
            auto* deletedB = managed.createAudioClip ("Deleted voice B", takeFile);
            auto* surviving8 = managed.createAudioClip ("Voice on old track 8", beatFile);
            auto* surviving9 = managed.createAudioClip ("Voice on old track 9", takeFile);
            expect (deletedA && deletedB && surviving8 && surviving9);
            if (deletedA && deletedB && surviving8 && surviving9)
            {
                deletedA->setTrackID ("TRK_3");
                deletedB->setTrackID ("TRK_3");
                surviving8->setTrackID ("TRK_8");
                surviving9->setTrackID ("TRK_9");
                surviving8->setStartPosition (12345);
                surviving9->setStartPosition (67890);

                const auto deletedIdA = deletedA->getID();
                const auto deletedIdB = deletedB->getID();
                const auto survivingId8 = surviving8->getID();
                const auto survivingId9 = surviving9->getID();
                const auto before = managed.getState().createCopy();

                const auto deleted = managed.deleteClipsOnTracks ({ "TRK_3" });
                expectEquals ((int) deleted.size(), 2);
                expect (managed.getClip (deletedIdA) == nullptr);
                expect (managed.getClip (deletedIdB) == nullptr);
                expect (managed.getClip (survivingId8) != nullptr);
                expect (managed.getClip (survivingId9) != nullptr);
                expectEquals (managed.getAllClips().size(), 2);
                expectEquals ((int) managed.deleteClipsOnTracks ({ "TRK_UNUSED" }).size(), 0);

                DAW::ClipManager reopened;
                reopened.restoreState (managed.getState());
                const auto* restored8 = reopened.getClip (survivingId8);
                const auto* restored9 = reopened.getClip (survivingId9);
                expect (restored8 != nullptr && restored9 != nullptr,
                        "save/reopen retains clips by stable owner, not old lane number");
                if (restored8)
                {
                    expectEquals (restored8->getTrackID(), juce::String ("TRK_8"));
                    expectEquals (restored8->getStartPosition(), (DAW::SamplePosition) 12345);
                }
                if (restored9)
                {
                    expectEquals (restored9->getTrackID(), juce::String ("TRK_9"));
                    expectEquals (restored9->getStartPosition(), (DAW::SamplePosition) 67890);
                }

                // The enclosing project topology command uses the same
                // before-state to restore both the deleted track and clips.
                DAW::ClipManager undone;
                undone.restoreState (before);
                expect (undone.getClip (deletedIdA) != nullptr);
                expect (undone.getClip (deletedIdB) != nullptr);
                expect (undone.getClip (survivingId8) != nullptr);
                expect (undone.getClip (survivingId9) != nullptr);
            }
        }

        tempDir.deleteRecursively();
    }
};

static RecordingIdentityRegressionTests recordingIdentityRegressionTests;
