#pragma once
#include <JuceHeader.h>
#include "MasterTrackStateModel.h"
#include "MasterInsertChain.h"
#include "MasterMeterEngine.h"
#include "MasterAutomationEngine.h"
#include "RenderSourceEngine.h"
#include "MasterGainRampCore.h"
#include "MasterCeilingCore.h"
#include "MasterDitherCore.h"
#include "../MeteringCore/MeteringFacadeCore.h"
#include "../PluginHostCore/PluginChainCore.h"
#include "../TrackCore/Track.h"

namespace DAW {

/**
 * MasterBusEngine — internal master bus signal processor.
 *
 * Signal flow (all on audio thread):
 *   Main Mix (from AudioEngine) → [Master Insert Chain] → [Master Fader/Gain]
 *     → [Master Meter tap] → [Render Source tap] → output
 *
 * This is the BACKEND processing engine. The visible Master Track in the mixer
 * is MasterTrackUI, which reads state from MasterTrackStateModel.
 *
 * Architectural rule:
 *   MasterBusEngine = backend signal path
 *   MasterTrackUI   = visible mixer channel strip
 */
class MasterBusEngine
{
public:
    void bindMasterTrack(Track* masterTrack) noexcept
    {
        masterTrack_ = masterTrack;
        if (masterTrack_)
            DBG("[MasterBusEngine] Master track bound: id=" + masterTrack_->getID()
                + " name=" + masterTrack_->getName());
    }

    void setPluginChain(PluginChainCore* pluginChain) noexcept
    {
        masterPluginChain_.store(pluginChain, std::memory_order_release);
        if (pluginChain != nullptr)
            DBG("[MasterBusEngine] Master FX chain bound");
    }

    void prepare(double sampleRate, int blockSize)
    {
        sampleRate_ = sampleRate;
        inserts_.prepare(sampleRate, blockSize);
        renderSource_.prepare(2, blockSize);
        gainRamp_.prepare(sampleRate, blockSize);
        ceiling_.prepare(sampleRate, blockSize);
        dither_.prepare(sampleRate, blockSize, 24);
        preMeter_.prepare(sampleRate, blockSize);
        postMeter_.prepare(sampleRate, blockSize);
        segmentedPre_.setSize(2, blockSize);
        segmentedPost_.setSize(2, blockSize);
        cancelSegmentedMeterBlock();
    }

    void releaseResources()
    {
        inserts_.releaseResources();
        renderSource_.releaseResources();
        segmentedPre_.setSize(0, 0);
        segmentedPost_.setSize(0, 0);
        cancelSegmentedMeterBlock();
    }

    // Explicit audio-thread-only callback transaction. Ordinary callers
    // retain the existing one-block path. No allocation or meter history
    // mutation until a complete chronological coverage has been captured.
    bool beginSegmentedMeterBlock(int totalSamples) noexcept
    {
        if (segmentedTotal_ != 0 || totalSamples <= 0 ||
            totalSamples > segmentedPre_.getNumSamples() ||
            totalSamples > segmentedPost_.getNumSamples() ||
            totalSamples > renderSource_.getRenderBuffer().getNumSamples()) return false;
        segmentedTotal_ = totalSamples;
        segmentedWritten_ = 0;
        segmentedFailed_ = false;
        return true;
    }

    void cancelSegmentedMeterBlock() noexcept
    {
        segmentedTotal_ = segmentedWritten_ = 0;
        segmentedFailed_ = false;
    }

    bool finishSegmentedMeterBlock() noexcept
    {
        const bool complete = segmentedTotal_ > 0 && !segmentedFailed_ &&
                              segmentedWritten_ == segmentedTotal_;
        if (complete)
        {
            const int n = segmentedTotal_;
            publishPreMeter(segmentedPre_.getReadPointer(0), segmentedPre_.getReadPointer(1), n);
            publishPostMeter(segmentedPost_.getReadPointer(0), segmentedPost_.getReadPointer(1), n);
            const auto& render = renderSource_.getRenderBuffer();
            publishFinalMeter(render.getReadPointer(0), render.getReadPointer(1), n);
        }
        cancelSegmentedMeterBlock();
        return complete;
    }

