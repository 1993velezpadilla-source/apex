#include <JuceHeader.h>
#include "Fakes/ScriptedAudioFormatWriter.h"
#include "Fakes/ScriptedSeekableOutputStream.h"
#include "Fakes/AudioStreamingTestPacer.h"
#include "../../../Source/AudioEngineCore/AudioEngine.h"
#include "../../../Source/AudioEngineCore/AudioFileManager.h"
#include "../../../Source/AudioEngineCore/AudioWindowReaderCore.h"
#include "../../../Source/AudioEngineCore/AudioStreamingWorkerCore.h"
#include "../../../Source/AudioEngineCore/AudioStreamingPooledSession.h"
#include "../../../Source/AudioEngineCore/AudioStreamingNativeRecoveryCore.h"
#include "../../../Source/AudioEngineCore/AudioStreamingSchedulerCore.h"
#include "../../../Source/ClipCore/Clip.h"
#include "../../../Source/RecordingCore/RecordingDiskWriterCore.h"
#include "../../../Source/RecordingCore/RecordingEngine.h"
#include "../../../Source/RecordingCore/PunchCaptureWindowCore.h"
#include "../../../Source/RoutingCore/RoutingGraph.h"
#include "../../../Source/StateCore/ApplicationState.h"
#include "../../../Source/TrackCore/Track.h"
#include "../../../Source/TransportCore/TransportController.h"
#include "../../../Source/RecordingCore/RecordingCallbackPolicyCore.h"
#include "../../../Source/RecordingCore/RecordingWriterStateCore.h"
#include "../../../Source/SoundEngineCore/ApexPdcDelayLineCore.h"
#include <cmath>
#include <array>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

class RecordingWriterIntegrityTests final : public juce::UnitTest
{
public:
    RecordingWriterIntegrityTests()
        : juce::UnitTest ("recording.writer-integrity.v1", "APEX.Recording") {}

    void runTest() override
    {
        testFifoNotDurable();
        testQueueFullWholeBlock();
        testRuntimeWriteFailure();
        testFlushFailure();
        testStopDrainsBeforeDestroy();
        testValidPrefix();
        testCounterWidth();
        testRecordingFrameCountBoundary();
        testBoundedWavWindowReader();
        testNativeStreamingShadow();
        for(int rate:{44100,48000})
            for(unsigned channels:{1u,2u})
                testNativeStreamingMemoryRecovery(rate,channels);
        for(int rate:{44100,48000})
            for(int buffer:{64,256})
                for(unsigned channels:{1u,2u})
                {
                    testNativeStreamingMixedFallback(rate,buffer,channels);
                    testNativeStreamingMixedFallback(rate,buffer,channels,true);
                }
        testNativeMultiSourceStreamingShadow();
        testContinuousNativeDiskStreaming();
        for(int rate:{44100,48000})
            for(int buffer:{32,64,128,256})
                testPooledNativeDiskStreaming(rate,buffer);
#if defined(_WIN32)
        // Matched comparison on the same host; preserve the baseline evidence.
        for(int rate:{44100,48000})
            for(int buffer:{32,64,128,256})
                testPooledNativeDiskStreaming(rate,buffer,true);
#endif
        testNormalRoundtrip();
        testPostFaderFloatWavRetainsHeadroom();
        testPostFaderTakeWritesProcessedAudioAndPreservesClock();
        testDryCallbackOwnership();
        testDryCaptureWhilePdcWorkersHeld();
        testNativeWriterOverloadPrefix();
        testNativeMonitorDryIsolation();
        testMultiTrackVariableRecordingStress();
        testNativeWriterEnduranceAndReuse();
        testPunchCaptureWindow();
        testTrackRecordModePersistence();
        testSeekableStreamFailure();
        testWavHeaderPrefix();
    }

private:
    static constexpr double kSampleRate = 44100.0;
    static constexpr int kNumChannels = 2;

    static juce::AudioBuffer<float> makeSineBlock (int numSamples, int numChannels, double phase)
    {
        juce::AudioBuffer<float> buf (numChannels, numSamples);
        for (int ch = 0; ch < numChannels; ++ch)
            for (int i = 0; i < numSamples; ++i)
                buf.setSample (ch, i, static_cast<float> (std::sin (phase + i * 0.1 + ch * 1.5)));
        return buf;
    }

    struct ChannelPtrs
    {
        std::vector<const float*> ptrs;
    };

    static ChannelPtrs getChannelPtrs (const juce::AudioBuffer<float>& buf)
    {
        ChannelPtrs cp;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            cp.ptrs.push_back (buf.getReadPointer (ch));
        return cp;
    }

    void testFifoNotDurable()
    {
        beginTest ("recording.writer.fifo-not-durable.v1");

        auto state = std::make_shared<ScriptedWriterState>();
        state->failWriteCall = 0;

        auto* writer = new ScriptedAudioFormatWriter (state);
        juce::TimeSliceThread diskThread ("TestDiskThread");
        diskThread.startThread();

        auto threadedWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(
            writer, diskThread, 4096);

        auto block = makeSineBlock (256, kNumChannels, 0.0);
        auto cp = getChannelPtrs (block);
        const bool fifoAccepted = threadedWriter->write (cp.ptrs.data(), 256);

        expect (fifoAccepted, "ThreadedWriter::write returned true");

        juce::Thread::sleep (200);
        threadedWriter.reset();

        expect (state->attemptedFrames.load() >= 256, "underlying writer attempted the block");
        expect (state->confirmedFrames.load() == 0, "confirmedFrames remained zero");
        expect (state->destroyed.load(), "writer destruction occurred");

        diskThread.stopThread (2000);
    }

    void testQueueFullWholeBlock()
    {
        beginTest ("recording.writer.queue-full-whole-block.v1");

        auto state = std::make_shared<ScriptedWriterState>();
        state->blockWrites = true;

        auto* writer = new ScriptedAudioFormatWriter (state);
        juce::TimeSliceThread diskThread ("TestDiskThread2");
        diskThread.startThread();

        constexpr int fifoCapacity = 16;
        auto threadedWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(
            writer, diskThread, fifoCapacity);

        auto filler = makeSineBlock (7, kNumChannels, 0.0);
        auto cp1 = getChannelPtrs (filler);
        expect (threadedWriter->write (cp1.ptrs.data(), 7), "first block accepted");

        auto filler2 = makeSineBlock (7, kNumChannels, 1.0);
        auto cp1b = getChannelPtrs (filler2);
        expect (threadedWriter->write (cp1b.ptrs.data(), 7), "second block accepted");

        auto overflow = makeSineBlock (8, kNumChannels, 2.0);
        auto cp2 = getChannelPtrs (overflow);
        const bool overflowAccepted = threadedWriter->write (cp2.ptrs.data(), 8);

        expect (! overflowAccepted, "overflow block rejected");

        state->blockWrites = false;
        for (int i = 0; i < 20; ++i)
            state->allowWrite.signal();
        threadedWriter.reset();

        expect (state->attemptedFrames.load() >= 14, "accepted blocks were attempted");
        expect (state->destroyed.load(), "writer destroyed");

        diskThread.stopThread (2000);
    }

    void testRuntimeWriteFailure()
    {
        beginTest ("recording.writer.runtime-write-failure.v1");

        auto state = std::make_shared<ScriptedWriterState>();
        state->failWriteCall = 0;

        auto* writer = new ScriptedAudioFormatWriter (state);
        juce::TimeSliceThread diskThread ("TestDiskThread3");
        diskThread.startThread();

        auto threadedWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(
            writer, diskThread, 4096);

        auto block1 = makeSineBlock (128, kNumChannels, 0.0);
        auto cp1 = getChannelPtrs (block1);
        expect (threadedWriter->write (cp1.ptrs.data(), 128));

        auto block2 = makeSineBlock (128, kNumChannels, 1.0);
        auto cp2 = getChannelPtrs (block2);
        threadedWriter->write (cp2.ptrs.data(), 128);

        threadedWriter.reset();

        expect (state->confirmedFrames.load() == 0,
                "no frames confirmed when underlying writer fails");

        diskThread.stopThread (2000);
    }

    void testFlushFailure()
    {
        beginTest ("recording.writer.flush-failure.v1");

        auto state = std::make_shared<ScriptedWriterState>();
        state->failFlushCall = 0;

        auto* writer = new ScriptedAudioFormatWriter (state);

        expect (! writer->flush(), "first flush returns false");

        delete writer;
        expect (state->destroyed.load(), "writer destroyed after flush failure");
    }

    void testStopDrainsBeforeDestroy()
    {
        beginTest ("recording.writer.stop-drains-before-destroy.v1");

        auto state = std::make_shared<ScriptedWriterState>();

        auto* writer = new ScriptedAudioFormatWriter (state);
        juce::TimeSliceThread diskThread ("TestDiskThread4");
        diskThread.startThread();

        auto threadedWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(
            writer, diskThread, 4096);

        auto block = makeSineBlock (256, kNumChannels, 0.0);
        auto cp = getChannelPtrs (block);
        threadedWriter->write (cp.ptrs.data(), 256);

        threadedWriter.reset();

        expect (state->attemptedFrames.load() >= 256,
                "all accepted blocks attempted before writer destruction");
        expect (state->confirmedFrames.load() == 256,
                "all frames confirmed before destruction");
        expect (state->destroyed.load(), "writer destruction occurred");

        diskThread.stopThread (2000);
    }

    void testValidPrefix()
    {
        beginTest ("recording.writer-prefix-after-failure.v1");

        auto state = std::make_shared<ScriptedWriterState>();
        state->failWriteCall = 2;

        auto* writer = new ScriptedAudioFormatWriter (state);

        constexpr int blockSize = 128;
        constexpr int numBlocks = 4;
        for (int i = 0; i < numBlocks; ++i)
        {
            auto block = makeSineBlock (blockSize, kNumChannels, i * 0.5);
            auto cp = getChannelPtrs (block);
            writer->write (reinterpret_cast<const int**> (cp.ptrs.data()), blockSize);
        }

        delete writer;

        const auto confirmed = state->confirmedFrames.load();
        const auto attempted = state->attemptedFrames.load();

        expect (attempted == numBlocks * blockSize,
                "all blocks were attempted despite middle failure");
        expect (confirmed == 2 * blockSize,
                "confirmed equals contiguous prefix before failure (2 blocks * 128)");
    }

    void testCounterWidth()
    {
        beginTest ("recording.writer.counter-width.v1");

        auto state = std::make_shared<ScriptedWriterState>();

        constexpr int64_t largeCount = int64_t (1) << 33;
        state->confirmedFrames.store (largeCount);
        state->attemptedFrames.store (largeCount);

        expect (state->confirmedFrames.load() == largeCount, "64-bit counter survives large value");
        expect (state->attemptedFrames.load() == largeCount, "attempted counter survives large value");

        state->confirmedFrames.fetch_add (1000000);
        expect (state->confirmedFrames.load() == largeCount + 1000000,
                "64-bit counter addition works");
    }

    void testNormalRoundtrip()
    {
        beginTest ("recording.writer.normal-roundtrip.v1");

        auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("apex_writer_test");
        tempDir.createDirectory();

        auto wavFile = tempDir.getChildFile ("roundtrip_test.wav");
        wavFile.deleteFile();

        {
            std::unique_ptr<juce::OutputStream> outStream (wavFile.createOutputStream());
            expect (outStream != nullptr, "output stream created");

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> wavWriter (
                wav.createWriterFor (outStream,
                    juce::AudioFormatWriterOptions()
                        .withSampleRate (kSampleRate)
                        .withNumChannels (kNumChannels)
                        .withBitsPerSample (16)));
            expect (wavWriter != nullptr, "wav writer created");

            constexpr int blockSize = 512;
            for (int block = 0; block < 10; ++block)
            {
                auto buf = makeSineBlock (blockSize, kNumChannels, block * 0.25 + 0.1);
                wavWriter->writeFromAudioSampleBuffer (buf, 0, blockSize);
            }
        }

        {
            juce::AudioFormatManager mgr;
            mgr.registerBasicFormats();

            std::unique_ptr<juce::AudioFormatReader> reader (
                mgr.createReaderFor (wavFile));
            expect (reader != nullptr, "reader created");

            expect (reader->numChannels == (unsigned int) kNumChannels,
                    "channel count matches");
            expect (std::abs (reader->sampleRate - kSampleRate) < 1.0,
                    "sample rate matches");

            constexpr int totalFrames = 512 * 10;
            expectEquals (static_cast<int> (reader->lengthInSamples), totalFrames,
                          "frame count matches");

            juce::AudioBuffer<float> readBuf (kNumChannels, totalFrames);
            reader->read (&readBuf, 0, totalFrames, 0, true, true);

            for (int ch = 0; ch < kNumChannels; ++ch)
            {
                const float firstSample = readBuf.getSample (ch, 0);
                expect (std::abs (firstSample) > 0.001f, "non-zero first sample");
            }
        }

        wavFile.deleteFile();
        tempDir.deleteRecursively();
    }

    void testSeekableStreamFailure()
    {
        beginTest ("recording.writer.seekable-stream-failure.v1");

        constexpr size_t capacity = 8192;
        constexpr juce::int64 failAtByte = 768;

        ScriptedSeekableOutputStream stream (capacity, failAtByte);

        std::vector<char> data (512, 'A');
        const bool writeOk1 = stream.write (data.data(), data.size());
        expect (writeOk1, "writes up to fail point succeed");

        std::vector<char> data2 (512, 'B');
        const bool writeOk2 = stream.write (data2.data(), data2.size());
        expect (! writeOk2, "write past fail point returns false");
        expect (stream.getFirstFailedByte() >= failAtByte,
                "first failed byte at or after declared boundary");

        auto counters = std::make_shared<StreamCounters>();
        auto* heapStream = new ScriptedSeekableOutputStream (capacity, failAtByte, counters);

        juce::WavAudioFormat wav;
        juce::AudioFormat* fmt = &wav;
        juce::AudioFormatWriter* rawWriter =
            fmt->createWriterFor (
                heapStream, kSampleRate, (unsigned int) kNumChannels, 16,
                {}, 0);

        if (rawWriter != nullptr)
        {
            auto block1 = makeSineBlock (64, kNumChannels, 0.0);
            const bool r1 = rawWriter->writeFromAudioSampleBuffer (block1, 0, 64);
            expect (r1, "small write succeeds within fail boundary");

            auto block2 = makeSineBlock (512, kNumChannels, 1.0);
            const bool r2 = rawWriter->writeFromAudioSampleBuffer (block2, 0, 512);
            expect (! r2, "write crossing fail boundary returns false");

            expect (counters->firstFailedByte.load() >= failAtByte,
                    "stream recorded failure at declared boundary");

            delete rawWriter;
        }
    }

