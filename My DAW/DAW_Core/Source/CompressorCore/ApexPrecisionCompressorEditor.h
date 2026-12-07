#pragma once
// APEX Precision C. Original JUCE hierarchy informed by published dynamics
// workflows (NOT FabFilter artwork/source). Real host controls, true DSP
// input/output history, and signed downward/upward gain-action metering.
#include <JuceHeader.h>
#include "../PluginHostCore/ApexEvoEyeStamp.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <complex>

namespace APEX::PrecisionC3
{
class PrecisionLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
                          float pos, float start, float end,
                          juce::Slider& s) override
    {
        const float side=static_cast<float>(std::min(w,h));
        const float cx=x+w*0.5f, cy=y+h*0.5f;
        const float radius=side*0.46f;
        const auto gold=juce::Colour(0xffffc44d);
        // Warm graphite disk, hairline metal ring, short amber stroke.
        g.setGradientFill(juce::ColourGradient(
            juce::Colour(0xff343137),cx,cy-radius,
            juce::Colour(0xff18171b),cx,cy+radius,true));
        g.fillEllipse(cx-radius,cy-radius,radius*2.0f,radius*2.0f);
        g.setColour(juce::Colour(0xff686366).withAlpha(0.70f));
        g.drawEllipse(cx-radius,cy-radius,radius*2.0f,radius*2.0f,1.1f);
        const auto initial=start+0.07f, finish=end-0.07f;
        juce::Path rail, lit;
        rail.addCentredArc(cx,cy,radius-3.3f,radius-3.3f,0.0f,
                            initial,finish,true);
        lit.addCentredArc(cx,cy,radius-3.3f,radius-3.3f,0.0f,
                           initial,initial+(finish-initial)*pos,true);
        g.setColour(juce::Colour(0xff535057));
        g.strokePath(rail,juce::PathStrokeType(3.5f,
                juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
        g.setColour(gold);
        g.strokePath(lit,juce::PathStrokeType(3.6f,
                juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
        const float a=initial+(finish-initial)*pos;
        g.setColour(gold.brighter(0.20f));
        g.fillEllipse(cx+std::sin(a)*(radius-3.3f)-2.1f,
                      cy-std::cos(a)*(radius-3.3f)-2.1f,4.2f,4.2f);
        g.setColour(juce::Colour(0xff252227));
        g.fillEllipse(cx-radius*0.67f,cy-radius*0.67f,
                       radius*1.34f,radius*1.34f);
        // Distinct thumb tick keeps values readable in compact screenshots.
        g.setColour(juce::Colour(0xffcfc5a9));
        g.drawLine(cx+std::sin(a)*radius*0.28f,
                   cy-std::cos(a)*radius*0.28f,
                   cx+std::sin(a)*radius*0.54f,
                   cy-std::cos(a)*radius*0.54f,1.8f);
        juce::ignoreUnused(s);
    }

    void drawLinearSlider(juce::Graphics& g,int x,int y,int width,int height,
                          float sliderPos,float,float,
                          juce::Slider::SliderStyle,
                          juce::Slider&) override
    {
        const float cy=y+height*0.53f, from=static_cast<float>(x)+8.0f;
        const float to=static_cast<float>(x+width)-8.0f;
        g.setColour(juce::Colour(0xff514951));
        g.drawLine(from,cy,to,cy,1.4f);
        g.setColour(juce::Colour(0xffdfb852));
        g.drawLine(from,cy,sliderPos,cy,2.4f);
        g.fillEllipse(sliderPos-3.2f,cy-3.2f,6.4f,6.4f);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b,
                              const juce::Colour& background,
                              bool hovered, bool down) override
    {
        auto box=b.getLocalBounds().toFloat().reduced(0.6f);
        const auto base=background.isTransparent()
            ? juce::Colour(0xff2a272b) : background;
        g.setColour(hovered ? base.brighter(0.13f) : base);
        g.fillRoundedRectangle(box,3.0f);
        g.setColour(down ? juce::Colour(0xffffca65)
                         : juce::Colour(0xff51494e));
        g.drawRoundedRectangle(box,3.0f,1.0f);
    }
    void drawComboBox(juce::Graphics& g,int width,int height,bool isDown,
                      int,int,int,int,juce::ComboBox&) override
    {
        g.setColour(juce::Colour(0xff302c30));
        g.fillRoundedRectangle(0.5f,0.5f,(float)width-1.0f,
                                (float)height-1.0f,4.0f);
        g.setColour(isDown ? juce::Colour(0xffffca65)
                           : juce::Colour(0xff5c5154));
        g.drawRoundedRectangle(0.5f,0.5f,(float)width-1.0f,
                                (float)height-1.0f,4.0f,1.0f);
        const float ax=(float)width-19.0f, ay=height*0.5f;
        juce::Path arrow;
        arrow.startNewSubPath(ax-5.0f,ay-2.0f);
        arrow.lineTo(ax,ay+3.0f);
        arrow.lineTo(ax+5.0f,ay-2.0f);
        g.setColour(juce::Colour(0xffe4b94e));
        g.strokePath(arrow,juce::PathStrokeType(1.5f));
    }
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor(Processor& processor)
        : juce::AudioProcessorEditor(&processor), processor_(processor)
    {
        setOpaque(true);
        setLookAndFeel(&lookAndFeel_);
        for (int i=0;i<6;++i)
        {
            const int idx=kKnobParams[static_cast<std::size_t>(i)];
            auto& knob=knobs_[static_cast<std::size_t>(i)];
            setupSlider(knob,idx,i<4);
        }
        for(int i=0;i<4;++i)
            setupSlider(minis_[static_cast<std::size_t>(i)],
                        kMiniParams[static_cast<std::size_t>(i)],false,true);
        for(int i=0;i<5;++i)
            setupSlider(utilities_[static_cast<std::size_t>(i)],
                        kUtilityParams[static_cast<std::size_t>(i)],false,true);

        for(auto* combo : {&style_,&character_,&preset_,&triggerSource_,&lookahead_,&oversampling_,&cleanTiming_,&vocalCurve_})
        {
            combo->setColour(juce::ComboBox::textColourId,juce::Colour(0xffebdfc3));
            combo->setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff302c30));
            combo->setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff585155));
            combo->setColour(juce::ComboBox::arrowColourId,juce::Colour(0xffecc15e));
        }
        style_.setName("C3 STYLE");
        character_.setName("C3 CHARACTER");
        preset_.setName("C3 PRESET");
        triggerSource_.setName("C3 TRIGGER SOURCE");
        lookahead_.setName("PRECISION LOOKAHEAD");
        oversampling_.setName("PRECISION OVERSAMPLING");
        style_.setTooltip("Compression topology and voicing");
        for(int i=0;i<14;++i)
            style_.addItem(kStyleNames[static_cast<std::size_t>(i)],i+1);
        style_.onChange=[this] { setDiscrete(Style,style_.getSelectedId()-1); };
        addAndMakeVisible(style_);
        constexpr std::array<const char*,4> characters {"Off","Tube","Diode","Bright"};
        for (int i=0;i<4;++i) character_.addItem(characters[i],i+1);
        character_.onChange=[this] { setDiscrete(Character,character_.getSelectedId()-1); };
        addAndMakeVisible(character_);

        triggerSource_.addItem("Internal",1);
        triggerSource_.addItem("External",2);
        triggerSource_.setTooltip("Trigger from main input or host-routed external sidechain");
        triggerSource_.onChange=[this] {
            setDiscrete(ExternalSidechain,triggerSource_.getSelectedId()-1);
        };
        addAndMakeVisible(triggerSource_);

        constexpr std::array<const char*,6> aheadChoices {
            "Off","1 ms","2 ms","5 ms","10 ms","20 ms"
        };
        for(int i=0;i<6;++i)
            lookahead_.addItem(aheadChoices[static_cast<std::size_t>(i)],i+1);
        lookahead_.setTooltip("Feed-forward lookahead. With transport timing available, changes are queued until STOP and host PDC acknowledgment.");
        lookahead_.onChange=[this] {
            setDiscrete(LookaheadMode,lookahead_.getSelectedId()-1);
        };
        addAndMakeVisible(lookahead_);

        oversampling_.addItem("Off",1);
        oversampling_.addItem("2x",2);
        oversampling_.setTooltip("Real 2x bandlimited character (+48 samples). With host transport info, switching during PLAY waits for STOP and PDC acknowledgment.");
        oversampling_.onChange=[this] {
            setDiscrete(Oversampling2x,oversampling_.getSelectedId()-1);
        };
        addAndMakeVisible(oversampling_);
        cleanTiming_.setName("CLEAN TIMING");
        cleanTiming_.addItem("Legacy",1);
        cleanTiming_.addItem("Refined",2);
        cleanTiming_.setTooltip("Opt-in Clean timing: calibrated attack/release; nominal threshold unchanged. Active only for manual Clean with Character Off.");
        cleanTiming_.onChange=[this] {
            setDiscrete(CleanTimingRefined,cleanTiming_.getSelectedId()-1);
        };
        addAndMakeVisible(cleanTiming_);
        vocalCurve_.setName("VOCAL CURVE");
        vocalCurve_.addItem("Legacy",1);
        vocalCurve_.addItem("Refined",2);
        vocalCurve_.setTooltip("Opt-in progressive Vocal curve. Active only for manual Vocal with Character Off.");
        vocalCurve_.onChange=[this] {
            setDiscrete(VocalCurveRefined,vocalCurve_.getSelectedId()-1);
        };
        addAndMakeVisible(vocalCurve_);

        charPrePost_.setName("C3 CHARACTER ROUTING");
        charPrePost_.setTooltip("Route original character saturation before or after compression");
        charPrePost_.onClick=[this] {
            rememberUndo();
            auto& p=processor_.getC3Parameter(CharacterPre);
            p.beginChangeGesture();
            p.setValueNotifyingHost(p.getValue() >= 0.5f ? 0.0f : 1.0f);
            p.endChangeGesture();
            updateCharacterRouting();
        };
        addAndMakeVisible(charPrePost_);

        constexpr std::array<const char*,4> buttonNames {
            "AUTO THRESHOLD","AUTO RELEASE","AUTO GAIN","BYPASS"
        };
        for(int i=0;i<4;++i)
        {
            auto& b=toggles_[static_cast<std::size_t>(i)];
            const int parameter=kToggleParams[static_cast<std::size_t>(i)];
            b.setButtonText(buttonNames[static_cast<std::size_t>(i)]);
            b.onClick=[this,parameter] {
                rememberUndo();
                auto& p=processor_.getC3Parameter(parameter);
                p.beginChangeGesture();
                p.setValueNotifyingHost(p.getValue() >= 0.5f ? 0.0f : 1.0f);
                p.endChangeGesture();
                refreshToggleColours();
            };
            addAndMakeVisible(b);
        }

        scToggle_.setName("C3 SIDECHAIN PANEL");
        scToggle_.setButtonText("SIDE CHAIN   ^");
        scToggle_.setTooltip("Open/close detector EQ. Right-click for"
                             " TRUE L/R or Mid/Side stereo processing."); 
        scToggle_.addMouseListener(this,false);
        scToggle_.onClick=[this] {
            sidechainOpen_=!sidechainOpen_;
            scToggle_.setButtonText(sidechainOpen_ ? "SIDE CHAIN   ^" : "SIDE CHAIN   v");
            resized(); repaint();
        };
        addAndMakeVisible(scToggle_);
        sidechainOpen_=true;

        aB_.setName("C3 A/B");
        aB_.setButtonText("A / B    A");
        aB_.setTooltip("Switch between two editable compressor snapshots");
        aB_.onClick=[this] { swapAB(); };
        addAndMakeVisible(aB_);
        copy_.setName("C3 COPY");
        copy_.setButtonText("COPY");
        copy_.setTooltip("Copy current A/B state into the other slot");
        copy_.onClick=[this] { snapshots_[1-activeSnapshot_]=snapshot(); };
        addAndMakeVisible(copy_);
        undo_.setName("C3 UNDO");
        undo_.setButtonText("UNDO");
        undo_.setTooltip("Undo the most recent panel parameter gesture");
        undo_.onClick=[this] { if(hasUndo_) { auto now=snapshot(); apply(undoState_);
            redoState_=now;hasRedo_=true;hasUndo_=false; } };
        addAndMakeVisible(undo_);
        redo_.setName("C3 REDO");
        redo_.setButtonText("REDO");
        redo_.onClick=[this] { if(hasRedo_) { undoState_=snapshot();apply(redoState_);
            hasUndo_=true;hasRedo_=false; } };
        addAndMakeVisible(redo_);

        preset_.addItem("Default",1);
        preset_.addItem("Vocal Control",2);
        preset_.addItem("Punchy Drums",3);
        preset_.addItem("Gentle Bus",4);
        preset_.addItem("Bass/DI Attack Enhancer (adapted)",5);
        preset_.addItem("Bass/DI Attack Reduction (adapted)",6);
        preset_.addItem("Bass/Punchy Bass Guitar (adapted)",7);
        preset_.addItem("Bass/Upright Bass Gentle (adapted)",8);
        preset_.addItem("Bass/Upright Bass Groovy (adapted)",9);
        preset_.addItem("Bass/Upright Bass Snappy (adapted)",10);
        preset_.addItem("Clean (adapted)",11);
        preset_.addItem("Default Setting (adapted)",12);
        preset_.addItem("Drums/Basic Punch (adapted)",13);
        preset_.addItem("Drums/Bus/A bit of Control (adapted)",14);
        preset_.addItem("Drums/Bus/Big Smack (adapted)",15);
        preset_.addItem("Drums/Bus/Groovy Glue 01 (adapted)",16);
        preset_.addItem("Drums/Bus/Groovy Glue 02 (adapted)",17);
        preset_.addItem("Drums/Bus/Obnoxious Squash (adapted)",18);
        preset_.addItem("Drums/Bus/Parallel Choke (adapted)",19);
        preset_.addItem("Drums/Bus/Parallel Weight (adapted)",20);
        preset_.addItem("Drums/Bus/Subtle Peak Control (adapted)",21);
        preset_.addItem("Drums/Compact (adapted)",22);
        preset_.addItem("Drums/Deep Field (adapted)",23);
        preset_.addItem("Drums/Drum Smasher #1 (adapted)",24);
        preset_.addItem("Drums/Extreme Pumping 1 (adapted)",25);
        preset_.addItem("Drums/Extreme Pumping 2 (adapted)",26);
        preset_.addItem("Drums/Extreme Pumping 3 (adapted)",27);
        preset_.addItem("Drums/Hard Knee Crush (adapted)",28);
        preset_.addItem("Drums/Kick/Anti-Punch (adapted)",29);
        preset_.addItem("Drums/Kick/Jazz KD Subtle Control (adapted)",30);
        preset_.addItem("Drums/Kick/Punchy Rock Kick 01 (adapted)",31);
        preset_.addItem("Drums/Kick/Punchy Rock Kick 02 (adapted)",32);
        preset_.addItem("Drums/Mid Spank (adapted)",33);
        preset_.addItem("Drums/Overheads/Hard Hitting (adapted)",34);
        preset_.addItem("Drums/Overheads/Subtle Splash Control (adapted)",35);
        preset_.addItem("Drums/Parallel Compression (adapted)",36);
        preset_.addItem("Drums/Room/Mid Focused Punch (adapted)",37);
        preset_.addItem("Drums/Room/Subtle Dynamics Control (adapted)",38);
        preset_.addItem("Drums/Smack (adapted)",39);
        preset_.addItem("Drums/Snare/Crunch Punch (adapted)",40);
        preset_.addItem("Drums/Snare/Natural Sustain (adapted)",41);
        preset_.addItem("Drums/Snare/Nice n Thick (adapted)",42);
        preset_.addItem("Drums/Snare/Snare Snap 01 (adapted)",43);
        preset_.addItem("Drums/Snare/Snare Snap 02 (adapted)",44);
        preset_.addItem("Drums/Snare/Snare Snap 03 (adapted)",45);
        preset_.addItem("Drums/Snare/Solid (adapted)",46);
        preset_.addItem("Drums/Suppress Bleed with Sidechain (adapted)",47);
        preset_.addItem("Drums/Thick (adapted)",48);
        preset_.addItem("Drums/Toms/Floor Low (adapted)",49);
        preset_.addItem("Drums/Toms/Floor Mid (adapted)",50);
        preset_.addItem("Drums/Toms/High (adapted)",51);
        preset_.addItem("Drums/Toms/Mid (adapted)",52);
        preset_.addItem("Guitar/Bite and Sustain (adapted)",53);
        preset_.addItem("Guitar/Low False Tone Fix (adapted)",54);
        preset_.addItem("Mastering/Bass Control mk1 (adapted)",55);
        preset_.addItem("Mastering/Bass Control mk2 (adapted)",56);
        preset_.addItem("Mastering/Bass Control mk3 (adapted)",57);
        preset_.addItem("Mastering/EDM Mega Mid Control (adapted)",58);
        preset_.addItem("Mastering/EDM Punch 01 (adapted)",59);
        preset_.addItem("Mastering/EDM Punch 02 (adapted)",60);
        preset_.addItem("Mastering/Fluffy (adapted)",61);
        preset_.addItem("Mastering/Gentle L-R Levelling (adapted)",62);
        preset_.addItem("Mastering/Gentle wide mastering (adapted)",63);
        preset_.addItem("Mastering/Golden Transparency (adapted)",64);
        preset_.addItem("Mastering/Hard knee limit (adapted)",65);
        preset_.addItem("Mastering/Hard Rock Punch Glue (adapted)",66);
        preset_.addItem("Mastering/Kick Whacks Side (adapted)",67);
        preset_.addItem("Mastering/Last Minute Vocal Tweak (adapted)",68);
        preset_.addItem("Mastering/Low-Mid Control (adapted)",69);
        preset_.addItem("Mastering/Low-Mid Control mk1 (adapted)",70);
        preset_.addItem("Mastering/Low-Mid Control mk2 (adapted)",71);
        preset_.addItem("Mastering/Low-Mid Control mk3 (adapted)",72);
        preset_.addItem("Mastering/M-S Parallel Glue (adapted)",73);
        preset_.addItem("Mastering/Mid Range Tonal Calmness (adapted)",74);
        preset_.addItem("Mastering/More detail in the low (adapted)",75);
        preset_.addItem("Mastering/Organic Thickness (adapted)",76);
        preset_.addItem("Mastering/Parallel Punch (adapted)",77);
        preset_.addItem("Mastering/Squash limit soft knee (adapted)",78);
        preset_.addItem("Mastering/Squash limit soft Opto (adapted)",79);
        preset_.addItem("Mastering/Tighten Classical Music (adapted)",80);
        preset_.addItem("Mastering/Tighten Classical Warm (adapted)",81);
        preset_.addItem("Mastering/Velvet Layer (adapted)",82);
        preset_.addItem("Mixbus/EDM Mid Side Transient Separation (adapted)",83);
        preset_.addItem("Mixbus/EDM Side Enhancer 01 (adapted)",84);
        preset_.addItem("Mixbus/EDM Side Enhancer 02 (adapted)",85);
        preset_.addItem("Mixbus/EDM Subtle Pump Pulse (adapted)",86);
        preset_.addItem("Mixbus/Low-Mid Control (adapted)",87);
        preset_.addItem("Mixbus/Slight Transient Extraction (adapted)",88);
        preset_.addItem("Piano/10 Tons of Weight (adapted)",89);
        preset_.addItem("Piano/Almost Choked (adapted)",90);
        preset_.addItem("Piano/Invisible Sustain (adapted)",91);
        preset_.addItem("Special/Add 34ms Look-Ahead (adapted)",92);
        preset_.addItem("Special/Limiting Snare in Middle (adapted)",93);
        preset_.addItem("Special/Love Me Tender (adapted)",94);
        preset_.addItem("Special/Mid Does Side (adapted)",95);
        preset_.addItem("Special/Mid Only Parallel (adapted)",96);
        preset_.addItem("Special/Parallel compression (adapted)",97);
        preset_.addItem("Special/Pump me to the radio (adapted)",98);
        preset_.addItem("Special/Pumper (adapted)",99);
        preset_.addItem("Special/Push that side (adapted)",100);
        preset_.addItem("Special/Side Does Mid (adapted)",101);
        preset_.addItem("Vocals/Agressive (adapted)",102);
        preset_.addItem("Vocals/Biting (adapted)",103);
        preset_.addItem("Vocals/Control (adapted)",104);
        preset_.addItem("Vocals/De-essing (adapted)",105);
        preset_.addItem("Vocals/De-essing Stereo Backing Vocals (adapted)",106);
        preset_.addItem("Vocals/Pro Voice Over (adapted)",107);
        preset_.addItem("Vocals/Punchy Vocals (adapted)",108);
        preset_.addItem("Vocals/Something For Nothing (adapted)",109);
        preset_.addItem("Vocals/Spoken Word Squeeze (adapted)",110);
        preset_.addItem("Vocals/Total Control (adapted)",111);
        preset_.addItem("Vocals/Upfront (adapted)",112);
        preset_.onChange=[this] { loadPreset(preset_.getSelectedId()); };
        addAndMakeVisible(preset_);
        preset_.setSelectedId(1,juce::dontSendNotification);

        snapshots_[0]=snapshot();
        snapshots_[1]=snapshots_[0];
        syncControls();
        setResizable(true,true);
        setResizeLimits(780,534,1880,1288);
        getConstrainer()->setFixedAspectRatio(1080.0/740.0);
        setSize(1080,740);
        startTimerHz(30);
    }

    ~Editor() override
    {
        stopTimer();
        setLookAndFeel(nullptr);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff161518));
        juce::Graphics::ScopedSaveState state(g);
        const float sc=scale();
        g.addTransform(juce::AffineTransform::scale(sc).translated(
            (getWidth()-1080.0f*sc)*0.5f,
            (getHeight()-740.0f*sc)*0.5f));

        // Full-bleed graphite surface, NO disconnected rounded control panels.
        g.setGradientFill(juce::ColourGradient(
            juce::Colour(0xff343035),540.0f,0.0f,
            juce::Colour(0xff19191d),540.0f,730.0f,false));
        g.fillRect(0,0,1080,740);
        g.setColour(juce::Colour(0xff111116)); g.fillRect(0,0,1080,50);
        g.setColour(juce::Colour(0xff403c3e)); g.drawHorizontalLine(50,0,1080);

        g.setColour(juce::Colour(0xffe7ba58));
        g.setFont(juce::Font(juce::FontOptions(28.0f,juce::Font::bold)));
        g.drawText("APEX",21,7,115,36,juce::Justification::centredLeft);
        APEX::Branding::EvoEyeStamp::paint(g,{18.0f,35.0f,30.0f,14.0f});
        g.setColour(juce::Colour(0xffe2d0a0));
        g.setFont(juce::Font(juce::FontOptions(24.0f,juce::Font::bold)));
        g.drawText("Precision C",129,8,220,34,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff787177));
        g.setFont(juce::Font(juce::FontOptions(10.0f)));
        g.drawText("BUBBLEGUM ENGINE",54,39,188,12,juce::Justification::left);

        paintScope(g);
        paintKnobLabels(g);
        paintMiniLabels(g);
        paintMeter(g);
        if(sidechainOpen_) paintSidechain(g);
        else
        {
            g.setColour(juce::Colour(0xff1a191d));
            g.fillRect(0,519,1080,185);
            g.setColour(juce::Colour(0xff615a59));
            g.setFont(juce::Font(juce::FontOptions(13.0f)));
            g.drawText("Detector controls hidden. Dynamics processing remains active.",
                       175,605,760,26,juce::Justification::centred);
        }
        paintFooter(g);
    }

    void resized() override
    {
        const std::array<juce::Rectangle<int>,6> mainBounds {{
            {77,315,106,106},{251,315,106,106},{578,315,106,106},
            {752,315,106,106},{926,325,65,69},{926,407,65,69}
        }};
        for(int i=0;i<6;++i)
        {
            const auto& b=mainBounds[static_cast<std::size_t>(i)];
            knobs_[static_cast<std::size_t>(i)].setBounds(rect(b.getX(),b.getY(),b.getWidth(),b.getHeight()));
        }
        const std::array<juce::Rectangle<int>,4> miniBounds {{
            {72,442,122,30},{241,442,122,30},{580,442,122,30},{749,442,122,30}
        }};
        for(int i=0;i<4;++i)
        {
            const auto& b=miniBounds[static_cast<std::size_t>(i)];
            minis_[static_cast<std::size_t>(i)].setBounds(rect(b.getX(),b.getY(),b.getWidth(),b.getHeight()));
        }
        toggles_[0].setBounds(rect(76,296,123,21));
        toggles_[1].setBounds(rect(753,296,128,21));
        toggles_[2].setBounds(rect(906,300,95,21));
        toggles_[3].setBounds(rect(980,708,93,25));

        scToggle_.setBounds(rect(447,489,189,25));
        for(int i=0;i<5;++i)
        {
            const std::array<juce::Rectangle<int>,5> utilityBounds {{
                {27,598,115,27},{27,656,115,27},{186,673,183,20},
                {749,673,121,20},{887,673,119,20}
            }};
            const auto& b=utilityBounds[static_cast<std::size_t>(i)];
            utilities_[static_cast<std::size_t>(i)].setBounds(
                rect(b.getX(),b.getY(),b.getWidth(),b.getHeight()));
            utilities_[static_cast<std::size_t>(i)].setVisible(sidechainOpen_||i>=3);
        }
        style_.setBounds(rect(407,365,128,30));
        triggerSource_.setBounds(rect(16,542,125,28));
        triggerSource_.setVisible(sidechainOpen_);
        // Style and Character belong to the center Dynamics control cluster,
        // not inside the detector EQ. Both remain usable if SC is collapsed.
        character_.setBounds(rect(407,420,128,29));
        charPrePost_.setBounds(rect(407,455,128,26));
        aB_.setBounds(rect(455,9,91,29));
        copy_.setBounds(rect(551,9,59,29));
        undo_.setBounds(rect(349,9,58,29));
        redo_.setBounds(rect(409,9,45,29));
        preset_.setBounds(rect(639,9,253,29));
        lookahead_.setBounds(rect(541,707,111,27));
        oversampling_.setBounds(rect(344,707,96,27));
        cleanTiming_.setBounds(rect(114,707,110,27));
        vocalCurve_.setBounds(rect(114,707,110,27));
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if(event.eventComponent==&scToggle_ && event.mods.isPopupMenu())
        {
            juce::PopupMenu menu;
            const bool ms=processor_.getC3Parameter(StereoMode)
                .getUnits()>0.5f;
            menu.addSectionHeader("STEREO COMPRESSION DOMAIN");
            menu.addItem(1,"L/R — independent channels",true,!ms);
            menu.addItem(2,"M/S — true Mid/Side domains",true,ms);
            juce::Component::SafePointer<Editor> safe(this);
            menu.showMenuAsync(juce::PopupMenu::Options()
                .withTargetComponent(&scToggle_),[safe](int id)
            {
                if(auto* e=safe.getComponent();e && (id==1||id==2))
                {
                    e->rememberUndo();
                    e->setDiscrete(StereoMode,id==2 ? 1 : 0);
                }
            });
            return;
        }
        if(!sidechainOpen_)return;
        const float x=(event.position.x-shiftX())/scale();
        const float y=(event.position.y-shiftY())/scale();
        if(y<539.0f||y>640.0f||x<173.0f||x>1010.0f) return;
        // Adversarial constraint: clicking an empty EQ region MUST NOT
        // unexpectedly move an arbitrary HP/LP point. Select an actual node.
        const int picked=closestDetectorNode(x,y,22.0f);
        if(picked<0)return;
        activeEqNode_=picked;
        rememberUndo();
        processor_.getC3Parameter(activeEqNode_).beginChangeGesture();
        if(activeEqNode_>=SC1Freq && activeEqNode_<=SC4Freq)
            processor_.getC3Parameter(activeEqNode_+1).beginChangeGesture();
        dragEqNode(x,y);
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if(activeEqNode_<0)return;
        dragEqNode((event.position.x-shiftX())/scale(),
                   (event.position.y-shiftY())/scale());
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        if(activeEqNode_>=0)
        {
            processor_.getC3Parameter(activeEqNode_).endChangeGesture();
            if(activeEqNode_>=SC1Freq && activeEqNode_<=SC4Freq)
                processor_.getC3Parameter(activeEqNode_+1).endChangeGesture();
            activeEqNode_=-1;
        }
    }
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override
    {
        if(!sidechainOpen_||wheel.deltaY==0.0f)return;
        const float x=(event.position.x-shiftX())/scale();
        const float y=(event.position.y-shiftY())/scale();
        const int picked=closestDetectorNode(x,y,21.0f);
        if(picked<SC1Freq||picked>SC4Freq)return;
        const int qIndex=picked+2;
        auto& param=processor_.getC3Parameter(qIndex);
        rememberUndo();
        const float value=param.getUnits();
        const float next=juce::jlimit(0.15f,18.0f,
                         value*std::pow(1.14f,wheel.deltaY*5.0f));
        param.beginChangeGesture();
        param.setValueNotifyingHost(param.toNormalised(next));
        param.endChangeGesture();
        selectedBell_=(picked-SC1Freq)/3;
        repaint(rect(155,519,851,183));
    }

