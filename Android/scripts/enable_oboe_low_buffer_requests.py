#!/usr/bin/env python3
"""Apply APEX Android Oboe negotiation and callback hardening to JUCE 8.0.12."""
from pathlib import Path
import sys
import json

OBOE_EDITS = json.loads("[[\"        // either invalid device was requested or its input&output don't have compatible sample rate\\n        jassert (result.size() > 0);\", \"        // Oboe can convert these project rates when the endpoint is fixed-rate.\\n        // Opening both streams and checking their client rates is authoritative.\\n        result.addIfNotAlreadyThere (44100.0);\\n        result.addIfNotAlreadyThere (48000.0);\\n        result.sort();\"], [\"return AndroidHighPerformanceAudioHelpers::getAvailableBufferSizes (getNativeBufferSize(), getAvailableSampleRates());\", \"// Do not open a second exclusive stream just to enumerate buffers.\\n        auto sizes = AndroidHighPerformanceAudioHelpers::getAvailableBufferSizes (\\n            jmax (1, AndroidHighPerformanceAudioHelpers::getNativeBufferSizeHint()), getAvailableSampleRates());\\n        for (const int trial : { 32, 48, 64, 96, 128, 160, 192, 256, 384, 512, 768, 1024, 1536, 2048, 4096 })\\n            sizes.addIfNotAlreadyThere (trial);\\n        sizes.sort();\\n        return sizes;\"], [\"        if (! deviceOpen)\\n            lastError = \\\"Failed to create audio session\\\";\", \"        if (! deviceOpen)\\n            lastError = \\\"Failed to create audio session\\\";\\n        else\\n        {\\n            const auto negotiated = session->getOutputCallbackSize();\\n            if (negotiated > 0)\\n                actualBufferSize = negotiated;\\n        }\"], [\"return AndroidHighPerformanceAudioHelpers::getDefaultBufferSize (getNativeBufferSize(), getCurrentSampleRate());\", \"return AndroidHighPerformanceAudioHelpers::getDefaultBufferSize (\\n            jmax (1, AndroidHighPerformanceAudioHelpers::getNativeBufferSizeHint()), getCurrentSampleRate());\"], [\"            builder.setSampleRate (newSampleRate);\", \"            builder.setSampleRate (newSampleRate);\\n            builder.setSampleRateConversionQuality (oboe::SampleRateConversionQuality::Medium);\\n\\n            // The processing quantum is independent of Android's burst-aligned queue.\\n            // Oboe adapts fixed callbacks without allocating on the audio thread.\\n            if (newCallback != nullptr && newBufferSize > 0)\\n                builder.setFramesPerDataCallback (newBufferSize);\"], [\"                stream->setBufferSizeInFrames (newBufferSize);\", \"                // APEX OUTPUT QUEUE BEGIN\\n                // Submit the selected size unchanged. Oboe/Android retain their\\n                // device-specific limits; never add an APEX two-burst floor.\\n                const auto queueResult = stream->setBufferSizeInFrames (newBufferSize);\\n                if (! queueResult)\\n                    JUCE_OBOE_LOG (\\\"Output queue request rejected: \\\" + getOboeString (queueResult.error()));\\n                // APEX OUTPUT QUEUE END\"], [\"            return outputStream != nullptr && outputStream->openedOk();\", \"            if (outputStream == nullptr || ! outputStream->openedOk())\\n                return false;\\n            const auto output = outputStream->getNativeStream();\\n            if (output == nullptr || output->getSampleRate() != sampleRate\\n                || output->getFramesPerCallback() != bufferSize)\\n                return false;\\n            if (inputStream != nullptr)\\n            {\\n                const auto input = inputStream->getNativeStream();\\n                if (input == nullptr || input->getSampleRate() != sampleRate)\\n                    return false;\\n            }\\n            return true;\"], [\"        int getCurrentBitDepth() const noexcept { return bitDepth; }\", \"        int getCurrentBitDepth() const noexcept { return bitDepth; }\\n\\n        int getOutputCallbackSize() const\\n        {\\n            if (outputStream != nullptr && outputStream->openedOk())\\n                if (auto stream = outputStream->getNativeStream())\\n                    return stream->getFramesPerCallback();\\n            return 0;\\n        }\\n\\n        int getOutputQueueSizeSamples() const\\n        {\\n            if (outputStream != nullptr && outputStream->openedOk())\\n                if (auto stream = outputStream->getNativeStream())\\n                    return stream->getBufferSizeInFrames();\\n            return 0;\\n        }\"], [\"              inputStreamNativeBuffer (static_cast<size_t> (numInputChannelsToUse * getBufferCapacityInFrames (true))),\\n              inputStreamSampleBuffer (numInputChannels, getBufferCapacityInFrames (true)),\\n              outputStreamSampleBuffer (numOutputChannels, getBufferCapacityInFrames (false))\", \"              inputContinuity (static_cast<size_t> (numInputChannelsToUse),\\n                               apex_oboe::InputContinuity (jmax (1, sampleRateToUse / 2000))),\\n              inputStreamNativeBuffer (static_cast<size_t> (numInputChannelsToUse) * static_cast<size_t> (jmax (8192, bufferSizeToUse, getBufferCapacityInFrames (true)))),\\n              inputStreamSampleBuffer (numInputChannels, jmax (8192, bufferSizeToUse, getBufferCapacityInFrames (true))),\\n              outputStreamSampleBuffer (numOutputChannels, jmax (8192, bufferSizeToUse, getBufferCapacityInFrames (false)))\"], [\"            const SpinLock::ScopedTryLockType lock { audioCallbackMutex };\\n\\n            if (lock.isLocked())\", \"            if (stream == nullptr || audioData == nullptr || numFrames <= 0)\\n                return oboe::DataCallbackResult::Stop;\\n\\n            // Every early return must deliver deterministic silence, not stale output.\\n            auto silence = [&]\\n            {\\n                std::fill_n (static_cast<SampleType*> (audioData),\\n                             static_cast<size_t> (numFrames) * static_cast<size_t> (stream->getChannelCount()),\\n                             SampleType{});\\n            };\\n            const SpinLock::ScopedTryLockType lock { audioCallbackMutex };\\n\\n            if (! lock.isLocked())\\n            {\\n                silence();\\n                return oboe::DataCallbackResult::Continue;\\n            }\\n\\n            if (lock.isLocked())\"], [\"                const auto expandedBufferSize = jmax (inputStreamNativeBuffer.size(),\\n                                                      static_cast<size_t> (numInputChannels * jmax (bufferSize, numFrames)));\\n                inputStreamNativeBuffer.resize (expandedBufferSize);\", \"                maxNativeCallbackFrames = jmax (maxNativeCallbackFrames, numFrames);\\n                latencyFramesUntilPoll -= numFrames;\\n                const bool pollLatency = latencyFramesUntilPoll <= 0;\\n                if (pollLatency)\\n                    latencyFramesUntilPoll = jmax (1, sampleRate / 10);\\n\\n                const auto inputElements = static_cast<size_t> (numInputChannels) * static_cast<size_t> (numFrames);\\n                if (inputElements > inputStreamNativeBuffer.size()\\n                    || numFrames > inputStreamSampleBuffer.getNumSamples()\\n                    || numFrames > outputStreamSampleBuffer.getNumSamples())\\n                {\\n                    silence();\\n                    return oboe::DataCallbackResult::Continue;\\n                }\\n\\n                // The planar buffers stay owned and preallocated. A short or failed\\n                // input read must never expose old samples or a shorter referenced buffer.\\n                inputStreamSampleBuffer.clear (0, numFrames);\"], [\"                        jassertfalse;\\n                        return oboe::DataCallbackResult::Continue;\", \"                        jassertfalse;\\n                        silence();\\n                        return oboe::DataCallbackResult::Continue;\"], [\"                    if (result)\\n                    {\\n                        auto referringDirectlyToOboeData = OboeAudioIODeviceBufferHelpers<SampleType>\\n                                                             ::referAudioBufferDirectlyToOboeIfPossible (inputStreamNativeBuffer.data(),\\n                                                                                                         inputStreamSampleBuffer,\\n                                                                                                         result.value());\\n\\n                        if (! referringDirectlyToOboeData)\\n                            OboeAudioIODeviceBufferHelpers<SampleType>::convertFromOboe (inputStreamNativeBuffer.data(), inputStreamSampleBuffer, result.value());\\n                    }\\n                    else\\n                    {\\n                        JUCE_OBOE_LOG (\\\"Failed to read from input stream: \\\" + getOboeString (result.error()));\\n                    }\", \"                    const auto received = result ? jlimit (0, numFrames, static_cast<int> (result.value())) : 0;\\n                    if (received > 0)\\n                        OboeAudioIODeviceBufferHelpers<SampleType>::convertFromOboe (\\n                            inputStreamNativeBuffer.data(), inputStreamSampleBuffer, received);\\n\\n                    if (received < numFrames)\\n                    {\\n                        ++inputShortReads;\\n                        inputMissingFrames += static_cast<uint64> (numFrames - received);\\n                    }\\n                    for (int ch = 0; ch < numInputChannels; ++ch)\\n                        inputContinuity[static_cast<size_t> (ch)].process (\\n                            inputStreamSampleBuffer.getWritePointer (ch), numFrames, received);\"], [\"                auto referringDirectlyToOboeData = OboeAudioIODeviceBufferHelpers<SampleType>\\n                                                     ::referAudioBufferDirectlyToOboeIfPossible (static_cast<SampleType*> (audioData),\\n                                                                                                 outputStreamSampleBuffer,\\n                                                                                                 numFrames);\\n\\n                if (! referringDirectlyToOboeData)\\n                    outputStreamSampleBuffer.clear();\", \"                outputStreamSampleBuffer.clear (0, numFrames);\"], [\"                if (! referringDirectlyToOboeData)\\n                    OboeAudioIODeviceBufferHelpers<SampleType>::convertToOboe (outputStreamSampleBuffer, static_cast<SampleType*> (audioData), numFrames);\", \"                OboeAudioIODeviceBufferHelpers<SampleType>::convertToOboe (\\n                    outputStreamSampleBuffer, static_cast<SampleType*> (audioData), numFrames);\"], [\"        std::vector<SampleType> inputStreamNativeBuffer;\", \"        std::vector<apex_oboe::InputContinuity> inputContinuity;\\n        uint64 inputShortReads = 0, inputMissingFrames = 0;\\n        int maxNativeCallbackFrames = 0, latencyFramesUntilPoll = 0;\\n        std::vector<SampleType> inputStreamNativeBuffer;\"], [\"                    if (isInputLatencyDetectionSupported)\\n                        inputLatency = getLatencyFor (*inputStream);\", \"                    if (pollLatency && isInputLatencyDetectionSupported)\\n                        inputLatency = getLatencyFor (*inputStream);\"], [\"                if (isOutputLatencyDetectionSupported)\\n                    outputLatency = getLatencyFor (*outputStream);\", \"                if (pollLatency && isOutputLatencyDetectionSupported)\\n                    outputLatency = getLatencyFor (*outputStream);\"], [\"            const SpinLock::ScopedLockType lock { audioCallbackMutex };\\n\\n            destroyStreams();\", \"            const SpinLock::ScopedLockType lock { audioCallbackMutex };\\n\\n            if (outputStream != nullptr)\\n                Logger::writeToLog (\\\"APEX_OBOE_STREAM_SUMMARY short_input_reads=\\\" + String (inputShortReads)\\n                    + \\\" missing_input_frames=\\\" + String (inputMissingFrames)\\n                    + \\\" max_callback_frames=\\\" + String (maxNativeCallbackFrames)\\n                    + \\\" xruns=\\\" + String (getXRunCount()));\\n            destroyStreams();\"], [\"namespace juce\\n{\", \"#include \\\"ApexOboeInputContinuity.h\\\"\\n\\nnamespace juce\\n{\"], [\"        void destroyStreams()\\n        {\\n            inputStream = nullptr;\", \"        void destroyStreams()\\n        {\\n            for (auto& channel : inputContinuity)\\n                channel.reset();\\n            latencyFramesUntilPoll = 0;\\n            inputStream = nullptr;\"], [\"    int getCurrentBufferSizeSamples() override          { return actualBufferSize; }\", \"    int getCurrentBufferSizeSamples() override          { return actualBufferSize; }\\n    int getOutputQueueSizeSamples() override            { return session != nullptr ? session->getOutputQueueSizeSamples() : 0; }\"], [\"            // Note: letting OS to choose the buffer capacity & frames per callback.\", \"            // Android chooses queue capacity/burst; APEX chooses the processing quantum.\"]]")
MANAGER_EDITS = json.loads("[[\"    if (bufferSize > 0 && currentAudioDevice->getAvailableBufferSizes().contains (bufferSize))\",\"    // APEX: Oboe negotiates the queue size itself. Enumeration is advisory;\\n    // a previously negotiated non-ladder size must not revert to the default.\\n    if (currentAudioDevice->getTypeName().containsIgnoreCase (\\\"Oboe\\\")\\n        && bufferSize > 0 && bufferSize <= 32768)\\n        return bufferSize;\\n\\n    if (bufferSize > 0 && currentAudioDevice->getAvailableBufferSizes().contains (bufferSize))\"]]")