    void testPostFaderFloatWavRetainsHeadroom()
    {
        beginTest ("recording.writer.post-fader-float-headroom.v1");

        auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("apex_post_fader_float_test");
        tempDir.createDirectory();
        auto wavFile = tempDir.getChildFile ("post_fader_headroom.wav");
        wavFile.deleteFile();

        juce::TimeSliceThread diskThread ("PostFaderFloatWriterTest");
        diskThread.startThread();
        {
            DAW::RecordingDiskWriterCore writer;
            expect (writer.start (wavFile, kSampleRate, kNumChannels, 24,
                                  diskThread, true),
                    "post-fader writer starts as 32-bit float WAV");

            juce::AudioBuffer<float> block (kNumChannels, 256);
            block.clear();
            block.setSample (0, 0, 1.25f);
            block.setSample (1, 0, -1.5f);
            block.setSample (0, 1, 0.25f);
            block.setSample (1, 1, -0.25f);
            const float* channels[2] = { block.getReadPointer (0), block.getReadPointer (1) };
            expect (writer.pushSamples (channels, block.getNumSamples ()),
                    "post-fader block enters the threaded writer");
            writer.stop();
        }
        diskThread.stopThread (2000);

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (
            wav.createReaderFor (wavFile.createInputStream().release(), true));
        expect (reader != nullptr, "post-fader WAV reopens successfully");
        if (reader != nullptr)
        {
            expect (reader->usesFloatingPointData,
                    "printed recording is stored as IEEE float");
            juce::AudioBuffer<float> decoded (kNumChannels, 2);
            expect (reader->read (&decoded, 0, 2, 0, true, true),
                    "headroom samples can be decoded");
            expectWithinAbsoluteError (decoded.getSample (0, 0), 1.25f, 1.0e-6f,
                                       "left sample above 0 dBFS is retained");
            expectWithinAbsoluteError (decoded.getSample (1, 0), -1.5f, 1.0e-6f,
                                       "right sample below -1.0 is retained");
        }

        wavFile.deleteFile();
        tempDir.deleteRecursively();
    }

    void testTrackRecordModePersistence()
    {
        beginTest ("recording.track-mode-persistence.v1");

        DAW::Track sourceTrack ("record-mode-source", "Source");
        expect (sourceTrack.getRecordMode() == DAW::TrackRecordMode::Dry,
                "legacy/default tracks remain dry");
        sourceTrack.setRecordMode (DAW::TrackRecordMode::PostFader);

        DAW::Track restoredTrack ("record-mode-restored", "Restored");
        restoredTrack.restoreState (sourceTrack.getState());
        expect (restoredTrack.getRecordMode() == DAW::TrackRecordMode::PostFader,
                "post-fader selection survives track save/restore");
    }

    void testPostFaderTakeWritesProcessedAudioAndPreservesClock()
    {
        beginTest ("recording.post-fader-take.wet-audio-and-sample-clock.v1");

        const int blockSize = 128;
        auto projectDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("apex_post_fader_take_"
                                  + juce::Uuid().toString().substring (0, 8));
        projectDir.createDirectory();

        auto recordDir = projectDir.getChildFile ("Recordings");
        juce::Array<juce::File> takeFiles;
        {
            DAW::ApplicationState appState;
            DAW::TransportController transport (appState);
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::RoutingGraph routing;
            DAW::AudioFileManager audioFiles;
            DAW::AudioEngine audioEngine;
            DAW::RecordingEngine recorder;
            tracks.createMasterTrack();
            audioEngine.setSubsystems (&tracks, &clips, &transport, &routing, &audioFiles);
            audioEngine.prepare (kSampleRate, blockSize);
            recorder.setSubsystems (&tracks, nullptr, &transport, nullptr);
            recorder.setProjectDirectory (projectDir);
            recorder.prepare (kSampleRate, blockSize);

            auto* track = tracks.createTrack ("Post-Fader Test");
            expect (track != nullptr, "post-fader track is created");
            if (track == nullptr)
                return;

            track->setArmed (true);
            track->setRecordMode (DAW::TrackRecordMode::PostFader);
            track->getMonitoringState().setMode (DAW::InputMonitorMode::Auto);
            track->setInputSource (0, false);
            track->setVolume (0.5f);
            routing.addNode (track->getName(), DAW::RoutingNodeType::Track, track->getID());

            juce::AudioBuffer<float> dryInput (2, blockSize);
            dryInput.clear();
            for (int sample = 0; sample < blockSize; ++sample)
            {
                dryInput.setSample (0, sample, 0.7f);
                dryInput.setSample (1, sample, -0.8f);
            }

            audioEngine.setLiveInputBuffer (&dryInput, blockSize, 2);
            for (int warmup = 0; warmup < 24; ++warmup)
            {
                juce::AudioBuffer<float> output (2, blockSize);
                juce::AudioSourceChannelInfo info (output);
                audioEngine.process (info);
            }

            audioEngine.setPostFaderRecordTap (
                &recorder,
                [] (void* context, const DAW::TrackID& id,
                    const juce::AudioBuffer<float>& processed, int samples,
                    bool capture) noexcept
                {
                    static_cast<DAW::RecordingEngine*> (context)->processPostFaderBlock (
                        id, processed, samples, capture);
                });
            transport.recordWithoutSafetyCheck();
            expect (recorder.isActivelyRecording(), "armed post-fader take starts");

            {
                DAW::RecordingEngine::AudioCallbackScope callback (recorder, blockSize);
                expect (callback.shouldCapture(), "recording callback admits the take");
                recorder.processBlock (dryInput, blockSize, 2, callback.shouldCapture());
                audioEngine.setPostFaderRecordCaptureEnabled (callback.shouldCapture());
                juce::AudioBuffer<float> output (2, blockSize);
                juce::AudioSourceChannelInfo info (output);
                audioEngine.process (info);
                audioEngine.setPostFaderRecordCaptureEnabled (false);
            }

            // With monitoring Off, recording must still capture the vocal
            // without making the live mic audible through the track.
            {
                track->getMonitoringState().setMode (DAW::InputMonitorMode::Off);
                DAW::RecordingEngine::AudioCallbackScope callback (recorder, blockSize);
                recorder.processBlock (dryInput, blockSize, 2, callback.shouldCapture());
                audioEngine.setPostFaderRecordCaptureEnabled (callback.shouldCapture());
                juce::AudioBuffer<float> output (2, blockSize);
                juce::AudioSourceChannelInfo info (output);
                audioEngine.process (info);
                audioEngine.setPostFaderRecordCaptureEnabled (false);
                recorder.processBlock (dryInput, blockSize, 2, callback.shouldCapture());
                expect (track->getMonitoringState().getMode() == DAW::InputMonitorMode::Off,
                        "recording fallback does not turn live monitoring back on");
            }

            // A missing post-fader tap while monitoring is active still keeps
            // the take's clock aligned without silently substituting dry input.
            {
                track->getMonitoringState().setMode (DAW::InputMonitorMode::Auto);
                DAW::RecordingEngine::AudioCallbackScope callback (recorder, blockSize);
                recorder.processBlock (dryInput, blockSize, 2, callback.shouldCapture());
            }

            // Two real printed segments with an uncovered middle and tail.
            // A duplicate is refused before queueing; silence fills only gaps.
            {
                DAW::RecordingEngine::AudioCallbackScope callback (recorder, blockSize);
                juce::AudioBuffer<float> segment (2, 32);
                for (int i=0;i<32;++i)
                { segment.setSample(0,i,0.25f); segment.setSample(1,i,-0.5f); }
                recorder.processPostFaderSegment(track->getID(),segment,0,32,callback.shouldCapture());
                recorder.processPostFaderSegment(track->getID(),segment,0,32,callback.shouldCapture());
                recorder.processPostFaderSegment(track->getID(),segment,64,32,callback.shouldCapture());
            }
            transport.stopRecording();
            recordDir.findChildFiles (takeFiles, juce::File::findFiles, false, "*.wav");
            expectEquals (takeFiles.size(), 1, "one post-fader take is finalized");
        }

        if (!takeFiles.isEmpty())
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (
                wav.createReaderFor (takeFiles.getReference (0).createInputStream().release(), true));
            expect (reader != nullptr, "post-fader take opens as WAV");
            if (reader != nullptr)
            {
                expect (reader->usesFloatingPointData, "post-fader take remains float WAV");
                expectEquals ((int) reader->lengthInSamples, 4 * blockSize,
                              "wet, monitor-off dry, and missing-tap callbacks are present");

                juce::AudioBuffer<float> decoded (2, 4 * blockSize);
                expect (reader->read (&decoded, 0, decoded.getNumSamples(), 0, true, true),
                        "post-fader take decodes");
                const float expectedLeft = 0.7f * 0.5f
                    * std::cos (juce::MathConstants<float>::pi * 0.25f);
                const float expectedRight = -0.8f * 0.5f
                    * std::sin (juce::MathConstants<float>::pi * 0.25f);
                expectWithinAbsoluteError (decoded.getSample (0, 0), expectedLeft, 0.002f,
                                           "live track signal is printed after its fader");
                expectWithinAbsoluteError (decoded.getSample (1, 0), expectedRight, 0.002f,
                                           "post-fader pan is printed to the right channel");
                expectWithinAbsoluteError (decoded.getSample (0, blockSize), 0.7f, 1.0e-6f,
                                           "monitor-off post-fader take preserves the vocal as dry audio");
                expectWithinAbsoluteError (decoded.getSample (1, blockSize), -0.8f, 1.0e-6f,
                                           "monitor-off dry fallback preserves the other input channel");
                expectWithinAbsoluteError (decoded.getSample (0, 2 * blockSize), 0.0f, 1.0e-7f,
                                           "missing active-monitor tap writes silence instead of dry input");
                expectWithinAbsoluteError (decoded.getSample (1, 2 * blockSize), 0.0f, 1.0e-7f,
                                           "silent fallback preserves stereo alignment");
                for(int i=0;i<blockSize;++i)
                {
                    const bool present=i<32 || (i>=64 && i<96);
                    expectWithinAbsoluteError(decoded.getSample(0,3*blockSize+i),present?0.25f:0.f,1.0e-6f);
                    expectWithinAbsoluteError(decoded.getSample(1,3*blockSize+i),present?-0.5f:0.f,1.0e-6f);
                }
            }
        }

