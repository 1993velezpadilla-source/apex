// ===========================================================================
// ClipWaveformCacheCore.cpp
// ===========================================================================
#include "ClipWaveformCacheCore.h"

namespace ArrangementEditor
{
    ClipWaveformCacheCore::ClipWaveformCacheCore()
        : juce::Thread("WaveformCache")
        , lifetimeToken_(std::make_shared<int>(0))
    {
        // Do not create one waiting worker thread for every clip renderer.
        // The cache starts on demand when a visible, drawable waveform needs
        // source or processed peaks.
    }

    ClipWaveformCacheCore::~ClipWaveformCacheCore()
    {
        lifetimeToken_.reset();
        signalThreadShouldExit();
        notify(); // wake the wait(500) so thread exits promptly
        stopThread(500);
    }

    // -----------------------------------------------------------------------
    // Zoom-adaptive peak resolution.
    // Picks a samplesPerPeak so the *visible* portion of the source always
    // has >= 2 peak columns per displayed pixel (pro-DAW min/max accuracy),
    // bounded by a fine-zoom floor and a global memory cap per clip.
    // -----------------------------------------------------------------------
    static int computeSamplesPerPeak(juce::int64 totalSamples, int targetWidth,
                                     int64_t visibleSamplesHint)
    {
        const auto visible = visibleSamplesHint > 0
            ? juce::jlimit((juce::int64)1, totalSamples, (juce::int64)visibleSamplesHint)
            : totalSamples;

        const auto wantedColumns = (juce::int64)juce::jmax(1, targetWidth) * 2;
        juce::int64 spp = visible / juce::jmax((juce::int64)1, wantedColumns);

        // Never coarser than the legacy whole-file baseline (8192 columns)
        spp = juce::jmin(spp, juce::jmax((juce::int64)1, totalSamples / 8192));

        // Fine-zoom floor + memory cap (~2M columns per clip)
        constexpr juce::int64 kMinSamplesPerPeak = 16;
        constexpr juce::int64 kMaxPeakColumns    = 2000000;
        spp = juce::jmax(spp, kMinSamplesPerPeak);
        spp = juce::jmax(spp, totalSamples / kMaxPeakColumns);

        return (int)juce::jmax((juce::int64)1, spp);
    }

    void ClipWaveformCacheCore::requestPeaks(const std::string& sourcePath, int targetWidth,
                                             int64_t visibleSamplesHint)
    {
        std::shared_ptr<const WaveformPeakData> published;
        {
            juce::CriticalSection::ScopedLockType lock(peaksLock_);
            cachedOverviewSource_.reset();
            // Retire the old source snapshot without modifying anything a
            // painting UI frame might still be reading.
            if (m_sourcePath != sourcePath)
                m_peaks.reset();
            published = m_peaks;
        }
        if (m_sourcePath == sourcePath && published && published->valid)
        {
            m_targetWidth = targetWidth;
            m_visibleSamplesHint = visibleSamplesHint;

            // Re-generate only if the stored peak resolution is >1.5x coarse.
            const int required = computeSamplesPerPeak(published->totalSamples,
                                                       targetWidth, visibleSamplesHint);
            if ((juce::int64)published->samplesPerPeak <= (juce::int64)required * 3 / 2)
                return;

            m_requestPending = true;
            if (!isThreadRunning())
                startThread(juce::Thread::Priority::low);
            notify();
            return;
        }

        m_sourcePath = sourcePath;
        m_targetWidth = targetWidth;
        m_visibleSamplesHint = visibleSamplesHint;
        m_requestPending = true;
        if (!isThreadRunning())
            startThread(juce::Thread::Priority::low);
        notify();
    }