# Full duplex capture is pulled by the output callback.
# Give input room for a whole callback plus producer burst jitter; limiting
# its queue to the output selection can discard samples before the next read.
OBOE_EDITS.extend([
    ("            builder.setDirection (direction);",
     "            builder.setDirection (direction);\n"
     "            if (direction == oboe::Direction::Input && newBufferSize > 0)\n"
     "                builder.setBufferCapacityInFrames (newBufferSize + jmax (newBufferSize, 2 * AndroidHighPerformanceAudioHelpers::getNativeBufferSizeHint()));"),
    ("            if (stream != nullptr && newBufferSize != 0)",
     "            if (stream != nullptr && direction == oboe::Direction::Output && newBufferSize != 0)"),
])

# Restore 94101 capture on both a clean SDK and one patched for 94301.
# Keep Oboe's VoiceRecognition default. VoicePerformance can select a
# different device-specific microphone gain / processing chain.
LEGACY_LIVE_OPEN = """            const auto originalPreset = builder.getInputPreset();
            const bool liveCapture = direction == oboe::Direction::Input;
            if (liveCapture)
                builder.setInputPreset (oboe::InputPreset::VoicePerformance);
            openResult = builder.openStream (stream);
            if (liveCapture && openResult != oboe::Result::OK)
            {
                stream.reset();
                builder.setInputPreset (originalPreset);
                openResult = builder.openStream (stream);
            }"""
STANDARD_OPEN = "            openResult = builder.openStream (stream);"

OBOE_EDITS.extend([
    ("        void start() override\n        {\n            if (inputStream != nullptr)",
     """        void start() override
        {
            startupInput.reset();
            if (inputStream != nullptr)"""),
    ("        bool isLatencyDetectionSupported (OboeStream* stream)",
     """        apex_oboe::StartupInput startupInput;

        bool isLatencyDetectionSupported (OboeStream* stream)"""),
    ("                    auto result = nativeInputStream->read (inputStreamNativeBuffer.data(), numFrames, 0);",
     """                    if (numInputChannels > 0)
                        startupInput.prime (*nativeInputStream, inputStreamNativeBuffer.data(),
                                            static_cast<int> (inputStreamNativeBuffer.size() / static_cast<size_t> (numInputChannels)), numFrames);
                    auto result = nativeInputStream->read (inputStreamNativeBuffer.data(), numFrames, 0);"""),
])

# Android-only diagnostics; the desktop SDK contract is unchanged. Zero means
# the backend does not expose its output queue separately from callback size.
DEVICE_EDITS = [(
    '    virtual int getCurrentBufferSizeSamples() = 0;',
    '    virtual int getCurrentBufferSizeSamples() = 0;\n\n'
    '   #if JUCE_ANDROID\n'
    '    /** APEX: actual output queue size, distinct from the processing quantum. */\n'
    '    virtual int getOutputQueueSizeSamples() { return 0; }\n'
    '   #endif'
)]

# Accept both a clean pinned SDK and a cached Preview 94401 checkout.
# Rewrite the final forms as well as the migration path for overlapping edits.
MIGRATIONS = []
def revise(edits, token, old, new):
    index, = [i for i, (_, result) in enumerate(edits) if token in result]
    original, previous = edits[index]
    assert previous.count(old) == 1
    current = previous.replace(old, new)
    MIGRATIONS.append((edits, previous, current))
    edits[index] = (original, current)


revise(OBOE_EDITS, 'startupInput.reset();', '            startupInput.reset();',
       '            startupInput.reset();\n            liveShortReads.store (0, std::memory_order_relaxed);')
revise(OBOE_EDITS, 'startupInput.prime', ')), numFrames);',
       ')), numFrames, stream->getFramesPerBurst());')
revise(OBOE_EDITS, 'latencyFramesUntilPoll -=', """                latencyFramesUntilPoll -= numFrames;
                const bool pollLatency = latencyFramesUntilPoll <= 0;
                if (pollLatency)
                    latencyFramesUntilPoll = jmax (1, sampleRate / 10);
""", "")
revise(OBOE_EDITS, 'int maxNativeCallbackFrames', ', latencyFramesUntilPoll = 0',
       ';\n        bool captureReady = false')
revise(OBOE_EDITS, 'void destroyStreams()', '            latencyFramesUntilPoll = 0;',
       """            latencyProbe.shutdown();
            captureReady = false;
            inputLatency.store (-1);
            outputLatency.store (-1);""")
revise(OBOE_EDITS, '++inputShortReads;', '                    if (received < numFrames)',
       """                    if (received == numFrames)
                        captureReady = true;
                    if (received < numFrames)""")
revise(OBOE_EDITS, '++inputShortReads;', '                        ++inputShortReads;',
       """                        ++inputShortReads;
                        if (captureReady)
                            liveShortReads.fetch_add (1, std::memory_order_relaxed);""")
revise(OBOE_EDITS, 'pollLatency && isInput', """                    if (pollLatency && isInputLatencyDetectionSupported)
                        inputLatency = getLatencyFor (*inputStream);""",
       "                    // No hardware timestamp queries in the input callback.")
revise(OBOE_EDITS, 'pollLatency && isOutput', """                if (pollLatency && isOutputLatencyDetectionSupported)
                    outputLatency = getLatencyFor (*outputStream);""",
       "                // No hardware timestamp queries in the output callback.")
revise(DEVICE_EDITS, 'getOutputQueueSizeSamples', '   #endif',
       """    /** Incomplete microphone reads since the first complete callback. */
    virtual int getLiveInputShortReads() const noexcept { return -1; }
   #endif""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override', ' : 0; }',
       """ : 0; }
    int getLiveInputShortReads() const noexcept override
    {
        return session != nullptr ? session->liveShortReads.load (std::memory_order_relaxed) : -1;
    }""")

# The pinned AAudio timestamp and counter getters acquire shared locks.
# Run them on a normal priority thread; only publish atomic snapshots. Join
# before either stream is released on stop or disconnect. Never acquire
# audioCallbackMutex or streamRestartMutex from this worker.
OBOE_EDITS.extend([
    ("        virtual int getInputLatencyInSamples() = 0;",
     """        virtual int getInputLatencyInSamples() = 0;
        std::atomic<int> liveShortReads { 0 };"""),
    ("""            isInputLatencyDetectionSupported  = isLatencyDetectionSupported (inputStream.get());
            isOutputLatencyDetectionSupported = isLatencyDetectionSupported (outputStream.get());""",
     """            if (outputStream->openedOk())
                (void) latencyProbe.startThread();"""),
    ("""        bool isInputLatencyDetectionSupported = false;
        int inputLatency = -1;

        bool isOutputLatencyDetectionSupported = false;
        int outputLatency = -1;""",
     """        std::atomic<int> inputLatency { -1 }, outputLatency { -1 };

        struct LatencyProbe final : public juce::Thread
        {
            explicit LatencyProbe (OboeSessionImpl& target)
                : juce::Thread ("APEX I/O timing"), sessionRef (target) {}
            ~LatencyProbe() override { shutdown(); }

            void shutdown()
            {
                if (isThreadRunning())
                    stopThread (-1);
            }

            void run() override
            {
                while (! threadShouldExit())
                {
                    if (sessionRef.inputStream != nullptr)
                        sessionRef.inputLatency.store (sessionRef.getLatencyFor (*sessionRef.inputStream));
                    if (sessionRef.outputStream != nullptr)
                        sessionRef.outputLatency.store (sessionRef.getLatencyFor (*sessionRef.outputStream));
                    if (! threadShouldExit())
                        wait (250);
                }
            }
            OboeSessionImpl& sessionRef;
        };
        LatencyProbe latencyProbe { *this };"""),
    ("""            auto nativeStream = stream.getNativeStream();

            if (auto latency = nativeStream->calculateLatencyMillis())""",
     """            auto nativeStream = stream.getNativeStream();
            if (nativeStream == nullptr)
                return -1;

            if (auto latency = nativeStream->calculateLatencyMillis())"""),
])

# Live capture: a 128-frame engine limit is not a request to collect a
# fixed 128-frame packet from a 192-frame endpoint. The existing Apex
# audio-device adapter consumes every frame immediately in bounded slices.
revise(OBOE_EDITS, 'return AndroidHighPerformanceAudioHelpers::getDefaultBufferSize',
       """return AndroidHighPerformanceAudioHelpers::getDefaultBufferSize (
            jmax (1, AndroidHighPerformanceAudioHelpers::getNativeBufferSizeHint()), getCurrentSampleRate());""",
       "return apex_oboe::defaultLiveBlock;")
revise(OBOE_EDITS, 'builder.setFramesPerDataCallback',
       """            // The processing quantum is independent of Android's burst-aligned queue.
            // Oboe adapts fixed callbacks without allocating on the audio thread.
            if (newCallback != nullptr && newBufferSize > 0)""",
       """            // The engine limit is independent of hardware cadence.
            if (newCallback != nullptr && newBufferSize > 0 && ! apex_oboe::nativeCadence (newBufferSize))""")
revise(OBOE_EDITS, 'output->getFramesPerCallback() != bufferSize',
       '|| output->getFramesPerCallback() != bufferSize)',
       '|| (! apex_oboe::nativeCadence (bufferSize) && output->getFramesPerCallback() != bufferSize))')
revise(OBOE_EDITS, 'int getOutputCallbackSize() const',
       """        int getOutputCallbackSize() const
        {""",
       """        int getOutputCallbackSize() const
        {
            // JUCE prepares the graph for this maximum, not the queue
            // depth or a larger, varying native callback.
            if (apex_oboe::nativeCadence (bufferSize))
                return bufferSize;""")

# Do not resize JUCE multi-client scratch on the first/largest burst.
# The Oboe backend bounds native blocks by its preallocated planar storage.
MANAGER_EDITS.extend([
    ("        tempBuffer.setSize (jmax (1, numOutputChannels), jmax (1, numSamples), false, false, true);",
     """       #if JUCE_ANDROID
        if (numOutputChannels > tempBuffer.getNumChannels() || numSamples > tempBuffer.getNumSamples())
        {
            for (int ch = 0; ch < numOutputChannels; ++ch)
                if (outputChannelData[ch] != nullptr)
                    zeromem (outputChannelData[ch], sizeof (float) * (size_t) numSamples);
            return;
        }
       #else
        tempBuffer.setSize (jmax (1, numOutputChannels), jmax (1, numSamples), false, false, true);
       #endif"""),
    ("void AudioDeviceManager::audioDeviceAboutToStartInt (AudioIODevice* const device)\n{",
     """void AudioDeviceManager::audioDeviceAboutToStartInt (AudioIODevice* const device)
{
   #if JUCE_ANDROID
    tempBuffer.setSize (jmax (2, device->getActiveOutputChannels().countNumberOfSetBits()),
                        jmax (8192, device->getCurrentBufferSizeSamples()));
   #endif"""),
])

