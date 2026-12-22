#pragma once
#include <JuceHeader.h>
#include "ApexTuneRenderCore.h"
#include "ApexTuneTransferAudio.h"

namespace apex::vocaltune
{
// One graphical editor and offline algorithm. APEX provides the source clip
// before track inserts. A VST3 host provides a transport-synchronised transfer.
class ApexTuneProcessor : public juce::AudioPluginInstance
{
public:
    ApexTuneProcessor() : AudioPluginInstance(BusesProperties()
        .withInput("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {}

    transfer::SliceClock sliceClock;
    // Native project edits are reported on the message thread. External
    // hosts receive JUCE's non-parameter state notification instead.
    std::function<void(juce::AudioProcessor*)> onNativeEdit;

    static constexpr int uid = 0x4176546e; // AvTn
    static constexpr const char* identifier = "APEX::VocalTune";
    static constexpr const char* name = "APEX Vocal Tune";
    // With a region the source, edits and persistence belong to the DAW's
    // clip service. An independent FX insert uses its own timeline transfer.
    static std::unique_ptr<ApexTuneProcessor> create(std::unique_ptr<juce::Component> region = {});

    const juce::String getName() const override { return name; }
    static bool matches(const juce::PluginDescription& d)
    {
        return d.uniqueId == uid && d.fileOrIdentifier == identifier
            && d.pluginFormatName.equalsIgnoreCase("APEX Native");
    }
    static juce::PluginDescription description()
    {
        juce::PluginDescription d;
        d.name = d.descriptiveName = name;
        d.pluginFormatName = "APEX Native";
        d.manufacturerName = "APEX";
        d.category = "Pitch Correction";
        d.fileOrIdentifier = identifier;
        d.uniqueId = d.deprecatedUid = uid;
        d.version = "1.0";
        d.numInputChannels = d.numOutputChannels = 2;
        return d;
    }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d = description(); }
    bool isBusesLayoutSupported(const BusesLayout& b) const override
    {
        if (b.inputBuses.size() != 1 || b.outputBuses.size() != 1) return false;
        const auto in = b.getMainInputChannelSet();
        return (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo())
            && in == b.getMainOutputChannelSet();
    }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    // Worker entry. Both editing and reopening a project must use exactly
    // the same source-time render, even with no editor window open.
    static ApexTuneRenderCore::Result renderRegion(const float* samples, int count, double rate,
        const ApexTuneAnalysis& scan, const std::vector<ApexTuneNote>& notes,
        const std::vector<ApexSibilantRegion>& sibilants)
    {
        return ApexTuneRenderCore::renderClipMono(samples, count, rate, scan, notes, sibilants);
    }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override
    {
        auto view = createView();
        if (!view) return nullptr;
        return new Editor(*this, std::move(view));
    }

protected:
    virtual std::unique_ptr<juce::Component> createView() = 0;

private:
    class Editor final : public juce::AudioProcessorEditor
    {
    public:
        Editor(ApexTuneProcessor& owner, std::unique_ptr<juce::Component> content)
            : AudioProcessorEditor(owner), view(std::move(content))
        {
            addAndMakeVisible(*view);
            setResizable(true, false);
            setResizeLimits(260, 160, 8192, 8192);
            setSize(960, 480);
        }
        void resized() override { view->setBounds(getLocalBounds()); }
    private:
        std::unique_ptr<juce::Component> view;
    };
};

}