private:
    static constexpr std::array<int,6> kKnobParams {{
        Threshold,Ratio,Attack,Release,Wet,DryGainDb
    }};
    static constexpr std::array<int,4> kMiniParams {{
        Knee,Range,Hold,Drive
    }};
    static constexpr std::array<int,5> kUtilityParams {{
        StereoLink,SidechainHP,SidechainLP,Input,Output
    }};
    static constexpr std::array<int,4> kToggleParams {{
        AutoThreshold,AutoRelease,AutoGain,Bypass
    }};

    float scale() const noexcept
    {
        return std::min(getWidth()/1080.0f,getHeight()/740.0f);
    }
    float shiftX() const noexcept {return (getWidth()-1080.0f*scale())*0.5f;}
    float shiftY() const noexcept {return (getHeight()-740.0f*scale())*0.5f;}
    juce::Rectangle<int> rect(int x,int y,int width,int height) const
    {
        return {juce::roundToInt(shiftX()+x*scale()),
                juce::roundToInt(shiftY()+y*scale()),
                juce::jmax(1,juce::roundToInt(width*scale())),
                juce::jmax(1,juce::roundToInt(height*scale()))};
    }
    void setupSlider(juce::Slider& slider,int index,bool main,bool linear=false)
    {
        auto& p=processor_.getC3Parameter(index);
        slider.setName(p.getName(80));
        slider.setTooltip(p.getName(80));
        slider.setSliderStyle(linear
            ? juce::Slider::LinearHorizontal : juce::Slider::RotaryVerticalDrag);
        slider.setRange(p.fromNormalised(0.0f),p.fromNormalised(1.0f),0.0);
        // Reference-workflow usability: attack spans 0.005..250 ms, while
        // release spans 5..3000 ms. A linear rotary mapping makes the first
        // tens of milliseconds nearly impossible to adjust accurately.
        // Skew only the on-screen slider position; host parameter values,
        // automation IDs and serialized normalized values remain unchanged.
        // This is particularly important on Legion Go / touchscreen.
        if(index==Attack)         slider.setSkewFactorFromMidPoint(10.0);
        else if(index==Release)   slider.setSkewFactorFromMidPoint(200.0);
        else if(index==SidechainHP)slider.setSkewFactorFromMidPoint(160.0);
        else if(index==SidechainLP)slider.setSkewFactorFromMidPoint(2600.0);
        // The previous real Windows screenshot showed 8-decimal floating-point
        // artifacts (19.99999924 ms, -18.0000000 dB), visually unlike a
        // professional compressor and impossible to scan at compact size.
        // Keep full DSP/automation precision while formatting ONLY GUI text.
        slider.setNumDecimalPlacesToDisplay(1);
        slider.textFromValueFunction=[this,index](double value)
        {
            if(index==DryGainDb && value<=-99.5) return juce::String("-inf dB");
            const int places=(index==Release) ? 0 : 1;
            return juce::String(value,places)
                + processor_.getC3Parameter(index).getLabel();
        };
        slider.valueFromTextFunction=[index](const juce::String& text)
        {
            if(index==DryGainDb
               && (text.containsIgnoreCase("inf") || text.trim()=="-100"))
                return -100.0;
            return text.trimStart().getDoubleValue();
        };
        if(main)
        {
            slider.setTextBoxStyle(juce::Slider::TextBoxBelow,false,92,20);
            slider.setColour(juce::Slider::textBoxBackgroundColourId,
                             juce::Colour(0xff262326));
            slider.setColour(juce::Slider::textBoxOutlineColourId,
                             juce::Colours::transparentBlack);
            slider.setColour(juce::Slider::textBoxTextColourId,
                             juce::Colour(0xfff3d685));
        }
        else slider.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        slider.setValue(p.getUnits(),juce::dontSendNotification);
        slider.setDoubleClickReturnValue(true,p.fromNormalised(p.getDefaultValue()));
        slider.onDragStart=[this,index] {
            rememberUndo();
            processor_.getC3Parameter(index).beginChangeGesture();
        };
        slider.onValueChange=[this,&slider,index] {
            auto& target=processor_.getC3Parameter(index);
            target.setValueNotifyingHost(target.toNormalised((float)slider.getValue()));
        };
        slider.onDragEnd=[this,index] { processor_.getC3Parameter(index).endChangeGesture(); };
        addAndMakeVisible(slider);
    }

    void paintScope(juce::Graphics& g)
    {
        // Main production-style level history, display at 50..490 with
        // current controls floating on the graph (as in manual p.6).
        const float top=53.0f,bottom=304.0f,left=20.0f,right=1007.0f;
        g.setGradientFill(juce::ColourGradient(
            juce::Colour(0xff29272c),left,top,
            juce::Colour(0xff1c1b20),left,bottom,false));
        g.fillRect(left,top,right-left,437.0f);
        g.setColour(juce::Colour(0xff3c383c));
        for(int db=0;db>=-60;db-=6)
        {
            float y=top+(0-db)/66.0f*(bottom-top);
            g.drawHorizontalLine(juce::roundToInt(y),left,right);
            g.setColour(juce::Colour(0xff797277));
            g.setFont(juce::Font(juce::FontOptions(10.0f)));
            g.drawText(juce::String(db),984,juce::roundToInt(y)-8,23,16,
                       juce::Justification::centredRight);
            g.setColour(juce::Colour(0xff38343a));
        }
        for(int i=1;i<=9;++i)
            g.drawVerticalLine((int)(left+i*(right-left)/10),top,bottom);

        // Underlay is based on actual DSP processed level history, not noise
        // waveforms invented for visual decoration.
        const auto count=processor_.meterHistoryCount();
        const auto frames=std::min<std::uint32_t>(
            count,(std::uint32_t)Processor::kMeterHistoryLength);
        juce::Path inPath,outPath,attenuationPath,boostPath;
        float lastX_=0.0f,lastAction_=0.0f;
        if(frames>1)
        {
            for(std::uint32_t i=0;i<frames;++i)
            {
                float in=-120.0f,out=-120.0f,gr=0.0f;
                processor_.meterHistoryFrame(count-frames+i,in,out,gr);
                const float x=left+(right-left)*i/(float)(frames-1);
                const auto levelY=[top,bottom](float db) {
                    return juce::jlimit(top,bottom,
                        top+(0.0f-db)/66.0f*(bottom-top));
                };
                const float iy=levelY(in),oy=levelY(out);
                // Signed gain-computer output: +dB reduction goes DOWN
                // (red); -dB reduction represents Upward BOOST (green).
                // Both are live DSP values, not a decorative waveform.
                // Zero must sit far enough from BOTH scope boundaries for
                // +36 dB attenuation and -24 dB upward boost. V15 used
                // y=125; -20 dB upward action was painted near y=73,
                // outside the screenshot's valid history inspection ROI.
                constexpr float actionZero=185.0f;
                const float gy=actionZero
                    +juce::jlimit(-24.0f,36.0f,gr)*2.6f;
                if(i==0)
                {
                    inPath.startNewSubPath(x,iy);
                    outPath.startNewSubPath(x,oy);
                }
                else
                {
                    inPath.lineTo(x,iy);
                    outPath.lineTo(x,oy);
                    if(std::abs(lastAction_)>0.025f || std::abs(gr)>0.025f)
                    {
                        const float lastY=actionZero
                            +juce::jlimit(-24.0f,36.0f,lastAction_)*2.6f;
                        const bool crossed=(lastAction_<0.0f&&gr>0.0f)
                            || (lastAction_>0.0f&&gr<0.0f);
                        if(crossed)
                        {
                            const float t=std::abs(lastAction_)
                                /(std::abs(lastAction_)+std::abs(gr));
                            const float atZero=lastX_+(x-lastX_)*t;
                            auto& before=lastAction_>0.0f
                                ? attenuationPath : boostPath;
                            auto& after=gr>0.0f ? attenuationPath : boostPath;
                            before.startNewSubPath(lastX_,lastY);
                            before.lineTo(atZero,actionZero);
                            after.startNewSubPath(atZero,actionZero);
                            after.lineTo(x,gy);
                        }
                        else
                        {
                            auto& path=(lastAction_>=0.0f&&gr>=0.0f)
                                ? attenuationPath : boostPath;
                            path.startNewSubPath(lastX_,lastY);
                            path.lineTo(x,gy);
                        }
                    }
                }
                lastX_=x;
                lastAction_=gr;
            }
            g.setColour(juce::Colour(0xff66666b).withAlpha(0.55f));
            g.strokePath(inPath,juce::PathStrokeType(1.4f));
            g.setColour(juce::Colour(0xffc4c2c2).withAlpha(0.87f));
            g.strokePath(outPath,juce::PathStrokeType(1.65f));
            g.setColour(juce::Colour(0xfff07171));
            g.strokePath(attenuationPath,juce::PathStrokeType(2.0f));
            g.setColour(juce::Colour(0xff77d6ab));
            g.strokePath(boostPath,juce::PathStrokeType(2.0f));
        }
        g.setColour(juce::Colour(0xff878188));
        g.setFont(juce::Font(juce::FontOptions(10.0f)));
        g.drawText("LIVE DSP   /   INPUT + OUTPUT   /   RED: DOWN   GREEN: UP",34,62,610,18,
                   juce::Justification::left);

        // V13: render the EXACT static gain-computer transfer expression
        // shared with actual DSP. Upward/TTM (approximate broadband), Vocal,
        // Vari-Mu and soft-knee styles must not draw a generic false curve.
        // Envelope history and Auto Threshold are dynamic, not depicted.
        Parameters graphParams;
        graphParams.thresholdDb=processor_.getC3Parameter(Threshold).getUnits();
        graphParams.ratio=processor_.getC3Parameter(Ratio).getUnits();
        graphParams.kneeDb=processor_.getC3Parameter(Knee).getUnits();
        graphParams.rangeDb=processor_.getC3Parameter(Range).getUnits();
        graphParams.style=static_cast<int>(std::lround(
            processor_.getC3Parameter(Style).getUnits()));
        juce::Path transfer;
        for(int i=0;i<=120;++i)
        {
            const float db=-60.0f+60.0f*i/120.0f;
            const double reduce=precisionStaticReductionDb(
                db,graphParams.thresholdDb,graphParams);
            const float x=28.0f+(520.0f*i/120.0f);
            const float y=bottom-(db-static_cast<float>(reduce)+60.0f)/60.0f*208.0f;
            if(i==0)transfer.startNewSubPath(x,y);
            else transfer.lineTo(x,y);
        }
        g.setColour(juce::Colour(0xffd0d74c).withAlpha(0.78f));
        g.strokePath(transfer,juce::PathStrokeType(1.7f));

        // Main control floor: one integrated surface, not a bank of cards.
        g.setGradientFill(juce::ColourGradient(
            juce::Colour(0x00201f23),20,306,
            juce::Colour(0xee201e23),20,490,false));
        g.fillRect(20,303,987,187);
        g.setColour(juce::Colour(0xff3d3639));
        g.drawHorizontalLine(485,20,1078);
    }

    void paintKnobLabels(juce::Graphics& g)
    {
        g.setColour(juce::Colour(0xffd6cbc0));
        g.setFont(juce::Font(juce::FontOptions(12.0f)));
        constexpr std::array<const char*,4> labels {{
            "THRESHOLD","RATIO","ATTACK","RELEASE"
        }};
        constexpr std::array<int,4> x {{68,242,569,746}};
        for(int i=0;i<4;++i)
            g.drawText(labels[static_cast<std::size_t>(i)],x[static_cast<std::size_t>(i)],
                       422,125,17,juce::Justification::centred);
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.drawText("STYLE",409,337,123,18,juce::Justification::centred);
        g.drawText("WET GAIN",910,394,91,16,juce::Justification::centred);
        g.drawText("DRY GAIN",913,473,95,16,juce::Justification::centred);
        g.setColour(juce::Colour(0xffe3c16a));
        g.setFont(juce::Font(juce::FontOptions(10.0f)));
        g.drawText("CHARACTER",416,403,113,14,juce::Justification::centred);
    }

    void paintMiniLabels(juce::Graphics& g)
    {
        g.setColour(juce::Colour(0xffa6a0a0));
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        constexpr std::array<const char*,4> labels {{
            "KNEE","RANGE","HOLD","DRIVE"
        }};
        constexpr std::array<int,4> xs {{73,243,582,752}};
        for(int i=0;i<4;++i)
        {
            const int p=kMiniParams[static_cast<std::size_t>(i)];
            const float val=processor_.getC3Parameter(p).getUnits();
            g.drawText(labels[static_cast<std::size_t>(i)]+
                       juce::String("   ")+juce::String(val,1),
                       xs[static_cast<std::size_t>(i)],475,125,15,
                       juce::Justification::centred);
        }
    }

    void paintMeter(juce::Graphics& g)
    {
        g.setColour(juce::Colour(0xff151418));g.fillRect(1010,51,70,438);
        const float output=processor_.outputLevel();
        const float signedAction=processor_.signedGainAction();
        const float level=juce::jlimit(0.0f,1.0f,(output+66.0f)/72.0f);
        const float reduction=juce::jlimit(0.0f,1.0f,std::abs(signedAction)/30.0f);
        g.setColour(juce::Colour(0xff4e494c));
        g.fillRect(1022,84,11,350);g.fillRect(1048,84,11,350);
        g.setColour(juce::Colour(0xffa5ac50));
        g.fillRect(1048.0f,84+350*(1-level),11.0f,350*level);
        // Center-zero meter: downward attenuation climbs in RED, upward
        // gain action fills below center in GREEN. In bypass this value
        // follows the DSP's smoothed wet activation back toward zero.
        constexpr float actionCenter=259.0f;
        const float actionExtent=175.0f*reduction;
        g.setColour(signedAction>=0.0f ? juce::Colour(0xffe77470)
                                       : juce::Colour(0xff77d6ab));
        g.fillRect(1022.0f,signedAction>=0.0f
            ? actionCenter-actionExtent : actionCenter,11.0f,actionExtent);
        g.setColour(juce::Colour(0xff8f878a));
        g.drawHorizontalLine(static_cast<int>(actionCenter),1020,1035);
        g.setColour(juce::Colour(0xffbcb2b3));
        g.setFont(juce::Font(juce::FontOptions(10.0f)));
        g.drawText(signedAction < -0.05f ? "UP" : "GR",1018,62,22,17,
                   juce::Justification::centred);
        g.drawText("OUT",1042,62,30,17,juce::Justification::centred);
        g.drawText(juce::String(signedAction < -0.05f ? "+" : "-")
                   +juce::String(std::abs(signedAction),1),
                   1010,444,36,18,juce::Justification::centred);
        g.drawText(juce::String(output,1),1044,444,32,18,juce::Justification::centred);
        g.drawText("dB",1032,462,22,16,juce::Justification::centred);
    }

    static float freqX(float frequency)
    {
        const float f=juce::jlimit(20.0f,20000.0f,frequency);
        return 178.0f+826.0f*(std::log(f/20.0f)/std::log(1000.0f));
    }
    static float freqAtX(float x)
    {
        return 20.0f*std::pow(1000.0f,juce::jlimit(0.0f,1.0f,(x-178)/826.0f));
    }
    // Complex z^-1 frequency response matches the *actual* RBJ detector
    // coefficients and existing one-pole HP/LP stages. GUI cannot substitute
    // an invented decorative EQ shape for these six real DSP filters.
    float detectorDbAt(float frequency) const
    {
        const double sampleRate=std::max(8000.0,processor_.getSampleRate());
        const double f=std::clamp((double)frequency,20.0,sampleRate*0.45);
        const double theta=6.283185307179586*f/sampleRate;
        const std::complex<double> z=std::polar(1.0,-theta);
        std::complex<double> response(1.0,0.0);
        const double hp=processor_.getC3Parameter(SidechainHP).getUnits();
        const double lp=processor_.getC3Parameter(SidechainLP).getUnits();
        if(hp>0.0)
        {
            const double c=std::exp(-6.283185307179586
                *std::min(hp,sampleRate*0.499)/sampleRate);
            response*=c*(1.0-z)/(1.0-c*z);
        }
        if(lp<19999.0)
        {
            const double c=std::exp(-6.283185307179586
                *std::min(lp,sampleRate*0.499)/sampleRate);
            response*=(1.0-c)/(1.0-c*z);
        }
        for(int band=0;band<4;++band)
        {
            const int start=SC1Freq+3*band;
            const double gain=processor_.getC3Parameter(start+1).getUnits();
            if(std::abs(gain)<1.0e-6)continue;
            const double center=std::clamp(
                (double)processor_.getC3Parameter(start).getUnits(),
                20.0,sampleRate*0.45);
            const double q=processor_.getC3Parameter(start+2).getUnits();
            const double w=6.283185307179586*center/sampleRate;
            const double cs=std::cos(w),a=std::pow(10.0,gain/40.0);
            const double alpha=std::sin(w)/(2.0*q);
            const double a0=1.0+alpha/a;
            const double b0=(1.0+alpha*a)/a0;
            const double b1=(-2.0*cs)/a0;
            const double b2=(1.0-alpha*a)/a0;
            const double a1=(-2.0*cs)/a0;
            const double a2=(1.0-alpha/a)/a0;
            response*=(b0+b1*z+b2*z*z)/(1.0+a1*z+a2*z*z);
        }
        return (float)(20.0*std::log10(std::max(1.0e-12,std::abs(response))));
    }
    float nodeY(int index) const
    {
        const float middle=589.0f;
        if(index>=SC1Freq&&index<=SC4Freq)
            return juce::jlimit(539.0f,639.0f,
                middle-processor_.getC3Parameter(index+1).getUnits()*2.6f);
        const float f=index==SidechainHP
            ? std::max(20.0f,processor_.getC3Parameter(index).getUnits())
            : processor_.getC3Parameter(index).getUnits();
        return juce::jlimit(539.0f,639.0f,
            middle-detectorDbAt(f)*2.8f);
    }
    int closestDetectorNode(float x,float y,float radius) const
    {
        constexpr std::array<int,6> params {{
            SidechainHP,SC1Freq,SC2Freq,SC3Freq,SC4Freq,SidechainLP
        }};
        int nearest=-1;
        float best=radius*radius;
        for(int idx:params)
        {
            float f=processor_.getC3Parameter(idx).getUnits();
            if(idx==SidechainHP&&f<=0.0f)f=20.0f;
            const float dx=x-freqX(f),dy=y-nodeY(idx);
            const float d=dx*dx+dy*dy;
            if(d<=best){best=d;nearest=idx;}
        }
        return nearest;
    }
    void dragEqNode(float x,float y)
    {
        if(activeEqNode_<0)return;
        float f=freqAtX(x);
        if(activeEqNode_==SidechainHP)
            f=juce::jlimit(0.0f,2000.0f,f);
        else if(activeEqNode_==SidechainLP)
            f=juce::jlimit(100.0f,20000.0f,f);
        auto& p=processor_.getC3Parameter(activeEqNode_);
        p.setValueNotifyingHost(p.toNormalised(f));
        if(activeEqNode_>=SC1Freq && activeEqNode_<=SC4Freq)
        {
            const int band=(activeEqNode_-SC1Freq)/3;
            selectedBell_=band;
            const float db=juce::jlimit(-18.0f,18.0f,
                (589.0f-y)/2.6f);
            auto& gain=processor_.getC3Parameter(activeEqNode_+1);
            gain.setValueNotifyingHost(gain.toNormalised(db));
        }
        else
        {
            for(int i=0;i<5;++i)
                if(kUtilityParams[static_cast<std::size_t>(i)]==activeEqNode_)
                    utilities_[static_cast<std::size_t>(i)].setValue(
                        f,juce::dontSendNotification);
        }
        repaint(rect(155,519,851,184));
    }

    void paintSidechain(juce::Graphics& g)
    {
        g.setColour(juce::Colour(0xff151419));g.fillRect(0,519,1080,184);
        g.setColour(juce::Colour(0xff4c474c));g.drawHorizontalLine(518,0,1080);
        g.drawVerticalLine(154,525,692);
        g.setColour(juce::Colour(0xff9b9291));
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.drawText("TRIGGER INPUT",20,521,130,17,juce::Justification::centred);
        g.drawText("STEREO LINK",20,575,130,18,juce::Justification::centred);
        g.drawText("HP FREQUENCY",20,631,130,17,juce::Justification::centred);
        // Controls sit BELOW the EQ frequency axis, never on top of the
        // response curve. These were overlapping the plot in V4 evidence.
        g.drawText("LOW PASS   " + juce::String(
            processor_.getC3Parameter(SidechainLP).getUnits(),0) + " Hz",
            185,653,185,17,juce::Justification::centred);
        g.drawText("INPUT   " + juce::String(
            processor_.getC3Parameter(Input).getUnits(),1) + " dB",
            747,653,126,17,juce::Justification::centred);
        g.drawText("OUTPUT   " + juce::String(
            processor_.getC3Parameter(Output).getUnits(),1) + " dB",
            884,653,124,17,juce::Justification::centred);

        const float top=539.0f,bottom=639.0f;
        g.setColour(juce::Colour(0xff343037));
        for(int i=0;i<=5;++i)
            g.drawHorizontalLine((int)(top+i*(bottom-top)/5),178,1005);
        constexpr std::array<float,4> freqs {{100.0f,1000.0f,10000.0f,20000.0f}};
        for(auto f:freqs)
        {
            float x=freqX(f);
            g.drawVerticalLine((int)x,top,bottom);
            g.setFont(juce::Font(juce::FontOptions(9.0f)));
            g.setColour(juce::Colour(0xff777074));
            g.drawText(juce::String((int)f)+" Hz",(int)x-35,641,70,15,
                       juce::Justification::centred);
            g.setColour(juce::Colour(0xff343037));
        }
        // Zero dB is the true center line. Gain boosts extend above it
        // and cuts below it. All six filters affect the live detector.
        constexpr float baseline=589.0f;
        g.setColour(juce::Colour(0xff565054));
        g.drawHorizontalLine((int)baseline,178,1005);
        juce::Path response;
        for(int i=0;i<=260;++i)
        {
            const float x=178.0f+i*826.0f/260.0f;
            const float f=freqAtX(x);
            const float db=detectorDbAt(f);
            const float y=juce::jlimit(top,bottom,baseline-db*2.6f);
            if(i==0)response.startNewSubPath(x,y);
            else response.lineTo(x,y);
        }
        g.setColour(juce::Colour(0xfff4bc4c));
        g.strokePath(response,juce::PathStrokeType(2.6f));

        // Genuine draggable high-pass, four parametric bells and low-pass.
        // Unlike a decorative Pro-Q clone, every circle is tied to real DSP.
        constexpr std::array<int,6> nodeParams {{
            SidechainHP,SC1Freq,SC2Freq,SC3Freq,SC4Freq,SidechainLP
        }};
        const std::array<juce::Colour,6> nodeColors {{
            juce::Colour(0xffd87983),juce::Colour(0xff71c884),
            juce::Colour(0xff65bed5),juce::Colour(0xffda83ce),
            juce::Colour(0xffe8ba60),juce::Colour(0xff8c9af0)
        }};
        for(int i=0;i<6;++i)
        {
            const int idx=nodeParams[static_cast<std::size_t>(i)];
            float f=processor_.getC3Parameter(idx).getUnits();
            if(idx==SidechainHP&&f<=0.0f)f=20.0f;
            const float x=freqX(f), y=nodeY(idx);
            const bool selected=i>=1&&i<=4&&(i-1)==selectedBell_;
            const float r=selected ? 8.5f : 7.0f;
            g.setColour(juce::Colour(0xff111116));
            g.fillEllipse(x-r-2,y-r-2,2*(r+2),2*(r+2));
            g.setColour(nodeColors[static_cast<std::size_t>(i)]);
            g.fillEllipse(x-r,y-r,2*r,2*r);
            g.setColour(juce::Colour(0xff19191d));
            g.setFont(juce::Font(juce::FontOptions(10.0f,juce::Font::bold)));
            g.drawText(i==0 ? "H" : i==5 ? "L" : juce::String(i),
                (int)(x-r),(int)(y-r), (int)(2*r),(int)(2*r),
                juce::Justification::centred);
        }
        const int selected=SC1Freq+3*selectedBell_;
        const auto freq=processor_.getC3Parameter(selected).getUnits();
        const auto gain=processor_.getC3Parameter(selected+1).getUnits();
        const auto q=processor_.getC3Parameter(selected+2).getUnits();
        g.setColour(juce::Colour(0xffc5b9a9));
        g.setFont(juce::Font(juce::FontOptions(10.0f)));
        g.setFont(juce::Font(juce::FontOptions(12.0f)));
        g.drawText("DETECTOR EQ   |   DRAG: FREQUENCY + GAIN   |   WHEEL: Q",
                   170,520,610,20,juce::Justification::centredLeft);
        g.drawText("BAND "+juce::String(selectedBell_+1)+"   "
                   +juce::String(freq,0)+" Hz    "
                   +juce::String(gain,1)+" dB    Q "
                   +juce::String(q,2),
                   397,674,340,20,juce::Justification::centred);
        const bool wantsExternal=processor_.getC3Parameter(ExternalSidechain).getUnits()>0.5f;
        g.setColour(wantsExternal
            ? (processor_.externalSidechainRouted()
                ? juce::Colour(0xff99daab) : juce::Colour(0xffffa369))
            : juce::Colour(0xffb0a3a6));
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.drawText(wantsExternal
            ? (processor_.externalSidechainRouted() ? "EXT ROUTED" : "EXT NOT ROUTED")
            : "INTERNAL",
            795,522,208,18,juce::Justification::centredRight);
    }

    void paintFooter(juce::Graphics& g)
    {
        g.setColour(juce::Colour(0xff111014)); g.fillRect(0,703,1080,37);
        g.setColour(juce::Colour(0xff3b353b));g.drawHorizontalLine(703,0,1080);
        g.setFont(juce::Font(juce::FontOptions(12.0f)));
        g.setColour(juce::Colour(0xffa59aa0));
        g.drawText(processor_.getC3Parameter(Style).getUnits()==10.f?"VOCAL CURVE":"CLEAN TIMING",16,710,98,21,juce::Justification::left);
        g.drawText("OVERSAMPLING",232,710,111,21,juce::Justification::left);
        g.drawText("LOOKAHEAD",453,710,87,21,juce::Justification::left);
        g.drawText(processor_.isLatencyModePendingStop()
            ? "STOP TO APPLY LATENCY CHANGE"
            : "PRECISION  /  APEX NATIVE",
            654,710,236,21,juce::Justification::right);
    }

    void setDiscrete(int idx,int value)
    {
        if(value<0)return;
        rememberUndo();
        auto& p=processor_.getC3Parameter(idx);
        p.beginChangeGesture();p.setValueNotifyingHost(p.toNormalised((float)value));p.endChangeGesture();
    }
    using Snapshot=std::array<float,ParameterCount>;
    Snapshot snapshot() const
    {
        Snapshot result{};
        for(int i=0;i<ParameterCount;++i)
            result[static_cast<std::size_t>(i)]=const_cast<Processor&>(processor_).getC3Parameter(i).getValue();
        return result;
    }
    void apply(const Snapshot& data)
    {
        for(int i=0;i<ParameterCount;++i)
        {
            auto& p=processor_.getC3Parameter(i);
            if(std::abs(p.getValue()-data[static_cast<std::size_t>(i)])<1.0e-7f)continue;
            p.beginChangeGesture();p.setValueNotifyingHost(data[static_cast<std::size_t>(i)]);
            p.endChangeGesture();
        }
        syncControls();repaint();
    }
    void rememberUndo() {undoState_=snapshot();hasUndo_=true;hasRedo_=false;}
    void swapAB()
    {
        snapshots_[activeSnapshot_]=snapshot();
        activeSnapshot_=1-activeSnapshot_;
        apply(snapshots_[activeSnapshot_]);
        aB_.setButtonText(activeSnapshot_==0?"A / B    A":"A / B    B");
    }
    void loadPreset(int id)
    {
        if(id<1)return;
        rememberUndo();
        auto data=snapshot();
        auto set=[&](int index,float v)
        {
            auto& p=processor_.getC3Parameter(index);
            data[static_cast<std::size_t>(index)]=p.toNormalised(v);
        };
        if(id==1) {set(Threshold,-18);set(Ratio,4);set(Attack,10);set(Release,120);
                   set(Knee,12);set(Hold,0);set(Style,0);}
        if(id==2) {set(Threshold,-22);set(Ratio,3);set(Attack,12);set(Release,100);
                   set(Knee,16);set(Style,10);}
        if(id==3) {set(Threshold,-16);set(Ratio,6);set(Attack,17);set(Release,80);
                   set(Knee,8);set(Style,3);}
        if(id==4) {set(Threshold,-10);set(Ratio,2);set(Attack,30);set(Release,200);
                   set(Knee,24);set(Style,12);}
        // Adapted reference settings: core controls only; unsupported routing/filter/mix settings retain defaults.
        if(id>=5 && id<=112) for(int j=0;j<ParameterCount;++j) data[static_cast<std::size_t>(j)]=processor_.getC3Parameter(j).getDefaultValue();
        if(id==5) { set(Threshold,-16);set(Ratio,4.4);set(Knee,6);set(Range,60);set(Attack,16);set(Release,22.7);set(Hold,4);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-16);set(Output,-1); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==6) { set(Threshold,-10);set(Ratio,3.2);set(Knee,36);set(Range,60);set(Attack,0.404);set(Release,32);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2.5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==7) { set(Threshold,-18);set(Ratio,4);set(Knee,0);set(Range,9);set(Attack,22);set(Release,18.5);set(Hold,15);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==8) { set(Threshold,-16);set(Ratio,2.2);set(Knee,72);set(Range,60);set(Attack,4.005);set(Release,18.5);set(Hold,43);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==9) { set(Threshold,-12);set(Ratio,4.5);set(Knee,1.5);set(Range,60);set(Attack,0.605);set(Release,115.6);set(Hold,32);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-16);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==10) { set(Threshold,-20);set(Ratio,2);set(Knee,6);set(Range,7.5);set(Attack,20);set(Release,16);set(Hold,4);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==11) { set(Threshold,-18);set(Ratio,1);set(Knee,24);set(Range,60);set(Attack,0.255);set(Release,209.2);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==12) { set(Threshold,-18);set(Ratio,4);set(Knee,18);set(Range,60);set(Attack,0.255);set(Release,209.2);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==13) { set(Threshold,-17);set(Ratio,18.82);set(Knee,24);set(Range,60);set(Attack,163.9);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,1.53);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==14) { set(Threshold,-11);set(Ratio,2);set(Knee,33);set(Range,3);set(Attack,1.835);set(Release,13.1);set(Hold,2.437);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1.2);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==15) { set(Threshold,-12);set(Ratio,10);set(Knee,24);set(Range,24);set(Attack,2.205);set(Release,215.1);set(Hold,42);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-3.5);set(DryGainDb,-9);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==16) { set(Threshold,-11);set(Ratio,3.4);set(Knee,72);set(Range,12);set(Attack,1.005);set(Release,607.6);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-3.2);set(DryGainDb,-3.8);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==17) { set(Threshold,-22);set(Ratio,1.7);set(Knee,12);set(Range,12);set(Attack,1.835);set(Release,51.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-0.5);set(DryGainDb,-7.5);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==18) { set(Threshold,-16.5);set(Ratio,10);set(Knee,0);set(Range,16);set(Attack,1.505);set(Release,27.7);set(Hold,1.597);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-8.5);set(DryGainDb,-3.5);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==19) { set(Threshold,-22);set(Ratio,8);set(Knee,9);set(Range,60);set(Attack,2.455);set(Release,41.1);set(Hold,98);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-4.5);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==20) { set(Threshold,-24);set(Ratio,1.8);set(Knee,3);set(Range,12);set(Attack,12);set(Release,20.7);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-10);set(DryGainDb,-3);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==21) { set(Threshold,-12);set(Ratio,1.24);set(Knee,72);set(Range,3);set(Attack,2.005);set(Release,67.9);set(Hold,4);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1.1);set(DryGainDb,-24);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==22) { set(Threshold,-36);set(Ratio,1.1);set(Knee,0);set(Range,60);set(Attack,0.105);set(Release,91.95);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,2.71);set(DryGainDb,-47.92);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==23) { set(Threshold,-30.07);set(Ratio,2.75);set(Knee,24);set(Range,60);set(Attack,63.3);set(Release,60.4);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,1.05);set(Wet,-0.59);set(DryGainDb,-7.81);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==24) { set(Threshold,-19.57);set(Ratio,8.58);set(Knee,4.01);set(Range,60);set(Attack,4.505);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1.23);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==25) { set(Threshold,-36);set(Ratio,10);set(Knee,24);set(Range,60);set(Attack,0.005);set(Release,762.7);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,16.5);set(DryGainDb,-47.92);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==26) { set(Threshold,-30);set(Ratio,10);set(Knee,12);set(Range,60);set(Attack,30);set(Release,259);set(Hold,3);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==27) { set(Threshold,-24);set(Ratio,10);set(Knee,18);set(Range,24);set(Attack,2.005);set(Release,358.6);set(Hold,10);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==28) { set(Threshold,-20.02);set(Ratio,17.69);set(Knee,0);set(Range,60);set(Attack,19.55);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2.17);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==29) { set(Threshold,-22);set(Ratio,3);set(Knee,12);set(Range,6);set(Attack,0.005);set(Release,22.7);set(Hold,50);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,3);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==30) { set(Threshold,-20);set(Ratio,1.8);set(Knee,48);set(Range,4.5);set(Attack,8.005);set(Release,448.2);set(Hold,10);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==31) { set(Threshold,-22);set(Ratio,6);set(Knee,3);set(Range,8);set(Attack,15);set(Release,39.88);set(Hold,14);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,2);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==32) { set(Threshold,-18);set(Ratio,12);set(Knee,2);set(Range,12);set(Attack,2.005);set(Release,9.3);set(Hold,40);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==33) { set(Threshold,-20.17);set(Ratio,40);set(Knee,0);set(Range,60);set(Attack,152.7);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,1.05);set(Wet,3.74);set(DryGainDb,4.65);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==34) { set(Threshold,-24);set(Ratio,3);set(Knee,0);set(Range,60);set(Attack,30);set(Release,49.9);set(Hold,2);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==35) { set(Threshold,-30);set(Ratio,1.3);set(Knee,24);set(Range,6);set(Attack,0.205);set(Release,49.9);set(Hold,20);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==36) { set(Threshold,-36);set(Ratio,10);set(Knee,24);set(Range,60);set(Attack,0.874);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,13.21);set(DryGainDb,-5.07);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==37) { set(Threshold,-28);set(Ratio,3.2);set(Knee,36);set(Range,12);set(Attack,14);set(Release,13.1);set(Hold,20);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,6.5);set(DryGainDb,-3);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==38) { set(Threshold,-30);set(Ratio,1.5);set(Knee,48);set(Range,60);set(Attack,1.005);set(Release,39.1);set(Hold,20);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,3);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==39) { set(Threshold,-36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,250);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-18.09);set(Wet,20.05);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==40) { set(Threshold,-20);set(Ratio,4);set(Knee,3);set(Range,12);set(Attack,0.103);set(Release,9.3);set(Hold,6.493);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==41) { set(Threshold,-18);set(Ratio,8.5);set(Knee,3.2);set(Range,9);set(Attack,0.206);set(Release,8);set(Hold,1.348);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2.5);set(DryGainDb,-18);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==42) { set(Threshold,-18);set(Ratio,6);set(Knee,22);set(Range,60);set(Attack,0.005);set(Release,99.64);set(Hold,3.204);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-12);set(Output,-1); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==43) { set(Threshold,-23);set(Ratio,2.4);set(Knee,7);set(Range,60);set(Attack,42);set(Release,27.7);set(Hold,8);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2);set(DryGainDb,-11);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==44) { set(Threshold,-16);set(Ratio,9);set(Knee,1);set(Range,60);set(Attack,0.706);set(Release,16);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1.2);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==45) { set(Threshold,-22);set(Ratio,12);set(Knee,2);set(Range,9);set(Attack,6.327);set(Release,34.5);set(Hold,6);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1.5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==46) { set(Threshold,-20);set(Ratio,2.5);set(Knee,23);set(Range,59.91);set(Attack,52);set(Release,48.84);set(Hold,2);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,2.5);set(DryGainDb,-6);set(Output,-2.5); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==47) { set(Threshold,-33.15);set(Ratio,40);set(Knee,0);set(Range,15.22);set(Attack,0.005);set(Release,26.8);set(Hold,59.12);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==48) { set(Threshold,-5.45);set(Ratio,2.75);set(Knee,24);set(Range,60);set(Attack,4.503);set(Release,41.26);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,24);set(Wet,-21.81);set(DryGainDb,-7.77);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==49) { set(Threshold,-13);set(Ratio,5);set(Knee,6);set(Range,8);set(Attack,32);set(Release,75.8);set(Hold,80);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==50) { set(Threshold,-13);set(Ratio,5);set(Knee,6);set(Range,8);set(Attack,32);set(Release,75.8);set(Hold,80);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==51) { set(Threshold,-12);set(Ratio,5);set(Knee,4.8);set(Range,8);set(Attack,8.005);set(Release,73.6);set(Hold,24);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==52) { set(Threshold,-12);set(Ratio,5.8);set(Knee,5);set(Range,8);set(Attack,14);set(Release,75.1);set(Hold,45);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==53) { set(Threshold,-20.08);set(Ratio,4);set(Knee,0);set(Range,60);set(Attack,15.23);set(Release,56.58);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-1.44);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==54) { set(Threshold,-14.63);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,0.105);set(Release,91.95);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,-1.44);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==55) { set(Threshold,-36);set(Ratio,20.62);set(Knee,24);set(Range,60);set(Attack,1.205);set(Release,244.4);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-24);set(Wet,20.65);set(DryGainDb,-7.61);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==56) { set(Threshold,-36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,0.258);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,-18.8);set(Wet,-5.6);set(DryGainDb,-2.19);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==57) { set(Threshold,-36);set(Ratio,20.13);set(Knee,24);set(Range,60);set(Attack,250);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,-12.05);set(Wet,-4.91);set(DryGainDb,-1.38);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==58) { set(Threshold,-3);set(Ratio,1.6);set(Knee,45);set(Range,4.5);set(Attack,12);set(Release,5);set(Hold,0.1);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,1.5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==59) { set(Threshold,-28);set(Ratio,2);set(Knee,0.5);set(Range,6);set(Attack,72);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-7.5);set(DryGainDb,-2.5);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==60) { set(Threshold,-24);set(Ratio,4);set(Knee,0.2);set(Range,6);set(Attack,58);set(Release,10);set(Hold,0.697);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-7.5);set(DryGainDb,-2.5);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==61) { set(Threshold,-36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,250);set(Release,91.95);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-12.85);set(Wet,-0.9);set(DryGainDb,-1.69);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==62) { set(Threshold,-26.3);set(Ratio,1.08);set(Knee,24);set(Range,60);set(Attack,151);set(Release,5);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,1.61);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==63) { set(Threshold,-22.92);set(Ratio,2);set(Knee,24);set(Range,60);set(Attack,0.126);set(Release,72.8);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,0);set(Wet,2.1);set(DryGainDb,-9.86);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==64) { set(Threshold,-6);set(Ratio,1.18);set(Knee,72);set(Range,60);set(Attack,0.205);set(Release,86.1);set(Hold,0.5);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==65) { set(Threshold,-10.04);set(Ratio,40);set(Knee,0);set(Range,60);set(Attack,0.005);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,1.75);set(DryGainDb,-47.92);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==66) { set(Threshold,-9);set(Ratio,1.75);set(Knee,26);set(Range,3);set(Attack,16);set(Release,89.68);set(Hold,0.138);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0.75);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==67) { set(Threshold,-9.82);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,40.94);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,1.85);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==68) { set(Threshold,-22.51);set(Ratio,1.4);set(Knee,24);set(Range,60);set(Attack,3.017);set(Release,420.5);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,2.9);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==69) { set(Threshold,0);set(Ratio,3.5);set(Knee,72);set(Range,6);set(Attack,2.005);set(Release,5);set(Hold,26);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-5.5);set(DryGainDb,-6);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==70) { set(Threshold,-36);set(Ratio,7.53);set(Knee,24);set(Range,60);set(Attack,3.017);set(Release,229.5);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-13.12);set(Wet,-3.61);set(DryGainDb,-0.27);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==71) { set(Threshold,-36);set(Ratio,17.51);set(Knee,24);set(Range,60);set(Attack,0.005);set(Release,387);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-14.08);set(Wet,2.84);set(DryGainDb,-1.13);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==72) { set(Threshold,-36);set(Ratio,4);set(Knee,24);set(Range,60);set(Attack,3.017);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,-8.43);set(Wet,-10.4);set(DryGainDb,-0.84);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==73) { set(Threshold,-19.13);set(Ratio,23.99);set(Knee,24);set(Range,60);set(Attack,140.5);set(Release,41.26);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-5.23);set(Wet,-2.3);set(DryGainDb,-1.67);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==74) { set(Threshold,-6);set(Ratio,1.09);set(Knee,72);set(Range,60);set(Attack,3.005);set(Release,5.9);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==75) { set(Threshold,-21.74);set(Ratio,4.27);set(Knee,24);set(Range,60);set(Attack,5.16);set(Release,13.7);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==76) { set(Threshold,-15);set(Ratio,1.85);set(Knee,24);set(Range,1.75);set(Attack,120);set(Release,26.6);set(Hold,8);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-2.2);set(DryGainDb,-7.5);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==77) { set(Threshold,-36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,250);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-10.65);set(Wet,3.61);set(DryGainDb,-1.33);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==78) { set(Threshold,-15.36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,0.105);set(Release,5.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2.77);set(DryGainDb,-14.45);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==79) { set(Threshold,-15.36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,3.017);set(Release,5.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2.07);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==80) { set(Threshold,-28.84);set(Ratio,2.29);set(Knee,24);set(Range,60);set(Attack,0.126);set(Release,79.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,0);set(Wet,9.6);set(DryGainDb,-9.86);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==81) { set(Threshold,-28.84);set(Ratio,2.29);set(Knee,24);set(Range,60);set(Attack,3.038);set(Release,79.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,0);set(Wet,9.6);set(DryGainDb,-9.86);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==82) { set(Threshold,-36);set(Ratio,8);set(Knee,24);set(Range,60);set(Attack,191.9);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-16.47);set(Wet,17.65);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==83) { set(Threshold,-22);set(Ratio,1.45);set(Knee,9);set(Range,60);set(Attack,50);set(Release,10);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,1.5);set(DryGainDb,-25);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==84) { set(Threshold,-15);set(Ratio,10);set(Knee,12);set(Range,6);set(Attack,1.005);set(Release,209.2);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-3);set(DryGainDb,-6);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==85) { set(Threshold,-14);set(Ratio,10);set(Knee,12);set(Range,12);set(Attack,0.502);set(Release,99.66);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-6);set(DryGainDb,-6);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==86) { set(Threshold,-6);set(Ratio,3);set(Knee,42);set(Range,4.5);set(Attack,6.005);set(Release,60.1);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-12);set(DryGainDb,-3);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Pumping")) set(Style,j); }
        if(id==87) { set(Threshold,-12);set(Ratio,10);set(Knee,24);set(Range,4.5);set(Attack,9.005);set(Release,48.3);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-1.75);set(DryGainDb,-8);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==88) { set(Threshold,-15.6);set(Ratio,1.32);set(Knee,3);set(Range,60);set(Attack,60);set(Release,17.3);set(Hold,1.1);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0.2);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Punch")) set(Style,j); }
        if(id==89) { set(Threshold,-16);set(Ratio,6);set(Knee,1);set(Range,7.5);set(Attack,30);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-1);set(DryGainDb,-6.5);set(Output,-0.5); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==90) { set(Threshold,-14);set(Ratio,10);set(Knee,0.95);set(Range,5);set(Attack,14);set(Release,13.1);set(Hold,4.501);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-13);set(Output,-0.5); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==91) { set(Threshold,-22);set(Ratio,1.4);set(Knee,12);set(Range,60);set(Attack,2.005);set(Release,5);set(Hold,1.252);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,1.5);set(DryGainDb,-14);set(Output,-1); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==92) { set(Threshold,-36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,161.2);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,-11.43);set(Wet,11.11);set(DryGainDb,-6.71);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==93) { set(Threshold,-12.56);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,0.005);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,1.45);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==94) { set(Threshold,-15.8);set(Ratio,29.33);set(Knee,24);set(Range,60);set(Attack,7.096);set(Release,176.3);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,24);set(Wet,-7.5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==95) { set(Threshold,-19.57);set(Ratio,40);set(Knee,0);set(Range,60);set(Attack,3.017);set(Release,27.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,1.05);set(Wet,4.85);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==96) { set(Threshold,-30.31);set(Ratio,6);set(Knee,0);set(Range,60);set(Attack,14.47);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,0);set(Wet,0.5);set(DryGainDb,-2.17);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==97) { set(Threshold,-36);set(Ratio,10);set(Knee,24);set(Range,60);set(Attack,0.874);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,13.21);set(DryGainDb,-5.07);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==98) { set(Threshold,-15.36);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,0.005);set(Release,5.5);set(Hold,0);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,2.07);set(DryGainDb,-8.32);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==99) { set(Threshold,-22.86);set(Ratio,7.44);set(Knee,0);set(Range,60);set(Attack,0.339);set(Release,125.2);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,7.35);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==100) { set(Threshold,-31.62);set(Ratio,10);set(Knee,24);set(Range,60);set(Attack,4.493);set(Release,328.3);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,0);set(Wet,0.63);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Clean")) set(Style,j); }
        if(id==101) { set(Threshold,-28.38);set(Ratio,7.28);set(Knee,0);set(Range,60);set(Attack,3.017);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,0);set(Wet,2.84);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==102) { set(Threshold,-5.19);set(Ratio,40);set(Knee,24);set(Range,60);set(Attack,23.42);set(Release,101.1);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,12.23);set(Wet,-13.97);set(DryGainDb,-6.97);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==103) { set(Threshold,-11.63);set(Ratio,6);set(Knee,0);set(Range,60);set(Attack,3.017);set(Release,41.26);set(Hold,0);set(AutoRelease,0);set(AutoGain,0);set(Input,15.2);set(Wet,-14.47);set(DryGainDb,-7.81);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==104) { set(Threshold,-4.09);set(Ratio,4);set(Knee,24);set(Range,60);set(Attack,0.005);set(Release,193);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,7.3);set(Wet,-4.5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Classic")) set(Style,j); }
        if(id==105) { set(Threshold,-36);set(Ratio,2.75);set(Knee,24);set(Range,60);set(Attack,3.017);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,0.19);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==106) { set(Threshold,-36);set(Ratio,2.75);set(Knee,24);set(Range,60);set(Attack,3.017);set(Release,5);set(Hold,0);set(AutoRelease,1);set(AutoGain,0);set(Input,-3.09);set(Wet,3.64);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==107) { set(Threshold,-21);set(Ratio,2.1);set(Knee,16);set(Range,59.63);set(Attack,2.005);set(Release,9.3);set(Hold,0.037);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-12);set(Output,-1); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Mastering")) set(Style,j); }
        if(id==108) { set(Threshold,-18);set(Ratio,3.8);set(Knee,5);set(Range,59.63);set(Attack,3.005);set(Release,41.87);set(Hold,16);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,-1);set(DryGainDb,-16);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Bus")) set(Style,j); }
        if(id==109) { set(Threshold,-18);set(Ratio,3.73);set(Knee,31.03);set(Range,8);set(Attack,19.46);set(Release,53.7);set(Hold,8);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,5);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==110) { set(Threshold,-23.96);set(Ratio,2.75);set(Knee,24);set(Range,60);set(Attack,17.24);set(Release,42.89);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-23.77);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Opto")) set(Style,j); }
        if(id==111) { set(Threshold,-15);set(Ratio,1.2);set(Knee,9);set(Range,12);set(Attack,2.005);set(Release,41.1);set(Hold,5);set(AutoRelease,1);set(AutoGain,1);set(Input,0);set(Wet,-2);set(DryGainDb,-12);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        if(id==112) { set(Threshold,-12);set(Ratio,4);set(Knee,18);set(Range,60);set(Attack,0.005);set(Release,54.82);set(Hold,0);set(AutoRelease,0);set(AutoGain,1);set(Input,0);set(Wet,0);set(DryGainDb,-100);set(Output,0); for(int j=0;j<14;++j) if(juce::String(kStyleNames[static_cast<std::size_t>(j)]).equalsIgnoreCase("Vocal")) set(Style,j); }
        apply(data);
    }
    void refreshToggleColours()
    {
        for(int i=0;i<4;++i)
        {
            auto& b=toggles_[static_cast<std::size_t>(i)];
            const bool on=processor_.getC3Parameter(kToggleParams[static_cast<std::size_t>(i)]).getUnits()>=0.5f;
            b.setColour(juce::TextButton::buttonColourId,
                        on ? juce::Colour(0xff706039) : juce::Colour(0xff29262a));
            b.setColour(juce::TextButton::textColourOffId,
                        on ? juce::Colour(0xffffda7a) : juce::Colour(0xffb6adb0));
        }
    }
    void updateCharacterRouting()
    {
        const bool pre=processor_.getC3Parameter(CharacterPre).getUnits() >= 0.5f;
        charPrePost_.setButtonText(pre ? "CHARACTER   PRE" : "CHARACTER   POST");
        charPrePost_.setColour(juce::TextButton::buttonColourId,
            pre ? juce::Colour(0xff564425) : juce::Colour(0xff302a30));
        charPrePost_.setColour(juce::TextButton::textColourOffId,
            pre ? juce::Colour(0xffffd169) : juce::Colour(0xffd2b879));
    }
    void syncControls()
    {
        for(int i=0;i<6;++i)
            knobs_[static_cast<std::size_t>(i)].setValue(
                processor_.getC3Parameter(kKnobParams[static_cast<std::size_t>(i)]).getUnits(),
                juce::dontSendNotification);
        for(int i=0;i<4;++i)
            minis_[static_cast<std::size_t>(i)].setValue(
                processor_.getC3Parameter(kMiniParams[static_cast<std::size_t>(i)]).getUnits(),
                juce::dontSendNotification);
        for(int i=0;i<5;++i)
            utilities_[static_cast<std::size_t>(i)].setValue(
                processor_.getC3Parameter(kUtilityParams[static_cast<std::size_t>(i)]).getUnits(),
                juce::dontSendNotification);
        style_.setSelectedId(1+(int)std::lround(processor_.getC3Parameter(Style).getUnits()),
                             juce::dontSendNotification);
        character_.setSelectedId(1+(int)std::lround(processor_.getC3Parameter(Character).getUnits()),
                                 juce::dontSendNotification);
        triggerSource_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(ExternalSidechain).getUnits()),
            juce::dontSendNotification);
        lookahead_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(LookaheadMode).getUnits()),
            juce::dontSendNotification);
        oversampling_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(Oversampling2x).getUnits()),
            juce::dontSendNotification);
        cleanTiming_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(CleanTimingRefined).getUnits()),
            juce::dontSendNotification);
        vocalCurve_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(VocalCurveRefined).getUnits()),
            juce::dontSendNotification);
        const bool vocalStyle=processor_.getC3Parameter(Style).getUnits()==10.f;
        cleanTiming_.setVisible(!vocalStyle);
        vocalCurve_.setVisible(vocalStyle);
        refreshToggleColours();
        updateCharacterRouting();
    }
    void timerCallback() override
    {
        for(int i=0;i<6;++i)
            if(!knobs_[static_cast<std::size_t>(i)].isMouseButtonDown())
                knobs_[static_cast<std::size_t>(i)].setValue(
                    processor_.getC3Parameter(kKnobParams[static_cast<std::size_t>(i)]).getUnits(),
                    juce::dontSendNotification);
        for(int i=0;i<4;++i)
            if(!minis_[static_cast<std::size_t>(i)].isMouseButtonDown())
                minis_[static_cast<std::size_t>(i)].setValue(
                    processor_.getC3Parameter(kMiniParams[static_cast<std::size_t>(i)]).getUnits(),
                    juce::dontSendNotification);
        for(int i=0;i<5;++i)
            if(!utilities_[static_cast<std::size_t>(i)].isMouseButtonDown())
                utilities_[static_cast<std::size_t>(i)].setValue(
                    processor_.getC3Parameter(kUtilityParams[static_cast<std::size_t>(i)]).getUnits(),
                    juce::dontSendNotification);
        style_.setSelectedId(1+(int)std::lround(processor_.getC3Parameter(Style).getUnits()),
                             juce::dontSendNotification);
        character_.setSelectedId(1+(int)std::lround(processor_.getC3Parameter(Character).getUnits()),
                                 juce::dontSendNotification);
        triggerSource_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(ExternalSidechain).getUnits()),
            juce::dontSendNotification);
        lookahead_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(LookaheadMode).getUnits()),
            juce::dontSendNotification);
        oversampling_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(Oversampling2x).getUnits()),
            juce::dontSendNotification);
        cleanTiming_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(CleanTimingRefined).getUnits()),
            juce::dontSendNotification);
        vocalCurve_.setSelectedId(1+(int)std::lround(
            processor_.getC3Parameter(VocalCurveRefined).getUnits()),
            juce::dontSendNotification);
        const bool vocalStyle=processor_.getC3Parameter(Style).getUnits()==10.f;
        cleanTiming_.setVisible(!vocalStyle);
        vocalCurve_.setVisible(vocalStyle);
        refreshToggleColours();
        updateCharacterRouting();
        repaint();
    }

    Processor& processor_;
    PrecisionLookAndFeel lookAndFeel_;
    std::array<juce::Slider,6> knobs_{};
    std::array<juce::Slider,4> minis_{};
    std::array<juce::Slider,5> utilities_{};
    std::array<juce::TextButton,4> toggles_{};
    juce::TextButton scToggle_,aB_,copy_,undo_,redo_,charPrePost_;
    juce::ComboBox style_,character_,preset_,triggerSource_,lookahead_,oversampling_,cleanTiming_,vocalCurve_;
    std::array<Snapshot,2> snapshots_{};
    Snapshot undoState_{},redoState_{};
    bool hasUndo_=false,hasRedo_=false;
    int activeSnapshot_=0,activeEqNode_=-1,selectedBell_=1;
    bool sidechainOpen_=true;
};

inline juce::AudioProcessorEditor* Processor::createEditor()
{
    return new Editor(*this);
}
} // namespace APEX::PrecisionC3
