#pragma once
// APEX Reverie: original APEX/Bubblegum JUCE GUI, never copied artwork.
// Every rotary knob has an always-visible value and host automation gestures.
#include <JuceHeader.h>
#include "../BubblegumKnobCore/NativeParameterSlider.h"
#include "../AnalysisCore/ApexResponsePreview.h"
#include <array>
#include <algorithm>
#include <cmath>
#include "ApexReverieProcessor.h"
#include "../PluginHostCore/ApexInstrumentEffectLook.h"

namespace APEX::Reverie
{
using ReverieLookAndFeel = APEX::SpaceUI::InstrumentEffectLook;
class Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor(Processor& processor)
        : juce::AudioProcessorEditor(&processor),processor_(processor)
    {
        setLookAndFeel(&look_);
        setOpaque(true);
        setResizable(true,true);
        setResizeLimits(320,300,2560,1600);

        mode_.setName("REVERB MODE");
        mode_.addItemList({"PURE PLATE","VINTAGE PLATE","HALL",
                           "CHAMBER","ROOM","AMBIENT"},1);
        mode_.onChange=[this]
        {
            auto& p=processor_.modeParameter();
            p.beginChangeGesture();
            p.setValueNotifyingHost(static_cast<float>(mode_.getSelectedId()-1)/5.0f);
            p.endChangeGesture();
        };
        mode_.setTooltip("Choose the reverb algorithm");
        mode_.setColour(juce::ComboBox::textColourId,juce::Colour(0xffeaf5ff));
        mode_.setJustificationType(juce::Justification::centred);
        addAndMakeVisible(mode_);

        era_.setName("COLOR ERA");
        era_.addItemList({"1970s","1980s","MODERN"},1);
        era_.onChange=[this]
        {
            auto& p=processor_.eraParameter();
            p.beginChangeGesture();
            p.setValueNotifyingHost(static_cast<float>(era_.getSelectedId()-1)/2.0f);
            p.endChangeGesture();
        };
        era_.setTooltip("Choose 1970s, 1980s or modern reverb color");
        era_.setColour(juce::ComboBox::textColourId,juce::Colour(0xffeaf5ff));
        era_.setJustificationType(juce::Justification::centred);
        addAndMakeVisible(era_);

        bypass_.setButtonText("BYPASS");
        bypass_.setName("BYPASS");
        bypass_.onClick=[this]
        {
            auto& p=processor_.bypassParameter();
            p.beginChangeGesture();
            p.setValueNotifyingHost(bypass_.getToggleState()?1.0f:0.0f);
            p.endChangeGesture();
        };
        bypass_.setColour(juce::ToggleButton::textColourId,juce::Colour(0xffc8dcea));
        bypass_.setTooltip("Bypass the Reverie reverb");
        addAndMakeVisible(bypass_);

        static constexpr const char* captions[10]={
            "PRE-DELAY","DECAY","SIZE","DAMPING","LOW CUT",
            "HIGH CUT","MODULATION","WIDTH","MIX","VOCAL DUCK"
        };
        static constexpr double minValue[10]={
            0.0,0.2,0.0,750.0,20.0,1500.0,0.0,0.0,0.0,0.0
        };
        static constexpr double maxValue[10]={
            250.0,18.0,100.0,20000.0,1500.0,20000.0,100.0,200.0,100.0,100.0
        };
        for(int i=0;i<10;++i)
        {
            auto& knob=knobs_[static_cast<size_t>(i)];
            knob.setName(captions[i]);
            knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            knob.setTextBoxStyle(juce::Slider::TextBoxBelow,false,132,28);
            knob.setRange(minValue[i],maxValue[i],i==1?0.01:(i==0?0.1:1.0));
            if(i==0) knob.setTextValueSuffix(" ms");
            if(i==1) knob.setTextValueSuffix(" s");
            if(i>=3 && i<=5) knob.setTextValueSuffix(" Hz");
            if(i>=7) knob.setTextValueSuffix(" %");
            knob.setTooltip(captions[i]);
            knob.setValue(processor_.floatAt(i+2).get(),juce::dontSendNotification);
            knob.setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xffdef5f8));
            knob.setColour(juce::Slider::textBoxBackgroundColourId,juce::Colour(0xff0b1627));
            knob.setColour(juce::Slider::textBoxOutlineColourId,juce::Colour(0xff56718d));
            knob.onDragStart=[this,i]
            {
                dragging_[i]=true;
                processor_.floatAt(i+2).beginChangeGesture();
            };
            knob.onDragEnd=[this,i]
            {
                processor_.floatAt(i+2).endChangeGesture();
                dragging_[i]=false;
            };
            knob.onValueChange=[this,i]
            {
                auto& p=processor_.floatAt(i+2);
                const bool entry=!dragging_[i];
                if(entry)p.beginChangeGesture();
                p.setValueNotifyingHost(p.convertTo0to1(
                    static_cast<float>(knobs_[static_cast<size_t>(i)].getValue())));
                if(entry)p.endChangeGesture();
                repaint(visual_);
            };
            look_.prepareDial(knob);
            knob.setDoubleClickReturnValue(true,knob.getValue());
            addAndMakeVisible(knob);
            auto& label=labels_[static_cast<size_t>(i)];
            label.setText(captions[i],juce::dontSendNotification);
            label.setJustificationType(juce::Justification::centred);
            label.setColour(juce::Label::textColourId,juce::Colour(0xffbdd3df));
            label.setFont(juce::Font(juce::FontOptions(14.0f,juce::Font::bold)));
            addAndMakeVisible(label);
        }
        mode_.setSelectedId(processor_.modeParameter().getIndex()+1,
                            juce::dontSendNotification);
        era_.setSelectedId(processor_.eraParameter().getIndex()+1,
                           juce::dontSendNotification);
        bypass_.setToggleState(processor_.bypassParameter().get(),
                               juce::dontSendNotification);
        setSize(1000,600);
        startTimerHz(20);
    }
    ~Editor() override {
        for (auto& dial : knobs_) dial.finishTouch();
        stopTimer(); setLookAndFeel(nullptr);
    }

    void paint(juce::Graphics& g) override
    {
        using namespace APEX::SpaceUI;
        look_.heading(g,{0,0,getWidth(),getHeight()<360?40:48},"Reverie");
        text(g,"SPACE",mode_.getBounds().withHeight(16).translated(0,-17),10,look_.ink);
        text(g,"COLOR",era_.getBounds().withHeight(16).translated(0,-17),10,look_.ink);
        look_.screen(g,visual_);
        auto plot=visual_.reduced(12,5);
        if(plot.getHeight()>44) {
            auto legend=plot.removeFromTop(16);
            auto duration=legend.removeFromRight(75);
            text(g,"STEREO TAIL RESPONSE",legend,10,look_.paper.withAlpha(.78f));
            if(response.seconds>0) text(g,juce::String(response.seconds,1)+" s",duration,10,look_.paper.withAlpha(.78f),juce::Justification::centredRight);
        }
        Analysis::ResponsePreview::draw(g,plot.toFloat(),response,look_.trace,look_.paper);
    }
    void resized() override
    {
        const bool portrait=getWidth()<580;
        auto area=getLocalBounds().reduced(10,0);area.removeFromTop(getHeight()<360?44:52);
        auto selectors=area.removeFromTop(62);selectors.removeFromTop(17);
        const int bw=64,gap=8;
        const int cw=(selectors.getWidth()-bw-2*gap)/2;
        mode_.setBounds(selectors.removeFromLeft(cw));selectors.removeFromLeft(gap);
        era_.setBounds(selectors.removeFromLeft(cw));selectors.removeFromLeft(gap);
        bypass_.setBounds(selectors);
        area.removeFromTop(6);
        const int rows=portrait?5:2;
        const int visualHeight=juce::jlimit(34,168,area.getHeight()-rows*(portrait?78:90)-16);
        visual_=area.removeFromTop(visualHeight);area.removeFromTop(8);area.removeFromBottom(8);
        bank_=area;
        // Pair the most-used spatial, tone and mix controls on portrait.
        constexpr std::array<int,10> vertical{{0,1,2,7,3,6,4,5,8,9}};
        constexpr std::array<int,10> horizontal{{0,1,2,7,8,3,4,5,6,9}};
        APEX::SpaceUI::layoutDials(knobs_,bank_.reduced(6,4),portrait?2:5,portrait?vertical:horizontal);
        for(int i=0;i<10;++i)
        {
            auto& label=labels_[i];
            label.setBounds(knobs_[i].getBounds().withHeight(16).translated(0,-17));
            label.setFont(juce::FontOptions(10.f));
            label.setColour(juce::Label::textColourId,look_.ink);
        }
    }

