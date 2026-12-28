// Linked into DeEsserProbe for Lite builds with APEX_ENABLE_TEST_HOOKS=1.
#include "../../My DAW/DAW_Core/Source/PluginHostCore/PluginChainCore.h"
#include "../../My DAW/DAW_Core/Source/DeEsserCore/ApexDeEsserProcessor.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace
{
void checkBusInsert(int frames, int polarity)
{
    constexpr double rate = 48000.0;
    const DAW::TrackID busId = "vocal-bus";
    DAW::PluginChainCore chain;
    chain.setAutomationContext(busId, nullptr, nullptr);
    chain.prepare(rate, frames);
    auto instance = std::make_unique<APEX::DeEsser::Processor>();
    auto* processor = instance.get();
    const int slot = chain.appendPluginInstanceForTesting(std::move(instance));
    if (slot < 0 || chain.getSlotMix(slot) != 1.0f || chain.getChainOutputMix() != 1.0f)
        throw std::runtime_error("De-Esser bus insert was not prepared at 100% wet");

    // Mirror AudioEngine::processBusNode after summing and trim. The De-Esser
    // always listens to the main input, even on a bus carrying a silent key.
    juce::AudioBuffer<float> audio(2, frames), silentKey(2, frames);
    silentKey.clear();
    int64_t position = 0;
    auto render = [&](bool bypass, float amplitude = 0.1f)
    {
        chain.setSlotBypassed(slot, bypass);
        double energy = 0;
        // Allow the envelope and host bypass fade to settle before measuring.
        // At 48 kHz every 48 blocks contain an integer number of 7 kHz cycles.
        for (int block = 0; block < 96; ++block)
        {
            for (int i = 0; i < frames; ++i)
            {
                const auto x = amplitude * float(std::sin(juce::MathConstants<double>::twoPi
                    * 7000.0 * ((position + i) % 48) / rate));
                audio.setSample(0, i, x);
                audio.setSample(1, i, polarity * x);
            }
            chain.processBlockWithAutomation(audio, nullptr, polarity < 0 ? &silentKey : nullptr,
                                             busId, nullptr, position, rate, 120.0, frames);
            position += frames;
            if (block < 48) continue;
            for (int i = 0; i < frames; ++i)
            {
                const float left = audio.getSample(0, i);
                const float right = audio.getSample(1, i);
                if (!std::isfinite(left) || !std::isfinite(right) || std::abs(left - polarity * right) > 1.e-6f)
                    throw std::runtime_error("De-Esser bus output lost stereo symmetry");
                energy += double(left) * left;
            }
        }
        return energy / (48 * frames);
    };

    const double dry = render(true);
    if (std::abs(dry - 0.005) > 1.e-8)
        throw std::runtime_error("Bypassed De-Esser did not pass the -20 dBFS peak signal");
    processor->consumeMeter();
    const double wet = render(false);
    const auto meter = processor->consumeMeter();
    if (!(meter.detectorGain > 0.06f && meter.detectorGain < 0.1f))
        throw std::runtime_error("Detector does not see the main bus");
    const double reduction = 10.0 * std::log10(dry / wet);
    std::printf("De-Esser bus insert / frames=%d / R=%+d L / meter=%.2f dB / output=%.2f dB\n",
                frames, polarity, meter.reductionDb, reduction);
    if (!(reduction > 1.0 && reduction <= 8.001 && meter.reductionDb > 1.f && meter.reductionDb <= 8.001f))
        throw std::runtime_error("De-Esser bus insert failed to tame the -20 dBFS peak 7 kHz tone");

    processor->reset();
    const double quiet = render(false, 0.01f);
    const auto low = processor->consumeMeter();
    if (std::abs(quiet - 0.00005) > 1.e-9 || low.reductionDb != 0.f
        || !(low.detectorGain > 0.006f && low.detectorGain < 0.01f))
        throw std::runtime_error("Below-threshold detector must work without changing the bus");
    processor->reset();
    if (processor->consumeMeter().detectorGain != 0.f)
        throw std::runtime_error("De-Esser detector survived reset");
}
}

void runLiteDeEsserBusTests()
{
    for (const int frames : {64, 512, 2048})
        for (const int polarity : {1, -1})
            checkBusInsert(frames, polarity);
}