    bool ClipWaveformCacheCore::setPeaksFromCachedOverview(
        const DAW::AudioFileManager::CachedAudioHandle& cachedAudio)
    {
        if (!cachedAudio)
            return false;

        juce::CriticalSection::ScopedLockType lock(peaksLock_);
        if (cachedOverviewSource_ == cachedAudio && m_peaks && m_peaks->valid)
            return true;

        const auto& rawMin = cachedAudio->getRawMinRef();
        const auto& rawMax = cachedAudio->getRawMaxRef();
        const auto totalSamples = cachedAudio->getBufferRef().getNumSamples();
        if (rawMin.empty() || rawMin.size() != rawMax.size() || totalSamples <= 0)
            return false;

        WaveformPeakData fresh;
        // The audio manager has already analysed this source. Split clips
        // can share those immutable peaks even as they enter the viewport.
        fresh.overview = cachedAudio;
        fresh.totalSamples = totalSamples;
        fresh.sourceSampleRate = cachedAudio->sampleRate > 0.0 ? cachedAudio->sampleRate : 44100.0;
        fresh.samplesPerPeak = juce::jmax(1, (int) std::ceil(
            (double) totalSamples / (double) rawMin.size()));
        fresh.valid = true;

        m_peaks = std::make_shared<const WaveformPeakData>(std::move(fresh));
        cachedOverviewSource_ = cachedAudio;
        return true;
    }

    void ClipWaveformCacheCore::run()
    {
        while (!threadShouldExit())
        {
            wait(500);

            // Buffer-based request (from OfflineHQ cache / bounce) takes priority
            if (generatePendingBufferPeaks())
            {
                std::weak_ptr<void> weak = lifetimeToken_;
                juce::MessageManager::callAsync([weak, this]() {
                    if (weak.lock() && onPeaksReady)
                        onPeaksReady();
                });
                continue;
            }

            if (m_requestPending && !threadShouldExit())
            {
                m_requestPending = false;
                generatePeaks();

                if (onPeaksReady)
                {
                    std::weak_ptr<void> weak = lifetimeToken_;
                    const juce::String filePath(m_sourcePath);
                    juce::MessageManager::callAsync([weak, this, filePath]() {
                        if (weak.lock())
                        {
                            DBG("[CRASH TRACE] action=waveform_async_complete file=" << filePath);
                            if (onPeaksReady) onPeaksReady();
                        }
                    });
                }
            }
        }
    }


    void ClipWaveformCacheCore::generatePeaks()
    {
        juce::File file(m_sourcePath);
        if (!file.existsAsFile())
        {
            juce::CriticalSection::ScopedLockType lock(peaksLock_);
            if (cachedOverviewSource_ || (m_peaks && m_peaks->processed)) return;
            m_peaks.reset();
            return;
        }

        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
        if (!reader)
        {
            juce::CriticalSection::ScopedLockType lock(peaksLock_);
            if (cachedOverviewSource_ || (m_peaks && m_peaks->processed)) return;
            m_peaks.reset();
            return;
        }

        juce::int64 totalSamples = reader->lengthInSamples;
        if (totalSamples <= 0 || m_targetWidth <= 0)
        {
            juce::CriticalSection::ScopedLockType lock(peaksLock_);
            if (cachedOverviewSource_ || (m_peaks && m_peaks->processed)) return;
            m_peaks.reset();
            return;
        }

        // Build into a local struct so the previous cache stays displayable
        // during regeneration (no waveform flicker while zooming).
        WaveformPeakData fresh;
        fresh.totalSamples = (int64_t)totalSamples;
        fresh.sourceSampleRate = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;

        const int samplesPerPeak = computeSamplesPerPeak(totalSamples, m_targetWidth,
                                                         m_visibleSamplesHint);
        fresh.samplesPerPeak = samplesPerPeak;

        int numPeaks = (int)std::ceil((double)totalSamples / (double)samplesPerPeak);
        fresh.minPeaks.resize(numPeaks, 0.f);
        fresh.maxPeaks.resize(numPeaks, 0.f);

        // Read in large sequential blocks (fast) rather than per-peak reads.
        const int peaksPerBlock = juce::jmax(1, 65536 / samplesPerPeak);
        const int blockSamples  = peaksPerBlock * samplesPerPeak;
        juce::AudioBuffer<float> buffer((int)reader->numChannels, blockSamples);

        for (int blockStart = 0; blockStart < numPeaks && !threadShouldExit(); blockStart += peaksPerBlock)
        {
            const juce::int64 startSample = (juce::int64)blockStart * samplesPerPeak;
            const int samplesRead = (int)juce::jmin((juce::int64)blockSamples, totalSamples - startSample);
            if (samplesRead <= 0)
                break;

            reader->read(&buffer, 0, samplesRead, startSample, true, true);

            const int blockPeaks = juce::jmin(peaksPerBlock, numPeaks - blockStart);
            for (int p = 0; p < blockPeaks; ++p)
            {
                const int offset = p * samplesPerPeak;
                const int len    = juce::jmin(samplesPerPeak, samplesRead - offset);
                if (len <= 0)
                    break;

                float minVal = 0.f;
                float maxVal = 0.f;
                for (int ch = 0; ch < (int)reader->numChannels; ++ch)
                {
                    auto range = buffer.findMinMax(ch, offset, len);
                    minVal = juce::jmin(minVal, range.getStart());
                    maxVal = juce::jmax(maxVal, range.getEnd());
                }

                fresh.minPeaks[blockStart + p] = minVal;
                fresh.maxPeaks[blockStart + p] = maxVal;

                // n-Track-style clip positions: remember every peak bucket
                // whose source reached or exceeded 0 dBFS.
                if (minVal <= -1.0f || maxVal >= 1.0f)
                    fresh.clippedPeaks.push_back(blockStart + p);
            }
        }

        if (threadShouldExit())
            return;

        // Thread-safe peak update: lock while swapping in the new data
        // This ensures paint() never accesses partially-written peak data
        {
            juce::CriticalSection::ScopedLockType lock(peaksLock_);
            if (cachedOverviewSource_ || (m_peaks && m_peaks->processed)) return;
            m_peaks.reset();
            fresh.valid = true;
            m_peaks = std::make_shared<const WaveformPeakData>(std::move(fresh));
        }
    }