# Publish actual callback size and granted Android performance modes to the
# UI. Only the control thread/worker queries native stream descriptors.
revise(DEVICE_EDITS, 'getLiveInputShortReads', '   #endif',
       """    virtual int getObservedCallbackFrames() const noexcept { return 0; }
    virtual String getDuplexPerformanceModes() const { return {}; }
   #endif""")
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        std::atomic<int> liveShortReads { 0 };',
       """        std::atomic<int> liveShortReads { 0 };
        std::atomic<int> lastCallbackFrames { 0 }, grantedModes { 0 };
        std::atomic<int> sampledQueue { 0 }, sampledXRuns { 0 };""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       'session->getOutputQueueSizeSamples() : 0; }',
       """session->sampledQueue.load() : 0; }
    int getObservedCallbackFrames() const noexcept override
    {
        return session != nullptr ? session->lastCallbackFrames.load (std::memory_order_relaxed) : 0;
    }
    String getDuplexPerformanceModes() const override
    {
        const int bits = session != nullptr ? session->grantedModes.load() : 0;
        if (bits == 0) return {};
        return String ((bits & 1) ? "AA " : "SL ")
             + ((bits & 2) ? ((bits & 4) ? "LL/" : "Std/") : "--/")
             + ((bits & 8) ? "LL" : "Std");
    }""")
revise(OBOE_EDITS, 'maxNativeCallbackFrames = jmax',
       '                maxNativeCallbackFrames = jmax (maxNativeCallbackFrames, numFrames);',
       """                maxNativeCallbackFrames = jmax (maxNativeCallbackFrames, numFrames);
                lastCallbackFrames.store (numFrames, std::memory_order_relaxed);""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            startupInput.reset();',
       """            startupInput.reset();
            lastCallbackFrames.store (0);
            sampledXRuns.store (0);
            sampledQueue.store (getOutputQueueSizeSamples());
            const auto out = outputStream->getNativeStream();
            const auto in = inputStream != nullptr ? inputStream->getNativeStream() : nullptr;
            if (out != nullptr)
                grantedModes.store (16 | (out->getAudioApi() == oboe::AudioApi::AAudio ? 1 : 0)
                    | (in != nullptr ? 2 : 0)
                    | (in != nullptr && in->getPerformanceMode() == oboe::PerformanceMode::LowLatency ? 4 : 0)
                    | (out->getPerformanceMode() == oboe::PerformanceMode::LowLatency ? 8 : 0));""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                    if (sessionRef.inputStream != nullptr)',
       """                    sessionRef.sampledQueue.store (sessionRef.getOutputQueueSizeSamples());
                    sessionRef.sampledXRuns.store (sessionRef.getXRunCount());
                    if (sessionRef.inputStream != nullptr)""")
OBOE_EDITS.append((
    "    int getXRunCount() const noexcept override          { return session->getXRunCount(); }",
    "    int getXRunCount() const noexcept override          { return session != nullptr ? session->sampledXRuns.load() : 0; }"
))

# AAudio can pick the capture capacity for its native low-latency route.
# JUCE 8.0.12's bundled Oboe workaround rounds *explicit* small requests to 4096.
revise(OBOE_EDITS, 'builder.setBufferCapacityInFrames',
       'if (direction == oboe::Direction::Input && newBufferSize > 0)',
       """if (direction == oboe::Direction::Input && newBufferSize > 0
                && ! (apex_oboe::nativeCadence (newBufferSize) && builder.willUseAAudio()))""")
revise(OBOE_EDITS, 'const auto received = result',
       '                    if (received > 0)',
       """                    startupInput.delivered (received);
                    if (received > 0)""")

# Keep the existing built-in microphone name. Offer the full original channel
# set explicitly too. Never change the layout of an external audio interface.
OBOE_EDITS.extend([
    ("        devices.add ({ name, id, sampleRates, numChannels });",
     """        if (isInput && deviceTypeString == "built-in microphone" && numChannels > 1)
        {
            devices.add ({ name, id, sampleRates, 2 });
            devices.add ({ name + " (all channels)", id, sampleRates, numChannels });
            return;
        }
        devices.add ({ name, id, sampleRates, numChannels });"""),
    ("                       int maxNumOutputChannelsToUse)",
     "                       int maxNumOutputChannelsToUse, bool autoMicToUse)"),
    ("          maxNumOutputChannels (maxNumOutputChannelsToUse)",
     """          maxNumOutputChannels (maxNumOutputChannelsToUse),
          autoMic (autoMicToUse)"""),
    ("    int maxNumOutputChannels;", "    int maxNumOutputChannels;\n    const bool autoMic;"),
    ("                                      outputDeviceInfo.numChannels);",
     """                                      outputDeviceInfo.numChannels,
                                      inputDeviceInfo.name.endsWith ("built-in microphone"));"""),
    ("                if (devices.getReference (i).id == oboeDeviceId)",
     """                if (devices.getReference (i).id == oboeDeviceId
                    && (! asInput || devices.getReference (i).name.endsWith ("built-in microphone") == oboeDevice->autoMic))"""),
    ("        std::unique_ptr<OboeStream> inputStream, outputStream;",
     """        bool captureConfigured = false;
        std::unique_ptr<OboeStream> inputStream, outputStream;"""),
    ("""            inputStream = std::make_unique<OboeStream> (inputDeviceId,
                                                        oboe::Direction::Input,
                                                        oboe::SharingMode::Exclusive,
                                                        numInputChannels,
                                                        streamFormat,
                                                        sampleRate,
                                                        bufferSize,
                                                        nullptr);""",
     """            // Negotiate only while constructing the session, before the
            // channel buffers exist. Reconnects must keep their layout.
            const bool probe = ! captureConfigured && owner.autoMic
                               && apex_oboe::nativeCadence (bufferSize) && outputStream->openedOk();
            numInputChannels = apex_oboe::openCapture (numInputChannels, probe, [this] (int channels)
            {
                inputStream.reset();
                inputStream = std::make_unique<OboeStream> (inputDeviceId, oboe::Direction::Input,
                    oboe::SharingMode::Exclusive, channels, streamFormat, sampleRate, bufferSize, nullptr);
                if (! inputStream->openedOk())
                    return apex_oboe::CaptureResult::failed;
                const auto mic = inputStream->getNativeStream();
                if (mic == nullptr || mic->getSampleRate() != sampleRate || mic->getChannelCount() != channels)
                    return apex_oboe::CaptureResult::failed;
                return mic->getPerformanceMode() == oboe::PerformanceMode::LowLatency
                    ? apex_oboe::CaptureResult::lowLatency : apex_oboe::CaptureResult::standard;
            });
            captureConfigured = true;"""),
    ("""            openStreams();
            start();""",
     """            openStreams();
            if (openedOk())
                start();""")
])
revise(OBOE_EDITS, 'if (input == nullptr || input->getSampleRate()',
       'input == nullptr || input->getSampleRate() != sampleRate',
       'input == nullptr || input->getSampleRate() != sampleRate || input->getChannelCount() != numInputChannels')
revise(OBOE_EDITS, 'const auto negotiated = session->getOutputCallbackSize();',
       '            const auto negotiated = session->getOutputCallbackSize();',
       """            if (session->getOpenedInputChannels() != numInputChans)
            {
                activeInputChans.clear();
                activeInputChans.setRange (0, session->getOpenedInputChannels(), true);
            }
            const auto negotiated = session->getOutputCallbackSize();""")
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        std::atomic<int> liveShortReads { 0 };',
       """        int getOpenedInputChannels() const noexcept { return numInputChannels; }
        std::atomic<int> inputErrors { -1 }, outputErrors { -1 }, micBurst { 0 }, micCapacity { 0 };
        std::atomic<int> liveShortReads { 0 };""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            if (out != nullptr)',
       """            inputErrors.store (-1);
            outputErrors.store (-1);
            micBurst.store (in != nullptr ? in->getFramesPerBurst() : 0);
            micCapacity.store (in != nullptr ? in->getBufferCapacityInFrames() : 0);
            if (out != nullptr)""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                while (! threadShouldExit())',
       """                apex_oboe::OutputGuard guard;
                const auto readErrors = [] (const auto& endpoint) -> int
                {
                    if (endpoint == nullptr) return -1;
                    const auto stream = endpoint->getNativeStream();
                    if (stream == nullptr || ! stream->isXRunCountSupported()) return -1;
                    const auto count = stream->getXRunCount();
                    return count ? count.value() : -1;
                };
                while (! threadShouldExit())""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                    sessionRef.sampledXRuns.store (sessionRef.getXRunCount());',
       """                    const int inErrors = readErrors (sessionRef.inputStream);
                    const int outErrors = readErrors (sessionRef.outputStream);
                    sessionRef.inputErrors.store (inErrors);
                    sessionRef.outputErrors.store (outErrors);
                    sessionRef.sampledXRuns.store (jmax (0, inErrors) + jmax (0, outErrors));
                    if (sessionRef.outputStream != nullptr && apex_oboe::nativeCadence (sessionRef.bufferSize))
                    {
                        const auto sink = sessionRef.outputStream->getNativeStream();
                        if (sink != nullptr && sink->getAudioApi() == oboe::AudioApi::AAudio
                            && sink->getPerformanceMode() == oboe::PerformanceMode::LowLatency)
                        {
                            const auto hw = sink->getHardwareSampleRate();
                            const int target = guard.observe (outErrors, sessionRef.sampledQueue.load(),
                                sink->getFramesPerBurst(), sink->getBufferCapacityInFrames(),
                                hw > 0 ? hw : sink->getSampleRate());
                            if (target > 0 && ! threadShouldExit())
                            {
                                const auto adjusted = sink->setBufferSizeInFrames (target);
                                if (adjusted)
                                    sessionRef.sampledQueue.store (adjusted.value());
                            }
                        }
                    }""")
revise(DEVICE_EDITS, 'getLiveInputShortReads', '   #endif',
       """    virtual int getCaptureXRuns() const noexcept { return -1; }
    virtual int getPlaybackXRuns() const noexcept { return -1; }
    virtual int getCaptureBurst() const noexcept { return 0; }
    virtual int getCaptureCapacity() const noexcept { return 0; }
   #endif""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    String getDuplexPerformanceModes() const override',
       """    int getCaptureXRuns() const noexcept override { return session != nullptr ? session->inputErrors.load() : -1; }
    int getPlaybackXRuns() const noexcept override { return session != nullptr ? session->outputErrors.load() : -1; }
    int getCaptureBurst() const noexcept override { return session != nullptr ? session->micBurst.load() : 0; }
    int getCaptureCapacity() const noexcept override { return session != nullptr ? session->micCapacity.load() : 0; }
    String getDuplexPerformanceModes() const override""")
# A reconnect may replace the Oboe streams inside a single JUCE device.
# Mark the boundary and identify fresh endpoint polls without touching the
# audio callback. Zero is reserved for a stopped or unavailable stream.
revise(DEVICE_EDITS, 'getLiveInputShortReads', '   #endif',
       """   #define APEX_OBOE_TAKE_COUNTERS 1
    virtual unsigned getTakeStreamGeneration() const noexcept { return 0; }
    virtual unsigned getTakePollSequence() const noexcept { return 0; }
   #endif""")
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        std::atomic<int> liveShortReads { 0 };',
       """        unsigned nextStreamGeneration = 0;
        std::atomic<unsigned> takeStream { 0 }, takePoll { 0 };
        std::atomic<int> liveShortReads { 0 };""")
revise(OBOE_EDITS, 'startupInput.reset();', '            startupInput.reset();',
       """            takeStream.store (0);
            startupInput.reset();""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            liveShortReads.store (0, std::memory_order_relaxed);',
       """            liveShortReads.store (0, std::memory_order_relaxed);
            takeStream.store (++nextStreamGeneration);""")
revise(OBOE_EDITS, 'void destroyStreams()', '            latencyProbe.shutdown();',
       """            takeStream.store (0);
            latencyProbe.shutdown();""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       """                    sessionRef.inputErrors.store (inErrors);
                    sessionRef.outputErrors.store (outErrors);""",
       """                    sessionRef.takePoll.fetch_add (1);
                    sessionRef.inputErrors.store (inErrors);
                    sessionRef.outputErrors.store (outErrors);
                    sessionRef.takePoll.fetch_add (1);""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    String getDuplexPerformanceModes() const override',
       """    unsigned getTakeStreamGeneration() const noexcept override { return session != nullptr ? session->takeStream.load() : 0; }
    unsigned getTakePollSequence() const noexcept override { return session != nullptr ? session->takePoll.load() : 0; }
    String getDuplexPerformanceModes() const override""")
# Measure the microphone queue independently from Android's output buffer.
# No timing queries, buffer allocation or device changes on the audio callback.
revise(DEVICE_EDITS, 'getTakeStreamGeneration', '   #endif',
       """   #define APEX_OBOE_MIC_SYNC 1
    virtual int getMicSyncMode() const noexcept { return -1; }
    virtual void setMicSyncEnabled (bool) noexcept {}
    virtual int getMicQueuedFrames() const noexcept { return -1; }
    virtual int getMicAdjustedFrames() const noexcept { return -1; }
    virtual int getMicPeakFrames (bool) noexcept { return -1; }
   #endif""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    String getDuplexPerformanceModes() const override',
       """    int getMicSyncMode() const noexcept override
    {
        if (session == nullptr || ! session->canSyncUsb.load()) return -1;
        return session->syncEnabled.load() ? 1 : 0;
    }
    void setMicSyncEnabled (bool enabled) noexcept override
    {
        if (session != nullptr) session->syncEnabled.store (enabled);
    }
    int getMicQueuedFrames() const noexcept override { return session != nullptr ? session->micQueued.load() : -1; }
    int getMicAdjustedFrames() const noexcept override { return session != nullptr ? session->micAdjusted.load() : -1; }
    int getMicPeakFrames (bool reset) noexcept override
    {
        if (session == nullptr) return -1;
        return reset ? session->micHigh.exchange (-1) : session->micHigh.load();
    }
    String getDuplexPerformanceModes() const override""")
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        std::atomic<int> liveShortReads { 0 };',
       """        std::atomic<bool> canSyncUsb { false }, syncEnabled { true };
        std::atomic<int> micQueued { -1 }, micHigh { -1 }, micAdjusted { 0 };
        std::atomic<int> liveShortReads { 0 };""")
