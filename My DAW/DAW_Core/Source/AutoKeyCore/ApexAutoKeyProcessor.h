#pragma once
#include "../AnalysisCore/ApexSpectrumAnalyzerCore.h"
#include "../PluginHostCore/ApexSpaceLookAndFeel.h"
#include "KeyEstimate.h"

namespace APEX::AutoKey {
inline constexpr auto identifier = "APEX::AutoKey";
inline juce::PluginDescription description() {
    juce::PluginDescription d;
    d.name = d.descriptiveName = "APEX Auto Key";
    d.pluginFormatName = "APEX Native";
    d.manufacturerName = "APEX";
    d.fileOrIdentifier = identifier;
    d.uniqueId = d.deprecatedUid = 0x41584b59;
    d.category = "Analysis";
    d.version = "1.0";
    d.numInputChannels = d.numOutputChannels = 2;
    return d;
}
inline bool matches(const juce::PluginDescription& d) {
    return d.uniqueId == 0x41584b59 && d.fileOrIdentifier == identifier
        && d.pluginFormatName.equalsIgnoreCase("APEX Native");
}
using Send = std::function<int(int)>;
class Processor final : public juce::AudioPluginInstance {
public:
    explicit Processor(Send target = {}) : AudioPluginInstance(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::stereo(),true)
        .withOutput("Output",juce::AudioChannelSet::stereo(),true)), send(std::move(target)) {}
    const juce::String getName() const override { return "APEX Auto Key"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d = description(); }
    bool isBusesLayoutSupported(const BusesLayout& b) const override {
        auto in = b.getMainInputChannelSet();
        return (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo()) && in == b.getMainOutputChannelSet();
    }
    void prepareToPlay(double rate,int) override { analyzer.prepare(rate); }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer&) override {
        analyzer.pushPre(b,b.getNumChannels(),b.getNumSamples());
    }
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int,const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    void getStateInformation(juce::MemoryBlock& dest) override {
        juce::XmlElement xml("ApexAutoKey");
        xml.setAttribute("tonality",key.load());
        copyXmlToBinary(xml,dest);
    }
    void setStateInformation(const void* data,int size) override {
        if (auto xml = getXmlFromBinary(data,size); xml && xml->hasTagName("ApexAutoKey")) {
            const int k = xml->getIntAttribute("tonality",-1);
            key.store(k>=0 && k<24 ? k : -1);
        }
    }
    Analysis::SpectrumAnalyzerCore analyzer{"APEX Auto Key"};
    std::atomic<int> key{-1};
    const Send send;
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit Editor(Processor& processor) : AudioProcessorEditor(&processor), p(processor) {
        setLookAndFeel(&skin);
        setOpaque(true);
        listen.setButtonText("Listen again");
        apply.setButtonText("Send to Live Tune");
        listen.onClick = [this]{ startListening(); };
        apply.onClick = [this]{
            const int key = p.key.load();
            if (p.send && key >= 0) {
                const int count = p.send(key);
                status = juce::String(count) + (count == 1 ? " Live Tune instance updated" : " Live Tune instances updated");
                repaint();
            }
        };
        addAndMakeVisible(listen); addAndMakeVisible(apply);
        setResizable(true,false);
        setResizeLimits(300,255,1800,1200);
        setSize(490,345);
        if (p.key.load() < 0) startListening();
        else apply.setEnabled(bool(p.send));
    }
    ~Editor() override { stopTimer(); p.analyzer.setTapMode(Analysis::SpectrumTapMode::Closed); setLookAndFeel(nullptr); }
    void resized() override {
        auto r = getLocalBounds().reduced(14);
        auto buttons = r.removeFromBottom(46);
        listen.setBounds(buttons.removeFromLeft(buttons.getWidth()*2/5).reduced(2,0));
        apply.setBounds(buttons.reduced(2,0));
        r.removeFromBottom(8); r.removeFromTop(40);
        panel = r;
    }
    void paint(juce::Graphics& g) override {
        using namespace SpaceUI;
        header(g,{0,0,getWidth(),48},"Auto Key");
        surface(g,panel);
        auto a=panel.reduced(12,6);
        text(g,status,a.removeFromBottom(22),12,muted(),juce::Justification::centred);
        const int key=p.key.load();
        static constexpr const char* notes[]{"C","C# / Db","D","D# / Eb","E","F","F# / Gb","G","G# / Ab","A","A# / Bb","B"};
        const float diameter=float(std::min(a.getWidth(),a.getHeight()));
        const auto centre=a.toFloat().getCentre();
        const float radius=diameter*.44f;
        const double peak=*std::max_element(estimate.energy.begin(),estimate.energy.end());
        for (int i=0;i<12;++i) {
            const float start=juce::MathConstants<float>::twoPi*(i-.45f)/12.f;
            const float stop=juce::MathConstants<float>::twoPi*(i+.45f)/12.f;
            const bool tonic=key>=0 && key%12==i;
            const float strength=peak>0 ? float(estimate.energy[size_t(i)]/peak) : 0.f;
            const float outer=radius+strength*diameter*.045f;
            juce::Path arc;
            arc.addCentredArc(centre.x,centre.y,outer,outer,0,start,stop,true);
            g.setColour((tonic?accent():violet()).withAlpha(tonic?1.f:.26f+.70f*strength));
            g.strokePath(arc,juce::PathStrokeType(tonic?5.f:3.f));
        }
        auto central=a.withSizeKeepingCentre(int(radius*1.76f),int(radius));
        auto title=central.removeFromTop(central.getHeight()*2/3);
        text(g,key<0 ? "Listen" : notes[key%12],title,std::min(36.f,radius*.45f),
             juce::Colours::white,juce::Justification::centred);
        text(g,key<0 ? "ANALYZING" : key<12 ? "MAJOR" : "MINOR",central,
             std::min(13.f,radius*.18f),violet(),juce::Justification::centred);
    }
private:
    void startListening() {
        stopTimer();
        p.analyzer.setTapMode(Analysis::SpectrumTapMode::Closed);
        estimate={}; candidate=-1; stable=0; lastFrame=-1;
        p.key.store(-1); apply.setEnabled(false);
        status="Play a section with chords or melody";
        p.analyzer.setTapMode(Analysis::SpectrumTapMode::Pre);
        startTimerHz(24); repaint();
    }
    void timerCallback() override {
        {
            auto frame = p.analyzer.acquireSnapshot();
            if (!frame.isValid() || frame.index()==lastFrame) return;
            lastFrame=frame.index();
            if (frame.discontinuous()) { estimate={}; candidate=-1; stable=0; }
            estimate.addSpectrum(frame.preDb(),Analysis::SpectrumAnalyzerCore::kSpectrumBins,frame.binHz());
            const int result=estimate.result();
            if (result!=candidate) { candidate=result; stable=0; }
            if (candidate>=0 && ++stable>=24) p.key.store(candidate);
        }
        if (p.key.load()>=0) {
            stopTimer(); p.analyzer.setTapMode(Analysis::SpectrumTapMode::Closed);
            status="Detected key and scale"; apply.setEnabled(bool(p.send));
        }
        repaint(panel);
    }
    Processor& p;
    SpaceUI::LookAndFeel skin;
    juce::TextButton listen,apply;
    juce::Rectangle<int> panel;
    juce::String status{"Detected key and scale"};
    KeyEstimate estimate;
    int candidate=-1,stable=0,lastFrame=-1;
};
inline juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
}
