#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <memory>

namespace apex::v3::native {
// Independent compact research editor. Palette follows the existing
// APEX Tune Live visual theme (midnight/cyan/gold), without modifying it.
class ResearchEditor final : public juce::AudioProcessorEditor {
    using SliderAttachment=juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment=juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    static juce::Colour midnight(){return juce::Colour::fromRGB(5,11,19);}
    static juce::Colour surface(){return juce::Colour::fromRGB(11,24,37);}
    static juce::Colour cyan(){return juce::Colour::fromRGB(25,192,212);}
    static juce::Colour gold(){return juce::Colour::fromRGB(255,187,103);}
    static juce::Colour ivory(){return juce::Colour::fromRGB(241,237,232);}
    static juce::Colour muted(){return juce::Colour::fromRGB(164,185,203);}
    juce::LookAndFeel_V4 theme;
    std::array<juce::Slider,4> knobs;
    std::array<juce::ComboBox,3> choices;
    std::array<juce::Label,7> labels;
    std::array<std::unique_ptr<SliderAttachment>,4> sliderLinks;
    std::array<std::unique_ptr<ComboAttachment>,3> comboLinks;
public:
    ResearchEditor(juce::AudioProcessor& processor,juce::AudioProcessorValueTreeState& state)
        :juce::AudioProcessorEditor(processor){
        theme.setColour(juce::Slider::rotarySliderFillColourId,gold());
        theme.setColour(juce::Slider::rotarySliderOutlineColourId,surface().brighter(.35f));
        theme.setColour(juce::Slider::thumbColourId,ivory());
        theme.setColour(juce::Slider::textBoxTextColourId,ivory());
        theme.setColour(juce::Slider::textBoxBackgroundColourId,midnight());
        theme.setColour(juce::Slider::textBoxOutlineColourId,cyan().withAlpha(.35f));
        theme.setColour(juce::ComboBox::backgroundColourId,surface());
        theme.setColour(juce::ComboBox::outlineColourId,cyan().withAlpha(.55f));
        theme.setColour(juce::ComboBox::textColourId,ivory());
        theme.setColour(juce::ComboBox::arrowColourId,muted());
        theme.setColour(juce::PopupMenu::backgroundColourId,surface());
        theme.setColour(juce::PopupMenu::textColourId,ivory());
        theme.setColour(juce::PopupMenu::highlightedBackgroundColourId,cyan().withAlpha(.35f));
        setLookAndFeel(&theme);
        const std::array<const char*,4> ids{"retune","humanize","flex","a4"};
        const std::array<const char*,7> names{"RETUNE SPEED","HUMANIZE","FLEX TUNE","A4 REFERENCE","VOCAL RANGE","KEY","SCALE"};
        for(size_t i=0;i<knobs.size();++i){
            auto& k=knobs[i];
            k.setName(names[i]);k.setComponentID(ids[i]);
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow,false,80,24);
            k.setDoubleClickReturnValue(true,i==0?20.:i==3?440.:0.);
            if(i==0)k.setTextValueSuffix(" ms");
            if(i==3)k.setTextValueSuffix(" Hz");
            addAndMakeVisible(k);
            sliderLinks[i]=std::make_unique<SliderAttachment>(state,ids[i],k);
        }
        const std::array<const char*,3> choiceIds{"range","key","scale"};
        const std::array<juce::StringArray,3> items{
            juce::StringArray{"Full","Baritone / Bass","Alto / Tenor","Soprano"},
            juce::StringArray{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"},
            juce::StringArray{"Chromatic","Major","Minor"}};
        for(size_t i=0;i<choices.size();++i){
            auto& c=choices[i];
            c.setName(names[i+4]);c.setComponentID(choiceIds[i]);
            c.addItemList(items[i],1);
            addAndMakeVisible(c);
            comboLinks[i]=std::make_unique<ComboAttachment>(state,choiceIds[i],c);
        }
        for(size_t i=0;i<labels.size();++i){
            labels[i].setText(names[i],juce::dontSendNotification);
            labels[i].setJustificationType(juce::Justification::centred);
            labels[i].setColour(juce::Label::textColourId,muted());
            labels[i].setFont(juce::Font(juce::FontOptions(11.f).withStyle("Bold")));
            labels[i].setInterceptsMouseClicks(false,false);
            addAndMakeVisible(labels[i]);
        }
        setResizable(true,true);
        setResizeLimits(320,460,1000,760);
        setSize(420,520);
    }
    ~ResearchEditor() override{setLookAndFeel(nullptr);}
    void paint(juce::Graphics& g) override{
        g.fillAll(midnight());
        const auto b=getLocalBounds().toFloat().reduced(10.f);
        g.setColour(surface());g.fillRoundedRectangle(b,14.f);
        g.setColour(cyan().withAlpha(.35f));g.drawRoundedRectangle(b,14.f,1.f);
        g.setFont(juce::Font(juce::FontOptions(22.f).withStyle("Bold")));
        g.setColour(gold());g.drawText("APEX LIVE TUNE V3",20,16,getWidth()-40,30,juce::Justification::centredLeft);
        g.setFont(juce::Font(juce::FontOptions(11.f)));
        g.setColour(muted());g.drawText("RESEARCH  /  MONO  /  100% WET",20,46,getWidth()-40,18,juce::Justification::centredLeft);
        g.setColour(cyan().withAlpha(.25f));g.drawHorizontalLine(72,20.f,float(getWidth()-20));
        g.setColour(muted());g.drawText("25 ms nominal transport  |  10 ms pitch updates",16,getHeight()-32,getWidth()-32,20,juce::Justification::centred);
    }
    void resized() override{
        auto body=getLocalBounds().reduced(18);
        body.removeFromTop(62);
        body.removeFromBottom(24);
        auto selectors=body.removeFromBottom(114);
        // Three rows remain usable at 320 px, without truncating range labels.
        for(size_t i=0;i<choices.size();++i){
            auto row=selectors.removeFromTop(38).reduced(2,3);
            labels[i+4].setBounds(row.removeFromLeft(98));
            choices[i].setBounds(row.reduced(3,0));
        }
        const int height=body.getHeight()/2;
        for(int row=0;row<2;++row){
            auto line=body.removeFromTop(height);
            for(int col=0;col<2;++col){
                const size_t i=size_t(row*2+col);
                auto cell=line.removeFromLeft(col==0?getLocalBounds().reduced(18).getWidth()/2:line.getWidth()).reduced(5,2);
                labels[i].setBounds(cell.removeFromTop(20));
                knobs[i].setBounds(cell);
            }
        }
    }
};
}