revise(OBOE_EDITS, 'apex_oboe::StartupInput startupInput;',
       '        apex_oboe::StartupInput startupInput;',
       """        apex_oboe::StartupInput startupInput;
        apex_oboe::MicSlew micSlew;
        std::atomic<int> correctionPeriod { 0 };
        unsigned observedTakePoll = 0;
        int freshForFrames = 0;
        bool pairedWithUsb = false;""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            startupInput.reset();',
       """            startupInput.reset();
            micSlew.reset();
            observedTakePoll = 0;
            freshForFrames = 0;
            correctionPeriod.store (0);
            micQueued.store (-1);
            micHigh.store (-1);
            micAdjusted.store (0);
            const auto route = owner.getName();
            pairedWithUsb = owner.autoMic && (route.endsWith (" USB device") ||
                            route.endsWith (" USB headset") || route.endsWith (" USB accessory"))
                            && apex_oboe::nativeCadence (bufferSize) && numInputChannels > 0
                            && numInputChannels <= 2;
            canSyncUsb.store (false);""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                apex_oboe::OutputGuard guard;',
       """                apex_oboe::OutputGuard guard;
                apex_oboe::MicBacklog micBacklog;""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                    sessionRef.takePoll.fetch_add (1);\n                    sessionRef.inputErrors.store (inErrors);',
       """                    int queued = -1;
                    bool canSync = false;
                    if (sessionRef.inputStream != nullptr)
                    {
                        const auto source = sessionRef.inputStream->getNativeStream();
                        if (source != nullptr && source->getAudioApi() == oboe::AudioApi::AAudio)
                        {
                            const auto available = source->getAvailableFrames();
                            if (available && available.value() >= 0)
                                queued = available.value();
                            canSync = sessionRef.pairedWithUsb;
                        }
                    }
                    sessionRef.canSyncUsb.store (canSync);
                    const int span = micBacklog.observe (queued, sessionRef.micBurst.load(),
                        sessionRef.lastCallbackFrames.load(), sessionRef.micCapacity.load(),
                        sessionRef.sampleRate, sessionRef.liveShortReads.load(), canSync && sessionRef.syncEnabled.load());
                    sessionRef.takePoll.fetch_add (1);
                    sessionRef.micQueued.store (queued);
                    if (queued > sessionRef.micHigh.load())
                        sessionRef.micHigh.store (queued);
                    sessionRef.correctionPeriod.store (span);
                    sessionRef.inputErrors.store (inErrors);""")
revise(OBOE_EDITS, 'startupInput.prime',
       '                    auto result = nativeInputStream->read (inputStreamNativeBuffer.data(), numFrames, 0);',
       """                    const auto tick = takePoll.load (std::memory_order_acquire);
                    if ((tick & 1u) == 0 && tick != observedTakePoll)
                    {
                        observedTakePoll = tick;
                        freshForFrames = sampleRate / 2;
                    }
                    const int span = pairedWithUsb && freshForFrames > 0 && syncEnabled.load (std::memory_order_relaxed)
                        ? correctionPeriod.load (std::memory_order_relaxed) : 0;
                    freshForFrames = jmax (0, freshForFrames - numFrames);
                    const int room = numInputChannels > 0
                        ? jmin (inputStreamSampleBuffer.getNumSamples(),
                                static_cast<int> (inputStreamNativeBuffer.size() / static_cast<size_t> (numInputChannels))) : 0;
                    const int wanted = micSlew.request (numFrames, room, numInputChannels, span);
                    int captured = 0;
                    if (wanted > 0)
                    {
                        auto result = nativeInputStream->read (inputStreamNativeBuffer.data(), wanted, 0);
                        if (result) captured = jlimit (0, wanted, static_cast<int> (result.value()));
                    }""")
revise(OBOE_EDITS, '++inputShortReads;',
       """                    const auto received = result ? jlimit (0, numFrames, static_cast<int> (result.value())) : 0;
                    startupInput.delivered (received);
                    if (received > 0)
                        OboeAudioIODeviceBufferHelpers<SampleType>::convertFromOboe (
                            inputStreamNativeBuffer.data(), inputStreamSampleBuffer, received);""",
       """                    if (captured > 0)
                        OboeAudioIODeviceBufferHelpers<SampleType>::convertFromOboe (
                            inputStreamNativeBuffer.data(), inputStreamSampleBuffer, captured);
                    const int received = micSlew.process (inputStreamSampleBuffer.getArrayOfWritePointers(), captured);
                    startupInput.delivered (received);
                    if (pairedWithUsb && micSlew.adjusted() != micAdjusted.load (std::memory_order_relaxed))
                        micAdjusted.store (micSlew.adjusted(), std::memory_order_relaxed);""")


# A requested maximum is a processing limit, not an Android device guarantee.
# CallbackMaxSizeEnforcer subdivides a larger native delivery. Keep the queue
# request independent, never reblock the microphone to obtain a smaller number.
revise(OBOE_EDITS, 'for (const int trial :', '{ 32, 48, 64,', '{ 16, 32, 48, 64,')
revise(DEVICE_EDITS, 'getMicSyncMode', '   #endif',
       """   #define APEX_OBOE_NATIVE_BUDGET 1
    virtual int getNativeCallbackCount() const noexcept { return -1; }
    virtual int getNativeOverruns() const noexcept { return -1; }
   #endif""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    int getMicSyncMode() const noexcept override',
       """    int getNativeCallbackCount() const noexcept override
    {
        return session != nullptr ? session->nativeCalls.load (std::memory_order_relaxed) : -1;
    }
    int getNativeOverruns() const noexcept override
    {
        return session != nullptr ? session->nativeLate.load (std::memory_order_relaxed) : -1;
    }
    int getMicSyncMode() const noexcept override""")
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        std::atomic<int> liveShortReads { 0 };',
       """        std::atomic<int> nativeCalls { 0 }, nativeLate { 0 };
        double ticksPerFrame = 0.0;
        std::atomic<int> liveShortReads { 0 };""")
revise(OBOE_EDITS, 'startupInput.reset();', '            startupInput.reset();',
       """            startupInput.reset();
            nativeCalls.store (0);
            nativeLate.store (0);
            ticksPerFrame = static_cast<double> (Time::getHighResolutionTicksPerSecond()) / jmax (1, sampleRate);""")
revise(OBOE_EDITS, 'maxNativeCallbackFrames = jmax',
       '                maxNativeCallbackFrames = jmax (maxNativeCallbackFrames, numFrames);',
       """                const auto nativeStart = Time::getHighResolutionTicks();
                maxNativeCallbackFrames = jmax (maxNativeCallbackFrames, numFrames);""")
revise(OBOE_EDITS, 'No hardware timestamp queries in the output callback.',
       '                // No hardware timestamp queries in the output callback.',
       """                // Count once per Oboe delivery including input pull, ALL
                // JUCE slices and conversion. No stream timestamp or driver calls.
                const auto duration = Time::getHighResolutionTicks() - nativeStart;
                if (static_cast<double> (duration) > ticksPerFrame * numFrames)
                    nativeLate.fetch_add (1, std::memory_order_relaxed);
                nativeCalls.fetch_add (1, std::memory_order_relaxed);""")

# Converted input availability uses client frames, while the underlying
# burst may still be expressed in hardware frames. Cache its rate at start.
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        double ticksPerFrame = 0.0;',
       """        double ticksPerFrame = 0.0;
        int captureClock = 0;""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            micBurst.store (in != nullptr ? in->getFramesPerBurst() : 0);',
       """            captureClock = in != nullptr && bufferSize <= 32 ? in->getHardwareSampleRate() : 0;
            micBurst.store (in != nullptr ? in->getFramesPerBurst() : 0);""")
revise(OBOE_EDITS, 'startupInput.prime',
       'numFrames, stream->getFramesPerBurst());',
       'numFrames, stream->getFramesPerBurst(), captureClock, sampleRate);')

# Recover transient capture starvation at tiny processing sizes. The reserve is
# prepared only at stream start. Neither starting REC nor the UI can reprime it.
revise(DEVICE_EDITS, 'getNativeCallbackCount', '   #endif',
       """   #define APEX_CAPTURE_RESERVE 1
    virtual int getInputReserveTarget() const noexcept { return -1; }
    virtual int getBridgedInputReads() const noexcept { return -1; }
    virtual int getMissingInputFrames() const noexcept { return -1; }
    virtual int getInputStretchFrames() const noexcept { return -1; }
   #endif""")
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    int getNativeCallbackCount() const noexcept override',
       """    int getInputReserveTarget() const noexcept override
    {
        return session != nullptr ? session->reserveTarget.load() : -1;
    }
    int getBridgedInputReads() const noexcept override
    {
        return session != nullptr ? session->bridgedReads.load (std::memory_order_relaxed) : -1;
    }
    int getMissingInputFrames() const noexcept override
    {
        return session != nullptr ? session->missingLiveFrames.load (std::memory_order_relaxed) : -1;
    }
    int getInputStretchFrames() const noexcept override
    {
        return session != nullptr ? session->stretchFrames.load (std::memory_order_relaxed) : -1;
    }
    int getNativeCallbackCount() const noexcept override""")
revise(OBOE_EDITS, 'std::atomic<int> liveShortReads',
       '        std::atomic<int> liveShortReads { 0 };',
       """        std::atomic<int> reserveTarget { 0 }, reservedInput { 0 }, bridgedReads { 0 };
        std::atomic<int> missingLiveFrames { 0 }, stretchFrames { 0 };
        std::atomic<int> liveShortReads { 0 };""")
