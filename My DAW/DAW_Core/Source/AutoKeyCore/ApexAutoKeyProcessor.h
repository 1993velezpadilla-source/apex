#pragma once
#include "../UICore/GraphicsQuality.h"
#include "../AnalysisCore/ApexSpectrumAnalyzerCore.h"
#include "../PluginHostCore/ApexSpaceLookAndFeel.h"
#include "AutoKeyPanel.h"
#include "BeatEstimate.h"
#include "../UICore/ApexSelectionSheet.h"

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
using ApplyKey = std::function<void(int)>;
using ApplyTempo = std::function<void(double)>;
using TrackSetup = std::function<void(juce::Component&, int)>;
using Send = std::function<int(int)>;
class Processor final : public juce::AudioPluginInstance {
public:
    explicit Processor(Send target = {}, ApplyTempo tempo = {}, ApplyKey project = {}, TrackSetup tracks = {}) : AudioPluginInstance(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::stereo(),true)
        .withOutput("Output",juce::AudioChannelSet::stereo(),true)), send(std::move(target)), applyTempo(std::move(tempo)), applyKey(std::move(project)), setupTracks(std::move(tracks)) {}
    const juce::String getName() const override { return "APEX Auto Key"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d = description(); }
    bool isBusesLayoutSupported(const BusesLayout& b) const override {
        auto in = b.getMainInputChannelSet();
        return (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo()) && in == b.getMainOutputChannelSet();
    }
    void prepareToPlay(double rate,int) override { analyzer.prepare(rate); analysisRate.store(rate); }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer&) override {
        if (captureTempo.load(std::memory_order_relaxed) && b.getNumChannels() > 0)
            tempoAudio.push(b.getReadPointer(0), b.getReadPointer(b.getNumChannels()-1), b.getNumSamples());
        analyzer.pushPre(b,b.getNumChannels(),b.getNumSamples());
    }
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    // Analysis only. Profiles never force a detection or apply key or BPM.
    struct Profile { const char* name; float low, high; int stableFrames; };
    inline static constexpr Profile profiles[] = {
        {"Full Mix",60,2200,24}, {"Quick Check",60,2200,16},
        {"Long Listen",60,2200,48}, {"Bass Focus",40,480,36},
        {"Low Voice",75,1000,32}, {"High Voice",145,1550,32},
        {"Piano",55,2700,28}, {"Acoustic Guitar",80,1750,30},
        {"Synth Lead",120,2600,22}, {"Skip Sub Bass",160,2200,36}
    };
    int getNumPrograms() override { return (int)std::size(profiles); }
    int getCurrentProgram() override { return profileIndex.load(); }
    void setCurrentProgram(int i) override { if (i>=0 && i<getNumPrograms()) profileIndex.store(i); }
    const juce::String getProgramName(int i) override {
        return i>=0 && i<getNumPrograms() ? juce::String(profiles[i].name) : juce::String();
    }
    std::atomic<int> profileIndex{0};
    void changeProgramName(int,const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    void getStateInformation(juce::MemoryBlock& dest) override {
        juce::XmlElement xml("ApexAutoKey");
        xml.setAttribute("analysisProfile",getCurrentProgram());
        xml.setAttribute("tonality",key.load());
        xml.setAttribute("bpm", bpm.load());
        copyXmlToBinary(xml,dest);
    }
    void setStateInformation(const void* data,int size) override {
        if (auto xml = getXmlFromBinary(data,size); xml && xml->hasTagName("ApexAutoKey")) {
            setCurrentProgram(juce::jlimit(0,getNumPrograms()-1,xml->getIntAttribute("analysisProfile",0)));
            const int k = xml->getIntAttribute("tonality",-1);
            key.store(k>=0 && k<24 ? k : -1);
            const auto v=xml->getDoubleAttribute("bpm"); bpm.store(v>=20 && v<=999 ? v : 0);
        }
    }
    Analysis::SpectrumAnalyzerCore analyzer{"APEX Auto Key"};
    std::atomic<int> key{-1};
    Analysis::SpectrumFifo tempoAudio;
    std::atomic<bool> captureTempo{false};
    std::atomic<double> bpm{0}, analysisRate{44100};
    const Send send;
    const ApplyTempo applyTempo;
    const ApplyKey applyKey;
    const TrackSetup setupTracks;
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit Editor(Processor& processor) : AudioProcessorEditor(&processor), p(processor) {

        setOpaque(true);
        addAndMakeVisible(presets);
        presets.onClick=[this] {
            std::vector<DAW::UI::ApexSelectionSheet::Choice> rows;
            for (int i=0; i<p.getNumPrograms(); ++i) {
                const auto& f=Processor::profiles[i];
                rows.push_back({i+1, f.name, juce::String((int)f.low)+" - "+juce::String((int)f.high)
                    +" Hz  /  "+juce::String(f.stableFrames)+" stable frames",true,true,i==p.getCurrentProgram()});
            }
            juce::Component::SafePointer<Editor> safe(this);
            DAW::UI::ApexSelectionSheet::show(presets,"Auto Key presets",std::move(rows),
                [safe](int id) {
                    if (!safe || id<=0 || id==safe->p.getCurrentProgram()+1) return;
                    safe->p.setCurrentProgram(id-1);
                    if (safe->p.key.load()<0) safe->restartEstimate();
                    else safe->status="Press Listen again for " + safe->p.getProgramName(id-1);
                    safe->repaint();
                },p.getCurrentProgram()+1);
        };
        tracks.setButtonText("Tune tracks...");
        tracks.onClick=[this] { if (p.setupTracks && p.key.load()>=0) p.setupTracks(tracks,p.key.load()); };
        tracks.setEnabled(p.key.load()>=0); if (p.setupTracks) addAndMakeVisible(tracks);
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
        tempo.setButtonText("Apply BPM");
        tempo.onClick = [this] {
            if (p.applyTempo && p.bpm.load()>0) {
                p.applyTempo(p.bpm.load());
                status="Project tempo updated"; repaint();
            }
        };
        tempo.setEnabled(p.applyTempo && p.bpm.load()>0);
        projectKey.setButtonText("Apply project key");
        projectKey.setEnabled(p.applyKey && p.key.load()>=0);
        projectKey.onClick = [this] {
            const int key=p.key.load();
            if (!p.applyKey || key<0) return;
            p.applyKey(key); status="Project key updated"; repaint();
        };
        addAndMakeVisible(listen); addAndMakeVisible(apply); addAndMakeVisible(tempo); addAndMakeVisible(projectKey);
        setResizable(true,false);
        setResizeLimits(300,255,1800,1200);
        setSize(584,386);
        apply.setEnabled(bool(p.send) && p.key.load() >= 0);
        if (p.key.load() < 0 && p.bpm.load() == 0) startListening();
        else if (p.bpm.load() == 0) {
            p.tempoAudio.reset(); p.captureTempo.store(true); startTimerHz(24);
        } else if (p.key.load() < 0) {
            p.analyzer.setTapMode(Analysis::SpectrumTapMode::Pre); startTimerHz(24);
        }
    }
    ~Editor() override { p.captureTempo.store(false); stopTimer(); p.analyzer.setTapMode(Analysis::SpectrumTapMode::Closed); }
    void resized() override {
        const bool compact=getHeight()<300;
        const int margin=getWidth()<390?12:18;
        auto r=getLocalBounds().reduced(margin,compact?7:12);
        header=r.removeFromTop(compact?28:36);
        presets.setBounds(header.removeFromRight(getWidth()<390?66:88).reduced(2,0));
        r.removeFromTop(compact?3:8);
        const bool twoRows=getWidth()<480;
        auto actions=r.removeFromBottom(twoRows?90:(compact?44:48));
        auto first=twoRows?actions.removeFromTop(44):actions.removeFromLeft(actions.getWidth()/2);
        auto second=actions;
        if (twoRows) second.removeFromTop(2);
        listen.setBounds(first.removeFromLeft(first.getWidth()/2).reduced(2,0)); apply.setBounds(first.reduced(2,0));
        projectKey.setBounds(second.removeFromLeft(second.getWidth()/2).reduced(2,0)); tempo.setBounds(second.reduced(2,0));
        message=r.removeFromBottom(tracks.isVisible()?44:(compact?19:28));
        if (tracks.isVisible()) tracks.setBounds(message.removeFromRight(100));
        keyboard=r.removeFromBottom(juce::jlimit(43,92,r.getHeight()/3));
        r.removeFromBottom(compact?5:8);
        panel=r;
    }
    void paint(juce::Graphics& g) override {
        using namespace Panel;
        const auto shell=getLocalBounds().toFloat();
        brushedMetal(g,shell);
        auto head=header.toFloat().reduced(14,0);
        label(g,"Auto Key",head,juce::jmin(header.getWidth()<245?18.f:30.f,head.getHeight()*.82f),Colour(0xfff6f2ec),
              juce::Font::bold,-.035f);
        if (header.getWidth()>=330) {
            auto brand=head.removeFromRight(59);
            label(g,"APEX",brand,18,Colour(0xffedb3ce),juce::Font::bold|juce::Font::italic,.025f,
                  juce::Justification::centredRight);
        }
        const auto bpm=p.bpm.load();
        label(g, bpm>0 ? juce::String(bpm,0)+" BPM" : juce::String("-- BPM"),
              head.removeFromRight(85),16,Colour(0xffffcfdd),juce::Font::bold,0,juce::Justification::centredRight);
        if (!::DAW::graphics::isLite())
        {
            screw(g,{header.getX()+3.f,float(header.getCentreY())});
            screw(g,{header.getRight()-3.f,float(header.getCentreY())});
        }

        auto glass=panel.toFloat().reduced(1);
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::plate(g,glass,LitePluginPaint::canvas);
            glass.reduce(2,2);
        }
        else
        {
            g.setColour(Colour(0xff555059));g.fillRoundedRectangle(glass.translated(0,1.4f),8);
            g.setColour(Colour(0xff131116));g.fillRoundedRectangle(glass,8);
            glass.reduce(2,2);
            juce::ColourGradient screen(Colour(0xff34242e),glass.getTopLeft(),
                                        Colour(0xff151218),glass.getBottomRight(),false);
            screen.addColour(.6,Colour(0xff221b24));
            g.setGradientFill(screen);g.fillRoundedRectangle(glass,7);
        }
        auto a=glass.reduced(juce::jlimit(9.f,23.f,glass.getWidth()*.04f),
                             juce::jlimit(7.f,17.f,glass.getHeight()*.085f));
        const int key=p.key.load();
        const bool locked=key>=0;
        const bool stacked=a.getWidth()<365 && a.getHeight()>134;
        auto meter=stacked?a.removeFromBottom(std::min(70.f,a.getHeight()*.34f))
                          :a.removeFromRight(a.getWidth()*(glass.getWidth()<350?.33f:.39f));
        if(stacked) a.removeFromBottom(7);
        else { meter.removeFromLeft(7); a.removeFromRight(8); }
        pitches(g,meter,estimate,key);
        const auto rose=Colour(0xffd8a9bd);
        label(g,locked?"DETECTED KEY":"LISTENING",a.removeFromTop(16),10,rose,juce::Font::bold,.15f);
        if(locked) {
            const auto root=noteName(key%12);
            const auto flat=noteName(key%12,true);
            const auto mode=key<12?"major":"minor";
            auto caption=a.removeFromBottom(std::min(22.f,a.getHeight()*.26f));
            if(flat!=root) label(g,"Also "+flat+" "+mode,caption,juce::jmin(14.f,caption.getHeight()),
                                 Colour(0xffcfbfc8));
            auto pitchFont=juce::Font(juce::FontOptions(juce::jmin(94.f,a.getHeight()*.99f,
                                                a.getWidth()*.55f),juce::Font::bold)).withExtraKerningFactor(-.045f);
            const float pitchWidth=juce::GlyphArrangement::getStringWidth(pitchFont,root)+4;
            g.setColour(Colour(0xffffe4c8));g.setFont(pitchFont);
            g.drawText(root,a.removeFromLeft(pitchWidth),juce::Justification::centredLeft,false);
            a.removeFromLeft(4);
            label(g,mode,a,juce::jmin(32.f,a.getHeight()*.48f,a.getWidth()*.37f),Colour(0xffecc1d4));
        } else {
            label(g,"Listening",a,juce::jmin(48.f,a.getWidth()*.21f),Colour(0xffffe4c8),juce::Font::bold,-.03f);
        }
        keybed(g,keyboard.toFloat(),key);
        auto msg=message.toFloat().reduced(3,0);
        const auto light=locked?Colour(0xff9de4c0):Colour(0xffeab789);
        auto lamp=msg.removeFromLeft(14);
        g.setColour(light.withAlpha(.14f));g.fillEllipse(Rect(10,10).withCentre(lamp.getCentre()));
        g.setColour(light);g.fillEllipse(Rect(5,5).withCentre(lamp.getCentre()));
        msg.removeFromLeft(3);label(g,status,msg,juce::jmin(13.f,msg.getHeight()*.63f),Colour(0xffe4dde0));
    }