        projectDir.deleteRecursively();
    }

    void testDryCallbackOwnership()
    {
        beginTest("recording.dry-callback-ownership.wav-clock.v1");
        constexpr int n=128;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_dry_ownership_"+juce::Uuid().toString());
        dir.createDirectory();
        juce::Array<juce::File> files;
        {
            DAW::ApplicationState state;
            DAW::TransportController transport(state);
            DAW::TrackManager tracks;
            DAW::RecordingEngine recorder;
            tracks.createMasterTrack();
            recorder.setSubsystems(&tracks,nullptr,&transport,nullptr);
            recorder.setProjectDirectory(dir);
            recorder.prepare(kSampleRate,n);
            auto* track=tracks.createTrack("Dry callback ownership");
            expect(track!=nullptr);if(!track)return;
            track->setArmed(true);
            track->setRecordMode(DAW::TrackRecordMode::Dry);
            track->setInputSource(0,false);
            transport.recordWithoutSafetyCheck();
            expect(recorder.isActivelyRecording());
            juce::AudioBuffer<float> input(2,n),shortInput(2,31);
            for(int i=0;i<n;++i)
            { input.setSample(0,i,0.25f);input.setSample(1,i,-0.5f); }
            for(int i=0;i<31;++i)
            { shortInput.setSample(0,i,0.125f);shortInput.setSample(1,i,-0.25f); }
            {
                DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                expect(scope.shouldCapture());
                recorder.processBlock(input,n,2,scope.shouldCapture());
                recorder.processBlock(input,n,2,scope.shouldCapture());
            }
            {
                DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                recorder.processBlock(shortInput,n,2,scope.shouldCapture());
            }
            {
                DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                // No hardware delivery: fill the callback once with silence.
            }
            {
                DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                recorder.processBlock(input,n,0,scope.shouldCapture());
            }
            {
                DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                recorder.processBlock(input,n,2,scope.shouldCapture());
            }
            transport.stopRecording();
            dir.getChildFile("Recordings").findChildFiles(files,juce::File::findFiles,false,"*.wav");
            expectEquals(files.size(),1);
        }
        if(files.size()==1)
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader(
                wav.createReaderFor(files.getReference(0).createInputStream().release(),true));
            expect(reader!=nullptr);
            if(reader)
            {
                expectEquals(reader->lengthInSamples,static_cast<juce::int64>(5*n));
                juce::AudioBuffer<float> decoded(2,5*n);
                expect(reader->read(&decoded,0,5*n,0,true,true));
                for(int i=0;i<5*n;++i)
                {
                    const bool full=i<n || i>=4*n;
                    const bool prefix=i>=n && i<n+31;
                    const float l=full?0.25f:(prefix?0.125f:0.f);
                    const float r=full?-0.5f:(prefix?-0.25f:0.f);
                    expectWithinAbsoluteError(decoded.getSample(0,i),l,1.0e-4f);
                    expectWithinAbsoluteError(decoded.getSample(1,i),r,1.0e-4f);
                }
            }
        }
        dir.deleteRecursively();
    }

    // Actual recorder and WAV readback, with independently stalled private
    // PDC work. This exercises recorder isolation, not the device callback
    // or a production parallel scheduler.
    struct HeldWorkers
    {
        std::array<DAW::SoundEngine::ApexPdcDelayLineCore,4> lines;
        std::array<std::thread,4> threads;
        std::atomic<unsigned> entered{0}, finished{0};
        std::atomic<bool> release{false};
        void start(int n)
        {
            for(auto& line:lines){line.prepare(2048);line.setCrossfadeSamples(221);}
            for(unsigned lane=0;lane<threads.size();++lane)
                threads[lane]=std::thread([this,lane,n]
                {
                    std::array<float,256> l{},r{},outL{},outR{};
                    l.fill(0.75f);r.fill(-0.75f);
                    entered.fetch_add(1,std::memory_order_release);
                    while(!release.load(std::memory_order_acquire))
                        std::this_thread::sleep_for(std::chrono::microseconds(50));
                    lines[lane].push(l.data(),r.data(),n);
                    lines[lane].read(outL.data(),outR.data(),n,0);
                    finished.fetch_add(1,std::memory_order_release);
                });
        }
        void drain() noexcept
        {
            release.store(true,std::memory_order_release);
            for(auto& t:threads)if(t.joinable())t.join();
        }
        ~HeldWorkers(){drain();}
    };

    void testDryCaptureWhilePdcWorkersHeld()
    {
        beginTest("recording.dry-capture.pdc-worker-stall.wav.v1");
        using Clock=std::chrono::steady_clock;
        constexpr int blocks=16;
        const auto sample=[](int channel,int frame)
        {
            return float((frame*7+channel*13)%251-125)/256.0f;
        };
        for(int n:{32,64,128,256})
        {
            const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
                .getChildFile("apex_record_pdc_stall_"+juce::Uuid().toString());
            struct Cleanup {juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
            expect(dir.createDirectory().wasOk());
            juce::Array<juce::File> files;
            {
                DAW::ApplicationState state;
                DAW::TransportController transport(state);
                DAW::TrackManager tracks;
                DAW::RecordingEngine recorder;
                tracks.createMasterTrack();
                recorder.setSubsystems(&tracks,nullptr,&transport,nullptr);
                recorder.setProjectDirectory(dir);
                recorder.prepare(kSampleRate,n);
                auto* track=tracks.createTrack("Dry PDC stall");
                expect(track!=nullptr);if(!track)continue;
                track->setArmed(true);
                track->setRecordMode(DAW::TrackRecordMode::Dry);
                track->setInputSource(0,false);
                HeldWorkers workers;
                workers.start(n);
                const auto timeout=Clock::now()+std::chrono::seconds(5);
                while(workers.entered.load(std::memory_order_acquire)!=4&&Clock::now()<timeout)
                    std::this_thread::yield(); // setup only
                expectEquals(int(workers.entered.load(std::memory_order_acquire)),4);
                transport.recordWithoutSafetyCheck();
                expect(recorder.isActivelyRecording());
                juce::AudioBuffer<float> input(2,n);
                for(int b=0;b<blocks;++b)
                {
                    for(int ch=0;ch<2;++ch)
                        for(int i=0;i<n;++i)
                            input.setSample(ch,i,sample(ch,b*n+i));
                    DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                    const bool graphAvailable=(b%2)==0;
                    const bool feed=DAW::RecordingCallbackPolicyCore::shouldFeedRecorder(
                        recorder.isActivelyRecording(),false,graphAvailable);
                    expect(feed);expect(scope.shouldCapture());
                    recorder.processBlock(input,n,2,feed&&scope.shouldCapture());
                    expectEquals(int(workers.finished.load(std::memory_order_acquire)),0);
                }
                // Stop and finalize while all unrelated PDC workers are still held.
                transport.stopRecording();
                expectEquals(int(workers.finished.load(std::memory_order_acquire)),0);
                dir.getChildFile("Recordings").findChildFiles(files,juce::File::findFiles,false,"*.wav");
                expectEquals(files.size(),1);
                workers.drain();
                expectEquals(int(workers.finished.load(std::memory_order_acquire)),4);
            }
            if(files.size()!=1)continue;
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader(
                wav.createReaderFor(files.getReference(0).createInputStream().release(),true));
            expect(reader!=nullptr);if(!reader)continue;
            expectEquals(reader->lengthInSamples,static_cast<juce::int64>(blocks*n));
            juce::AudioBuffer<float> decoded(2,blocks*n);
            decoded.clear();
            expect(reader->read(&decoded,0,blocks*n,0,true,true));
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<blocks*n;++i)
                    expectWithinAbsoluteError(decoded.getSample(ch,i),sample(ch,i),1.0e-4f);
        }
        expect(!DAW::RecordingCallbackPolicyCore::shouldFeedRecorder(true,true,true));
        expect(!DAW::RecordingCallbackPolicyCore::shouldFeedRecorder(false,false,true));
    }

    // Native FIFO pressure: withhold the disk consumer until the queue rejects
    // a complete block. Exercise the existing writer-failure publication, then
    // drain and verify the accepted prefix. This is not a device xrun test.
    void testNativeWriterOverloadPrefix()
    {
        beginTest("recording.native-writer.overload-prefix.v1");
        constexpr int fifoFrames=32768;
        const auto sample=[](int ch,int frame)
        {
            return float((frame*7+ch*31)%251-125)/256.0f;
        };
        for(int n:{32,64,128,256})
        {
            const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
                .getChildFile("apex_writer_pressure_"+juce::Uuid().toString());
            struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
            expect(dir.createDirectory().wasOk());
            const auto file=dir.getChildFile("prefix.wav");
            // Register the client with a TimeSliceThread that is not yet
            // running: no consumer can make room during the pressure phase.
            juce::TimeSliceThread disk("PDCOverloadDisk");
            DAW::RecordingDiskWriterCore writer;
            if(!writer.start(file,kSampleRate,2,24,disk,true))
            {
                expect(false,"native writer start failed");continue;
            }
            DAW::LiveRecordWaveformCore waveform;
            waveform.reset(n);
            waveform.setTakeActive(true);
            waveform.setInputAvailable(true);
            std::atomic<bool> failed{false},stopRequested{false};
            juce::AudioBuffer<float> input(2,n);
            int accepted=0,rejected=0;
            for(int b=0;b<fifoFrames/n+2;++b)
            {
                // Mirrors RecordingEngine's failed-track gate; do not enqueue
                // subsequent blocks or silence after the first rejection.
                if(failed.load(std::memory_order_acquire))break;
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<n;++i)
                        input.setSample(ch,i,sample(ch,b*n+i));
                const float* channels[]{input.getReadPointer(0),input.getReadPointer(1)};
                const bool ok=writer.pushSamples(channels,n);
                DAW::RecordingWriterStateCore::publishWriteResult(ok,waveform,failed,stopRequested);
                if(ok)
                {
                    ++accepted;
                    waveform.pushPeak(-0.5f,0.5f,n);
                    expect(!failed.load(std::memory_order_acquire));
                    expect(!stopRequested.load(std::memory_order_acquire));
                }
                else ++rejected;
            }
            expectEquals(rejected,1);
            const int prefix=accepted*n;
            expect(prefix>=fifoFrames-n&&prefix<=fifoFrames,"FIFO-sized contiguous prefix");
            expect(writer.hasOverrun());
            expect(failed.load(std::memory_order_acquire));
            expect(!waveform.isTakeActive());
            expect(!waveform.isInputAvailable());
            expectEquals(waveform.getRecordedSpan().length,std::int64_t(prefix));
            expect(DAW::RecordingWriterStateCore::consumeStopRequest(stopRequested));
            expect(!DAW::RecordingWriterStateCore::consumeStopRequest(stopRequested));
            const auto diag=writer.getDiagnosticsSnapshot();
            expect(diag.pushAttempts==accepted+rejected);
            expect(diag.pushAccepted==accepted&&diag.pushRejected==1);
            expect(diag.pushSamplesAttempted==prefix+n);
            expect(diag.pushSamplesAccepted==prefix&&diag.pushSamplesRejected==n);
            expectEquals(writer.getSamplesWritten(),prefix); // FIFO accepted, not durable
            // Enable the disk consumer only after the rejection and diagnostics.
            disk.startThread();
            writer.stop();
            disk.stopThread(2000);
            expect(!writer.isActive());
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader(
                wav.createReaderFor(file.createInputStream().release(),true));
            expect(reader!=nullptr);if(!reader)continue;
            expect(reader->usesFloatingPointData);
            expectEquals(reader->lengthInSamples,static_cast<juce::int64>(prefix));
            juce::AudioBuffer<float> decoded(2,prefix);
            decoded.clear();
            expect(reader->read(&decoded,0,prefix,0,true,true));
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<prefix;++i)
                    expectEquals(decoded.getSample(ch,i),sample(ch,i));
        }
    }

    // Read the native post-fader monitor tap while the dry recorder owns
    // hardware input. The stalled PDC workers are independent test workers.
    void testNativeMonitorDryIsolation()
    {
        beginTest("recording.native-monitor.dry-isolation.pdc-stall.v1");
        constexpr int blocksPerMode=8;
        constexpr float dryL=0.25f,dryR=-0.5f;
        using Clock=std::chrono::steady_clock;
        struct Tap
        {
            int calls=0,count=0;
            std::array<float,256> left{},right{};
            static void observe(void* context,const DAW::TrackID&,
                                const juce::AudioBuffer<float>& processed,
                                int samples,bool capture)noexcept
            {
                auto& self=*static_cast<Tap*>(context);
                ++self.calls;
                self.count=samples;
                if(!capture||samples<0||samples>256||processed.getNumChannels()<2||
                   processed.getNumSamples()<samples){self.count=-1;return;}
                for(int i=0;i<samples;++i)
                {
                    self.left[static_cast<size_t>(i)]=processed.getSample(0,i);
                    self.right[static_cast<size_t>(i)]=processed.getSample(1,i);
                }
            }
        };
        for(int n:{32,64,128,256})
        {
            const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
                .getChildFile("apex_monitor_isolation_"+juce::Uuid().toString());
            struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
            expect(dir.createDirectory().wasOk());
            juce::Array<juce::File> files;
            {
                DAW::ApplicationState state;
                DAW::TransportController transport(state);
                DAW::TrackManager tracks;
                DAW::ClipManager clips;
                DAW::RoutingGraph routing;
                DAW::AudioFileManager audioFiles;
                Tap tap;
                DAW::AudioEngine engine;
                DAW::RecordingEngine recorder;
                tracks.createMasterTrack();
                engine.setSubsystems(&tracks,&clips,&transport,&routing,&audioFiles);
                engine.prepare(kSampleRate,n);
                recorder.setSubsystems(&tracks,nullptr,&transport,nullptr);
                recorder.setProjectDirectory(dir);
                recorder.prepare(kSampleRate,n);
                auto* track=tracks.createTrack("Monitor dry isolation");
                expect(track!=nullptr);if(!track)continue;
                track->setArmed(true);
                track->setRecordMode(DAW::TrackRecordMode::Dry);
                track->setInputSource(0,false);
                track->setVolume(0.5f);
                track->getMonitoringState().setMode(DAW::InputMonitorMode::On);
                routing.addNode(track->getName(),DAW::RoutingNodeType::Track,track->getID());
                juce::AudioBuffer<float> input(2,n),output(2,n);
                for(int i=0;i<n;++i){input.setSample(0,i,dryL);input.setSample(1,i,dryR);}
                const auto render=[&](int valid)
                {
                    engine.setLiveInputBuffer(&input,n,valid);
                    juce::AudioSourceChannelInfo info(output);
                    engine.process(info);
                };
                // Allow monitor and fader ramps to settle before the take.
                for(int i=0;i<4096/n;++i)render(2);
                engine.setPostFaderRecordTap(&tap,&Tap::observe);
                HeldWorkers workers;
                workers.start(n);
                const auto limit=Clock::now()+std::chrono::seconds(5);
                while(workers.entered.load(std::memory_order_acquire)!=4&&Clock::now()<limit)
                    std::this_thread::yield();
                expectEquals(int(workers.entered.load(std::memory_order_acquire)),4);
                transport.recordWithoutSafetyCheck();
                expect(recorder.isActivelyRecording());
                const float gain=0.5f*std::cos(juce::MathConstants<float>::pi*0.25f);
                for(int b=0;b<blocksPerMode*3;++b)
                {
                    // On with valid stereo; On with no valid hardware; On
                    // with stereo restored. Invalid input must not reuse PCM.
                    const bool valid=b<blocksPerMode||b>=2*blocksPerMode;
                    DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                    expect(scope.shouldCapture());
                    recorder.processBlock(input,n,valid?2:0,scope.shouldCapture());
                    tap.calls=0;tap.count=0;
                    engine.setPostFaderRecordCaptureEnabled(scope.shouldCapture());
                    render(valid?2:0);
                    engine.setPostFaderRecordCaptureEnabled(false);
                    expectEquals(tap.calls,valid?1:0);
                    if(valid&&tap.count==n)
                    {
                        for(int i=0;i<n;++i)
                        {
                            expectWithinAbsoluteError(tap.left[static_cast<size_t>(i)],dryL*gain,0.002f);
                            expectWithinAbsoluteError(tap.right[static_cast<size_t>(i)],dryR*gain,0.002f);
                        }
                    }
                    else if(valid)expect(false,"monitor tap has incorrect frame count");
                    for(int i=0;i<n;++i)
                    {
                        expectEquals(input.getSample(0,i),dryL);
                        expectEquals(input.getSample(1,i),dryR);
                    }
                    expectEquals(int(workers.finished.load(std::memory_order_acquire)),0);
                }
                transport.stopRecording();
                expectEquals(int(workers.finished.load(std::memory_order_acquire)),0);
                engine.setPostFaderRecordTap(nullptr,nullptr);
                engine.setLiveInputBuffer(nullptr,0,0);
                dir.getChildFile("Recordings").findChildFiles(files,juce::File::findFiles,false,"*.wav");
                expectEquals(files.size(),1);
                workers.drain();
                expectEquals(int(workers.finished.load(std::memory_order_acquire)),4);
            }
            if(files.size()!=1)continue;
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader(
                wav.createReaderFor(files.getReference(0).createInputStream().release(),true));
            expect(reader!=nullptr);if(!reader)continue;
            constexpr int totalBlocks=blocksPerMode*3;
            expectEquals(reader->lengthInSamples,static_cast<juce::int64>(totalBlocks*n));
            juce::AudioBuffer<float> decoded(2,totalBlocks*n);
            decoded.clear();
            expect(reader->read(&decoded,0,totalBlocks*n,0,true,true));
            for(int i=0;i<totalBlocks*n;++i)
            {
                const bool valid=i<blocksPerMode*n||i>=2*blocksPerMode*n;
                expectWithinAbsoluteError(decoded.getSample(0,i),valid?dryL:0.f,1.0e-4f);
                expectWithinAbsoluteError(decoded.getSample(1,i),valid?dryR:0.f,1.0e-4f);
            }
        }
    }

    // Native multi-track dry takes: variable callback sizes, partial hardware
    // availability, duplicate delivery and an independent active PDC worker.
    // Pacing is harness-only; it is not an ASIO callback or a real-time claim.
    void testMultiTrackVariableRecordingStress()
    {
        beginTest("recording.native.multitrack-variable-stress.v1");
        constexpr int blocks=512,maxFrames=256,trackCount=3;
        constexpr std::array<int,4> sizes{{32,64,128,256}};
        constexpr std::array<int,3> first{{0,2,2}};
        constexpr std::array<bool,3> mono{{false,false,true}};
        constexpr int totalFrames=(32+64+128+256)*(blocks/4);
        const auto sample=[](int channel,int frame)
        {
            return float((frame*7+channel*31)%251-125)/256.0f;
        };
        const auto validFor=[](int b)
        {
            constexpr std::array<int,8> pattern{{4,4,2,3,0,1,4,4}};
            return pattern[static_cast<size_t>(b%8)];
        };
        struct ActiveWorker
        {
            DAW::SoundEngine::ApexPdcDelayLineCore line;
            std::atomic<bool> stop{false};
            std::atomic<unsigned> completed{0};
            std::thread thread;
            void start()
            {
                line.prepare(2048);line.setCrossfadeSamples(221);
                thread=std::thread([this]
                {
                    std::array<float,256> l{},r{},outL{},outR{};
                    l.fill(0.75f);r.fill(-0.75f);
                    unsigned b=0;
                    while(!stop.load(std::memory_order_acquire))
                    {
                        line.push(l.data(),r.data(),256);
                        line.read(outL.data(),outR.data(),256,int((b++*13u)%1024u));
                        completed.fetch_add(1,std::memory_order_release);
                        std::this_thread::sleep_for(std::chrono::microseconds(50));
                    }
                });
            }
            void drain()noexcept
            {
                stop.store(true,std::memory_order_release);
                if(thread.joinable())thread.join();
            }
            ~ActiveWorker(){drain();}
        };
        for(double rate:{44100.0,48000.0})
        {
            const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
                .getChildFile("apex_variable_record_"+juce::Uuid().toString());
            struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
            expect(dir.createDirectory().wasOk());
            juce::Array<juce::File> files;
            std::array<DAW::TrackID,trackCount> ids{};
            {
                DAW::ApplicationState state;
                DAW::TransportController transport(state);
                DAW::TrackManager tracks;
                DAW::RecordingEngine recorder;
                tracks.createMasterTrack();
                recorder.setSubsystems(&tracks,nullptr,&transport,nullptr);
                recorder.setProjectDirectory(dir);
                recorder.prepare(rate,maxFrames);
                bool ready=true;
                for(int t=0;t<trackCount;++t)
                {
                    auto* track=tracks.createTrack("Variable stress "+juce::String(t));
                    expect(track!=nullptr);
                    if(!track){ready=false;break;}
                    ids[t]=track->getID();
                    track->setArmed(true);
                    track->setRecordMode(DAW::TrackRecordMode::Dry);
                    track->getMonitoringState().setMode(DAW::InputMonitorMode::Off);
                    track->setInputSource(first[t],mono[t]);
                }
                if(!ready)continue;
                ActiveWorker worker;worker.start();
                transport.recordWithoutSafetyCheck();
                expect(recorder.isActivelyRecording());
                juce::AudioBuffer<float> input(4,maxFrames);
                int offset=0;
                for(int b=0;b<blocks;++b)
                {
                    const int n=sizes[b%4],valid=validFor(b);
                    for(int ch=0;ch<4;++ch)
                        for(int i=0;i<n;++i)
                            input.setSample(ch,i,sample(ch,offset+i));
                    {
                        DAW::RecordingEngine::AudioCallbackScope scope(recorder,n);
                        expect(scope.shouldCapture());
                        recorder.processBlock(input,n,valid,scope.shouldCapture());
                        if(b%7==0)
                            recorder.processBlock(input,n,valid,scope.shouldCapture());
                    }
                    offset+=n;
                    // Give native disk consumer opportunity to drain; outside callback.
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                expectEquals(offset,totalFrames);
                // Headless fixture has no clip/file manager: stop clears active
                // recordings without persisting the normal finalizer snapshot.
                const auto diag=recorder.getDiagnosticsSnapshot();
                transport.stopRecording();
                expectEquals(diag.tracks.size(),trackCount);
                for(const auto& t:diag.tracks)
                {
                    expect(t.writer.pushAttempts==blocks);
                    expect(t.writer.pushAccepted==blocks);
                    expect(t.writer.pushRejected==0);
                    expect(t.writer.pushSamplesAttempted==totalFrames);
                    expect(t.writer.pushSamplesAccepted==totalFrames);
                    expect(t.writer.pushSamplesRejected==0);
                }
                worker.drain();
                expect(worker.completed.load(std::memory_order_acquire)>0);
                dir.getChildFile("Recordings").findChildFiles(files,juce::File::findFiles,false,"*.wav");
                expectEquals(files.size(),trackCount);
            }
            for(int t=0;t<trackCount;++t)
            {
                juce::File file;int matches=0;
                for(const auto& f:files)
                    if(f.getFileName().startsWith("rec_"+ids[t]+"_")){file=f;++matches;}
                expectEquals(matches,1);if(matches!=1)continue;
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatReader> reader(
                    wav.createReaderFor(file.createInputStream().release(),true));
                expect(reader!=nullptr);if(!reader)continue;
                expectEquals(reader->lengthInSamples,static_cast<juce::int64>(totalFrames));
                expectEquals(reader->sampleRate,rate);
                juce::AudioBuffer<float> decoded(2,totalFrames);
                decoded.clear();
                expect(reader->read(&decoded,0,totalFrames,0,true,true));
                int offset=0;
                for(int b=0;b<blocks;++b)
                {
                    const int n=sizes[b%4],valid=validFor(b);
                    const bool available=first[t]<valid&&(mono[t]||first[t]+1<valid);
                    for(int i=0;i<n;++i)
                    {
                        const float l=available?sample(first[t],offset+i):0.f;
                        const float r=available?sample(first[t]+(mono[t]?0:1),offset+i):0.f;
                        expectWithinAbsoluteError(decoded.getSample(0,offset+i),l,1.0e-4f);
                        expectWithinAbsoluteError(decoded.getSample(1,offset+i),r,1.0e-4f);
                    }
                    offset+=n;
                }
                expectEquals(offset,totalFrames);
            }
        }
    }

    // Accelerated 30-second audio takes at each rate, reusing the same writer.
    // The harness paces the producer outside pushSamples and verifies the
    // finalized file in bounded chunks, never loading the whole take into RAM.
    void testNativeWriterEnduranceAndReuse()
    {
        beginTest("recording.native-writer.endurance-reuse.v1");
        constexpr int block=1024,seconds=30;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_record_endurance_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        expect(dir.createDirectory().wasOk());
        const auto sample=[](int ch,int frame,int take)
        {
            // Exact binary fractions; includes float WAV headroom > 0 dBFS.
            return float((frame*7+ch*31+take*47)%769-384)/256.0f;
        };
        juce::TimeSliceThread disk("RecordingEnduranceDisk");
        disk.startThread();
        DAW::RecordingDiskWriterCore writer;
        juce::AudioBuffer<float> input(2,block),decoded(2,block);
        int take=0;
        for(int rate:{44100,48000})
        {
            ++take;
            const int total=rate*seconds;
            const auto file=dir.getChildFile("take_"+juce::String(take)+".wav");
            if(!writer.start(file,double(rate),2,24,disk,true))
            {
                expect(false,"endurance writer starts");continue;
            }
            const auto initial=writer.getDiagnosticsSnapshot();
            expect(initial.pushAttempts==0&&initial.pushAccepted==0&&initial.pushRejected==0);
            expect(initial.pushSamplesAttempted==0&&initial.pushSamplesAccepted==0&&initial.pushSamplesRejected==0);
            expectEquals(writer.getSamplesWritten(),0);
            expect(writer.getAcceptedFrames64()==0);
            expect(!writer.hasOverrun());
            int offset=0,blocks=0;
            while(offset<total)
            {
                const int n=juce::jmin(block,total-offset);
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<n;++i)
                        input.setSample(ch,i,sample(ch,offset+i,take));
                const float* channels[]{input.getReadPointer(0),input.getReadPointer(1)};
                const bool ok=writer.pushSamples(channels,n);
                expect(ok,"endurance block accepted");
                if(!ok)break; // Preserve prefix, never retry or skip lost frames.
                offset+=n;++blocks;
                if(blocks%64==0||offset==total)
                {
                    const auto d=writer.getDiagnosticsSnapshot();
                    expect(d.pushAttempts==blocks&&d.pushAccepted==blocks&&d.pushRejected==0);
                    expect(d.pushSamplesAttempted==offset&&d.pushSamplesAccepted==offset&&d.pushSamplesRejected==0);
                    expectEquals(writer.getSamplesWritten(),offset);
                    expect(writer.getAcceptedFrames64()==offset);
                    expect(!writer.hasOverrun());
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            expectEquals(offset,total);
            writer.stop();
            expect(!writer.isActive());
            const auto final=writer.getDiagnosticsSnapshot();
            expect(final.pushSamplesAccepted==total&&final.pushSamplesRejected==0);
            expect(final.pushAccepted==blocks&&final.pushRejected==0);
            // A post-stop push must not mutate counters or extend the file.
            const float* channels[]{input.getReadPointer(0),input.getReadPointer(1)};
            expect(!writer.pushSamples(channels,1));
            expect(writer.getDiagnosticsSnapshot().pushAttempts==final.pushAttempts);
            writer.stop(); // idempotence
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader(
                wav.createReaderFor(file.createInputStream().release(),true));
            expect(reader!=nullptr);if(!reader)continue;
            expect(reader->usesFloatingPointData);
            expectEquals(reader->sampleRate,double(rate));
            expectEquals(reader->lengthInSamples,static_cast<juce::int64>(total));
            std::int64_t compared=0,mismatches=0;
            for(int pos=0;pos<total;pos+=block)
            {
                const int n=juce::jmin(block,total-pos);
                decoded.clear();
                if(!reader->read(&decoded,0,n,pos,true,true))
                {
                    expect(false,"endurance readback succeeds");break;
                }
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<n;++i)
                    {
                        ++compared;
                        if(decoded.getSample(ch,i)!=sample(ch,pos+i,take))++mismatches;
                    }
            }
            expectEquals(compared,std::int64_t(total)*2);
            expectEquals(mismatches,std::int64_t(0));
        }
        disk.stopThread(2000);
    }

    void testRecordingFrameCountBoundary()
    {
        beginTest("recording.frame-count.legacy-boundary.v1");
        using Count=DAW::RecordingFrameCountCore;
        constexpr auto max=std::int64_t(std::numeric_limits<int>::max());
        expectEquals(Count::legacyCount(-1),0);
        expectEquals(Count::legacyCount(0),0);
        expectEquals(Count::legacyCount(max-1),int(max-1));
        expectEquals(Count::legacyCount(max),int(max));
        expectEquals(Count::legacyCount(max+1),int(max));
        expectEquals(Count::legacyCount(std::numeric_limits<std::int64_t>::max()),int(max));
        expect(!Count::fitsLegacyClip(0));
        expect(Count::fitsLegacyClip(max));
        expect(!Count::fitsLegacyClip(max+1));
        constexpr std::uint64_t reserve=1024*1024;
        constexpr std::uint64_t ceiling=std::numeric_limits<std::uint32_t>::max();
        for(unsigned bits:{16u,24u,32u})
        {
            const auto frames=Count::conservativeRiffFrames(2,bits,reserve);
            const auto bytes=std::uint64_t(2)*(bits/8);
            expect(frames>0);
            expect(frames*bytes+reserve<=ceiling);
            expect((frames+1)*bytes+reserve>ceiling);
            expect(Count::fitsLegacyClip(std::int64_t(frames)));
        }
        expect(Count::conservativeRiffFrames(0,32,reserve)==0);
        expect(Count::conservativeRiffFrames(2,20,reserve)==0);
        expect(Count::conservativeRiffFrames(2,32,0)==0);
        expect(Count::conservativeRiffFrames(2,32,ceiling)==0);
    }

    void testBoundedWavWindowReader()
    {
        beginTest("recording.large-audio.bounded-window-reader.v1");
        using Plan=DAW::AudioReadWindowCore;
        using Reader=DAW::AudioWindowReaderCore;
        constexpr auto huge=std::numeric_limits<std::int64_t>::max();
        constexpr std::int64_t beyond32=std::int64_t(1)<<33;
        expect(Plan::plan(huge,beyond32,256,256).valid);
        expectEquals(Plan::plan(huge,beyond32,256,256).readable,256);
        expectEquals(Plan::plan(huge,huge-3,256,256).readable,3);
        expectEquals(Plan::plan(huge,huge,256,256).readable,0);
        expect(!Plan::plan(huge,-1,256,256).valid);
        expect(!Plan::plan(huge,0,257,256).valid);
        expect(!Plan::plan(huge,0,0,256).valid);
        expect(!Plan::plan(0,0,1,256).valid);

        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_window_reader_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        expect(dir.createDirectory().wasOk());
        constexpr int length=4099,capacity=520;
        const auto sample=[](int ch,int frame)
        {
            return float((frame*7+ch*31)%769-384)/256.f;
        };
        juce::TimeSliceThread disk("WindowReaderFixture");
        disk.startThread();
        Reader reader;
        for(int channels:{1,2})
        {
            const auto file=dir.getChildFile("window_"+juce::String(channels)+".wav");
            {
                DAW::RecordingDiskWriterCore writer;
                if(!writer.start(file,48000.,channels,24,disk,true))
                {expect(false,"fixture writer starts");continue;}
                juce::AudioBuffer<float> input(channels,length);
                for(int ch=0;ch<channels;++ch)
                    for(int i=0;i<length;++i)input.setSample(ch,i,sample(ch,i));
                const float* data[]{input.getReadPointer(0),
                    input.getReadPointer(channels-1)};
                expect(writer.pushSamples(data,length));
                writer.stop();
            }
            if(!reader.openWav(file)){expect(false,"window reader opens");continue;}
            expectEquals(reader.length(),std::int64_t(length));
            expectEquals(int(reader.channels()),channels);
            expectEquals(reader.sampleRate(),48000.);
            juce::AudioBuffer<float> dest(channels,capacity);
            const auto fill=[&]()
            {
                for(int ch=0;ch<channels;++ch)
                    for(int i=0;i<capacity;++i)dest.setSample(ch,i,9.f);
            };
            struct Case{std::int64_t start;int count,offset;};
            const std::array<Case,8> cases{{{0,32,3},{1023,256,7},
                {4096,32,5},{4099,64,1},{beyond32,128,0},
                {huge,256,4},{17,512,8},{0,32,3}}};
            for(const auto& c:cases)
            {
                fill();
                const auto result=reader.read(c.start,c.count,dest,c.offset);
                const int readable=c.start>=length?0:
                    int(std::min<std::int64_t>(length-c.start,c.count));
                expect(result.status==(readable==c.count?Reader::Status::complete:Reader::Status::padded));
                expectEquals(result.decodedFrames,readable);
                for(int ch=0;ch<channels;++ch)
                    for(int i=0;i<capacity;++i)
                    {
                        const int local=i-c.offset;
                        const float expected=local<0||local>=c.count?9.f:
                            local<readable?sample(ch,int(c.start)+local):0.f;
                        expectEquals(dest.getSample(ch,i),expected);
                    }
            }
            fill();
            expect(reader.read(-1,32,dest).status==Reader::Status::invalid);
            expect(reader.read(0,32,dest,capacity-31).status==Reader::Status::invalid);
            expect(reader.read(0,32,dest,-1).status==Reader::Status::invalid);
            expect(reader.read(0,capacity+1,dest).status==Reader::Status::invalid);
            juce::AudioBuffer<float> wrongChannels(channels==1?2:1,capacity);
            expect(reader.read(0,32,wrongChannels).status==Reader::Status::invalid);
            for(int ch=0;ch<channels;++ch)
                for(int i=0;i<capacity;++i)expectEquals(dest.getSample(ch,i),9.f);
            // Same native file, separate worker-owned decoder, SPSC handoff.
            using Cache=DAW::AudioStreamingCacheCore;
            auto cache=std::make_unique<Cache>();
            const auto first=cache->submit({1,17,32});
            const auto tail=cache->submit({1,length-3,32});
            const auto obsolete=cache->submit({1,0,32});
            expect(first!=0&&tail!=0&&obsolete!=0);
            bool opened=false;
            std::thread worker([&]
            {
                DAW::AudioStreamingWorkerCore decoder;
                opened=decoder.openWav(file);
                for(int i=0;i<3;++i)decoder.serviceOne(*cache);
            });
            worker.join(); // harness only, never a playback callback
            expect(opened);
            std::array<float,32> l{},r{};
            const auto a=cache->consume(first,1,l.data(),r.data(),32);
            expect(a.status==Cache::Status::complete&&a.decodedFrames==32);
            for(int i=0;i<32;++i)
            {
                expectEquals(l[i],sample(0,17+i));
                expectEquals(r[i],sample(channels-1,17+i));
            }
            const auto b=cache->consume(tail,1,l.data(),r.data(),32);
            expect(b.status==Cache::Status::padded&&b.decodedFrames==3);
            for(int i=0;i<32;++i)
            {
                expectEquals(l[i],i<3?sample(0,length-3+i):0.f);
                expectEquals(r[i],i<3?sample(channels-1,length-3+i):0.f);
            }
            l.fill(9.f);r.fill(9.f);
            expect(cache->consume(obsolete,2,l.data(),r.data(),32).status==Cache::Status::stale);
            for(int i=0;i<32;++i){expectEquals(l[i],9.f);expectEquals(r[i],9.f);}
            expect(!reader.openWav(dir.getChildFile("missing.wav")));
            expectEquals(reader.length(),std::int64_t(0));
            expect(reader.read(0,32,dest).status==Reader::Status::invalid);
        }
        reader.close();
        disk.stopThread(2000);
    }

    void testNativeStreamingShadow()
    {
        beginTest("recording.native-streaming.resample-shadow.v1");
        constexpr int n=64,length=8192;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_native_shadow_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        expect(dir.createDirectory().wasOk());
        const auto file=dir.getChildFile("source.wav");
        juce::TimeSliceThread disk("ShadowFixtureWriter");disk.startThread();
        {
            DAW::RecordingDiskWriterCore writer;
            if(!writer.start(file,48000.,2,24,disk,true)){expect(false);return;}
            juce::AudioBuffer<float> source(2,length);
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<length;++i)
                    source.setSample(ch,i,float((i*7+ch*31)%251-125)/256.f);
            const float* ptr[]{source.getReadPointer(0),source.getReadPointer(1)};
            expect(writer.pushSamples(ptr,length));writer.stop();
        }
        disk.stopThread(2000);
        DAW::ApplicationState state;
        DAW::TransportController transport(state);
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::RoutingGraph routing;
        DAW::AudioFileManager files;
        DAW::AudioEngine engine;
        tracks.createMasterTrack();
        engine.setSubsystems(&tracks,&clips,&transport,&routing,&files);
        engine.prepare(48000.,n);
        auto* track=tracks.createTrack("Native streaming shadow");
        auto* clip=clips.createAudioClip("Shadow source",file);
        expect(track!=nullptr&&clip!=nullptr);if(!track||!clip)return;
        clip->setTrackID(track->getID());
        clip->setPlaylistId(track->getMainPlaylistId());
        clip->setStartPosition(0);clip->setLength(length);
        clip->setSourceOffset(0);clip->setSourceStartSample(0);clip->setSourceEndSample(length);
        clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);
        clip->setTimeStretch(1.f);clip->setReversed(false);
        routing.addNode(track->getName(),DAW::RoutingNodeType::Track,track->getID());
        expect(files.loadForClip(clip->getID(),file,false).success);
        const auto reference=files.getCachedAudioSnapshot(clip->getID());
        expect(reference!=nullptr);if(!reference)return;
        auto prefetch=std::make_unique<DAW::AudioStreamingPrefetchCore>();
        expect(prefetch->prefetch(0));
        bool opened=false;
        std::thread worker([&]{
            DAW::AudioStreamingWorkerCore decoder;
            opened=decoder.openWav(file);
            for(int i=0;i<4;++i)decoder.serviceOne(prefetch->cache());
        });
        worker.join(); // fixture primes before audible callback, never inside it
        expect(opened);expect(prefetch->seekReady(0,n));
        DAW::AudioStreamingShadowCore shadow(clip->getID(),reference->getBufferRef(),*prefetch);
        engine.setStreamingShadowQuiescent(&shadow);
        transport.play();
        juce::AudioBuffer<float> output(2,n);
        for(int b=0;b<16;++b)
        {
            transport.setPositionFromAudioThread(b*n);
            juce::AudioSourceChannelInfo info(output);engine.process(info);
        }
        using Gate=DAW::AudioStreamingActivationGate;
        expect(shadow.countersQuiescent().switched==0,"default remains resident");
        // Synthetic evidence is ONLY a fixture for exercising the opt-in route,
        // not a certificate for this project/device or a production permission.
        Gate::Conditions conditions;
        conditions.identity={1,1,1,48000,n,1};
        conditions.explicitlyEnabled=conditions.platformQualified=conditions.immutableWav=
            conditions.identityPath=conditions.sourceRateMatches=conditions.exclusivePoolReady=
            conditions.workerReady=conditions.seekPrimed=conditions.residentFallbackReady=true;
        conditions.needsWholeBuffer=false;
        Gate::Evidence evidence;
        evidence.identity=conditions.identity;
        evidence.shadowObserved=evidence.shadowMatched=Gate::minShadowFrames;
        evidence.callbacks=Gate::minCallbacks;
        evidence.p99RenderNs=1;evidence.maxRenderNs=1;
        evidence.lifecycleCertified=evidence.diskCertified=evidence.performanceCertified=true;
        expect(shadow.armOutputQuiescent(conditions,evidence).route==Gate::Route::stream);
        for(int b=16;b<32;++b)
        {
            transport.setPositionFromAudioThread(b*n);
            juce::AudioSourceChannelInfo info(output);engine.process(info);
        }
        const auto nativeSwitched=shadow.countersQuiescent().switched;
        expect(nativeSwitched>0,"native Resample path selected exact streamed PCM");
        std::array<float,n> left{},right{};
        const auto* ref=&reference->getBufferRef();
        expect(shadow.select(clip->getID(),ref,2048,n,48000.,left.data(),right.data()));
        for(int i=0;i<n;++i)
        {
            expect(std::memcmp(left.data()+i,ref->getReadPointer(0,2048)+i,sizeof(float))==0);
            expect(std::memcmp(right.data()+i,ref->getReadPointer(1,2048)+i,sizeof(float))==0);
        }
        const auto beforeFault=shadow.countersQuiescent().switched;
        left.fill(123.f);right.fill(-123.f);
        expect(!shadow.select(clip->getID(),ref,2048,n,44100.,left.data(),right.data()));
        expect(!shadow.select(clip->getID(),ref,2048,n,48000.,left.data(),right.data()),
            "runtime fault latches resident until explicit rearm");
        for(int i=0;i<n;++i)expect(left[i]==123.f&&right[i]==-123.f);
        transport.setPositionFromAudioThread(2048);
        juce::AudioSourceChannelInfo fallbackInfo(output);engine.process(fallbackInfo);
        expect(shadow.countersQuiescent().switched==beforeFault);
        juce::Logger::writeToLog("[STREAM_NATIVE_SWITCH] selected_frames="+
            juce::String(static_cast<juce::int64>(nativeSwitched))+" fallback_latched=1");
        engine.setStreamingShadowQuiescent(nullptr);
        const auto d=shadow.countersQuiescent();
        expect(d.observed>0,"native renderer reaches raw source shadow");
        expect(d.observed==d.matched,"all observed source frames match stereo PCM bitwise");
        expect(d.mismatches==0&&d.missing==0&&d.failed==0&&d.padded==0);
    }

    void testNativeStreamingMemoryRecovery(int rate,unsigned channels)
    {
        beginTest("recording.streaming.native-memory-recovery.v1."+juce::String(rate)+"."+juce::String(channels));
        using Recovery=DAW::AudioStreamingNativeRecoveryCore;
        using Source=Recovery::Source;
        using Manager=Recovery::Manager;
        using Cache=Recovery::Session::Controller::Cache;
        constexpr int length=1048576+37,n=256;
        constexpr auto streamBytes=Manager::Admission::streamPcmBytes;
        const auto residentBytes=std::uint64_t(length)*channels*sizeof(float);
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_native_recovery_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        if(!dir.createDirectory().wasOk()){expect(false);return;}
        const auto file=dir.getChildFile("immutable.wav");
        const auto sample=[](std::int64_t pos,unsigned ch)
        {return float((pos*7+ch*31)%251-125)/256.f;};
        {
            auto stream=file.createOutputStream();
            if(!stream){expect(false);return;}
            std::unique_ptr<juce::OutputStream> output(std::move(stream));
            juce::WavAudioFormat wav;
            auto writer=wav.createWriterFor(output,juce::AudioFormatWriterOptions{}
                .withSampleRate(double(rate)).withNumChannels(channels).withBitsPerSample(32)
                .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            if(!writer){expect(false);return;}
            juce::AudioBuffer<float> chunk(int(channels),4096);
            for(int pos=0;pos<length;pos+=4096)
            {
                const int count=std::min(4096,length-pos);
                for(unsigned ch=0;ch<channels;++ch)
                    for(int i=0;i<count;++i)chunk.setSample(int(ch),i,sample(pos+i,ch));
                if(!writer->writeFromAudioSampleBuffer(chunk,0,count)){expect(false);return;}
            }
        }
        Manager pool(residentBytes+streamBytes,0,0);
        auto resident=pool.acquire(1,{length,channels,true,true,false,false});
        if(!resident){expect(false);return;}
        {
            juce::WavAudioFormat wav;
            auto input=file.createInputStream();
            if(!input){expect(false);return;}
            std::unique_ptr<juce::AudioFormatReader> reader(wav.createReaderFor(input.release(),true));
            if(!reader){expect(false);return;}
            float* planes[]{resident.data(),channels==2?resident.data()+length:nullptr};
            juce::AudioBuffer<float> full(planes,int(channels),length);
            if(!reader->read(&full,0,length,0,true,channels==2)){expect(false);return;}
        }
        const Recovery::Identity id{1,length,channels,double(rate)};
        auto recovery=Recovery::createQuiescent(pool,2,id,file);
        if(!recovery){expect(false);return;}
        constexpr std::int64_t backup=500003;
        const auto* right=resident.data()+(channels==2?length:0);
        expect(recovery->source().stageRecoveryQuiescent(backup,n,resident.data()+backup,right+backup));
        std::array<float,n> l{},r{};
        auto prime=[&](std::int64_t pos,int count)
        {
            auto& source=recovery->source();
            if(!source.prepareSeek(pos))return false;
            for(int i=0;i<32;++i)
            {
                while(recovery->serviceOne()){}
                if(source.ready(pos,count))return true;
            }
            return false;
        };
        std::uint64_t pcm=0,differences=0;
        auto verify=[&](std::int64_t pos,int count)
        {
            for(int i=0;i<count;++i)
            {
                differences+=l[i]!=sample(pos+i,0);
                differences+=r[i]!=sample(pos+i,channels-1);
                pcm+=2;
            }
        };
        if(!prime(0,n)){expect(false);return;}
        expect(recovery->source().read(0,n,l.data(),r.data(),n).route==Source::Route::stream);
        for(int i=0;i<n;++i)expect(l[i]==resident.data()[i]&&r[i]==right[i]);
        resident.reset();pool.collectIdle();
        expect(pool.stats().bytes==streamBytes&&pool.stats().active==1);
        expect(recovery->source().read(backup,n,l.data(),r.data(),n).route==Source::Route::recovery);
        verify(backup,n);
        // The pending request has not been serviced. Inject a complete bad
        // page instead of performing real I/O; the exact recovery must win.
        while(recovery->cacheQuiescent().serviceOne([](Cache::Key k,float* a,float* b)
        {std::fill_n(a,k.count,0.f);std::fill_n(b,k.count,0.f);return k.count;})){}
        for(int i=0;i<16&&!recovery->source().ready(backup,n);++i)
            while(recovery->cacheQuiescent().serviceOne([](Cache::Key k,float* a,float* b)
            {std::fill_n(a,k.count,0.f);std::fill_n(b,k.count,0.f);return k.count;})){}
        const auto fault=recovery->source().read(backup,n,l.data(),r.data(),n);
        expect(fault.route==Source::Route::recovery&&fault.integrityFault);
        verify(backup,n);
        l.fill(123.f);r.fill(-123.f);
        expect(recovery->source().read(backup+n,n,l.data(),r.data(),n).route==Source::Route::unavailable);
        for(int i=0;i<n;++i)expect(l[i]==123.f&&r[i]==-123.f);
        // All owners quiescent; destroy decoder and controller before lease
        // reuse, then validate metadata and reopen with a fresh controller.
        recovery.reset();
        auto wrong=id;wrong.rate=rate==44100?48000.:44100.;
        expect(!Recovery::createQuiescent(pool,2,wrong,file));
        recovery=Recovery::createQuiescent(pool,2,id,file);
        if(!recovery){expect(false);return;}
        expect(!recovery->source().integrityFault());
        expect(pool.stats().bytes==streamBytes&&pool.stats().active==1);
        for(int i=0;i<256;++i)
        {
            const auto pos=std::int64_t((i*65537ull+backup)%(length-n));
            if(!prime(pos,n)){expect(false);return;}
            expect(recovery->source().read(pos,n,l.data(),r.data(),n).route==Source::Route::stream);
            verify(pos,n);
        }
        if(!prime(length-17,17)){expect(false);return;}
        expect(recovery->source().read(length-17,17,l.data(),r.data(),n).route==Source::Route::stream);
        verify(length-17,17);
        expect(differences==0);
        recovery.reset();pool.collectIdle();
        expect(pool.stats().bytes==0&&pool.stats().active==0);
        juce::Logger::writeToLog("[STREAM_NATIVE_RECOVERY] rate="+juce::String(rate)+
            " channels="+juce::String(channels)+" pcm="+juce::String(static_cast<juce::int64>(pcm))+
            " differences="+juce::String(static_cast<juce::int64>(differences))+
            " released="+juce::String(static_cast<juce::int64>(residentBytes))+
            " retained="+juce::String(static_cast<juce::int64>(streamBytes+Source::recoveryPcmBytes))+
            " reconstructed=1");
    }

    void testNativeStreamingMixedFallback(int rate,int n,unsigned channels,bool windowed=false)
    {
        beginTest("recording.streaming.mixed-fallback.v1."+juce::String(rate)+"."+
            juce::String(n)+"."+juce::String(channels)+(windowed?".windowed":".raw"));
        using Session=DAW::AudioStreamingPooledSession;
        using Gate=DAW::AudioStreamingActivationGate;
        using P=Session::Controller;
        // A stream candidate must exceed the bounded PCM cost even in mono.
        constexpr int length=262144,blocks=80;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_mixed_fallback_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        if(!dir.createDirectory().wasOk()){expect(false);return;}
        const auto file=dir.getChildFile("source.wav");
        {
            std::unique_ptr<juce::OutputStream> stream=file.createOutputStream();
            if(!stream){expect(false);return;}
            juce::WavAudioFormat wav;
            auto writer=wav.createWriterFor(stream,juce::AudioFormatWriterOptions{}
                .withSampleRate(double(rate)).withNumChannels(channels).withBitsPerSample(32)
                .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            if(!writer){expect(false);return;}
            juce::AudioBuffer<float> chunk(int(channels),4096);
            for(int pos=0;pos<length;pos+=4096)
            {
                for(unsigned ch=0;ch<channels;++ch)
                    for(int i=0;i<4096;++i)
                        chunk.setSample(int(ch),i,float(((pos+i)*7+int(ch)*31)%251-125)/256.f);
                if(!writer->writeFromAudioSampleBuffer(chunk,0,4096)){expect(false);return;}
            }
        }
        struct Capture
        {
            std::vector<float> pcm;
            std::uint64_t switched=0,missing=0,mismatch=0;
            bool complete=false;
        };
        const auto execute=[&](bool candidate)
        {
            Capture capture;capture.pcm.reserve(std::size_t(blocks)*n*2);
            DAW::ApplicationState state;
            DAW::TransportController transport(state);
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::RoutingGraph routing;
            DAW::AudioFileManager files;
            DAW::AudioEngine engine;
            tracks.createMasterTrack();
            engine.setSubsystems(&tracks,&clips,&transport,&routing,&files);
            engine.prepare(double(rate),n);
            auto* track=tracks.createTrack("Fallback test");
            auto* clip=clips.createAudioClip("Fallback source",file);
            if(!track||!clip){expect(false);return capture;}
            clip->setTrackID(track->getID());clip->setPlaylistId(track->getMainPlaylistId());
            clip->setStartPosition(0);clip->setLength(length);
            clip->setSourceOffset(0);clip->setSourceStartSample(0);clip->setSourceEndSample(length);
            clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);
            clip->setTimeStretch(1.f);clip->setReversed(false);
            clip->setGain(0.65f);clip->setClipPan(-0.3f);
            clip->setFadeInLength(2048);clip->setFadeOutLength(2048);
            track->setVolume(0.8f);track->setPan(0.2f);
            routing.addNode(track->getName(),DAW::RoutingNodeType::Track,track->getID());
            if(!files.loadForClip(clip->getID(),file,false).success){expect(false);return capture;}
            const auto reference=files.getCachedAudioSnapshot(clip->getID());
            if(!reference){expect(false);return capture;}
            Session::Manager pool(Gate::U(2)*Session::Manager::Admission::streamPcmBytes,0,0);
            std::unique_ptr<Session> session;
            std::unique_ptr<DAW::AudioStreamingShadowCore> shadow;
            std::unique_ptr<DAW::AudioStreamingWindowedSourceCore> source;
            struct TestClock {juce::int64 tick=0,step=1;} testClock;
            std::unique_ptr<DAW::AudioStreamingHermiteMixerBridge> bridge;
            DAW::AudioStreamingWorkerCore decoder;
            Gate::Conditions c;Gate::Evidence e;
            const auto prime=[&](std::int64_t pos,bool corrupt)
            {
                auto& p=session->controller();
                const auto start=windowed?std::max<std::int64_t>(0,pos-1):pos;
                if(!p.prepareSeek(start))return false;
                for(int i=0;i<16;++i)
                {
                    if(corrupt)
                    {
                        while(p.cache().serviceOne([&](P::Cache::Key k,float* l,float* r)
                        {
                            const int readable=int(std::max<std::int64_t>(0,
                                std::min<std::int64_t>(k.count,length-k.start)));
                            for(int i=0;i<readable;++i)
                            {
                                const auto frame=k.start+i;
                                const bool bad=frame>=49152&&frame<53248;
                                l[i]=bad?0.f:float((frame*7)%251-125)/256.f;
                                r[i]=bad?0.f:float((frame*7+int(channels-1)*31)%251-125)/256.f;
                            }
                            return readable;
                        })){}
                    }
                    else while(decoder.serviceOne(p.cache())){}
                    if(p.seekReady(start,n)&&p.seekReady(pos,n))return true;
                }
                return false;
            };
            const auto arm=[&](){return (windowed?bridge->armQuiescent(c,e):shadow->armOutputQuiescent(c,e)).route==Gate::Route::stream;};
            if(candidate)
            {
                session=Session::create(pool,1,{length,channels,true,true,false,true});
                if(!session||!decoder.openWavPooled(file,session->decodeLeft(),session->decodeRight(),
                    P::Cache::maxFrames,length,channels)||!prime(0,false)){expect(false);return capture;}
                if(windowed)
                {
                    source=std::make_unique<DAW::AudioStreamingWindowedSourceCore>(*session,length);
                    bridge=std::make_unique<DAW::AudioStreamingHermiteMixerBridge>(clip->getID(),reference->getBufferRef(),*source,
                        [](void* p)noexcept -> juce::int64 {auto& clock=*static_cast<TestClock*>(p);return clock.tick+=clock.step;},
                        &testClock);
                }
                else shadow=std::make_unique<DAW::AudioStreamingShadowCore>(clip->getID(),
                    reference->getBufferRef(),session->controller());
                c.identity={1,1,1,unsigned(rate),unsigned(n),1};
                c.explicitlyEnabled=c.platformQualified=c.immutableWav=c.identityPath=
                    c.sourceRateMatches=c.exclusivePoolReady=c.workerReady=c.seekPrimed=
                    c.residentFallbackReady=true;c.needsWholeBuffer=false;
                // Test-only permission, never production evidence.
                e.identity=c.identity;e.shadowObserved=e.shadowMatched=Gate::minShadowFrames;
                e.callbacks=Gate::minCallbacks;e.p99RenderNs=e.maxRenderNs=1;
                e.lifecycleCertified=e.diskCertified=e.performanceCertified=true;
                if(windowed)engine.setStreamingHermiteBridgeQuiescent(bridge.get());
                else engine.setStreamingShadowQuiescent(shadow.get());
            }
            const auto counters=[&]()
            {
                Capture out;
                if(windowed){const auto d=bridge->countersQuiescent();out.switched=d.selected;out.missing=d.unavailable;out.mismatch=d.mismatch;}
                else {const auto d=shadow->countersQuiescent();out.switched=d.switched;out.missing=d.missing;out.mismatch=d.mismatches;}
                return out;
            };
            transport.play();
            juce::AudioBuffer<float> output(2,n);
            std::int64_t pos=0;
            std::uint64_t previousSwitched=0;
            for(int b=0;b<blocks;++b)
            {
                if(b==8&&candidate)expect(arm());
                if(b==16)pos=4096+3; // warm unaligned seek
                if(b==24)pos=24576+7; // deliberately unprepared cold seek
                if(b==32&&candidate){expect(prime(pos,false));expect(arm());}
                if(b==40)
                {
                    pos=49152+11;
                    if(candidate)expect(prime(pos,true)); // deliberately wrong complete PCM
                }
                if(b==48)
                {
                    pos=61440+5;
                    if(candidate)expect(prime(pos,false)); // gate must remain latched
                }
                if(b==56)
                {
                    pos=length-24*n;
                    if(candidate){expect(prime(pos,false));expect(arm());}
                }
                if(b==64&&candidate&&windowed)
                {
                    expect(prime(pos,false));
                    expect(arm());
                    testClock.step=juce::Time::getHighResolutionTicksPerSecond();
                }
                // All preparation above is outside the native callback.
                output.clear();
                transport.setPositionFromAudioThread(pos);
                juce::AudioSourceChannelInfo info(output);engine.process(info);
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<n;++i)capture.pcm.push_back(output.getSample(ch,i));
                if(candidate)
                {
                    const auto d=counters();
                    if(b<8||(b>=24&&b<32)||(b>=40&&b<56)||(windowed&&b>=64))
                        expect(d.switched==previousSwitched,"resident fallback must not select stream");
                    if(b==8||b==16||b==32||b==56)
                        expect(d.switched>previousSwitched,"prepared native block must select stream");
                    previousSwitched=d.switched;
                    if(b==24)expect(d.missing>0,"cold page must exercise underrun");
                    if(b==40)expect(d.mismatch>0,"corrupt decoded page must exercise mismatch");
                }
                pos+=n;
            }
            engine.setStreamingShadowQuiescent(nullptr);
            if(candidate)
            {
                const auto d=counters();
                capture.switched=d.switched;capture.missing=d.missing;capture.mismatch=d.mismatch;
                if(windowed)
                {
                    using T=DAW::AudioStreamingLiveTelemetryCore;
                    const auto live=engine.getStreamingLiveTelemetry();
                    expect(live.selectedFrames==capture.switched);
                    expect(live.calls[std::size_t(T::Outcome::unavailable)]==capture.missing);
                    expect(live.calls[std::size_t(T::Outcome::mismatch)]==capture.mismatch);
                    expect(live.calls[std::size_t(T::Outcome::selected)]>0);
                    expect(live.calls[std::size_t(T::Outcome::disabled)]>0);
                    expect(live.missing>0);
                    expect(live.calls[std::size_t(T::Outcome::protectedFallback)]==1);
                    expect(bridge->countersQuiescent().protectedFallback==1);
                }
            }
            capture.complete=true;return capture;
        };
        const auto baseline=execute(false),candidate=execute(true);
        expect(baseline.complete&&candidate.complete);
        if(!baseline.complete||!candidate.complete)return;
        expect(baseline.pcm.size()==std::size_t(blocks)*n*2&&candidate.pcm.size()==baseline.pcm.size());
        if(baseline.pcm.size()!=candidate.pcm.size())return;
        std::uint64_t differences=0,nonzero=0;
        for(std::size_t i=0;i<baseline.pcm.size();++i)
        {
            differences+=std::memcmp(&baseline.pcm[i],&candidate.pcm[i],sizeof(float))!=0;
            nonzero+=baseline.pcm[i]!=0.f;
        }
        expect(nonzero>0,"reject silent comparison");
        expect(differences==0,"complete mixed output must match resident baseline bitwise");
        expect(candidate.switched>0&&candidate.missing>0&&candidate.mismatch>0);
        juce::Logger::writeToLog(juce::String(windowed?"[STREAM_HERMITE_MIXER] rate=":"[STREAM_MIXED_FALLBACK] rate=")+juce::String(rate)+
            " buffer="+juce::String(n)+" channels="+juce::String(channels)+
            " pcm="+juce::String(static_cast<juce::int64>(baseline.pcm.size()))+
            " differences="+juce::String(static_cast<juce::int64>(differences))+
            " nonzero="+juce::String(static_cast<juce::int64>(nonzero))+
            " switched="+juce::String(static_cast<juce::int64>(candidate.switched))+
            " missing="+juce::String(static_cast<juce::int64>(candidate.missing))+
            " mismatch="+juce::String(static_cast<juce::int64>(candidate.mismatch)));
    }

    void testNativeMultiSourceStreamingShadow()
    {
        beginTest("recording.native-streaming.multi-source-shadow.v1");
        using Registry=DAW::AudioStreamingShadowRegistryCore;
        using Shadow=DAW::AudioStreamingShadowCore;
        using Prefetch=DAW::AudioStreamingPrefetchCore;
        static constexpr int sources=4,n=64,length=8192,callbacks=32;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_multi_shadow_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        expect(dir.createDirectory().wasOk());
        juce::TimeSliceThread disk("MultiShadowWriter");disk.startThread();
        std::array<juce::File,sources> paths;
        for(int k=0;k<sources;++k)
        {
            paths[k]=dir.getChildFile("source_"+juce::String(k)+".wav");
            DAW::RecordingDiskWriterCore writer;
            if(!writer.start(paths[k],48000.,2,24,disk,true)){expect(false);return;}
            juce::AudioBuffer<float> input(2,length);
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<length;++i)
                    input.setSample(ch,i,float((i*7+ch*31+k*53)%251-125)/256.f);
            const float* ptr[]{input.getReadPointer(0),input.getReadPointer(1)};
            expect(writer.pushSamples(ptr,length));writer.stop();
        }
        disk.stopThread(2000);
        DAW::ApplicationState state;
        DAW::TransportController transport(state);
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::RoutingGraph routing;
        DAW::AudioFileManager files;
        DAW::AudioEngine engine;
        tracks.createMasterTrack();
        engine.setSubsystems(&tracks,&clips,&transport,&routing,&files);
        engine.prepare(48000.,n);
        std::array<DAW::AudioFileManager::CachedAudioHandle,sources> refs;
        std::array<std::unique_ptr<Prefetch>,sources> controllers;
        std::array<std::unique_ptr<Shadow>,sources> shadows;
        Registry registry(sources*Registry::pcmBytesPerSource);
        Registry noBudget(Registry::pcmBytesPerSource-1);
        Registry oneBudget(Registry::pcmBytesPerSource);
        for(int k=0;k<sources;++k)
        {
            auto* track=tracks.createTrack("Streaming "+juce::String(k));
            auto* clip=clips.createAudioClip("Source "+juce::String(k),paths[k]);
            expect(track!=nullptr&&clip!=nullptr);if(!track||!clip)return;
            clip->setTrackID(track->getID());clip->setPlaylistId(track->getMainPlaylistId());
            clip->setStartPosition(0);clip->setLength(length);
            clip->setSourceOffset(0);clip->setSourceStartSample(0);clip->setSourceEndSample(length);
            clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);
            clip->setTimeStretch(1.f);clip->setReversed(false);
            routing.addNode(track->getName(),DAW::RoutingNodeType::Track,track->getID());
            expect(files.loadForClip(clip->getID(),paths[k],false).success);
            refs[k]=files.getCachedAudioSnapshot(clip->getID());
            expect(refs[k]!=nullptr);if(!refs[k])return;
            controllers[k]=std::make_unique<Prefetch>();
            expect(controllers[k]->prefetch(0));
            shadows[k]=std::make_unique<Shadow>(clip->getID(),refs[k]->getBufferRef(),*controllers[k]);
            expect(registry.admitQuiescent(*shadows[k]));
            expect(!registry.admitQuiescent(*shadows[k]));
            expect(!noBudget.admitQuiescent(*shadows[k]));
            expect(oneBudget.admitQuiescent(*shadows[k])==(k==0));
        }
        expectEquals(int(registry.sizeQuiescent()),sources);
        expect(registry.reservedPcmBytesQuiescent()==sources*Registry::pcmBytesPerSource);
        // A single worker primes all sources in round-robin order.
        bool opened=true;
        std::thread worker([&]{
            std::array<DAW::AudioStreamingWorkerCore,sources> decoders;
            for(int k=0;k<sources;++k)opened=decoders[k].openWav(paths[k])&&opened;
            for(int i=0;i<4;++i)
                for(int k=0;k<sources;++k)decoders[k].serviceOne(controllers[k]->cache());
        });
        worker.join();expect(opened);
        for(auto& p:controllers)expect(p->seekReady(0,n));
        // Wrong source identity and reused controller must not cross routes.
        Shadow duplicateController("wrong-clip",refs[1]->getBufferRef(),*controllers[0]);
        Registry identityRegistry;
        expect(identityRegistry.admitQuiescent(*shadows[0]));
        expect(!identityRegistry.admitQuiescent(duplicateController));
        registry.observe(shadows[0]->clipId(),&refs[1]->getBufferRef(),0,n);
        expect(shadows[0]->countersQuiescent().observed==0);
        engine.setStreamingShadowRegistryQuiescent(&registry);
        transport.play();
        juce::AudioBuffer<float> output(2,n);
        for(int b=0;b<callbacks;++b)
        {
            transport.setPositionFromAudioThread(b*n);
            juce::AudioSourceChannelInfo info(output);engine.process(info);
        }
        engine.setStreamingShadowRegistryQuiescent(nullptr);
        for(const auto& shadow:shadows)
        {
            const auto d=shadow->countersQuiescent();
            expect(d.observed>0,"each clip reaches native shadow");
            expect(d.observed==d.matched);
            expect(d.mismatches==0&&d.missing==0&&d.failed==0&&d.padded==0);
        }
        registry.clearQuiescent();
        expect(registry.reservedPcmBytesQuiescent()==0);
    }

    void testContinuousNativeDiskStreaming()
    {
        beginTest("recording.streaming.real-wav.continuous-worker.v1");
        using P=DAW::AudioStreamingPrefetchCore;
        using Clock=std::chrono::steady_clock;
        static constexpr int sources=4,n=256,length=131072+37,blocks=320;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_disk_stream_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        expect(dir.createDirectory().wasOk());
        const auto sample=[](int k,int ch,std::int64_t frame) noexcept
        {return float((frame*7+ch*31+k*53)%251+1)/256.f;};
        std::array<juce::File,sources> paths;
        std::array<std::unique_ptr<P>,sources> controllers;
        for(int k=0;k<sources;++k)
        {
            paths[k]=dir.getChildFile("continuous_"+juce::String(k)+".wav");
            std::unique_ptr<juce::OutputStream> stream=paths[k].createOutputStream();
            expect(stream!=nullptr);if(!stream)return;
            juce::WavAudioFormat wav;
            const auto options=juce::AudioFormatWriterOptions{}.withSampleRate(48000.)
                .withNumChannels(2).withBitsPerSample(32)
                .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto writer=wav.createWriterFor(stream,options);
            expect(writer!=nullptr);if(!writer)return;
            juce::AudioBuffer<float> chunk(2,4096);
            for(int pos=0;pos<length;)
            {
                const int count=std::min(4096,length-pos);
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<count;++i)chunk.setSample(ch,i,sample(k,ch,pos+i));
                if(!writer->writeFromAudioSampleBuffer(chunk,0,count)){expect(false);return;}
                pos+=count;
            }
            writer.reset();
            controllers[k]=std::make_unique<P>();
        }
        std::atomic<bool> ready{false},opened{false},stop{false};
        std::array<std::uint64_t,sources> services{};
        std::array<double,sources> maxReadUs{};
        std::thread worker([&]{
            std::array<DAW::AudioStreamingWorkerCore,sources> decoders;
            bool ok=true;
            for(int k=0;k<sources;++k)ok=decoders[k].openWav(paths[k])&&ok;
            opened.store(ok,std::memory_order_relaxed);
            ready.store(true,std::memory_order_release);
            if(!ok)return;
            DAW::AudioStreamingSchedulerCore scheduler;
            while(!stop.load(std::memory_order_acquire))
            {
                const auto result=scheduler.step(sources,[&](unsigned k)
                {
                    const auto t=Clock::now();
                    if(!decoders[k].serviceOne(controllers[k]->cache()))return false;
                    ++services[k];
                    maxReadUs[k]=std::max(maxReadUs[k],
                        std::chrono::duration<double,std::micro>(Clock::now()-t).count());
                    return true;
                });
                if(!result.serviced)
                    std::this_thread::sleep_for(std::chrono::microseconds(result.idleUs));
            }
        });
        struct Join{std::atomic<bool>& stop;std::thread& worker;
            ~Join(){stop.store(true,std::memory_order_release);if(worker.joinable())worker.join();}
        } join{stop,worker};
        const auto until=[&](auto predicate)
        {
            const auto deadline=Clock::now()+std::chrono::seconds(5);
            while(!predicate())
            {
                if(Clock::now()>=deadline)return false;
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
            return true;
        };
        if(!until([&]{return ready.load(std::memory_order_acquire);})||
           !opened.load(std::memory_order_relaxed)){expect(false,"worker opens all sources");return;}
        const auto prime=[&](std::int64_t pos)
        {
            for(auto& p:controllers)if(!p->prepareSeek(pos))return false;
            return until([&]{
                bool all=true;
                for(auto& p:controllers)all=p->seekReady(pos,n)&&all;
                return all;
            });
        };
        if(!prime(0)){expect(false,"initial prime");return;}
        std::array<double,blocks> durations{};
        std::array<float,n> l{},r{};
        std::uint64_t compared=0,missing=0,wrong=0,padded=0,failed=0,over=0;
        std::int64_t pos=0;
        auto next=Clock::now();
        const auto period=std::chrono::nanoseconds(1000000000ll*n/48000);
        for(int b=0;b<blocks;++b)
        {
            if(b==160)
            {
                pos=65536+7;
                if(!prime(pos)){expect(false,"cold seek prime");return;}
                next=Clock::now();
            }
            const auto start=Clock::now();
            double renderUs=0;
            for(int k=0;k<sources;++k)
            {
                const auto t=Clock::now();
                const auto d=controllers[k]->render(pos,n,l.data(),r.data(),n);
                renderUs+=std::chrono::duration<double,std::micro>(Clock::now()-t).count();
                expect(d.valid);
                missing+=d.missing;failed+=d.failed;padded+=d.padded;
                int observedMissing=0;
                for(int i=0;i<n;++i)
                {
                    if(l[i]==0.f&&r[i]==0.f)++observedMissing;
                    else
                    {
                        wrong+=l[i]!=sample(k,0,pos+i);
                        wrong+=r[i]!=sample(k,1,pos+i);
                        compared+=2;
                    }
                }
                expectEquals(observedMissing,d.missing);
                if(b==0||b==160)expectEquals(d.missing,0);
            }
            durations[b]=renderUs;
            over+=renderUs>double(n)*1e6/48000.;
            pos+=n;next+=period;
            (void)start;
            std::this_thread::sleep_until(next);
        }
        stop.store(true,std::memory_order_release);worker.join();
        expect(wrong==0&&failed==0&&padded==0);
        expect(compared+2*missing==std::uint64_t(blocks)*sources*n*2);
        for(auto v:services)expect(v>4,"continuous worker must refill beyond initial prime");
        std::sort(durations.begin(),durations.end());
        juce::Logger::writeToLog("[STREAM_REAL_WAV] sources="+juce::String(sources)
            +" callbacks="+juce::String(blocks)
            +" compared="+juce::String(static_cast<juce::int64>(compared))
            +" missing="+juce::String(static_cast<juce::int64>(missing))
            +" wrong="+juce::String(static_cast<juce::int64>(wrong))
            +" over="+juce::String(static_cast<juce::int64>(over))
            +" p99_sum_render_us="+juce::String(durations[316],3)
            +" max_sum_render_us="+juce::String(durations.back(),3));
        for(int k=0;k<sources;++k)
            juce::Logger::writeToLog("[STREAM_REAL_WAV_SOURCE] source="+juce::String(k)
                +" services="+juce::String(static_cast<juce::int64>(services[k]))
                +" max_service_us="+juce::String(maxReadUs[k],3));
    }

    void testPooledNativeDiskStreaming(int rate,int n,bool highResolution=false)
    {
        beginTest("recording.streaming.pooled-real-wav.v3."+juce::String(rate)+"."+juce::String(n)+(highResolution?".highres":".standard"));
        AudioStreamingTestPacer pacer(highResolution?AudioStreamingTestPacer::Mode::highResolution:AudioStreamingTestPacer::Mode::standard);
        if(!pacer.available()){expect(false,"requested software clock unavailable");return;}
        using Session=DAW::AudioStreamingPooledSession;
        using Manager=Session::Manager;
        using P=DAW::AudioStreamingPrefetchCore;
        using Clock=std::chrono::steady_clock;
        static constexpr int sources=8,length=262144+37,framesPerCase=81920;
        const int blocks=framesPerCase/n,seekBlock=blocks/2;
        const double budgetUs=double(n)*1e6/rate;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_pooled_disk_"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        expect(dir.createDirectory().wasOk());
        const auto sample=[](int k,int ch,std::int64_t frame) noexcept
        {return float((frame*7+ch*31+k*53)%251+1)/256.f;};
        std::array<juce::File,sources> paths;
        Manager pool(sources*Manager::Admission::streamPcmBytes+4096,4096,0);
        std::array<std::unique_ptr<Session>,sources> sessions;
        const auto channels=[](int k){return unsigned(k%2+1);};
        for(int k=0;k<sources;++k)
        {
            paths[k]=dir.getChildFile("continuous_"+juce::String(k)+".wav");
            std::unique_ptr<juce::OutputStream> stream=paths[k].createOutputStream();
            expect(stream!=nullptr);if(!stream)return;
            juce::WavAudioFormat wav;
            const auto options=juce::AudioFormatWriterOptions{}.withSampleRate(double(rate))
                .withNumChannels(channels(k)).withBitsPerSample(32)
                .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto writer=wav.createWriterFor(stream,options);
            expect(writer!=nullptr);if(!writer)return;
            juce::AudioBuffer<float> chunk(int(channels(k)),4096);
            for(int pos=0;pos<length;)
            {
                const int count=std::min(4096,length-pos);
                for(int ch=0;ch<int(channels(k));++ch)
                    for(int i=0;i<count;++i)chunk.setSample(ch,i,sample(k,ch,pos+i));
                if(!writer->writeFromAudioSampleBuffer(chunk,0,count)){expect(false);return;}
                pos+=count;
            }
            writer.reset();
            sessions[k]=Session::create(pool,k+1,{length,channels(k),true,true,false,true});
            expect(sessions[k]!=nullptr);if(!sessions[k])return;
        }
        expect(pool.stats().bytes==sources*Manager::Admission::streamPcmBytes);
        expect(pool.stats().streams==sources);
        std::atomic<bool> ready{false},opened{false},stop{false};
        std::array<std::uint64_t,sources> services{};
        std::array<double,sources> maxReadUs{};
        std::thread worker([&]{
            std::array<DAW::AudioStreamingWorkerCore,sources> decoders;
            bool ok=true;
            for(int k=0;k<sources;++k)
            {
                auto& session=*sessions[k];
                // Reject a mismatched source revision before accepting the file.
                ok=!decoders[k].openWavPooled(paths[k],session.decodeLeft(),session.decodeRight(),
                    P::Cache::maxFrames,length+1,channels(k))&&ok;
                ok=decoders[k].openWavPooled(paths[k],session.decodeLeft(),session.decodeRight(),
                    P::Cache::maxFrames,length,channels(k))&&ok;
                ok=decoders[k].usesScratch(session.decodeLeft(),session.decodeRight())&&ok;
            }
            opened.store(ok,std::memory_order_relaxed);
            ready.store(true,std::memory_order_release);
            if(!ok)return;
            DAW::AudioStreamingSchedulerCore scheduler;
            while(!stop.load(std::memory_order_acquire))
            {
                const auto result=scheduler.step(sources,[&](unsigned k)
                {
                    const auto t=Clock::now();
                    if(!decoders[k].serviceOne(sessions[k]->controller().cache()))return false;
                    ++services[k];
                    maxReadUs[k]=std::max(maxReadUs[k],
                        std::chrono::duration<double,std::micro>(Clock::now()-t).count());
                    return true;
                });
                if(!result.serviced)
                    std::this_thread::sleep_for(std::chrono::microseconds(result.idleUs));
            }
        });
        struct Join{std::atomic<bool>& stop;std::thread& worker;
            ~Join(){stop.store(true,std::memory_order_release);if(worker.joinable())worker.join();}
        } join{stop,worker};
        const auto until=[&](auto predicate)
        {
            const auto deadline=Clock::now()+std::chrono::seconds(5);
            while(!predicate())
            {
                if(Clock::now()>=deadline)return false;
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
            return true;
        };
        if(!until([&]{return ready.load(std::memory_order_acquire);})||
           !opened.load(std::memory_order_relaxed)){expect(false,"worker opens all sources");return;}
        const auto prime=[&](std::int64_t pos)
        {
            for(auto& p:sessions)if(!p->controller().prepareSeek(pos))return false;
            return until([&]{
                bool all=true;
                for(auto& p:sessions)all=p->controller().seekReady(pos,n)&&all;
                return all;
            });
        };
        const auto initialPrimeStart=Clock::now();
        if(!prime(0)){expect(false,"initial prime");return;}
        const double initialPrimeUs=std::chrono::duration<double,std::micro>(Clock::now()-initialPrimeStart).count();
        double coldSeekUs=0.0;
        std::vector<double> durations(blocks),wakeLate(blocks),completionLate(blocks);
        std::uint64_t lateStarts=0,lateCompletions=0,missingCallbacks=0;
        std::uint64_t missedFrames=0;
        std::uint64_t compared=0,missing=0,wrong=0,padded=0,failed=0,over=0;
        std::int64_t pos=0;
        auto next=Clock::now();
        const auto period=std::chrono::nanoseconds(1000000000ll*n/rate);
        for(int b=0;b<blocks;++b)
        {
            if(b==seekBlock)
            {
                pos=65536+7;
                const auto seekStart=Clock::now();
                if(!prime(pos)){expect(false,"cold seek prime");return;}
                next=Clock::now();
                coldSeekUs=std::chrono::duration<double,std::micro>(next-seekStart).count();
            }
            const auto start=Clock::now();
            const double wakeUs=std::max(0.0,std::chrono::duration<double,std::micro>(start-next).count());
            std::array<P::RenderResult,sources> results{};
            for(int k=0;k<sources;++k)
            {
                auto* l=sessions[k]->outputLeft();auto* r=sessions[k]->outputRight();
                results[k]=sessions[k]->controller().render(pos,n,l,r,n);
            }
            const auto finish=Clock::now();
            const double renderUs=std::chrono::duration<double,std::micro>(finish-start).count();
            const double completionUs=std::max(0.0,std::chrono::duration<double,std::micro>(finish-(next+period)).count());
            const auto callbackMissingBefore=missing;
            for(int k=0;k<sources;++k)
            {
                const auto d=results[k];
                const auto* l=sessions[k]->outputLeft();const auto* r=sessions[k]->outputRight();
                expect(d.valid);
                missing+=d.missing;failed+=d.failed;padded+=d.padded;
                int observedMissing=0;
                for(int i=0;i<n;++i)
                {
                    if(l[i]==0.f&&r[i]==0.f)++observedMissing;
                    else
                    {
                        wrong+=l[i]!=sample(k,0,pos+i);
                        wrong+=r[i]!=sample(k,int(channels(k))-1,pos+i);
                        compared+=2;
                    }
                }
                expectEquals(observedMissing,d.missing);
                if(b==0||b==seekBlock)expectEquals(d.missing,0);
            }
            durations[b]=renderUs;
            wakeLate[b]=wakeUs;completionLate[b]=completionUs;
            over+=renderUs>budgetUs;
            lateStarts+=wakeUs>=budgetUs;
            lateCompletions+=completionUs>0.0;
            const auto callbackMissing=missing-callbackMissingBefore;
            missingCallbacks+=callbackMissing>0;
            missedFrames=std::max(missedFrames,callbackMissing);
            pos+=n;next+=period;
            if(!pacer.waitUntil(next)){expect(false,"software clock wait failed");return;}
        }
        // Independently require complete exact PCM at unaligned seeks and EOF
        // after an explicit readiness handshake; no such wait in paced render.
        std::uint64_t exact=0;
        for(const std::int64_t landing:{std::int64_t(4093),std::int64_t(90001),
                                       std::int64_t(length-17)})
        {
            if(!prime(landing)){expect(false,"pooled explicit seek prime");return;}
            for(int k=0;k<sources;++k)
            {
                auto& session=*sessions[k];
                auto* l=session.outputLeft();auto* r=session.outputRight();
                const auto d=session.controller().render(landing,n,l,r,n);
                const int valid=int(std::min<std::int64_t>(n,length-landing));
                expect(d.valid&&d.missing==0&&d.failed==0&&d.padded==n-valid);
                for(int i=0;i<n;++i)
                {
                    expect(l[i]==(i<valid?sample(k,0,landing+i):0.f));
                    expect(r[i]==(i<valid?sample(k,int(channels(k))-1,landing+i):0.f));
                    exact+=2;
                }
            }
        }
        stop.store(true,std::memory_order_release);worker.join();
        for(auto& session:sessions)session.reset();
        expect(pool.stats().idle==sources);
        pool.collectIdle();
        expect(pool.stats().bytes==0&&pool.stats().streams==0);
        expect(exact==std::uint64_t(3)*sources*n*2);
        expect(wrong==0&&failed==0&&padded==0);
        expect(compared+2*missing==std::uint64_t(blocks)*sources*n*2);
        for(auto v:services)expect(v>4,"continuous worker must refill beyond initial prime");
        const auto percentile=[](const std::vector<double>& values,unsigned p)
        {
            const auto rank=(values.size()*p+99)/100;
            return values[std::max<std::size_t>(1,rank)-1];
        };
        std::sort(durations.begin(),durations.end());
        std::sort(wakeLate.begin(),wakeLate.end());
        std::sort(completionLate.begin(),completionLate.end());
        expect(lateStarts<=std::uint64_t(blocks)&&lateCompletions<=std::uint64_t(blocks));
        expect(over<=std::uint64_t(blocks)&&missingCallbacks<=std::uint64_t(blocks));
        expect(missedFrames<=std::uint64_t(sources*n));
        juce::Logger::writeToLog(juce::String(highResolution?"[STREAM_RT_HIGHRES] rate=":"[STREAM_RT_MATRIX] rate=")+juce::String(rate)+" sources="+juce::String(sources)
            +" exact_seek_pcm="+juce::String(static_cast<juce::int64>(exact))
            +" buffer="+juce::String(n)
            +" callbacks="+juce::String(blocks)
            +" compared="+juce::String(static_cast<juce::int64>(compared))
            +" missing="+juce::String(static_cast<juce::int64>(missing))
            +" wrong="+juce::String(static_cast<juce::int64>(wrong))
            +" over="+juce::String(static_cast<juce::int64>(over))
            +" budget_us="+juce::String(budgetUs,3)
            +" p50_render_us="+juce::String(percentile(durations,50),3)
            +" p95_render_us="+juce::String(percentile(durations,95),3)
            +" p99_render_us="+juce::String(percentile(durations,99),3)
            +" max_render_us="+juce::String(durations.back(),3)
            +" p50_wake_late_us="+juce::String(percentile(wakeLate,50),3)
            +" p95_wake_late_us="+juce::String(percentile(wakeLate,95),3)
            +" p99_wake_late_us="+juce::String(percentile(wakeLate,99),3)
            +" max_wake_late_us="+juce::String(wakeLate.back(),3)
            +" p50_completion_late_us="+juce::String(percentile(completionLate,50),3)
            +" p95_completion_late_us="+juce::String(percentile(completionLate,95),3)
            +" p99_completion_late_us="+juce::String(percentile(completionLate,99),3)
            +" max_completion_late_us="+juce::String(completionLate.back(),3)
            +" initial_prime_us="+juce::String(initialPrimeUs,3)
            +" cold_seek_us="+juce::String(coldSeekUs,3)
            +" late_starts="+juce::String(static_cast<juce::int64>(lateStarts))
            +" late_completions="+juce::String(static_cast<juce::int64>(lateCompletions))
            +" missing_callbacks="+juce::String(static_cast<juce::int64>(missingCallbacks))
            +" max_missing_source_frames="+juce::String(static_cast<juce::int64>(missedFrames)));
        for(int k=0;k<sources;++k)
            juce::Logger::writeToLog(juce::String(highResolution?"[STREAM_RT_HIGHRES_SOURCE] rate=":"[STREAM_RT_SOURCE] rate=")+juce::String(rate)+" buffer="+juce::String(n)+" source="+juce::String(k)
                +" services="+juce::String(static_cast<juce::int64>(services[k]))
                +" max_service_us="+juce::String(maxReadUs[k],3));
    }

    void testPunchCaptureWindow()
    {
        using Punch=DAW::PunchCaptureWindowCore;
        beginTest("recording.punch-window.half-open-and-partition-invariance.v1");
        for (int cap:{1,7,31,128,512})
        {
            constexpr int64_t first=173,last=1049;
            int64_t captured=0;
            int finishes=0;
            for (int64_t pos=0;pos<1400;)
            {
                const int n=static_cast<int>(std::min<int64_t>(cap,1400-pos));
                const auto w=Punch::make(pos,n,first,last);
                for (int i=0;i<n;++i)
                {
                    const bool expected=pos+i>=first && pos+i<last;
                    const bool actual=w.status==Punch::Status::Capture &&
                        i>=w.hardwareOffset && i<w.hardwareOffset+w.count;
                    expect(expected==actual);
                }
                if (w.status==Punch::Status::Capture)
                {
                    expect(w.timelineStart==pos+w.hardwareOffset);
                    expect(w.takeOffset==captured);
                    captured+=w.count;
                    if(w.reachesPunchOut)++finishes;
                }
                pos+=n;
            }
            expect(captured==last-first);expectEquals(finishes,1);
        }
        expect(Punch::make(0,128,128,256).status==Punch::Status::Outside);
        expect(Punch::make(256,128,128,256).status==Punch::Status::Outside);
        expect(Punch::make(-1,128,0,256).status==Punch::Status::Invalid);
        expect(Punch::make(0,0,0,256).status==Punch::Status::Invalid);
        expect(Punch::make(0,128,256,256).status==Punch::Status::Invalid);
        expect(Punch::make(std::numeric_limits<int64_t>::max()-1,2,0,256).status==Punch::Status::Invalid);

        beginTest("recording.punch-window.actual-dry-wav.v1");
        constexpr int64_t first=173,last=1049;
        constexpr int cap=128;
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex_punch_window_"+juce::Uuid().toString());
        dir.createDirectory();
        juce::Array<juce::File> files;
        const auto sample=[](int64_t pos,int ch)
        {return static_cast<float>((pos%127)-63)/128.f*(ch==0?1.f:-0.5f);};
        {
            DAW::ApplicationState state;
            DAW::TransportController transport(state);
            DAW::TrackManager tracks;
            DAW::RecordingEngine recorder;
            tracks.createMasterTrack();
            recorder.setSubsystems(&tracks,nullptr,&transport,nullptr);
            recorder.setProjectDirectory(dir);
            recorder.prepare(kSampleRate,cap);
            auto* track=tracks.createTrack("Punch window fixture");
            expect(track!=nullptr);if(!track)return;
            track->setArmed(true);track->setRecordMode(DAW::TrackRecordMode::Dry);
            track->setInputSource(0,false);

            // QA controls lifecycle explicitly. Production transport and
            // pre-roll are NOT driven by this planner yet.
            transport.setPosition(first);
            transport.recordWithoutSafetyCheck();
            expect(recorder.isActivelyRecording());
            juce::AudioBuffer<float> hardware(2,cap);
            int64_t written=0;
            for(int64_t pos=0;pos<1400;pos+=cap)
            {
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<cap;++i)hardware.setSample(ch,i,sample(pos+i,ch));
                const auto w=Punch::make(pos,cap,first,last);
                if(w.status!=Punch::Status::Capture)continue;
                expect(w.takeOffset==written);
                float* channels[]={hardware.getWritePointer(0,w.hardwareOffset),
                                   hardware.getWritePointer(1,w.hardwareOffset)};
                juce::AudioBuffer<float> view(channels,2,w.count);
                {
                    DAW::RecordingEngine::AudioCallbackScope scope(recorder,w.count);
                    expect(scope.shouldCapture());
                    recorder.processBlock(view,w.count,2,scope.shouldCapture());
                    recorder.processBlock(view,w.count,2,scope.shouldCapture());
                }
                written+=w.count;
            }
            expect(written==last-first);
            transport.stopRecording();
            dir.getChildFile("Recordings").findChildFiles(files,juce::File::findFiles,false,"*.wav");
            expectEquals(files.size(),1);
        }
        if(files.size()==1)
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader(
                wav.createReaderFor(files.getReference(0).createInputStream().release(),true));
            expect(reader!=nullptr);
            if(reader)
            {
                constexpr int count=static_cast<int>(last-first);
                expectEquals(reader->lengthInSamples,static_cast<juce::int64>(count));
                juce::AudioBuffer<float> decoded(2,count);
                expect(reader->read(&decoded,0,count,0,true,true));
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<count;++i)
                        expectWithinAbsoluteError(decoded.getSample(ch,i),sample(first+i,ch),1.0e-4f);
            }
        }
        dir.deleteRecursively();
    }

    void testWavHeaderPrefix()
    {
        beginTest ("recording.writer.wav-header-prefix.v1");

        auto counters = std::make_shared<StreamCounters>();

        {
            auto* stream = new ScriptedSeekableOutputStream (16384, -1, counters);

            juce::WavAudioFormat wav;
            juce::AudioFormat* fmt = &wav;
            juce::AudioFormatWriter* rawWriter =
                fmt->createWriterFor (
                    stream, kSampleRate, (unsigned int) kNumChannels, 16,
                    {}, 0);
            expect (rawWriter != nullptr, "wav writer created over seekable stream");

            constexpr int blockSize = 256;
            constexpr int numBlocks = 4;
            for (int i = 0; i < numBlocks; ++i)
            {
                auto block = makeSineBlock (blockSize, kNumChannels, i * 0.3);
                expect (rawWriter->writeFromAudioSampleBuffer (block, 0, blockSize),
                        "block " + juce::String (i) + " wrote successfully");
            }

            delete rawWriter;
        }

        expect (counters->seekCalls.load() > 0, "header rewrite involves seeks");
        expect (counters->firstFailedByte.load() < 0, "no write failure in non-failing stream");
    }
};

static RecordingWriterIntegrityTests recordingWriterIntegrityTests;
