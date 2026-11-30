#include <JuceHeader.h>
#include <cmath>
#include <iostream>
#include <vector>

static int fail(const char* message) { std::cerr << "FAIL " << message << '\n'; return 1; }

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc != 2 && argc != 3) return fail("pass real VST3 bundle path and optional expected PDC");
    const int expectedPdc=argc==3 ? juce::String::fromUTF8(argv[2]).getIntValue() : 1920;
    if(expectedPdc!=0 && expectedPdc!=1920)return fail("unexpected test PDC argument");
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile(descriptions, juce::String::fromUTF8(argv[1]));
    if (descriptions.size() != 1) return fail("expected one loadable VST3 plugin");
    juce::String error;
    auto plugin = format.createInstanceFromDescription(*descriptions[0], 48000, 128, error);
    if (!plugin) { std::cerr << error << '\n'; return fail("VST3 instantiation"); }
    plugin->setRateAndBufferSizeDetails(48000, 128);
    plugin->prepareToPlay(48000, 128);
    if (plugin->getLatencySamples() != expectedPdc) return fail("external VST3 PDC mismatch");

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
    std::vector<float> outputWindow; outputWindow.reserve(48000);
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
                outputWindow.push_back(value);
                if (previous <= 0 && value > 0) ++crossings;
            }
            previous = value;
        }
    }
    // Last second: independent zero crossings, not the engine's detector.
    std::cout << "hosted_output_hz=" << crossings << " energy=" << energy << '\n';
    if (energy < 1 || std::abs(crossings-440)>6) return fail("actual VST3 wet correction");

    int count=0; double first=0,last=0;
    for(size_t i=1;i<outputWindow.size();++i) {
        const double a=outputWindow[i-1],b=outputWindow[i];
        if(a<=0 && b>0) {
            const double position=double(i-1)-a/(b-a);
            if(count++==0)first=position;
            last=position;
        }
    }
    const double measured=count>1 ? (count-1)*48000.0/(last-first) : 0;
    const double cents=measured>0 ? 1200*std::log2(measured/440.0) : 9999;
    std::cout<<"hosted_fine_hz="<<measured<<" residual_cents="<<cents
             <<" pdc_samples="<<expectedPdc<<'\n';
    if(std::abs(cents)>(expectedPdc==0 ? 3.0 : 20.0))return fail("fine wet output pitch gate");

    if(expectedPdc==0) {
        // A plosive added during active tuning must remain on its original
        // sample. Report this separately from the slower note acquisition.
        auto impulseRun=[&](bool inject) {
            plugin->reset(); float atImpulse=0;
            constexpr int impulseSample=72000;
            for(int block=0;block<750;++block) {
                for(int i=0;i<128;++i) {
                    const int at=block*128+i;
                    float x=float(.2*std::sin(juce::MathConstants<double>::twoPi*sourceHz*at/48000));
                    if(inject && at==impulseSample)x+=.25f;
                    audio.setSample(0,i,x); audio.setSample(1,i,x);
                }
                plugin->processBlock(audio,midi);
                if(impulseSample>=block*128 && impulseSample<(block+1)*128)
                    atImpulse=audio.getSample(0,impulseSample-block*128);
            }
            return atImpulse;
        };
        const float baseline=impulseRun(false),injected=impulseRun(true);
        const float gain=(injected-baseline)/.25f;
        std::cout<<"tracking_same_sample_impulse_gain="<<gain<<'\n';
        if(!std::isfinite(gain)||gain<.9f||gain>1.1f)return fail("Tracking transient timing/gain");
    }

    auto reopened = format.createInstanceFromDescription(*descriptions[0], 48000, 128, error);
    if (!reopened) return fail("new VST3 instance");
    reopened->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    reopened->prepareToPlay(48000,128);
    if (reopened->getLatencySamples()!=expectedPdc) return fail("reopened VST3 PDC");
    auto editor = std::unique_ptr<juce::AudioProcessorEditor>(reopened->createEditorIfNeeded());
    if (!editor || editor->getWidth()<=0 || editor->getHeight()<=0) return fail("real VST3 editor");
    editor.reset();
    reopened->releaseResources(); plugin->releaseResources();
    std::cout << "PASS real VST3 scan/load/PDC/controls/state/wet/editor\n";
    return 0;
}
