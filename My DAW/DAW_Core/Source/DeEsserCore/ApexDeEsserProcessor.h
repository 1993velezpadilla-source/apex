#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <type_traits>

namespace APEX::DeEsser
{
class Editor;
class Processor final : public juce::AudioPluginInstance
{
public:
    static constexpr int kUniqueId = 0x41584453;
    static constexpr auto kFileOrIdentifier = "APEX::DeEsser";
    static constexpr auto kPluginName = "APEX De-Esser";

    Processor() : AudioPluginInstance(BusesProperties()
        .withInput("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
        state(*this, nullptr, "ApexDeEsser", makeLayout()) {}

    const juce::String getName() const override { return kPluginName; }
    void fillInPluginDescription(juce::PluginDescription& d) const override
    {
        d.name = d.descriptiveName = kPluginName;
        d.pluginFormatName = "APEX Native";
        d.category = "Dynamics";
        d.manufacturerName = "APEX";
        d.version = "1.0";
        d.fileOrIdentifier = kFileOrIdentifier;
        d.uniqueId = d.deprecatedUid = kUniqueId;
        d.numInputChannels = d.numOutputChannels = 2;
    }
    bool isBusesLayoutSupported(const BusesLayout& layout) const override
    {
        const auto input = layout.getMainInputChannelSet();
        return input == layout.getMainOutputChannelSet() &&
            (input == juce::AudioChannelSet::mono() || input == juce::AudioChannelSet::stereo());
    }
    void prepareToPlay(double rate, int) override
    {
        sampleRate = juce::jmax(1.0, rate);
        coefficientsValid = false;
        attack = float(std::exp(-1.0 / (.001 * sampleRate)));
        release = float(std::exp(-1.0 / (.055 * sampleRate)));
        reset();
    }
    void reset() override
    {
        low.fill(0); envelope = 0;
        reductionPeak.store(0, std::memory_order_relaxed);
        blockReduction.store(0, std::memory_order_relaxed);
        detectorGain.store(0, std::memory_order_relaxed);
    }
    struct Meter
    {
        float reductionDb, blockDb;
        uint32_t sequence;
        float detectorGain;
    };
    // One audio writer, one UI reader. Preserve transients between UI frames.
    Meter consumeMeter() noexcept
    {
        const auto n = sequence.load(std::memory_order_acquire);
        return { reductionPeak.exchange(0, std::memory_order_relaxed),
                 blockReduction.load(std::memory_order_relaxed), n,
                 detectorGain.load(std::memory_order_relaxed) };
    }
    juce::AudioProcessorValueTreeState& parameters() noexcept { return state; }
    inline static constexpr const char* ids[] = {"frequency", "threshold", "range"};
    inline static constexpr const char* presetNames[] = {
        "APEX Default", "Gentle Vocal", "Lead Vocal", "Strong S", "Airy Vocal",
        "Low Shush", "Close Rap", "Soft Doubles", "Bright Condenser", "Gentle Bus",
       #if defined(APEX_LITE) && APEX_LITE
        "Quiet Vocal Bus",
       #endif
    };
    inline static constexpr float presets[][3] = {
        {5200, -25, 8}, {6000, -22, 3}, {5200, -28, 6},
        {4500, -34, 10}, {8000, -26, 4},
        {3800, -27, 4}, {5600, -30, 7}, {6900, -32, 5},
        {7500, -29, 6}, {8500, -20, 2},
       #if defined(APEX_LITE) && APEX_LITE
        {5200, -40, 4},
       #endif
    };
    static_assert(std::size(presetNames)==std::size(presets));
    bool modified() const noexcept
    {
        const int p = currentProgram.load(std::memory_order_relaxed);
        return std::abs(frequency->load() - presets[p][0]) > .01f
            || std::abs(threshold->load() - presets[p][1]) > .01f
            || std::abs(range->load() - presets[p][2]) > .01f;
    }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals guard;
        const int channels = juce::jmin(2, audio.getNumChannels());
        const float crossover = std::min(double(frequency->load()), .45 * sampleRate);
        const float thresholdDb = threshold->load();
        const float rangeDb = range->load();
        // Audio-thread cache. Automation still takes effect at this block's
        // boundary, with no change in envelope or meter processing.
        if (!coefficientsValid || crossover != lastCrossover)
        {
           #if defined(APEX_LITE) && APEX_LITE
            // A trapezoidal one-pole split has unity high-band gain at
            // Nyquist. Taking x - low *after* the old low-pass update
            // attenuated both the detector and the correction on the bus.
            const double g = std::tan(juce::MathConstants<double>::pi * crossover / sampleRate);
            highScale = float(1.0 / (1.0 + g));
            stateStep = float(2.0 * g / (1.0 + g));
           #else
            pole = float(std::exp(-juce::MathConstants<double>::twoPi * crossover / sampleRate));
           #endif
        }
        if (!coefficientsValid || thresholdDb != lastThreshold)
            onset = juce::Decibels::decibelsToGain(thresholdDb);
        if (!coefficientsValid || rangeDb != lastRange)
            floorGain = juce::Decibels::decibelsToGain(-rangeDb);
        lastCrossover = crossover;
        lastThreshold = thresholdDb;
        lastRange = rangeDb;
        coefficientsValid = true;
        float minimumGain = 1;
        auto samples = audio.getArrayOfWritePointers();
#if APEX_DSP_OPTIMIZED || (defined(APEX_LITE) && APEX_LITE)
        // Resolve stereo width once and keep each pole in a register.
        // Both channels feed the same peak envelope, including dry spans.
        auto process = [&](auto width)
        {
            constexpr bool stereo = decltype(width)::value;
            auto* left = samples[0];
            auto* right = stereo ? samples[1] : nullptr;
            float l = low[0], r = low[1], env = envelope;
            const auto split = [&](float& input, float& stateLow) noexcept
            {
                if (!std::isfinite(input)) input = 0.0f;
               #if defined(APEX_LITE) && APEX_LITE
                // Legacy standalone Lite has a different crossover response.
                const float delta = input - stateLow;
                const float high = highScale * delta;
                stateLow += stateStep * delta;
                return high;
               #else
                // The integrated app must retain the original project sound
                // regardless of the graphics preset selected by the user.
                stateLow = input + pole * (stateLow - input);
                return input - stateLow;
               #endif
            };
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const float hl = split(left[i], l);
                float hr = 0.0f;
                if constexpr (stereo) hr = split(right[i], r);
                const float peak = std::max(std::abs(hl), std::abs(hr));
                env = peak + (peak > env ? attack : release) * (env - peak);
               #if defined(APEX_LITE) && APEX_LITE
                if (env <= onset) continue;
               #endif
                const float gain = env > onset ? std::max(floorGain, onset / env) : 1.f;
                minimumGain = std::min(minimumGain, gain);
                left[i] += (gain - 1.f) * hl;
                if constexpr (stereo) right[i] += (gain - 1.f) * hr;
            }
            low[0] = l;
            low[1] = r;
            envelope = env;
        };
        if (channels == 2) process(std::true_type{});
        else if (channels == 1) process(std::false_type{});
#else
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            std::array<float, 2> high{};
            float peak = 0;
            for (int ch = 0; ch < channels; ++ch)
            {
                low[ch] = samples[ch][i] + pole * (low[ch] - samples[ch][i]);
                high[ch] = samples[ch][i] - low[ch];
                peak = std::max(peak, std::abs(high[ch]));
            }
            const float smoothing = peak > envelope ? attack : release;
            envelope = peak + smoothing * (envelope - peak);
            const float gain = envelope > onset ? std::max(floorGain, onset / envelope) : 1.f;
            minimumGain = std::min(minimumGain, gain);
            for (int ch = 0; ch < channels; ++ch)
                samples[ch][i] += (gain - 1.f) * high[ch];
        }
#endif
       #if APEX_DSP_OPTIMIZED || (defined(APEX_LITE) && APEX_LITE)
        // The detector often stays at unity or at exactly the range floor
        // for many blocks. Cache only the conversion on the audio thread.
        // Publish every block, including a peak consumed by the UI mid-run.
        if (minimumGain != lastMeterGain)
        {
            lastMeterGain = minimumGain;
            lastMeterDb = -juce::Decibels::gainToDecibels(minimumGain);
        }
        const float db = lastMeterDb;
       #else
        const float db = -juce::Decibels::gainToDecibels(minimumGain);
       #endif
        float previous = reductionPeak.load(std::memory_order_relaxed);
        // Single bounded CAS. Failure can only be the UI consuming/resetting
        // this value; publish this block's peak after that reset.
        if (db > previous && !reductionPeak.compare_exchange_strong(
                previous, db, std::memory_order_relaxed))
            reductionPeak.store(db, std::memory_order_relaxed);
        // Snapshot the envelope already computed by the linked detector.
        // The editor converts it to dB. No extra filtering or sample scan.
        detectorGain.store(envelope, std::memory_order_relaxed);
        blockReduction.store(db, std::memory_order_relaxed);
        sequence.fetch_add(1, std::memory_order_release);
    }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override { return (int)std::size(presets); }
    int getCurrentProgram() override { return currentProgram.load(std::memory_order_relaxed); }
    void setCurrentProgram(int p) override
    {
        if (p < 0 || p >= getNumPrograms()) return;
        for (int i = 0; i < 3; ++i)
            if (auto* parameter = state.getParameter(ids[i]))
                parameter->setValueNotifyingHost(parameter->convertTo0to1(presets[p][i]));
        currentProgram.store(p, std::memory_order_relaxed);
    }
    const juce::String getProgramName(int p) override
    {
        return p >= 0 && p < getNumPrograms() ? presetNames[p] : juce::String();
    }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& data) override
    {
        auto saved = state.copyState();
        saved.setProperty("program", getCurrentProgram(), nullptr);
        if (auto xml = saved.createXml()) copyXmlToBinary(*xml, data);
    }
    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(state.state.getType()))
            {
                auto saved = juce::ValueTree::fromXml(*xml);
                currentProgram.store(juce::jlimit(0, getNumPrograms()-1, int(saved.getProperty("program", 0))),
                                     std::memory_order_relaxed);
                state.replaceState(saved);
            }
    }

