#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialise;
    if (argc != 3 || (std::string(argv[1]) != "--fixture" && std::string(argv[1]) != "--probe"))
    {
        std::cerr << "Usage: ApexVst3Lab --fixture|--probe <installed VST3 path>\n";
        return 2;
    }
    const bool fixture = std::string(argv[1]) == "--fixture";
    auto file = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2]));
    if (!file.exists()) { std::cerr << "BLOCKED: plugin path missing\n"; return 3; }
    juce::AudioPluginFormatManager manager;
    auto* format = new juce::VST3PluginFormat();
    manager.addFormat(format);
    juce::OwnedArray<juce::PluginDescription> types;
    format->findAllTypesForFile(types, file.getFullPathName());
    std::cout << "DISCOVERED=" << types.size() << std::endl;
    if (types.size() != 1) { std::cerr << "Expected one unambiguous plugin class\n"; return 4; }
    if (fixture && types[0]->name != "Apex Lab Gain") return 5;
    juce::String error;
    auto instance = manager.createPluginInstance(*types[0], 48000.0, 512, error);
    if (!instance) { std::cerr << "LOAD_FAILED: " << error << "\n"; return 6; }
    std::cout << "INSTANCE_CREATED; parameters=" << instance->getParameters().size() << std::endl;
    if (!fixture)
    {
        std::cout << "Instantiation only; no license or audio-render claim.\n";
        return 0;
    }
    auto layout = instance->getBusesLayout();
    if (layout.inputBuses.size() != 1 || layout.outputBuses.size() != 1) return 7;
    layout.inputBuses.set(0, juce::AudioChannelSet::stereo());
    layout.outputBuses.set(0, juce::AudioChannelSet::stereo());
    if (!instance->setBusesLayout(layout)) return 8;
    for (double rate : {44100.0, 48000.0})
    {
        instance->setNonRealtime(true);
        instance->setRateAndBufferSizeDetails(rate, 512);
        instance->prepareToPlay(rate, 512);
        juce::AudioBuffer<float> audio(2, 512);
        juce::MidiBuffer midi;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
                audio.setSample(ch, i, float((ch ? -0.2 : 0.3) * std::sin(i * 0.1)));
        juce::AudioBuffer<float> reference;
        reference.makeCopyOf(audio);
        instance->processBlock(audio, midi);
        bool ok = true;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
            {
                const auto actual = audio.getSample(ch, i);
                ok = ok && std::isfinite(actual) && std::abs(actual - 0.5f * reference.getSample(ch, i)) < 1e-6f;
            }
        instance->releaseResources();
        if (!ok) { std::cerr << "FIXTURE_OUTPUT_MISMATCH\n"; return 9; }
        std::cout << rate << " Hz: 1024 fixture samples PASS" << std::endl;
    }
    return 0;
}