revise(OBOE_EDITS, 'apex_oboe::StartupInput startupInput;',
       '        apex_oboe::MicSlew micSlew;',
       """        apex_oboe::MicSlew micSlew;
        apex_oboe::CaptureReserve captureReserve;""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            micCapacity.store (in != nullptr ? in->getBufferCapacityInFrames() : 0);',
       """            micCapacity.store (in != nullptr ? in->getBufferCapacityInFrames() : 0);
            const bool splitAudio = pairedWithUsb && in != nullptr && out != nullptr
                && in->getAudioApi() == oboe::AudioApi::AAudio && out->getAudioApi() == oboe::AudioApi::AAudio;
            const int usbBurst = splitAudio ? out->getFramesPerBurst() : 0;
            const int reserve = apex_oboe::CaptureReserve::targetFor (bufferSize, sampleRate,
                jmax (micBurst.load(), usbBurst), splitAudio);
            captureReserve.reset (reserve);
            captureReady = false;
            reserveTarget.store (reserve);
            reservedInput.store (0);
            bridgedReads.store (0);
            stretchFrames.store (0);
            missingLiveFrames.store (0);
            // On the split route avoid switching from one to two bursts
            // after a pair of audible XRuns. Keep JUCE's DSP limit unchanged.
            if (reserve > 0 && out->getPerformanceMode() == oboe::PerformanceMode::LowLatency)
            {
                const int initial = apex_oboe::CaptureReserve::outputTarget (
                    reserve, sampledQueue.load(), usbBurst, out->getBufferCapacityInFrames(), sampleRate);
                if (initial > 0)
                {
                    const auto grant = out->setBufferSizeInFrames (initial);
                    if (grant) sampledQueue.store (grant.value());
                }
            }""")
revise(OBOE_EDITS, 'startupInput.prime',
       '                    if (numInputChannels > 0)',
       '                    if (numInputChannels > 0 && captureReserve.held() == 0)')
revise(OBOE_EDITS, 'startupInput.prime',
       '                    const int wanted = micSlew.request (numFrames, room, numInputChannels, span);',
       """                    const int demand = micSlew.request (numFrames, room, numInputChannels, span);
                    const int wanted = captureReserve.request (demand, room, numInputChannels,
                        span == 0 && syncEnabled.load (std::memory_order_relaxed));""")
revise(OBOE_EDITS, '++inputShortReads;',
       '                    const int received = micSlew.process (inputStreamSampleBuffer.getArrayOfWritePointers(), captured);',
       """                    auto* const* planes = inputStreamSampleBuffer.getArrayOfWritePointers();
                    const int delivered = captureReserve.process (planes, captured);
                    const int received = micSlew.process (planes, delivered);
                    if (captureReserve.target() > 0)
                    {
                        reservedInput.store (captureReserve.held(), std::memory_order_relaxed);
                        stretchFrames.store (captureReserve.stretched(), std::memory_order_relaxed);
                        if (captureReserve.rescued() && received == numFrames)
                            bridgedReads.fetch_add (1, std::memory_order_relaxed);
                    }""")
revise(OBOE_EDITS, '++inputShortReads;',
       """                        if (captureReady)
                            liveShortReads.fetch_add (1, std::memory_order_relaxed);""",
       """                        if (captureReady)
                        {
                            liveShortReads.fetch_add (1, std::memory_order_relaxed);
                            missingLiveFrames.fetch_add (numFrames - received, std::memory_order_relaxed);
                        }""")
revise(OBOE_EDITS, 'struct LatencyProbe final',
       """                    sessionRef.micQueued.store (queued);
                    if (queued > sessionRef.micHigh.load())
                        sessionRef.micHigh.store (queued);""",
       """                    // MicBacklog above sees hardware only. The displayed
                    // backlog also includes audio already held in this session.
                    const int total = queued < 0 ? -1 : queued + sessionRef.reservedInput.load();
                    sessionRef.micQueued.store (total);
                    if (total > sessionRef.micHigh.load())
                        sessionRef.micHigh.store (total);""")
OBOE_EDITS.append((
    "        int getInputLatencyInSamples() override     { return inputLatency; }",
    """        int getInputLatencyInSamples() override
        {
            const int driver = inputLatency.load();
            return driver >= 0 ? driver + reservedInput.load() : driver;
        }"""))


# The extra period is held upstream, outside the two-burst software FIFO.
# Subtract that intentional margin for clock steering only. Display real
# queue depths and keep the full measured latency for record compensation.
revise(OBOE_EDITS, 'apex_oboe::StartupInput startupInput;',
       '        apex_oboe::CaptureReserve captureReserve;',
       """        apex_oboe::CaptureReserve captureReserve;
        int sourceMargin = 0;""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            captureReserve.reset (reserve);',
       """            sourceMargin = reserve > 0 && in->getPerformanceMode() == oboe::PerformanceMode::LowLatency
                ? apex_oboe::CaptureReserve::sourceMargin (reserve, micBurst.load(), micCapacity.load(),
                                                           sampleRate, captureClock) : 0;
            captureReserve.reset (reserve, sourceMargin);""")
revise(OBOE_EDITS, 'startupInput.reset();',
       """            // On the split route avoid switching from one to two bursts
            // after a pair of audible XRuns. Keep JUCE's DSP limit unchanged.""",
       """            // Choose the output margin at open, independently of JUCE's DSP limit.""")
revise(OBOE_EDITS, 'startupInput.reset();',
       '            reserveTarget.store (reserve);',
       '            reserveTarget.store (reserve + sourceMargin);')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                    const int span = micBacklog.observe (queued, sessionRef.micBurst.load(),',
       """                    const int excess = queued < 0 || queued > sessionRef.micCapacity.load()
                        ? -1 : jmax (0, queued - sessionRef.sourceMargin);
                    const int span = micBacklog.observe (excess, sessionRef.micBurst.load(),""")

# Migrate the previous USB name check in cached SDKs and apply the same
# capability-based rules to fresh SDKs. Keep channel negotiation separate.
def use_duplex_capabilities():
    for i, (before, old) in enumerate(OBOE_EDITS):
        new = old.replace('pairedWithUsb', 'duplexSync').replace('canSyncUsb', 'canSyncInput')
        if 'startupInput.reset();' in new:
            def replace_region(text, first, end, replacement):
                a = text.index(first)
                b = text.index(end, a)
                return text[:a] + replacement + text[b:]
            new = replace_region(new, '            const auto route = owner.getName();',
                                 '            canSyncInput.store (false);', '')
            new = replace_region(new, '            const bool splitAudio =',
                                 '            sourceMargin = reserve',
                """            const bool inputAAudio = in != nullptr && in->getAudioApi() == oboe::AudioApi::AAudio;
            const bool outputAAudio = out != nullptr && out->getAudioApi() == oboe::AudioApi::AAudio;
            const int outputBurst = outputAAudio ? out->getFramesPerBurst() : 0;
            duplexSync = apex_oboe::canTrackDuplex (bufferSize, numInputChannels, inputAAudio,
                outputAAudio, micBurst.load(), outputBurst, micCapacity.load());
            const int reserve = apex_oboe::CaptureReserve::targetFor (bufferSize, sampleRate,
                jmax (micBurst.load(), outputBurst), duplexSync);
""")
            new = replace_region(new, '            if (reserve > 0 && out->getPerformanceMode()',
                                 '                if (initial > 0)',
                """            if (outputAAudio && out->getPerformanceMode() == oboe::PerformanceMode::LowLatency)
            {
                const auto hw = out->getHardwareSampleRate();
                const int initial = apex_oboe::CaptureReserve::outputTarget (
                    bufferSize, sampledQueue.load(), outputBurst, out->getBufferCapacityInFrames(),
                    hw > 0 ? hw : sampleRate);
""")
        if 'struct LatencyProbe final' in new:
            new = new.replace('canSync = sessionRef.duplexSync;',
                              'canSync = sessionRef.duplexSync && queued >= 0;')
            new = new.replace('hw > 0 ? hw : sink->getSampleRate());',
                              'hw > 0 ? hw : sink->getSampleRate(), sessionRef.bufferSize);')
        if new != old:
            MIGRATIONS.append((OBOE_EDITS, old, new))
            OBOE_EDITS[i] = (before, new)

use_duplex_capabilities()

# Base Auto 16 patch. A larger slice is legal only for the opted-in
# APEX client, which preallocates 512+ frames on Oboe. All other listeners
# continue to receive JUCE's original maximum, including multi-client setups.
DEVICE_EDITS.append(('    virtual ~AudioIODeviceCallback()  = default;', """    virtual ~AudioIODeviceCallback()  = default;
   #if JUCE_ANDROID
   #define APEX_OBOE_LIVE_AUTO 1
    virtual int apexPreparedGroupLimit() const noexcept { return 0; }
    virtual bool tryApexGroup (const float* const*, int, float* const*, int,
                               int, const AudioIODeviceCallbackContext&) { return false; }
   #endif"""))
revise(DEVICE_EDITS, 'getMicSyncMode()', '    virtual int getMicSyncMode()',
       '''    virtual int getApexLiveGroup() const noexcept { return 0; }
    virtual int getMicSyncMode()''')
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    int getMicSyncMode() const noexcept override',
       '''    int getApexLiveGroup() const noexcept override
    {
        return session != nullptr ? session->autoGroup.load (std::memory_order_relaxed) : 0;
    }
    int getMicSyncMode() const noexcept override''')
revise(OBOE_EDITS, 'std::atomic<int> nativeCalls',
       '        std::atomic<int> nativeCalls',
       '''        std::atomic<int> autoGroup { 0 };
        std::atomic<int> nativeCalls''')
revise(OBOE_EDITS, 'int maxNativeCallbackFrames',
       '        bool captureReady = false;',
       '''        apex_oboe::LiveLoadGuard loadGuard;
        bool captureReady = false;''')
revise(OBOE_EDITS, 'startupInput.reset();', '            startupInput.reset();',
       '''            startupInput.reset();
            loadGuard = {};
            autoGroup.store (bufferSize);''')
revise(OBOE_EDITS, 'nativeLate.fetch_add',
       '''                if (static_cast<double> (duration) > ticksPerFrame * numFrames)
                    nativeLate.fetch_add (1, std::memory_order_relaxed);''',
       '''                const bool missed = static_cast<double> (duration) > ticksPerFrame * numFrames;
                if (missed)
                    nativeLate.fetch_add (1, std::memory_order_relaxed);
                if (bufferSize == 16)
                {
                    const auto stamp = takePoll.load (std::memory_order_acquire);
                    const int inputXR = inputErrors.load (std::memory_order_relaxed);
                    const int outputXR = outputErrors.load (std::memory_order_relaxed);
                    const int depth = micQueued.load (std::memory_order_relaxed);
                    const int limit = loadGuard.observe (bufferSize, sampleRate, numFrames, missed,
                        inputXR, outputXR, depth, micBurst.load (std::memory_order_relaxed),
                        stamp == takePoll.load (std::memory_order_acquire) ? stamp : (stamp | 1u));
                    autoGroup.store (limit, std::memory_order_relaxed);
                }''')
# Migrate the interim 957 inline limit. The shared OutputGuard owns this
# policy so its two- and three-burst branches are exercised directly.
_cached957 = next(after for _, after in OBOE_EDITS if 'struct LatencyProbe final' in after)
MIGRATIONS.append((OBOE_EDITS, _cached957.replace(
    'sink->getSampleRate(), sessionRef.bufferSize);',
    """sink->getSampleRate(),
                                sessionRef.sampledQueue.load() < 3 * sink->getFramesPerBurst()
                                    ? sessionRef.bufferSize : 0);"""), _cached957))
MANAGER_EDITS.extend([
    ("        maximumSize = device->getCurrentBufferSizeSamples();",
     """        maximumSize = device->getCurrentBufferSizeSamples();
       #if JUCE_ANDROID
        apexLiveDevice = maximumSize == 16 ? device : nullptr;
       #endif"""),
    ("    int maximumSize = 0;\n};",
     """    int maximumSize = 0;
   #if JUCE_ANDROID
    AudioIODevice* apexLiveDevice = nullptr;
   #endif
};"""),
    ("""        int position = 0;

        while (position < numSamples)
        {
            const auto blockLength = jmin (maximumSize, numSamples - position);""",
     """        int position = 0;
       #if JUCE_ANDROID
        // Read once for this complete native delivery. This is a cached
        // atomic value. It never polls the driver or requests more input.
        const int group = apexLiveDevice != nullptr ? apexLiveDevice->getApexLiveGroup() : 0;
        bool tryLarger = group == 32 || group == 96;
       #endif
        while (position < numSamples)
        {
            const auto blockLength = jmin (maximumSize, numSamples - position);"""),
    ("""            inner.audioDeviceIOCallbackWithContext (storedInputChannels.data(),""",
     """           #if JUCE_ANDROID
            if (tryLarger && numSamples - position > maximumSize)
            {
                const int count = jmin (group, numSamples - position);
                if (inner.tryApexGroup (storedInputChannels.data(), numInputChannels,
                                        storedOutputChannels.data(), numOutputChannels, count, context))
                {
                    position += count;
                    continue;
                }
                tryLarger = false;
            }
           #endif
            inner.audioDeviceIOCallbackWithContext (storedInputChannels.data(),"""),
    ("""    AudioIODeviceCallback* getAudioIODeviceCallback() { return &enforcer; }""",
     """    AudioIODeviceCallback* getAudioIODeviceCallback() { return &enforcer; }

   #if JUCE_ANDROID
    bool tryApexGroup (const float* const* in, int ni, float* const* out, int no,
                       int n, const AudioIODeviceCallbackContext& context) override
    {
        // The manager also takes this recursive critical section. Keep
        // registration stable from checking capacity through dispatch.
        const ScopedLock lock (owner.audioCallbackLock);
        if (owner.callbacks.size() != 1 || owner.callbacks.getUnchecked (0)->apexPreparedGroupLimit() < n)
            return false;
        owner.audioDeviceIOCallbackInt (in, ni, out, no, n, context);
        return true;
    }
   #endif"""),
])