    /**
     * Processes the master bus in-place.
     * Called from audio thread after all tracks have been mixed.
     */
    void processBlock(float* L, float* R, int numSamples, int renderOffset = 0,
                      bool liveMeters = true) noexcept
    {
        juce::ScopedNoDenormals noDenormals;
        jassert(L != nullptr && R != nullptr && numSamples > 0);
        const bool segmented = segmentedTotal_ > 0;
        if (segmented && (segmentedFailed_ || !L || !R || numSamples <= 0 ||
            renderOffset != segmentedWritten_ || numSamples > segmentedTotal_ - segmentedWritten_))
        {
            segmentedFailed_ = true;
            return; // QA caller must discard partial output, not replay DSP.
        }

        if (masterTrack_ != nullptr)
        {
            state_.masterGain.store(masterTrack_->getVolume(), std::memory_order_relaxed);
            state_.masterMute.store(masterTrack_->isMuted(), std::memory_order_relaxed);
        }

        // 1. Master insert chain (part of render path)
        inserts_.process(L, R, numSamples);

        // 2. Real master plugin chain (same visible chain used by the mixer strip)
        if (auto* chain = masterPluginChain_.load(std::memory_order_acquire))
        {
            float* channels[] = { L, R };
            juce::AudioBuffer<float> masterView(channels, 2, numSamples);
            chain->processBlock(masterView, numSamples);

            // Note: getNumSlots() must NOT be called on the audio thread (data race with slots_ vector).
                // Signal presence alone is sufficient to confirm the chain is active.
                if (!debugLoggedFxActivity_
                    && (masterView.getMagnitude(0, 0, numSamples) > 0.0f
                        || masterView.getMagnitude(1, 0, numSamples) > 0.0f))
                {
                    debugLoggedFxActivity_ = true;
                    DBG("[MasterBusEngine] Master FX chain processing active audio");
                }
        }

        // 3. Master pre-fader meter tap
        if (segmented) captureMeterSlice(segmentedPre_, L, R, renderOffset, numSamples);
        else if (liveMeters) publishPreMeter(L, R, numSamples);
        if (liveMeters && masterTrack_)
            masterTrack_->publishFxOutput(L, R, numSamples, (float)(numSamples / sampleRate_));

        // 4. Master fader gain + mute on the same final signal path.
        // Mute is handled by ramping the gain to 0 (preventing the click
        // that would come from an instant buffer clear).
        float gain = state_.masterGain.load(std::memory_order_relaxed);
        bool  mute = state_.masterMute.load(std::memory_order_relaxed);
        gainRamp_.setTargetGain(mute ? 0.0f : gain);
        gainRamp_.applyToStereoBuffer(L, R, numSamples);

        // 5. All output displays use the exact rendered signal, including
        // the master ceiling and dither. The FX tap above stays pre-fader.
        ceiling_.process(L, R, numSamples);
        dither_.process(L, R, numSamples);

        // 6. A bounce must not leave offline peaks in the live UI.
        if (segmented) captureMeterSlice(segmentedPost_, L, R, renderOffset, numSamples);
        else if (liveMeters)
        {
            publishPostMeter(L, R, numSamples);
            publishFinalMeter(L, R, numSamples);
        }

        // 7. Render source capture (BEFORE monitor section)
        renderSource_.captureBlock(L, R, numSamples, renderOffset);
        if (segmented) segmentedWritten_ += numSamples;
    }

    // ── Accessors ────────────────────────────────────────────────────────
    MasterTrackStateModel&  getState()        noexcept { return state_; }
    MasterInsertChain&      getInserts()      noexcept { return inserts_; }
    MasterMeterEngine&      getMeter()        noexcept { return meter_; }
    MasterAutomationEngine& getAutomation()   noexcept { return automation_; }
    RenderSourceEngine&     getRenderSource() noexcept { return renderSource_; }
    MasterGainRampCore&     getGainRamp()     noexcept { return gainRamp_; }
    MasterCeilingCore&      getCeiling()      noexcept { return ceiling_; }
    MasterDitherCore&       getDither()       noexcept { return dither_; }
    MeteringFacadeCore&     getPreMeter()     noexcept { return preMeter_; }
    MeteringFacadeCore&     getPostMeter()    noexcept { return postMeter_; }

private:
    static void captureMeterSlice(juce::AudioBuffer<float>& buffer, const float* L,
                                  const float* R, int offset, int count) noexcept
    {
        juce::FloatVectorOperations::copy(buffer.getWritePointer(0, offset), L, count);
        juce::FloatVectorOperations::copy(buffer.getWritePointer(1, offset), R, count);
    }

    void publishPreMeter(const float* L, const float* R, int numSamples) noexcept
    {
        preMeter_.processBlock(L, R, numSamples);
        preMeter_.setPreFaderMetrics(preMeter_.getMetrics());
    }

    void publishPostMeter(const float* L, const float* R, int numSamples) noexcept
    {
        postMeter_.processBlock(L, R, numSamples);
        postMeter_.setPostFaderMetrics(postMeter_.getMetrics());
    }

    void publishFinalMeter(const float* L, const float* R, int numSamples) noexcept
    {
        meter_.pushBlock(L, R, numSamples);
        postMeter_.publishDisplay(meter_.getPeakL(), meter_.getPeakR(), (float)(numSamples / sampleRate_));
        state_.peakL.store(meter_.getPeakL(), std::memory_order_relaxed);
        state_.peakR.store(meter_.getPeakR(), std::memory_order_relaxed);
        if (meter_.isClipped())
            state_.clipped.store(true, std::memory_order_relaxed);

        if (masterTrack_ != nullptr)
            masterTrack_->setPeakLevels(meter_.getPeakL(), meter_.getPeakR(),
                                        (float)(numSamples / sampleRate_));
    }

    double sampleRate_ = 44100.;
    juce::AudioBuffer<float> segmentedPre_, segmentedPost_;
    int segmentedTotal_ = 0, segmentedWritten_ = 0;
    bool segmentedFailed_ = false;
    MasterTrackStateModel  state_;
    MasterInsertChain      inserts_;
    MasterMeterEngine      meter_;
    MasterAutomationEngine automation_;
    RenderSourceEngine     renderSource_;
    MasterGainRampCore     gainRamp_;
    MasterCeilingCore      ceiling_;
    MasterDitherCore       dither_;
    MeteringFacadeCore     preMeter_;
    MeteringFacadeCore     postMeter_;
    Track*                 masterTrack_ = nullptr;
    std::atomic<PluginChainCore*> masterPluginChain_ { nullptr };
    bool                   debugLoggedMuteZero_ = false;
    bool                   debugLoggedFxActivity_ = false;
};

} // namespace DAW