private:
    using Params = juce::AudioProcessorValueTreeState;
    static Params::ParameterLayout makeLayout()
    {
        Params::ParameterLayout p;
        auto add = [&](const char* id, const char* name, float min, float max, float initial) {
            p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1}, name, min, max, initial));
        };
        add("frequency", "Frequency (Hz)", 2500, 11000, 5200);
        add("threshold", "Threshold (dB)", -60, 0, -25);
        add("range", "Maximum reduction (dB)", 0, 18, 8);
        return p;
    }
    static_assert(std::atomic<float>::is_always_lock_free);
    std::atomic<float> reductionPeak{0}, blockReduction{0};
    std::atomic<uint32_t> sequence{0};
    std::atomic<int> currentProgram{0};
    Params state;
    std::atomic<float>* frequency = state.getRawParameterValue("frequency");
    std::atomic<float>* threshold = state.getRawParameterValue("threshold");
    std::atomic<float>* range = state.getRawParameterValue("range");
    double sampleRate = 48000;
    bool coefficientsValid = false;
    float lastCrossover = 0, lastThreshold = 0, lastRange = 0;
    std::atomic<float> detectorGain {0};
   #if APEX_DSP_OPTIMIZED || (defined(APEX_LITE) && APEX_LITE)
    float lastMeterGain = -1.0f, lastMeterDb = 0.0f;
   #endif
   #if defined(APEX_LITE) && APEX_LITE
    float highScale = 0, stateStep = 0;
   #else
    float pole = 0;
   #endif
    float onset = 0, floorGain = 0;
    std::array<float, 2> low{};
    float attack = 0, release = 0, envelope = 0;
};
}

#include "../DeEsserUI/ApexDeEsserEditor.h"
