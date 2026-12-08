#pragma once
#include "../../../Source/SoundEngineCore/ApexClipGainFadeCore.h"
#include "../../../Source/SoundEngineCore/ApexSourceReadContractCore.h"
#include "../../../Source/SoundEngineCore/ApexIdentityFallbackReadPlanCore.h"
#include "../../../Source/SoundEngineCore/ApexFallbackTimePitchContractCore.h"
#include "../../../Source/ClipCore/Clip.h"
#include "../../../Source/AudioEngineCore/AudioFileManager.h"
#include <cmath>
#include <limits>

namespace ArrangementEditor::GlueRender
{
    // Isolated modern identity-path renderer for offline consolidation.
    // Captures values from detached clip state. Does not read live DSP state,
    // touch the device callback, apply track FX, or guess pitch/stretch DSP.
    // The result is pre-track, post-clip stereo; the destination playback
    // path must explicitly avoid applying these baked controls a second time.
    class StaticClipDsp
    {
    public:
        bool prepare(const DAW::AudioClip& clip, DAW::AudioFileManager::CachedAudioHandle audio,
                     double engineRate, float initialGain,
                     std::shared_ptr<const std::vector<float>> tunedMono = {})
        {
            ready_ = false;
            if (!audio || !std::isfinite(engineRate) || engineRate <= 0.0
                || !std::isfinite(audio->sampleRate) || audio->sampleRate <= 0.0
                || !std::isfinite(initialGain) || !std::isfinite(clip.getGain())
                || !std::isfinite(clip.getClipPan())
                || clip.getTimePitchMode() == DAW::TimePitchModeIds::Resample
                || !DAW::SoundEngine::ApexFallbackTimePitchContractCore::isIdentityModernMode(
                    clip.getPitch(), clip.getFineTuneCents(), clip.getTimeStretch(),
                    clip.getFormantSemitones(), clip.getPreserveFormants())
                || clip.getAutoCrossfadeState().hasAnyRange()
                || clip.getLength() <= 0 || clip.getLength() > std::numeric_limits<int>::max()
                || clip.getFadeInLength() < 0 || clip.getFadeInLength() > std::numeric_limits<int>::max()
                || clip.getFadeOutLength() < 0 || clip.getFadeOutLength() > std::numeric_limits<int>::max())
                return false;
            const auto& b = audio->getBufferRef();
            if (b.getNumChannels() < 1 || b.getNumChannels() > 2 || b.getNumSamples() <= 0)
                return false;
            if (tunedMono && (tunedMono->size() != static_cast<std::size_t>(b.getNumSamples())
                || clip.hasBakedStereoMix())) return false;
            tunedMono_ = std::move(tunedMono);
            bounds_ = DAW::SoundEngine::ApexSourceReadContractCore::makeSourceBounds(
                clip.getSourceOffset(), clip.getSourceStartSample(), clip.getSourceEndSample(), b.getNumSamples());
            if (!bounds_.valid || bounds_.sourceStartBound < 0)
                return false;
            ratio_ = audio->sampleRate / engineRate;
            if (!std::isfinite(ratio_) || ratio_ <= 0.0
                || ratio_ * double(clip.getLength()) >= double(std::numeric_limits<int>::max()))
                return false;
            audio_ = std::move(audio);
            engineRate_ = engineRate;
            lastGain_ = initialGain;
            targetGain_ = clip.getGain();
            DAW::SoundEngine::ApexClipGainFadeCore::panGains(clip.getClipPan(),
                clip.hasBakedStereoMix(), panLeft_, panRight_);
            length_ = static_cast<int>(clip.getLength());
            fadeIn_ = static_cast<int>(clip.getFadeInLength());
            fadeOut_ = static_cast<int>(clip.getFadeOutLength());
            fadeInCurve_ = clip.getFadeInCurve();
            fadeOutCurve_ = clip.getFadeOutCurve();
            reversed_ = clip.isReversed();
            muted_ = clip.isMuted();
            cursor_ = 0;
            ready_ = true;
            return true;
        }

        // Sequential blocks only: restarting a render requires prepare() to
        // restore the explicitly chosen initial gain history.
        bool renderNext(juce::AudioBuffer<float>& output, int count)
        {
            if (!ready_ || count <= 0 || count > length_ - cursor_
                || output.getNumChannels() != 2 || output.getNumSamples() < count)
                return false;
            gain_.resize(static_cast<std::size_t>(count));
            DAW::SoundEngine::ApexClipGainFadeCore::gainRamp(lastGain_, targetGain_,
                engineRate_, gain_.data(), count);
            output.clear(0, count);
            const auto& source = audio_->getBufferRef();
            for (int s = 0; s < count; ++s)
            {
                const auto read = DAW::SoundEngine::ApexIdentityFallbackReadPlanCore::makeReadPlan(
                    cursor_, s, ratio_, reversed_, bounds_.sourceStartBound,
                    bounds_.sourceEndBound, source.getNumSamples());
                if (!read.valid || muted_) continue;
                const float fade = DAW::SoundEngine::ApexClipGainFadeCore::fade(
                    read.posInClip, length_, fadeIn_, fadeOut_, fadeInCurve_, fadeOutCurve_);
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float sample = tunedMono_ ? (*tunedMono_)[static_cast<std::size_t>(read.sourceIndex)]
                        : source.getSample(std::min(ch, source.getNumChannels() - 1),
                            static_cast<int>(read.sourceIndex));
                    if (!std::isfinite(sample)) { ready_ = false; return false; }
                    const float mixed = DAW::SoundEngine::ApexClipGainFadeCore::mixIdentitySample(
                        sample, gain_[static_cast<std::size_t>(s)], ch == 0 ? panLeft_ : panRight_, fade);
                    if (!std::isfinite(mixed)) { ready_ = false; return false; }
                    output.setSample(ch, s, mixed);
                }
            }
            cursor_ += count;
            return true;
        }

    private:
        DAW::AudioFileManager::CachedAudioHandle audio_;
        std::shared_ptr<const std::vector<float>> tunedMono_;
        DAW::SoundEngine::SourceBoundsPlan bounds_;
        std::vector<float> gain_;
        double engineRate_ = 0.0, ratio_ = 1.0;
        float lastGain_ = 0.0f, targetGain_ = 1.0f, panLeft_ = 1.0f, panRight_ = 1.0f;
        int cursor_ = 0, length_ = 0, fadeIn_ = 0, fadeOut_ = 0, fadeInCurve_ = 0, fadeOutCurve_ = 0;
        bool reversed_ = false, muted_ = false, ready_ = false;
    };
}
