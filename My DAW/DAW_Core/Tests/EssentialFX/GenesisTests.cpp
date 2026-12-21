#include "../../Source/GenesisCore/GenesisProcessor.h"
#include <cmath>
#include <memory>
#include <stdexcept>

void testGenesis(const juce::File& folder)
{
    using APEX::Genesis::Processor;
    const auto verifyGenesis = [](bool valid, const char* message) {
        if (!valid) throw std::runtime_error(message);
    };
    const auto set = [&](Processor& p, const char* id, float value) {
        auto* parameter = p.state.getParameter(id);
        verifyGenesis(parameter != nullptr, "Genesis parameter missing");
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    };
    auto desc = APEX::Genesis::description();
    verifyGenesis(APEX::Genesis::matches(desc), "Genesis descriptor invalid");
    desc.pluginFormatName = "VST3";
    verifyGenesis(!APEX::Genesis::matches(desc), "Genesis matched foreign format");
    {
        Processor original, recalled;
        verifyGenesis(original.getNumPrograms() == 10, "Genesis program count");
        for (int i = 0; i < original.getNumPrograms(); ++i)
        {
            original.setCurrentProgram(i);
            verifyGenesis(original.getCurrentProgram() == i && original.getProgramName(i).isNotEmpty(), "Genesis preset");
            set(original, "quality", float(i % 4));
            set(original, "amount", float(11 + i * 15));
            verifyGenesis(original.matchingPreset()==-1 && original.getCurrentProgram()>=0, "Genesis custom preset state");
            set(original, "external", float(i % 2));
            juce::MemoryBlock data;
            original.getStateInformation(data);
            verifyGenesis(data.getSize() > 0, "Genesis empty state");
            recalled.setStateInformation(data.getData(), int(data.getSize()));
            for (auto id : {"input", "low", "mid", "high", "amount", "drive", "output",
                            "quality", "character", "limiter", "external", "bypass"})
            {
                const auto* a = original.state.getParameter(id);
                const auto* b = recalled.state.getParameter(id);
                verifyGenesis(a && b && std::abs(a->getValue() - b->getValue()) < 1.e-5f, "Genesis recall");
            }
        }
    }
    juce::MidiBuffer midi;
    for (int channels : {1, 2})
    {
        Processor p;
        auto layout = p.getBusesLayout();
        verifyGenesis(layout.inputBuses.size() == 2 && layout.inputBuses[1].isDisabled(), "Genesis default aux");
        layout.inputBuses.getReference(0) = layout.outputBuses.getReference(0)
            = (channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
        verifyGenesis(p.setBusesLayout(layout), "Genesis main layout");
        const int rate = channels == 1 ? 44100 : 48000;
        p.setRateAndBufferSizeDetails(rate, 64);
        p.prepareToPlay(rate, 64);
        const int latency = p.getLatencySamples();
        verifyGenesis(latency == (channels == 1 ? 136 : 144), "Genesis reported latency");
        set(p, "external", 1);
        juce::AudioBuffer<float> audio(channels, 64);
        // Let the bypass ramp settle, then check the exact impulse position across callbacks.
        for (bool host : {false, true})
        {
            set(p, "bypass", host ? 0.f : 1.f);
            for (int block = -14; block < 6; ++block)
            {
                audio.clear();
                if (block == 0) audio.setSample(0, 53, .625f);
                if (host) p.processBlockBypassed(audio, midi); else p.processBlock(audio, midi);
                if (block < 0) continue;
                for (int ch = 0; ch < channels; ++ch)
                    for (int n = 0; n < 64; ++n)
                        verifyGenesis(audio.getSample(ch, n) == (ch == 0 && block * 64 + n == 53 + latency ? .625f : 0.f),
                                      "Genesis bypass shifted or leaked");
            }
        }
        verifyGenesis(!p.sidechainActive.load(), "Genesis missing aux reported connected");
        p.releaseResources();
    }

    // Feed identical main audio with and without a hot external key. Only the
    // detector should see the key, and its channels must remain untouched.
    auto keyedRms = [&](float key) {
        Processor p;
        auto layout = p.getBusesLayout();
        layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
        verifyGenesis(p.setBusesLayout(layout), "Genesis stereo aux");
        set(p, "external", 1); set(p, "limiter", 0); set(p, "amount", 150);
        p.setRateAndBufferSizeDetails(48000, 128);
        p.prepareToPlay(48000, 128);
        juce::AudioBuffer<float> audio(4, 128);
        for (int block = 0; block < 100; ++block)
        {
            for (int n = 0; n < 128; ++n)
            {
                const float s = std::sin(float((block * 128 + n) % 48) * juce::MathConstants<float>::twoPi / 48.f);
                for (int ch = 0; ch < 4; ++ch) audio.setSample(ch, n, s * (ch < 2 ? .04f : key));
            }
            const auto probe = audio.getSample(2, 12);
            p.processBlock(audio, midi);
            for (int ch : {2, 3}) verifyGenesis(audio.getSample(ch, 12) == probe, "Genesis overwrote aux");
        }
        verifyGenesis(p.sidechainActive.load(), "Genesis connected aux ignored");
        return audio.getRMSLevel(0, 0, 128);
    };
    const auto quiet = keyedRms(0), loud = keyedRms(1);
    verifyGenesis(loud > 0 && loud < quiet * .9f, "Genesis external detector ineffective");

    Processor p;
    p.setRateAndBufferSizeDetails(48000, 128);
    p.prepareToPlay(48000, 128);
    std::unique_ptr<juce::AudioProcessorEditor> view(p.createEditor());
    auto* editor = dynamic_cast<APEX::Genesis::Editor*>(view.get());
    verifyGenesis(editor != nullptr, "Genesis editor missing");
    juce::AudioBuffer<float> preview(2, 128);
    for (int block = 0; block < 200; ++block)
    {
        for (int n = 0; n < 128; ++n)
        {
            const double phase = juce::MathConstants<double>::twoPi * (block * 128 + n) / 48000.;
            const float v = float(.41 * std::sin(80 * phase) + .35 * std::sin(850 * phase) + .22 * std::sin(6400 * phase));
            preview.setSample(0, n, v); preview.setSample(1, n, v * .9f);
        }
        p.processBlock(preview, midi);
        if (block % 16 == 15) editor->sampleMeters();
    }
    verifyGenesis(p.outputRms.load() > .01f, "Genesis output meter silent");
    editor->sampleMeters();
    const juce::Point<int> sizes[] = {{360,680}, {740,340}, {1080,650}, {320,580}, {600,300}, {320,300}, {360,400}};
    for (auto size : sizes)
    {
        editor->setSize(size.x, size.y);
        juce::Array<juce::Rectangle<int>> controls;
        for (auto* c : editor->getChildren())
        {
            if (!dynamic_cast<juce::Slider*>(c) && !dynamic_cast<juce::Button*>(c) && !dynamic_cast<juce::ComboBox*>(c)) continue;
            const auto b = c->getBounds();
            verifyGenesis(c->isVisible() && !b.isEmpty() && editor->getLocalBounds().contains(b), "Genesis control outside");
            for (auto other : controls) verifyGenesis(!other.intersects(b), "Genesis controls overlap");
            controls.add(b);
        }
        verifyGenesis(controls.size() == 13, "Genesis incomplete panel");
        auto image = editor->createComponentSnapshot(editor->getLocalBounds(), true, 1.f);
        juce::MemoryOutputStream png;
        const auto name = juce::String("Genesis-") + juce::String(size.x) + "x" + juce::String(size.y) + ".png";
        verifyGenesis(juce::PNGImageFormat().writeImageToStream(image, png)
                      && folder.getChildFile(name).replaceWithData(png.getData(), png.getDataSize()), "Genesis render");
    }
}