# Auto 32 has the same single-client contract as Auto 16. Never delay
# an input frame to form a larger DSP group than the current delivery.
revise(MANAGER_EDITS, 'apexLiveDevice = maximumSize',
       'apexLiveDevice = maximumSize == 16 ? device : nullptr;',
       'apexLiveDevice = (maximumSize == 16 || maximumSize == 32) ? device : nullptr;')
revise(MANAGER_EDITS, 'bool tryLarger =',
       'bool tryLarger = group == 32 || group == 96;',
       'bool tryLarger = group > maximumSize && (group == 32 || group == 96);')
revise(OBOE_EDITS, 'nativeLate.fetch_add',
       'if (bufferSize == 16)', 'if (bufferSize == 16 || bufferSize == 32)')

# A stack-local vote is valid for just this synchronous native callback.
# A stopped recorder, stopped transport and one admitted APEX client must
# agree for every slice. No delayed timer, device restart or retained pointer.
DEVICE_EDITS.append(('    const uint64_t* hostTimeNs = nullptr;',
                     '''    const uint64_t* hostTimeNs = nullptr;
   #if JUCE_ANDROID
   #define APEX_OBOE_IDLE_RECOVERY 1
    int* apexIdleFrames = nullptr;
   #endif'''))
revise(MANAGER_EDITS, 'numOutputChannels > tempBuffer.getNumChannels()',
       '        if (numOutputChannels > tempBuffer.getNumChannels()',
       '''        if (context.apexIdleFrames != nullptr && (callbacks.size() != 1 || testSound != nullptr))
            *context.apexIdleFrames = -1;
        if (numOutputChannels > tempBuffer.getNumChannels()''')
revise(DEVICE_EDITS, 'getApexLiveGroup()',
       '    virtual int getApexLiveGroup()',
       '''    virtual int getApexIdleTrimmed() const noexcept { return 0; }
    virtual int getApexLiveGroup()''')
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    int getApexLiveGroup() const noexcept override',
       '''    int getApexIdleTrimmed() const noexcept override
    {
        return session != nullptr ? session->idleTrimmed.load (std::memory_order_relaxed) : 0;
    }
    int getApexLiveGroup() const noexcept override''')
revise(OBOE_EDITS, 'std::atomic<int> autoGroup',
       '        std::atomic<int> autoGroup',
       '''        std::atomic<int> rawMicQueue { -1 }, idleTrimmed { 0 };
        std::atomic<int> autoGroup''')
revise(OBOE_EDITS, 'apex_oboe::LiveLoadGuard loadGuard;',
       '        apex_oboe::LiveLoadGuard loadGuard;',
       '''        apex_oboe::IdleMicRecovery idleRecovery;
        apex_oboe::LiveLoadGuard loadGuard;''')
revise(OBOE_EDITS, 'startupInput.reset();', '            loadGuard = {};',
       '''            loadGuard = {};
            idleRecovery = {};
            rawMicQueue.store (-1);
            idleTrimmed.store (0);''')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                    sessionRef.micQueued.store (total);',
       '''                    sessionRef.rawMicQueue.store (queued);
                    sessionRef.micQueued.store (total);''')

OBOE_EDITS.extend([
    ('''                  float* const* outputChannelData, int numOutputChannels, int32_t numFrames)''',
     '''                  float* const* outputChannelData, int numOutputChannels, int32_t numFrames,
                  const AudioIODeviceCallbackContext& apexContext)'''),
    ('''                                                  numFrames,
                                                  {});''',
     '''                                                  numFrames,
                                                  apexContext);'''),
    ('''                owner.process (inputStreamSampleBuffer.getArrayOfReadPointers(), numInputChannels,
                               outputStreamSampleBuffer.getArrayOfWritePointers(), numOutputChannels,
                               numFrames);''',
     '''                int idleFrames = 0;
                AudioIODeviceCallbackContext apexContext {};
                const bool smallDuplex = duplexSync && (bufferSize == 16 || bufferSize == 32)
                                      && captureReady && captureReserve.ready() && captureReserve.target() > 0;
                if (smallDuplex) apexContext.apexIdleFrames = &idleFrames;
                owner.process (inputStreamSampleBuffer.getArrayOfReadPointers(), numInputChannels,
                               outputStreamSampleBuffer.getArrayOfWritePointers(), numOutputChannels,
                               numFrames, apexContext);

                if (smallDuplex && inputStream != nullptr)
                {
                    const auto sequence = takePoll.load (std::memory_order_acquire);
                    const int hardware = rawMicQueue.load (std::memory_order_relaxed);
                    const int faults = inputErrors.load (std::memory_order_relaxed);
                    const bool idle = idleFrames == numFrames;
                    const int trim = idleRecovery.request (idle,
                        syncEnabled.load (std::memory_order_relaxed) && captureReserve.held() > 0,
                        numFrames, sampleRate, micBurst.load(), micCapacity.load(), hardware, faults,
                        sequence == takePoll.load (std::memory_order_acquire) ? sequence : (sequence | 1u));
                    if (trim > 0 && idle)
                    {
                        // Only after the whole delivery has finished and before
                        // handing the monitor mix to the endpoint. Zero timeout.
                        const auto source = inputStream->getNativeStream();
                        const auto pulled = source->read (inputStreamNativeBuffer.data(), trim, 0);
                        const int used = pulled ? jlimit (0, trim, static_cast<int> (pulled.value())) : 0;
                        idleRecovery.completed (trim, used, numFrames);
                        if (used > 0)
                        {
                            OboeAudioIODeviceBufferHelpers<SampleType>::convertFromOboe (
                                inputStreamNativeBuffer.data(), inputStreamSampleBuffer, used);
                            const int retired = captureReserve.replaceIdlePrefix (
                                inputStreamSampleBuffer.getArrayOfWritePointers(), used, micSlew.held());
                            micSlew.forgetIdleTail (sampleRate);
                            reservedInput.store (captureReserve.held(), std::memory_order_relaxed);
                            idleTrimmed.fetch_add (retired, std::memory_order_relaxed);
                        }
                    }
                    idleRecovery.smoothMonitor (outputStreamSampleBuffer.getArrayOfWritePointers(),
                                                numOutputChannels, numFrames, sampleRate, idle);
                }'''),
])

# Retire 16 as a user request. The native callback may still be shorter
# than 32, so do not clamp its size or round up the last DSP slice.
revise(OBOE_EDITS, 'for (const int trial :', '        for (const int trial : { 16, 32,',
       '''        for (int i = sizes.size(); --i >= 0;)
            if (sizes[i] < 32)
                sizes.remove (i);
        for (const int trial : { 32,''')
OBOE_EDITS.append((
    'actualBufferSize = (bufferSize <= 0) ? getDefaultBufferSize() : bufferSize;',
    'actualBufferSize = (bufferSize <= 0) ? getDefaultBufferSize() : jmax (32, bufferSize);'))
revise(MANAGER_EDITS, 'Enumeration is advisory', '        return bufferSize;',
       '        return jmax (32, bufferSize);')
revise(MANAGER_EDITS, 'apexLiveDevice = (', 'maximumSize == 16 || maximumSize == 32',
       'maximumSize == 32 || maximumSize == 64')
revise(OBOE_EDITS, 'captureClock = in', 'in != nullptr && bufferSize <= 32',
       'in != nullptr && apex_oboe::autoLiveBlock (bufferSize)')
revise(OBOE_EDITS, 'const bool smallDuplex', 'duplexSync && (bufferSize == 16 || bufferSize == 32)',
       'duplexSync && apex_oboe::autoLiveBlock (bufferSize)')
revise(OBOE_EDITS, 'nativeLate.fetch_add', 'if (bufferSize == 16 || bufferSize == 32)',
       'if (apex_oboe::autoLiveBlock (bufferSize))')

# Migrate both fresh JUCE and previously patched SDKs. A 2048-frame
# processing maximum can exceed the entire granted queue (e.g. 1024).
# Do not accumulate a fixed packet before servicing a duplex endpoint.
revise(OBOE_EDITS, 'builder.setFramesPerDataCallback',
       """            // The engine limit is independent of hardware cadence.
            if (newCallback != nullptr && newBufferSize > 0 && ! apex_oboe::nativeCadence (newBufferSize))
                builder.setFramesPerDataCallback (newBufferSize);""",
       """            // Let Oboe choose callback frames even for mix buffers.
            // CallbackMaxSizeEnforcer splits only oversized deliveries.""")
revise(OBOE_EDITS, 'output->getFramesPerCallback() != bufferSize',
       """output->getSampleRate() != sampleRate
                || (! apex_oboe::nativeCadence (bufferSize) && output->getFramesPerCallback() != bufferSize)""",
       'output->getSampleRate() != sampleRate')
revise(OBOE_EDITS, 'int getOutputCallbackSize() const',
       """            if (apex_oboe::nativeCadence (bufferSize))
                return bufferSize;
            if (outputStream != nullptr && outputStream->openedOk())
                if (auto stream = outputStream->getNativeStream())
                    return stream->getFramesPerCallback();
            return 0;""",
       """            return bufferSize;""")
revise(OBOE_EDITS, 'builder.setBufferCapacityInFrames',
       '! (apex_oboe::nativeCadence (newBufferSize) && builder.willUseAAudio())',
       '! builder.willUseAAudio()')
revise(OBOE_EDITS, 'const bool probe = ! captureConfigured',
       'apex_oboe::nativeCadence (bufferSize)', 'apex_oboe::liveCaptureBlock (bufferSize)')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       'sessionRef.outputStream != nullptr && apex_oboe::nativeCadence (sessionRef.bufferSize)',
       'sessionRef.outputStream != nullptr')

# The panel lists processing maxima. Driver burst sizes only belong in the
# diagnostics and must never turn into extra entries after a route change.
old_menu, = [result for _, result in OBOE_EDITS if 'for (const int trial :' in result]
revise(OBOE_EDITS, 'for (const int trial :', old_menu,
       '''Array<int> sizes;
        for (const int size : apex_oboe::processingSizes)
            sizes.add (size);
        return sizes;''')
revise(OBOE_EDITS, 'actualBufferSize = (bufferSize <= 0)',
       '(bufferSize <= 0) ? getDefaultBufferSize() : jmax (32, bufferSize)',
       'apex_oboe::processingPreference (bufferSize)')
revise(MANAGER_EDITS, 'Enumeration is advisory',
       '''// APEX: Oboe negotiates the queue size itself. Enumeration is advisory;
    // a previously negotiated non-ladder size must not revert to the default.''',
       '''// APEX: pass legacy preferences through to Oboe open() for migration.
    // updateCurrentSetup() then stores the resolved processing maximum.''')

# Resize a live AAudio output queue without stopping the stream, re-opening
# the microphone, or resetting the render graph. Device and rate changes
# continue through JUCE's normal stop/open path.
revise(DEVICE_EDITS, 'getApexLiveGroup()', '    virtual int getApexLiveGroup()',
       '''    virtual bool tryApexBufferChange (int) { return false; }
    virtual int getApexLiveGroup()''')
revise(OBOE_EDITS, 'int getCurrentBufferSizeSamples() override',
       '    int getApexLiveGroup() const noexcept override',
       '''    bool tryApexBufferChange (int frames) override
    {
        if (frames != apex_oboe::processingPreference (frames) || session == nullptr
            || ! isPlaying() || ! session->changeQueue (frames))
            return false;
        actualBufferSize = frames;
        return true;
    }
    int getApexLiveGroup() const noexcept override''')
revise(OBOE_EDITS, 'int getOpenedInputChannels()',
       '        int getOpenedInputChannels()',
       '''        virtual bool changeQueue (int) = 0;
        int getOpenedInputChannels()''')

# The driver calls are confined to the message and telemetry threads. The
# render thread consumes the new maximum once at the next delivery boundary.
revise(OBOE_EDITS, 'startupInput.reset();', '        void start() override',
       '''        bool changeQueue (int frames) override
        {
            const ScopedLock lock (queueChangeLock);
            if (takeStream.load() == 0 || outputStream == nullptr)
                return false;
            const auto out = outputStream->getNativeStream();
            if (out == nullptr || out->getAudioApi() != oboe::AudioApi::AAudio)
                return false;
            const int hw = out->getHardwareSampleRate();
            const int margin = out->getPerformanceMode() == oboe::PerformanceMode::LowLatency
                ? apex_oboe::CaptureReserve::outputTarget (frames, frames, out->getFramesPerBurst(),
                    out->getBufferCapacityInFrames(), hw > 0 ? hw : sampleRate) : 0;
            const auto grant = out->setBufferSizeInFrames (jmax (frames, margin));
            if (! grant || grant.value() <= 0)
                return false;
            sampledQueue.store (grant.value());
            requestedBlock.store (frames, std::memory_order_release);
            return true;
        }

        void start() override''')
