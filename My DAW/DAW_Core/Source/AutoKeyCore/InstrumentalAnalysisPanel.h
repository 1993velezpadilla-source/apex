#pragma once
#include "FileEstimate.h"
#include "AutoKeyPanel.h"
#include "../AudioEngineCore/AudioFileManager.h"

namespace APEX::AutoKey {
class InstrumentalAnalysisPanel final : public juce::Component {
public:
    InstrumentalAnalysisPanel() {
        addAndMakeVisible(result);
        for (auto* b : {&key,&globalKey,&tempo,&close,&tracks}) addAndMakeVisible(b);
        result.setJustificationType(juce::Justification::centred);
        result.setFont(juce::Font(juce::FontOptions(20.f,juce::Font::bold)));
        tracks.onClick=[this] {
            if (current && current() && detected.key>=0 && setupTracks) setupTracks(tracks,detected.key);
        };
        close.onClick=[this]{setVisible(false);};
        key.onClick=[this]{ if (!current || !current()) {setVisible(false);return;} if (sendKey && detected.key>=0) {
            const int n=sendKey(detected.key); key.setButtonText("Sent to "+juce::String(n)+" Live Tune");
        }};
        globalKey.onClick=[this]{
            if (!current || !current()) {setVisible(false);return;}
            if (applyKey && detected.key>=0) {applyKey(detected.key);globalKey.setButtonText("Project key applied");}
        };
        tempo.onClick=[this]{ if (!current || !current()) {setVisible(false);return;} if (applyTempo && detected.bpm>0) {
            applyTempo(detected.bpm); tempo.setButtonText("BPM applied");
        }};
    }
    void analyze(DAW::AudioFileManager::PreparedAudio prepared, const juce::String& name,
                 juce::ThreadPool& pool, std::function<bool()> stillCurrent) {
        current=stillCurrent;
        const int token=++generation;
        detected={}; tracks.setEnabled(false); globalKey.setEnabled(false); globalKey.setButtonText("Apply project key"); key.setEnabled(false); tempo.setEnabled(false);
        key.setButtonText("Send to Live Tune"); tempo.setButtonText("Apply BPM to project");
        result.setText("Analyzing "+name,juce::dontSendNotification);
        setVisible(true); toFront(true);
        juce::Component::SafePointer<InstrumentalAnalysisPanel> safe(this);
        pool.addJob([safe,token,prepared=std::move(prepared),stillCurrent=std::move(stillCurrent)] {
            const auto found=analyzeInstrumental(prepared.decodedSource->getBufferRef(),prepared.result.sampleRate);
            juce::MessageManager::callAsync([safe,token,found,stillCurrent] {
                if (!safe || safe->generation!=token) return;
                if (!stillCurrent()) {safe->setVisible(false);return;}
                safe->detected=found; safe->tracks.setEnabled(found.key>=0 && bool(safe->setupTracks));
                auto text=found.key<0 ? juce::String("Key uncertain")
                    : Panel::noteName(found.key%12)+(found.key<12?" major":" minor");
                text+="   /   "; text+=found.bpm>0 ? juce::String(found.bpm,0)+" BPM" : juce::String("BPM uncertain");
                safe->result.setText(text,juce::dontSendNotification);
                safe->globalKey.setEnabled(found.key>=0 && bool(safe->applyKey));safe->key.setEnabled(found.key>=0);safe->tempo.setEnabled(found.bpm>0);
            });
        });
    }
    void paint(juce::Graphics& g) override {
        g.setColour(juce::Colour(0xff191820));g.fillRoundedRectangle(getLocalBounds().toFloat(),10);
        g.setColour(juce::Colour(0xffeda7cc));g.setFont(18);
        g.drawText("Auto Key",16,4,getWidth()-75,35,juce::Justification::centredLeft);
    }
    void resized() override {
        auto r=getLocalBounds().reduced(12);close.setBounds(r.removeFromTop(28).removeFromRight(42));
        auto buttons=r.removeFromBottom(44);
        tracks.setBounds(r.removeFromBottom(38).reduced(1,1));
        const auto width=buttons.getWidth()/3;
        key.setBounds(buttons.removeFromLeft(width).reduced(1,0));
        globalKey.setBounds(buttons.removeFromLeft(width).reduced(1,0));
        tempo.setBounds(buttons.reduced(2,0));result.setBounds(r);
    }
    std::function<void(juce::Component&,int)> setupTracks;
    std::function<int(int)> sendKey;
    std::function<void(int)> applyKey;
    std::function<void(double)> applyTempo;
private:
    std::function<bool()> current;
    int generation=0; FileEstimate detected; juce::Label result;
    juce::TextButton tracks{"Set up Live Tune on tracks..."},key{"Live Tune"},globalKey{"Apply project key"},tempo{"Apply BPM to project"},close{"X"};
};
}
