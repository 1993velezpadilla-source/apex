#include <JuceHeader.h>
#include <cmath>
#include <iostream>

static int fail(const char* message) { std::cerr << "FAIL " << message << '\n'; return 1; }

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc != 2) return fail("pass the real VST3 bundle path");
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile(descriptions, juce::String::fromUTF8(argv[1]));
    if (descriptions.size() != 1) return fail("expected one loadable VST3 plugin");
    juce::String error;
    auto plugin = format.createInstanceFromDescription(*descriptions[0], 48000, 128, error);
    if (!plugin) { std::cerr << error << '\n'; return fail("VST3 instantiation"); }
    plugin->setRateAndBufferSizeDetails(48000, 128);
    plugin->prepareToPlay(48000, 128);
    if (plugin->getLatencySamples() != 1920) return fail("Studio PDC must be 40ms at 48k");

    // VST3 uses numeric parameter IDs derived from JUCE IDs. Verify names
    // and state through the external host rather than assuming native RTTI.
    auto byName = [&](const char* name) -> juce::AudioProcessorParameter* {
        for (auto* p : plugin->getParameters()) if (p->getName(128) == name) return p;
        return nullptr;
    };
    auto* amount = byName("Correction Amount");
    auto* speed = byName("Retune Speed");
    auto* humanize = byName("Humanize");
    auto* flex = byName("Flex Tune");
    auto* bypass = byName("Bypass");
    if (!amount || !speed || !humanize || !flex || !bypass) return fail("missing hosted controls");
    amount->setValueNotifyingHost(1); speed->setValueNotifyingHost(0);
    humanize->setValueNotifyingHost(0); flex->setValueNotifyingHost(0);
    juce::MemoryBlock saved;
    plugin->getStateInformation(saved);
    amount->setValueNotifyingHost(0.1f);
    plugin->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    if (std::abs(amount->getValue()-1) > 1e-5f) return fail("VST3 state restore");

    juce::AudioBuffer<float> audio(2, 128);
    juce::MidiBuffer midi;
    double energy = 0;
    int crossings = 0; float previous = 0;
    const double sourceHz = 440 * std::exp2(30.0/1200);
    for (int block = 0; block < 1125; ++block) {
        for (int i = 0; i < 128; ++i) {
            const float value = static_cast<float>(0.2*std::sin(juce::MathConstants<double>::twoPi
                                                       * sourceHz*(block*128+i)/48000));
            audio.setSample(0, i, value); audio.setSample(1, i, value);
        }
        plugin->processBlock(audio, midi);
        for (int i = 0; i < 128; ++i) {
            const float value = audio.getSample(0, i);
            if (!std::isfinite(value) || std::abs(value)>2) return fail("invalid wet sample");
            if (block >= 750) {
                energy += value*value;
                if (previous <= 0 && value > 0) ++crossings;
            }
            previous = value;
        }
    }
    // Last second: independent zero crossings, not the engine's detector.
    std::cout << "hosted_output_hz=" << crossings << " energy=" << energy << '\n';
    if (energy < 1 || std::abs(crossings-440)>6) return fail("actual VST3 wet correction");

    auto reopened = format.createInstanceFromDescription(*descriptions[0], 48000, 128, error);
    if (!reopened) return fail("new VST3 instance");
    reopened->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    reopened->prepareToPlay(48000,128);
    if (reopened->getLatencySamples()!=1920) return fail("reopened VST3 PDC");
    auto editor = std::unique_ptr<juce::AudioProcessorEditor>(reopened->createEditorIfNeeded());
    if (!editor || editor->getWidth()<=0 || editor->getHeight()<=0) return fail("real VST3 editor");
    editor.reset();
    reopened->releaseResources(); plugin->releaseResources();
    std::cout << "PASS real VST3 scan/load/PDC/controls/state/wet/editor\n";
    return 0;
}