revise(OBOE_EDITS, 'startupInput.reset();', '            autoGroup.store (bufferSize);',
       '''            requestedBlock.store (bufferSize);
            autoGroup.store (bufferSize);''')
revise(OBOE_EDITS, 'startupInput.reset();',
       '            captureClock = in != nullptr && apex_oboe::autoLiveBlock (bufferSize) ? in->getHardwareSampleRate() : 0;',
       '''            inputClock = in != nullptr ? in->getHardwareSampleRate() : 0;
            captureClock = apex_oboe::autoLiveBlock (bufferSize) ? inputClock : 0;''')
revise(OBOE_EDITS, 'startupInput.reset();',
       '''            duplexSync = apex_oboe::canTrackDuplex (bufferSize, numInputChannels, inputAAudio,
                outputAAudio, micBurst.load(), outputBurst, micCapacity.load());''',
       '''            clockCapable = apex_oboe::canTrackDuplex (32, numInputChannels, inputAAudio,
                outputAAudio, micBurst.load(), outputBurst, micCapacity.load());
            duplexSync = clockCapable && apex_oboe::liveCaptureBlock (bufferSize);
            captureBurst = jmax (micBurst.load(), outputBurst);
            fastMic = in != nullptr && in->getPerformanceMode() == oboe::PerformanceMode::LowLatency;''')
revise(OBOE_EDITS, 'startupInput.reset();',
       'sourceMargin = reserve > 0 && in->getPerformanceMode() == oboe::PerformanceMode::LowLatency',
       'sourceMargin = reserve > 0 && fastMic')
revise(OBOE_EDITS, 'apex_oboe::StartupInput startupInput;', '        int sourceMargin = 0;',
       '''        CriticalSection queueChangeLock;
        std::atomic<int> requestedBlock { 0 }, sourceMargin { 0 };
        int inputClock = 0, captureBurst = 0;
        bool clockCapable = false, fastMic = false;''')
revise(OBOE_EDITS, 'apex_oboe::StartupInput startupInput;', '        bool duplexSync = false;',
       '''        std::atomic<bool> duplexSync { false };

        void acceptBlockChange() noexcept
        {
            const int next = requestedBlock.load (std::memory_order_acquire);
            if (next == bufferSize || next <= 0) return;
            const bool resetReserve = apex_oboe::autoLiveBlock (next) != apex_oboe::autoLiveBlock (bufferSize);
            bufferSize = next;
            loadGuard = {};
            autoGroup.store (next, std::memory_order_relaxed);
            const bool sync = clockCapable && apex_oboe::liveCaptureBlock (next);
            duplexSync.store (sync, std::memory_order_relaxed);
            // 32 <-> 64 has an identical reserve. Keep that PCM intact.
            if (! resetReserve) return;
            captureClock = apex_oboe::autoLiveBlock (next) ? inputClock : 0;
            const int target = apex_oboe::CaptureReserve::targetFor (next, sampleRate, captureBurst, sync);
            const int margin = fastMic && target > 0 ? apex_oboe::CaptureReserve::sourceMargin (
                target, micBurst.load(), micCapacity.load(), sampleRate, captureClock) : 0;
            sourceMargin.store (margin);
            captureReserve.reset (target, margin);
            reserveTarget.store (target + margin);
            reservedInput.store (0);
            idleRecovery = {};
            micSlew.reset();
            freshForFrames = 0;
            captureReady = false;
        }''')
revise(OBOE_EDITS, 'maxNativeCallbackFrames = jmax',
       '                const auto nativeStart = Time::getHighResolutionTicks();',
       '''                acceptBlockChange();
                const auto nativeStart = Time::getHighResolutionTicks();''')
revise(OBOE_EDITS, 'struct LatencyProbe final', '                apex_oboe::OutputGuard guard;',
       '''                apex_oboe::OutputGuard guard;
                int guardedBlock = 0;''')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                            const auto hw = sink->getHardwareSampleRate();',
       '''                            const ScopedLock lock (sessionRef.queueChangeLock);
                            const int requested = sessionRef.requestedBlock.load();
                            if (requested != guardedBlock)
                            {
                                guardedBlock = requested;
                                guard = {};
                            }
                            const auto hw = sink->getHardwareSampleRate();''')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       'sink->getSampleRate(), sessionRef.bufferSize);',
       'sink->getSampleRate(), requested);')
revise(OBOE_EDITS, 'void destroyStreams()', '            latencyProbe.shutdown();',
       '''            latencyProbe.shutdown();
            const ScopedLock lock (queueChangeLock);
            if (const int last = requestedBlock.load(); last > 0) bufferSize = last;''')

# Android can decline LowLatency. Base the normal-mixer safety margin on
# the granted AAudio endpoint, not on its device name or the requested mode.
# The initial raw request and fast-path handling remain independent.
revise(OBOE_EDITS, 'startupInput.reset();',
       '                    out->getBufferCapacityInFrames(), hw > 0 ? hw : sampleRate) : 0;',
       '''                    out->getBufferCapacityInFrames(), hw > 0 ? hw : sampleRate)
                : out->getPerformanceMode() == oboe::PerformanceMode::None
                    ? apex_oboe::OutputGuard::standardTarget (frames, out->getFramesPerBurst(),
                        out->getBufferCapacityInFrames(), out->getSampleRate()) : 0;''')
revise(OBOE_EDITS, 'startupInput.reset();',
       '            if (out != nullptr)\n                grantedModes.store',
       '''            else if (outputAAudio && out->getPerformanceMode() == oboe::PerformanceMode::None)
            {
                const int target = apex_oboe::OutputGuard::standardTarget (
                    sampledQueue.load(), outputBurst, out->getBufferCapacityInFrames(), out->getSampleRate());
                if (target > 0)
                {
                    const auto grant = out->setBufferSizeInFrames (target);
                    if (grant && grant.value() > 0) sampledQueue.store (grant.value());
                }
            }
            if (out != nullptr)
                grantedModes.store''')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                            && sink->getPerformanceMode() == oboe::PerformanceMode::LowLatency)',
       '''                            && (sink->getPerformanceMode() == oboe::PerformanceMode::LowLatency
                                || sink->getPerformanceMode() == oboe::PerformanceMode::None))''')
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '''                            const int target = guard.observe (outErrors, sessionRef.sampledQueue.load(),
                                sink->getFramesPerBurst(), sink->getBufferCapacityInFrames(),
                                hw > 0 ? hw : sink->getSampleRate(), requested);''',
       '''                            const bool standard = sink->getPerformanceMode() == oboe::PerformanceMode::None;
                            const int target = guard.observe (outErrors, sink->getBufferSizeInFrames(),
                                sink->getFramesPerBurst(), sink->getBufferCapacityInFrames(),
                                ! standard && hw > 0 ? hw : sink->getSampleRate(), requested, standard);''')

# Reuse JUCE's prepared-client check when a new maximum exceeds the initial
# one. Fixed clients retain their original bound. All slices are immediate.
revise(MANAGER_EDITS, 'apexLiveDevice = (',
       'apexLiveDevice = (maximumSize == 32 || maximumSize == 64) ? device : nullptr;',
       'apexLiveDevice = device;')
revise(MANAGER_EDITS, 'bool tryLarger =',
       '        bool tryLarger = group > maximumSize && (group == 32 || group == 96);',
       '''        const int sliceLimit = group > 0 ? jmin (group, maximumSize) : maximumSize;
        bool tryLarger = group > maximumSize && maximumSize < 512;
       #else
        const int sliceLimit = maximumSize;''')
revise(MANAGER_EDITS, 'bool tryLarger =', 'jmin (maximumSize, numSamples - position)',
       'jmin (sliceLimit, numSamples - position)')
revise(MANAGER_EDITS, 'if (tryLarger &&', 'jmin (group, numSamples - position)',
       'jmin (jmin (group, 512), numSamples - position)')
MANAGER_EDITS.append((
    '''    stopDevice();

    if (getCurrentDeviceTypeObject() == nullptr''',
    '''   #if JUCE_ANDROID
    if (currentAudioDevice != nullptr && currentAudioDevice->isOpen())
    {
        auto timingOnly = currentSetup;
        timingOnly.bufferSize = newSetup.bufferSize;
        if (timingOnly == newSetup && currentAudioDevice->tryApexBufferChange (newSetup.bufferSize))
        {
            updateCurrentSetup();
            for (int i = 0; i < availableDeviceTypes.size(); ++i)
                if (availableDeviceTypes.getUnchecked (i)->getTypeName() == currentDeviceType)
                    *(lastDeviceTypeConfigs.getUnchecked (i)) = currentSetup;
            if (treatAsChosenDevice) updateXml();
            return {};
        }
    }
   #endif
    stopDevice();

    if (getCurrentDeviceTypeObject() == nullptr'''))

MANAGER_HEADER_EDITS = [(
    '    int getXRunCount() const noexcept;',
    """    int getXRunCount() const noexcept;
   #if JUCE_ANDROID
    int getCallbackOverruns() const noexcept { return loadMeasurer.getXRunCount(); }
   #endif"""
)]

# A normal 960-frame endpoint with only 2116 frames of capacity cannot
# satisfy the existing three-period recovery request. Reserve space at open
# on modest devices without a low-latency feature. Keep the usual initial
# output size, and fall back to Android's original choice if the hint fails.
OBOE_EDITS.append((STANDARD_OPEN, """            int reserveCapacity = 0;
            if (direction == oboe::Direction::Output && newCallback != nullptr && builder.willUseAAudio())
                reserveCapacity = apex_oboe::OutputGuard::recoveryCapacity (
                    newSampleRate, newBufferSize, SystemStats::getMemorySizeInMegabytes(),
                    AndroidHighPerformanceAudioHelpers::hasLowLatencyAudioPath());
            if (reserveCapacity > 0)
                builder.setBufferCapacityInFrames (reserveCapacity);
            for (int attempt = 0; attempt < 2; ++attempt)
            {
                openResult = builder.openStream (stream);
                if (openResult == oboe::Result::OK || reserveCapacity == 0 || stream != nullptr || attempt > 0)
                    break;
                builder.setBufferCapacityInFrames (oboe::kUnspecified);
            }"""))
revise(OBOE_EDITS, '#include "ApexOboeInputContinuity.h"', '#include "ApexOboeInputContinuity.h"',
       """#include "ApexOboeInputContinuity.h"
#if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
 #include <android/log.h>
#endif""")
revise(OBOE_EDITS, 'startupInput.reset();', '            liveShortReads.store (0, std::memory_order_relaxed);',
       """           #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
            if (outputAAudio)
                __android_log_print (ANDROID_LOG_INFO, "APEX_QUEUE", "open burst=%d capacity=%d queue=%d standard=%d",
                    outputBurst, out->getBufferCapacityInFrames(), sampledQueue.load(),
                    (int) (out->getPerformanceMode() == oboe::PerformanceMode::None));
           #endif
            liveShortReads.store (0, std::memory_order_relaxed);""")
revise(OBOE_EDITS, 'struct LatencyProbe final', '                                    sessionRef.sampledQueue.store (adjusted.value());',
       """                                    sessionRef.sampledQueue.store (adjusted.value());
                               #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
                                __android_log_print (ANDROID_LOG_INFO, "APEX_QUEUE", "retry target=%d queue=%d",
                                    target, sessionRef.sampledQueue.load());
                               #endif""")

# Distinguish a fresh automatic startup from a saved or manual 128.
# The same initial 128 request opens both streams. Inspect the actual
# AAudio grant only after they have opened and before JUCE prepares clients.
revise(MANAGER_EDITS, 'return jmax (32, bufferSize);',
       """    if (currentAudioDevice->getTypeName().containsIgnoreCase ("Oboe")
        && bufferSize > 0 && bufferSize <= 32768)
        return jmax (32, bufferSize);""",
       """    if (currentAudioDevice->getTypeName().containsIgnoreCase ("Oboe"))
    {
        if (bufferSize == 0) return 0; // automatic, resolved at Oboe open
        if (bufferSize > 0 && bufferSize <= 32768)
            return jmax (32, bufferSize);
    }""")