    // -----------------------------------------------------------------------
    // generatePeaksFromBuffer — extract peaks from a pre-rendered AudioBuffer.
    // Called after OfflineHQ render completes or clip is bounced.
    // Shows the PROCESSED waveform (with stretch applied visually).
    // -----------------------------------------------------------------------
    bool ClipWaveformCacheCore::generatePendingBufferPeaks()
    {
        juce::AudioBuffer<float> buffer;
        double sourceRate = 44100.0;
        {
            juce::ScopedLock lock(bufferLock_);
            if (!hasPendingBuffer_ || threadShouldExit())
                return false;
            hasPendingBuffer_ = false;
            buffer = std::move(pendingBuffer_);
            sourceRate = pendingBufferRate_;
        }

        const int totalSamples = buffer.getNumSamples();
        const int channels = buffer.getNumChannels();
        if (totalSamples <= 0 || channels <= 0)
            return true;

        // Build peaks in local struct first, then lock when updating m_peaks
        WaveformPeakData fresh;
        fresh.totalSamples = totalSamples;

        // Fixed, bounded overview even if the clip is millions of pixels
        // wide. Ceiling divisions include a short final bucket without overflow.
        constexpr int maxColumns = DAW::AudioFileManager::CachedAudio::kOverviewCols;
        const int samplesPerPeak = 1 + (totalSamples - 1) / maxColumns;
        fresh.samplesPerPeak = samplesPerPeak;
        fresh.sourceSampleRate = sourceRate;
        const int numPeaks = 1 + (totalSamples - 1) / samplesPerPeak;

        fresh.minPeaks.resize(numPeaks, 0.f);
        fresh.maxPeaks.resize(numPeaks, 0.f);

        for (int i = 0; i < numPeaks && !threadShouldExit(); ++i)
        {
            const int start = i * samplesPerPeak;
            const int len   = juce::jmin(samplesPerPeak, totalSamples - start);

            float minVal = 0.f, maxVal = 0.f;
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto range = buffer.findMinMax(ch, start, len);
                minVal = juce::jmin(minVal, range.getStart());
                maxVal = juce::jmax(maxVal, range.getEnd());
            }
            fresh.minPeaks[i] = minVal;
            fresh.maxPeaks[i] = maxVal;
        }

        fresh.processed = std::make_shared<const juce::AudioBuffer<float>>(std::move(buffer));

        // A new request can arrive while peaks are computed. Keep the
        // previous display until the latest buffer has been processed.
        juce::ScopedLock pendingLock(bufferLock_);
        if (!hasPendingBuffer_ && !threadShouldExit())
        {
            juce::CriticalSection::ScopedLockType lock(peaksLock_);
            fresh.valid = true;
            m_peaks = std::make_shared<const WaveformPeakData>(std::move(fresh));
        }
        return true;
    }

} // namespace ArrangementEditor