private:
    void timerCallback() override
    {
        // Detached editors can still render host previews and follow automation.
        if (getParentComponent() != nullptr && !isShowing()) return;
        bool changed=false;
        for(int i=0;i<10;++i)
            if(!dragging_[i])
            {
                auto& knob=knobs_[static_cast<size_t>(i)];
                const auto next=processor_.floatAt(i+2).get();
                changed=changed || std::abs(knob.getValue()-next)>.001;
                knob.setValue(next,juce::dontSendNotification);
            }
        const int nextMode=processor_.modeParameter().getIndex()+1;
        const int nextEra=processor_.eraParameter().getIndex()+1;
        if(mode_.getSelectedId()!=nextMode)
            mode_.setSelectedId(nextMode,juce::dontSendNotification);
        if(era_.getSelectedId()!=nextEra)
            era_.setSelectedId(nextEra,juce::dontSendNotification);
        bypass_.setToggleState(processor_.bypassParameter().get(),
                               juce::dontSendNotification);
        std::array<float,Processor::kParameterCount> values{};
        for(int i=0;i<Processor::kParameterCount;++i) values[i]=processor_.getParameters()[i]->getValue();
        if (!requested || values!=lastValues) {
            lastValues=values; requested=true;
            const auto settings=processor_.settings();
            const double seconds=settings.decaySeconds<=3 ? 3.5 : settings.decaySeconds<=8 ? 9. : 19.;
            preview.request([settings,seconds](auto& frame,const auto& cancel) {
                Engine engine;
                engine.prepare(Analysis::ResponsePreview::rate);
                engine.setSettings(settings); engine.reset();
                Analysis::ResponsePreview::measure(frame,seconds,[&](float* left,float* right,int count) {
                    for(int i=0;i<count;++i) engine.process(left[i],right[i]);
                },cancel);
            });
        }
        if(preview.take(response) || changed) repaint(visual_);
    }
    Analysis::ResponsePreview preview;
    Analysis::ResponsePreview::Frame response;
    std::array<float,Processor::kParameterCount> lastValues{};
    bool requested=false;
    Processor& processor_;
    ReverieLookAndFeel look_{APEX::SpaceUI::roomFinish};
    APEX::SpaceUI::Choice mode_,era_;
    juce::ToggleButton bypass_;
    std::array<DAW::NativeParameterSlider,10> knobs_{};
    std::array<juce::Label,10> labels_{};
    juce::Rectangle<int> visual_,bank_;
    std::array<bool,10> dragging_{};
};

inline juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
} // namespace APEX::Reverie