revise(OBOE_EDITS, 'int getOutputCallbackSize() const',
       '        int getOutputCallbackSize() const',
       """        void resolveInitialLimit (int preference)
        {
            if (preference != 0 || outputStream == nullptr || ! outputStream->openedOk())
                return;
            const auto sink = outputStream->getNativeStream();
            if (sink != nullptr && sink->getAudioApi() == oboe::AudioApi::AAudio
                && sink->getPerformanceMode() == oboe::PerformanceMode::None)
                bufferSize = apex_oboe::initialProcessingLimit (
                    preference, sampleRate, sink->getFramesPerBurst(),
                    SystemStats::getMemorySizeInMegabytes(), true);
        }

        int getOutputCallbackSize() const""")
revise(OBOE_EDITS, 'const auto negotiated = session->getOutputCallbackSize();',
       '            const auto negotiated = session->getOutputCallbackSize();',
       """            session->resolveInitialLimit (bufferSize);
            const auto negotiated = session->getOutputCallbackSize();""")

# Lite can group two already-delivered slices for ordinary playback. Keep
# the hardware and input request intact, including on a duplex stream.
# Session control owns the automatic flag. The callback sees autoGroup only.
revise(DEVICE_EDITS, 'int* apexIdleFrames', '    int* apexIdleFrames = nullptr;',
       '''    int* apexIdleFrames = nullptr;
   #define APEX_OBOE_STANDARD_GROUP 1
    bool apexStandardGroup = false;''')
revise(OBOE_EDITS, 'void resolveInitialLimit (int preference)',
       '        void resolveInitialLimit (int preference)',
       '''        apex_oboe::StandardMixer standardMixer;

        void resolveInitialLimit (int preference)''')
revise(OBOE_EDITS, 'void resolveInitialLimit (int preference)',
       '                    SystemStats::getMemorySizeInMegabytes(), true);',
       '''                    SystemStats::getMemorySizeInMegabytes(), true);
           #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
            standardMixer.automatic = bufferSize == 256;
           #endif''')
revise(OBOE_EDITS, 'startupInput.reset();',
       '            requestedBlock.store (frames, std::memory_order_release);',
       '''            if (standardMixer.automatic)
            {
                standardMixer.automatic = false;
                // Also honour an explicit 256: acceptBlockChange would
                // otherwise see the same block and leave grouping enabled.
                autoGroup.store (256);
            }
            requestedBlock.store (frames, std::memory_order_release);''')
revise(OBOE_EDITS, 'startupInput.reset();',
       '''                const int target = apex_oboe::OutputGuard::standardTarget (
                    sampledQueue.load(), outputBurst, out->getBufferCapacityInFrames(), out->getSampleRate());''',
       '''                const int group = standardMixer.group (bufferSize, out->getSampleRate(), outputBurst);
                autoGroup.store (group);
                const int target = apex_oboe::OutputGuard::standardTarget (
                    sampledQueue.load(), outputBurst, out->getBufferCapacityInFrames(), out->getSampleRate(),
                    group > bufferSize && in == nullptr && numInputChannels == 0);''')
revise(OBOE_EDITS, 'if (smallDuplex) apexContext.apexIdleFrames',
       '                if (smallDuplex) apexContext.apexIdleFrames = &idleFrames;',
       '''                if (smallDuplex) apexContext.apexIdleFrames = &idleFrames;
               #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
                apexContext.apexStandardGroup = bufferSize == 256 && autoGroup.load (std::memory_order_relaxed) == 512;
               #endif''')

# A standard session can have a microphone open without monitoring it.
# The timing probe may assist playback only after the whole delivery was
# approved by the client. Keep control-thread calls out of onAudioReady.
revise(OBOE_EDITS, 'auto silence = [&]', '                std::fill_n (static_cast<SampleType*> (audioData),',
       '''               #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
                if (autoGroup.load (std::memory_order_relaxed) == 512)
                    playbackEvidence.observe (false);
               #endif
                std::fill_n (static_cast<SampleType*> (audioData),''')
revise(DEVICE_EDITS, 'int* apexIdleFrames', '    bool apexStandardGroup = false;',
       '''    bool apexStandardGroup = false;
   #define APEX_OBOE_PLAYBACK_PRESSURE 1
    int* apexPlainFrames = nullptr;''')
revise(MANAGER_EDITS, '*context.apexIdleFrames = -1;', '            *context.apexIdleFrames = -1;',
       '''            *context.apexIdleFrames = -1;
        if (context.apexPlainFrames != nullptr && (callbacks.size() != 1 || testSound != nullptr))
            *context.apexPlainFrames = -1;''')
revise(OBOE_EDITS, 'std::atomic<int> nativeCalls', '        std::atomic<int> autoGroup { 0 };',
       '''        std::atomic<int> autoGroup { 0 };
       #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
        apex_oboe::PlaybackInterval playbackEvidence;
       #endif''')
revise(OBOE_EDITS, 'startupInput.reset();', '            startupInput.reset();',
       '''            startupInput.reset();
           #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
            playbackEvidence.reset();
           #endif''')
revise(OBOE_EDITS, 'if (smallDuplex) apexContext.apexIdleFrames',
       '                apexContext.apexStandardGroup = bufferSize == 256 && autoGroup.load (std::memory_order_relaxed) == 512;',
       '''                apexContext.apexStandardGroup = bufferSize == 256 && autoGroup.load (std::memory_order_relaxed) == 512;
                int plainFrames = 0;
                if (apexContext.apexStandardGroup)
                    apexContext.apexPlainFrames = &plainFrames;''')
revise(OBOE_EDITS, 'if (smallDuplex) apexContext.apexIdleFrames',
       '                               numFrames, apexContext);',
       '''                               numFrames, apexContext);
               #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
                if (apexContext.apexStandardGroup)
                    playbackEvidence.observe (plainFrames == numFrames);
               #endif''')

# process() borrows the callback pointer during rendering. Its temporary
# absence is not a stopped device and must not trigger a microphone reopen.
revise(OBOE_EDITS, 'bool tryApexBufferChange (int frames)',
       '! isPlaying() || ! session->changeQueue (frames)',
       '! running || ! session->changeQueue (frames)')

# Benchmark-only numeric counters. The existing 250 ms timing thread
# samples each device off the audio thread. Do not log from onAudioReady.
revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                    if (! threadShouldExit())\n                        wait (250);',
       """                   #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
                    if ((sessionRef.takePoll.load() & 7u) == 0u)
                        __android_log_print (ANDROID_LOG_INFO, "APEX_AUDIO_STATS",
                            "id=%u poll=%u block=%d frames=%d queue=%d calls=%d late=%d in=%d out=%d short=%d lost=%d",
                            sessionRef.takeStream.load(), sessionRef.takePoll.load(), sessionRef.requestedBlock.load(),
                            sessionRef.lastCallbackFrames.load(), sessionRef.sampledQueue.load(), sessionRef.nativeCalls.load(),
                            sessionRef.nativeLate.load(), inErrors, outErrors,
                            sessionRef.liveShortReads.load(), sessionRef.missingLiveFrames.load());
                   #endif
                    if (! threadShouldExit())
                        wait (250);""")

revise(OBOE_EDITS, 'struct LatencyProbe final',
       '                            const int target = guard.observe (outErrors, sink->getBufferSizeInFrames(),',
       '''                           #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
                            if (standard && requested == 256 && sessionRef.autoGroup.load() == 512)
                                guard.playbackEvidence (sessionRef.playbackEvidence.consume());
                           #endif
                            const int target = guard.observe (outErrors, sink->getBufferSizeInFrames(),''')

# Keep one timing window for the whole Oboe delivery. The synchronous
# JUCE splitter forwards this context to all slices and never owns it.
revise(DEVICE_EDITS, 'int* apexIdleFrames', '    int* apexPlainFrames = nullptr;',
       '''    int* apexPlainFrames = nullptr;
   #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
    #define APEX_OBOE_BOOST_DELIVERY 1
    int* apexFramesRemaining = nullptr;
    int apexDeliveryFrames = 0;
    int64_t apexDeliveryStart = 0;
   #endif''')
revise(OBOE_EDITS, 'if (smallDuplex) apexContext.apexIdleFrames',
       '                int plainFrames = 0;',
       '''                int deliveryRemaining = numFrames;
                apexContext.apexFramesRemaining = &deliveryRemaining;
                apexContext.apexDeliveryFrames = numFrames;
                apexContext.apexDeliveryStart = nativeStart;
                int plainFrames = 0;''')
revise(MANAGER_EDITS, '*context.apexIdleFrames = -1;', '            *context.apexPlainFrames = -1;',
       '''            *context.apexPlainFrames = -1;
       #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
        if (context.apexFramesRemaining != nullptr && (callbacks.size() != 1 || testSound != nullptr))
            *context.apexFramesRemaining = -1;
       #endif''')

# Materialize the planar I/O pages while constructing the session, before
# the Oboe stream starts. Reopening or changing a running queue must not clear
# live audio. Keep the regular short-read and per-callback clears in place.
PLANAR_CTOR = "              outputStreamSampleBuffer (numOutputChannels, jmax (8192, bufferSizeToUse, getBufferCapacityInFrames (false)))"
OBOE_EDITS.append((PLANAR_CTOR + """
        {
        }""", PLANAR_CTOR + """
        {
           #if (defined(APEX_RUNTIME_PROFILES) && APEX_RUNTIME_PROFILES) || (defined(APEX_LITE) && APEX_LITE)
            if (numInputChannels > 0)
                inputStreamSampleBuffer.clear();
            if (numOutputChannels > 0)
                outputStreamSampleBuffer.clear();
           #endif
        }"""))

PREVIOUS_QUEUE_POLICY = '                // A one-burst queue is especially vulnerable to scheduling jitter.\n                // Start at two bursts, or the requested size if larger.\n                const auto safeRequest = jmax (newBufferSize, 2 * stream->getFramesPerBurst());\n                stream->setBufferSizeInFrames (safeRequest);'

def patch(source, edits):
    for target, previous, current in MIGRATIONS:
        if target is edits and current not in source and source.count(previous) == 1:
            source = source.replace(previous, current)
    if edits is OBOE_EDITS and LEGACY_LIVE_OPEN in source:
        source = source.replace(LEGACY_LIVE_OPEN, STANDARD_OPEN)
    if PREVIOUS_QUEUE_POLICY in source:
        source = source.replace(PREVIOUS_QUEUE_POLICY, '                // APEX OUTPUT QUEUE BEGIN\n                // Submit the selected size unchanged. Oboe/Android retain their\n                // device-specific limits; never add an APEX two-burst floor.\n                const auto queueResult = stream->setBufferSizeInFrames (newBufferSize);\n                if (! queueResult)\n                    JUCE_OBOE_LOG ("Output queue request rejected: " + getOboeString (queueResult.error()));\n                // APEX OUTPUT QUEUE END')
    for before, after in edits:
        if source.count(after) == 1:
            continue
        if source.count(before) != 1:
            raise SystemExit("Unexpected JUCE source; refusing ambiguous patch: " + before[:100])
        source = source.replace(before, after)
    return source

if __name__ == "__main__":
    from apex_writer_wake import patch_writer
    root = Path(sys.argv[1]) / "modules/juce_audio_devices"
    targets = [
        (root / "native/juce_Oboe_android.cpp", OBOE_EDITS),
        (root / "audio_io/juce_AudioDeviceManager.cpp", MANAGER_EDITS),
        (root / "audio_io/juce_AudioIODevice.h", DEVICE_EDITS),
        (root / "audio_io/juce_AudioDeviceManager.h", MANAGER_HEADER_EDITS),
    ]
    changes = []
    for path, edits in targets:
        source = path.read_text(encoding="utf-8")
        updated = patch(source, edits)
        if edits is OBOE_EDITS and ("builder.setInputPreset" in updated or updated.count(STANDARD_OPEN) != 1):
            raise SystemExit("Unexpected Oboe capture configuration; check microphone routing")
        if source != updated:
            changes.append((path, updated))
    patch_writer(Path(sys.argv[1]))
    for path, source in changes:
        path.write_text(source, encoding="utf-8")
    helper = Path(__file__).resolve().parent.parent / "Source/ApexOboeInputContinuity.h"
    (root / "native/ApexOboeInputContinuity.h").write_bytes(helper.read_bytes())
    print("APEX Oboe native live cadence, bounded DSP blocks and separate output queue enabled")
