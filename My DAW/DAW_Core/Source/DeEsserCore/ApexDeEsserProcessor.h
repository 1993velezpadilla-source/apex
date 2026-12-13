#pragma once
#include <JuceHeader.h>
#include <array>
#include <cmath>

namespace APEX::DeEsser
{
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
        attack = float(std::exp(-1.0 / (.001 * sampleRate)));
        release = float(std::exp(-1.0 / (.055 * sampleRate)));
        reset();
    }
    void reset() override { low.fill(0); envelope = 0; }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals guard;
        const int channels = juce::jmin(2, audio.getNumChannels());
        const float crossover = std::min(double(frequency->load()), .45 * sampleRate);
        const float pole = float(std::exp(-juce::MathConstants<double>::twoPi * crossover / sampleRate));
        const float onset = juce::Decibels::decibelsToGain(threshold->load());
        const float floor = juce::Decibels::decibelsToGain(-range->load());
        auto samples = audio.getArrayOfWritePointers();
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
            const float gain = envelope > onset ? std::max(floor, onset / envelope) : 1.f;
            for (int ch = 0; ch < channels; ++ch)
                samples[ch][i] += (gain - 1.f) * high[ch];
        }
    }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor(*this); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Default"; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& data) override
    {
        if (auto xml = state.copyState().createXml()) copyXmlToBinary(*xml, data);
    }
    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(state.state.getType())) state.replaceState(juce::ValueTree::fromXml(*xml));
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
    Params state;
    std::atomic<float>* frequency = state.getRawParameterValue("frequency");
    std::atomic<float>* threshold = state.getRawParameterValue("threshold");
    std::atomic<float>* range = state.getRawParameterValue("range");
    double sampleRate = 48000;
    std::array<float, 2> low{};
    float attack = 0, release = 0, envelope = 0;
};
}