private:
    void restartEstimate() {
        estimate={}; candidate=-1; stable=0; lastFrame=-1;
        activeProfile=p.getCurrentProgram();
        status=p.getProgramName(activeProfile)+"  /  Play chords or melody";
    }
    void startListening() {
        stopTimer();
        p.analyzer.setTapMode(Analysis::SpectrumTapMode::Closed);
        p.captureTempo.store(false); p.tempoAudio.reset();
        beat={}; checkedBins=0; tempoDrops=p.tempoAudio.dropCount();
        p.bpm.store(0); tempo.setEnabled(false); p.captureTempo.store(true);
        restartEstimate();
        p.key.store(-1); tracks.setEnabled(false); apply.setEnabled(false); projectKey.setEnabled(false);
        p.analyzer.setTapMode(Analysis::SpectrumTapMode::Pre);
        startTimerHz(24); repaint();
    }
    void timerCallback() override {
        if (p.bpm.load()==0) {
            const int drops=p.tempoAudio.dropCount();
            if (drops!=tempoDrops) { beat={}; checkedBins=0; tempoDrops=drops; }
            const int n=p.tempoAudio.drainNewest(left.data(),right.data(),int(left.size()));
            beat.push(left.data(),right.data(),n,p.analysisRate.load());
            if (beat.bins()-checkedBins>=100) {
                checkedBins=beat.bins();
                const auto value=beat.result();
                if (value>0) {
                    p.bpm.store(value); p.captureTempo.store(false);
                    tempo.setEnabled(bool(p.applyTempo)); repaint();
                }
            }
        }
        // Once key detection finishes the tempo collector may keep going.
        // Redraw on the result transition, not on every tempo polling tick.
        if (p.key.load()<0) {
            if (activeProfile!=p.getCurrentProgram()) restartEstimate();
            const auto& f=Processor::profiles[activeProfile];
            auto frame = p.analyzer.acquireSnapshot();
            if (!frame.isValid() || frame.index()==lastFrame) return;
            lastFrame=frame.index();
            if (frame.discontinuous()) { estimate={}; candidate=-1; stable=0; }
            estimate.addSpectrum(frame.preDb(),Analysis::SpectrumAnalyzerCore::kSpectrumBins,frame.binHz(),f.low,f.high);
            const int result=estimate.result();
            if (result!=candidate) { candidate=result; stable=0; }
            if (candidate>=0 && ++stable>=f.stableFrames) p.key.store(candidate);
        }
        if (p.key.load()>=0) {
            if (p.bpm.load()>0) stopTimer();
            const bool justLocked=p.analyzer.getTapMode()!=Analysis::SpectrumTapMode::Closed;
            if (justLocked) p.analyzer.setTapMode(Analysis::SpectrumTapMode::Closed);
            if (!apply.isEnabled() && !projectKey.isEnabled()) status="Detected key and scale";
            tracks.setEnabled(bool(p.setupTracks)); apply.setEnabled(bool(p.send)); projectKey.setEnabled(bool(p.applyKey));
            if (justLocked) repaint();
        } else repaint(panel);
    }
    Processor& p;
    int activeProfile=-1;
    juce::TextButton presets{"Presets"};
    juce::TextButton tracks;
    Panel::Button listen{false},apply{true},tempo{true},projectKey{true};
    BeatEstimate beat;
    std::array<float,Analysis::SpectrumFifo::kCapacity> left{},right{};
    int checkedBins=0,tempoDrops=0;
    juce::Rectangle<int> header,panel,keyboard,message;
    juce::String status{"Detected key and scale"};
    KeyEstimate estimate;
    int candidate=-1,stable=0,lastFrame=-1;
};
inline juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
}
