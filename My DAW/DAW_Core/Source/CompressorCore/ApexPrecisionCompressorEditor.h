#pragma once
#include "../UICore/GraphicsQuality.h"
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include "../CommandCore/PluginEditScope.h"
#include "../BubblegumKnobCore/NativeParameterSlider.h"
// APEX Precision C. Original JUCE hierarchy informed by published dynamics
// workflows (NOT FabFilter artwork/source). Real host controls, true DSP
// input/output history, and signed downward/upward gain-action metering.
#include <JuceHeader.h>
#include "../PluginHostCore/ApexEvoEyeStamp.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <complex>
#include "PrecisionCLayout.h"
#include "../UICore/ApexSelectionSheet.h"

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
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::dial(g,cx,cy,radius,start+.07f,end-.07f,pos,gold);
        }
        else
        {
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
        }
        juce::ignoreUnused(s);
    }

    juce::Font getLabelFont(juce::Label& label) override
    {
        if(dynamic_cast<juce::Slider*>(label.getParentComponent())!=nullptr)
            return juce::Font(juce::FontOptions(12.0f));
        return juce::LookAndFeel_V4::getLabelFont(label);
    }
    juce::Font getTextButtonFont(juce::TextButton&,int height) override
    { return juce::Font(juce::FontOptions(height<=18?9.0f:12.0f)); }

    juce::Slider::SliderLayout getSliderLayout(juce::Slider& s) override
    {
        auto layout=juce::LookAndFeel_V4::getSliderLayout(s);
        if(s.getTextBoxPosition()==juce::Slider::TextBoxRight
            && s.getSliderStyle()==juce::Slider::RotaryVerticalDrag)
        {
            layout.textBoxBounds.setY(6);
            layout.textBoxBounds.setHeight(18);
        }
        return layout;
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
    class Canvas final : public juce::Component
    {
    public:
        explicit Canvas(Editor& owner) : owner_(owner) { setOpaque(true); }
        void paint(juce::Graphics& g) override { owner_.paintSurface(g); }
        void mouseDown(const juce::MouseEvent& e) override { owner_.mouseDown(e); }
        void mouseDrag(const juce::MouseEvent& e) override { owner_.mouseDrag(e); }
        void mouseUp(const juce::MouseEvent& e) override { owner_.mouseUp(e); }
        void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& w) override
        { if(!owner_.handleDetectorWheel(e,w)) juce::Component::mouseWheelMove(e,w); }
    private:
        Editor& owner_;
    };
public:
    explicit Editor(Processor& processor)
        : juce::AudioProcessorEditor(&processor), processor_(processor)
    {
        setOpaque(true);
        setLookAndFeel(&lookAndFeel_);
        for (int i=0;i<(int)kKnobParams.size();++i)
        {
            const int idx=kKnobParams[static_cast<std::size_t>(i)];
            auto& knob=knobs_[static_cast<std::size_t>(i)];
            setupSlider(knob,idx,true);
        }
        for(int i=0;i<(int)kMiniParams.size();++i)
            setupSlider(minis_[static_cast<std::size_t>(i)],
                        kMiniParams[static_cast<std::size_t>(i)],false,true);
        for(int i=0;i<(int)kUtilityParams.size();++i)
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
        canvas_.addAndMakeVisible(style_);
        constexpr std::array<const char*,4> characters {"Off","Tube","Diode","Bright"};
        for (int i=0;i<4;++i) character_.addItem(characters[i],i+1);
        character_.onChange=[this] { setDiscrete(Character,character_.getSelectedId()-1); };
        canvas_.addAndMakeVisible(character_);

        triggerSource_.addItem("Internal",1);
        triggerSource_.addItem("External",2);
        triggerSource_.setTooltip("Trigger from main input or host-routed external sidechain");
        triggerSource_.onChange=[this] {
            setDiscrete(ExternalSidechain,triggerSource_.getSelectedId()-1);
        };
        canvas_.addAndMakeVisible(triggerSource_);

        constexpr std::array<const char*,6> aheadChoices {
            "Off","1 ms","2 ms","5 ms","10 ms","20 ms"
        };
        for(int i=0;i<6;++i)
            lookahead_.addItem(aheadChoices[static_cast<std::size_t>(i)],i+1);
        lookahead_.setTooltip("Feed-forward lookahead. With transport timing available, changes are queued until STOP and host PDC acknowledgment.");
        lookahead_.onChange=[this] {
            setDiscrete(LookaheadMode,lookahead_.getSelectedId()-1);
        };
        canvas_.addAndMakeVisible(lookahead_);

        oversampling_.addItem("Off",1);
        oversampling_.addItem("2x",2);
        oversampling_.setTooltip("Real 2x bandlimited character (+48 samples). With host transport info, switching during PLAY waits for STOP and PDC acknowledgment.");
        oversampling_.onChange=[this] {
            setDiscrete(Oversampling2x,oversampling_.getSelectedId()-1);
        };
        canvas_.addAndMakeVisible(oversampling_);
        cleanTiming_.setName("CLEAN TIMING");
        cleanTiming_.addItem("Legacy",1);
        cleanTiming_.addItem("Refined",2);
        cleanTiming_.setTooltip("Opt-in Clean timing: calibrated attack/release; nominal threshold unchanged. Active only for manual Clean with Character Off.");
        cleanTiming_.onChange=[this] {
            setDiscrete(CleanTimingRefined,cleanTiming_.getSelectedId()-1);
        };
        canvas_.addAndMakeVisible(cleanTiming_);
        vocalCurve_.setName("VOCAL CURVE");
        vocalCurve_.addItem("Legacy",1);
        vocalCurve_.addItem("Refined",2);
        vocalCurve_.setTooltip("Opt-in progressive Vocal curve. Active only for manual Vocal with Character Off.");
        vocalCurve_.onChange=[this] {
            setDiscrete(VocalCurveRefined,vocalCurve_.getSelectedId()-1);
        };
        canvas_.addAndMakeVisible(vocalCurve_);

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
        canvas_.addAndMakeVisible(charPrePost_);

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
            canvas_.addAndMakeVisible(b);
        }

        scToggle_.setName("C3 SIDECHAIN PANEL");
        scToggle_.setButtonText("SIDE CHAIN   +");
        scToggle_.setTooltip("Open/close detector EQ. Right-click for"
                             " TRUE L/R or Mid/Side stereo processing."); 
        scToggle_.addMouseListener(this,false);
        scToggle_.onClick=[this] {
            sidechainOpen_=!sidechainOpen_;
            if(sidechainOpen_) {detailsOpen_=false;detailsToggle_.setButtonText("DETAILS   +");}
            scToggle_.setButtonText(sidechainOpen_ ? "SIDE CHAIN   -" : "SIDE CHAIN   +");
            resized(); repaint();
        };
        canvas_.addAndMakeVisible(scToggle_);
        sidechainOpen_=false;
        detailsToggle_.setButtonText("DETAILS   +");
        detailsToggle_.onClick=[this] {
            detailsOpen_=!detailsOpen_;
            if(detailsOpen_) {sidechainOpen_=false;scToggle_.setButtonText("SIDE CHAIN   +");}
            detailsToggle_.setButtonText(detailsOpen_?"DETAILS   -":"DETAILS   +");
            resized();
        };
        canvas_.addAndMakeVisible(detailsToggle_);

        aB_.setName("C3 A/B");
        aB_.setButtonText("A / B    A");
        aB_.setTooltip("Switch between two editable compressor snapshots");
        aB_.onClick=[this] { swapAB(); };
        canvas_.addAndMakeVisible(aB_);
        copy_.setName("C3 COPY");
        copy_.setButtonText("COPY");
        copy_.setTooltip("Copy current A/B state into the other slot");
        copy_.onClick=[this] { snapshots_[1-activeSnapshot_]=snapshot(); };
        canvas_.addAndMakeVisible(copy_);
        undo_.setName("C3 UNDO");
        undo_.setButtonText("UNDO");
        undo_.setTooltip("Undo the most recent panel parameter gesture");
        undo_.onClick=[this] { if(hasUndo_) { auto now=snapshot(); apply(undoState_);
            redoState_=now;hasRedo_=true;hasUndo_=false; } };
        canvas_.addAndMakeVisible(undo_);
        redo_.setName("C3 REDO");
        redo_.setButtonText("REDO");
        redo_.onClick=[this] { if(hasRedo_) { undoState_=snapshot();apply(redoState_);
            hasUndo_=true;hasRedo_=false; } };
        canvas_.addAndMakeVisible(redo_);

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
        canvas_.addAndMakeVisible(preset_);
        preset_.setSelectedId(1,juce::dontSendNotification);

        domain_.addItem("L/R stereo",1);
        domain_.addItem("Mid / Side",2);
        domain_.setName("Stereo compression domain");
        domain_.onChange=[this] { setDiscrete(StereoMode,domain_.getSelectedId()-1); };
        canvas_.addAndMakeVisible(domain_);
        eqQ_.setName("Selected detector band Q");
        eqQ_.setSliderStyle(juce::Slider::LinearHorizontal);
        eqQ_.setRange(0.15,18.0,0.01);
        eqQ_.setSkewFactorFromMidPoint(1.0);
        eqQ_.setTextBoxStyle(juce::Slider::TextBoxRight,false,52,24);
        eqQ_.setViewportIgnoreDragFlag(true);
        eqQ_.onDragStart=[this] {
            rememberUndo(); qGesture_=SC1Q+3*selectedBell_;
            processor_.getC3Parameter(qGesture_).beginChangeGesture();
        };
        eqQ_.onValueChange=[this] {
            auto& p=processor_.getC3Parameter(qGesture_>=0?qGesture_:SC1Q+3*selectedBell_);
            p.setValueNotifyingHost(p.toNormalised((float)eqQ_.getValue()));
        };
        eqQ_.onDragEnd=[this] {
            if(qGesture_>=0) processor_.getC3Parameter(qGesture_).endChangeGesture();
            qGesture_=-1;
        };
        canvas_.addAndMakeVisible(eqQ_);
        viewport_.setViewedComponent(&canvas_,false);
        viewport_.setScrollBarsShown(true,false);
        viewport_.setScrollBarThickness(6);
        viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId,juce::Colour(0xff765497));
        viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
        addAndMakeVisible(viewport_);
        snapshots_[0]=snapshot();
        snapshots_[1]=snapshots_[0];
        syncControls();
        setResizable(true,true);
        setResizeLimits(300,300,2400,1800);
        setSize(1080,700);
        startTimerHz(30);
    }

    // Explicit offline QA entrypoint: renders the real JUCE editor, without
    // opening an audio device, scanning plugins or loading a user's session.
    static bool writeDiagnosticFrames(const juce::File& folder)
    {
        if(folder.createDirectory().failed()) return false;
        Processor processor;
        processor.setRateAndBufferSizeDetails(48000.0,256);
        processor.prepareToPlay(48000.0,256);
        juce::AudioBuffer<float> audio(2,256);juce::MidiBuffer midi;
        for(int block=0;block<110;++block)
        {
            for(int ch=0;ch<2;++ch) for(int i=0;i<256;++i)
                audio.setSample(ch,i,0.55f*std::sin((float)(block*256+i)*0.0576f));
            processor.processBlock(audio,midi);
        }
        Editor editor(processor);
        const auto before=editor.snapshot();
        const std::array<juce::Point<int>,4> sizes{{{1080,700},{350,680},{740,340},{820,1180}}};
        const std::array<const char*,4> names{{"desktop","portrait","landscape-small","desktop-narrow"}};
        juce::String report;
        for(std::size_t n=0;n<sizes.size();++n) for(int state=0;state<3;++state)
        {
            editor.sidechainOpen_=state==1; editor.detailsOpen_=state==2;
            editor.scToggle_.setButtonText(state==1?"SIDE CHAIN   -":"SIDE CHAIN   +");
            editor.detailsToggle_.setButtonText(state==2?"DETAILS   -":"DETAILS   +");
            editor.setSize(sizes[n].x,sizes[n].y);editor.resized();
            if(before!=editor.snapshot()) return false;
            if(editor.canvas_.getHeight()!=editor.getHeight()||editor.canvas_.getWidth()!=editor.getWidth())return false;
            if(editor.viewport_.getVerticalScrollBar().isVisible())return false;
            for(int i=0;i<editor.canvas_.getNumChildComponents();++i)
            {
                auto* c=editor.canvas_.getChildComponent(i);
                if(c->isVisible()&&!editor.canvas_.getLocalBounds().contains(c->getBounds())) return false;
            }
            const juce::String stem=juce::String(names[n])+(state==0?"-closed":state==1?"-sidechain":"-details");
            for(int tail=0;tail<2;++tail)
            {
                editor.viewport_.setViewPosition(0,tail?editor.canvas_.getHeight():0);
                auto image=editor.createComponentSnapshot(editor.getLocalBounds(),true,1.0f);
                juce::FileOutputStream stream(folder.getChildFile(stem+(tail?"-bottom.png":".png")));
                if(!stream.openedOk()||!juce::PNGImageFormat().writeImageToStream(image,stream)) return false;
            }
            report<<stem<<" viewport="<<editor.getWidth()<<"x"<<editor.getHeight()
                  <<" canvas="<<editor.canvas_.getWidth()<<"x"<<editor.canvas_.getHeight()
                  <<" graph="<<editor.layout_.plot.w<<"x"<<editor.layout_.plot.h<<"\n";
        }
        // These are real hosted parameters; resizing/collapsing never writes DSP state.
        report<<"PRECISION_C_GUI_PASS layouts=12 snapshots=24 state_preserved=true no_scroll=true knob_cap=56\n";
        processor.releaseResources();
        return DAW::UI::ApexSelectionSheet::writeDiagnosticFrames(folder)
            && folder.getChildFile("report.txt").replaceWithText(report);
    }

    ~Editor() override
    {
        for (auto& dial : knobs_) dial.finishTouch();
        for (auto& dial : minis_) dial.finishTouch();
        for (auto& dial : utilities_) dial.finishTouch();
        eqQ_.finishTouch();
        stopTimer();
        endEqGesture();
        if(qGesture_>=0) processor_.getC3Parameter(qGesture_).endChangeGesture();
        viewport_.setViewedComponent(nullptr,false);
        setLookAndFeel(nullptr);
    }

    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff090a10)); }

    static juce::Rectangle<int> box(UI::Box b) { return {b.x,b.y,b.w,b.h}; }
    void resized() override
    {
        viewport_.setBounds(getLocalBounds());
        layout_=UI::Layout::make(std::max(300,getWidth()),getHeight(),sidechainOpen_,detailsOpen_);
        canvas_.setSize(layout_.width,layout_.height);
        viewport_.setViewPosition(0,0);
        const bool portrait=layout_.portrait;
        for(std::size_t i=0;i<knobs_.size();++i)
        {
            auto c=box(layout_.cards[i]);
            auto& k=knobs_[i];
            const int d=layout_.knobDiameter;
            k.setTextBoxStyle(portrait?juce::Slider::TextBoxRight:juce::Slider::TextBoxBelow,
                             false,portrait?std::max(62,c.getWidth()-50):std::min(86,c.getWidth()-4),18);
            k.setBounds(portrait?juce::Rectangle<int>(c.getX()+3,c.getY()+2,c.getWidth()-6,46)
                                :juce::Rectangle<int>(c.getCentreX()-(d+8)/2,c.getY()+18,d+8,d+18));
            k.setVisible(layout_.showPrimary);
        }
        for(std::size_t i=0;i<minis_.size();++i)
        {
            minis_[i].setBounds(box(layout_.mini[i]).withTrimmedTop(18));
            minis_[i].setVisible(detailsOpen_&&!sidechainOpen_);
        }
        utilities_[3].setBounds(box(layout_.mini[3]).withTrimmedTop(18));
        utilities_[3].setVisible(detailsOpen_&&!sidechainOpen_);
        charPrePost_.setVisible(!portrait||(detailsOpen_&&!sidechainOpen_));
        toggles_[2].setVisible(!portrait||(detailsOpen_&&!sidechainOpen_));
        for(int i=0;i<3;++i)
        {
            utilities_[i].setBounds(box(layout_.utility[i]).withTrimmedTop(12));
            utilities_[i].setVisible(sidechainOpen_);
            toggles_[i].setBounds(box(layout_.automatic[i]));
            if(i<2)toggles_[i].setVisible(layout_.showPrimary);
        }
        toggles_[0].setButtonText(portrait?"AUTO":"AUTO THR");
        toggles_[1].setButtonText(portrait?"AUTO":"AUTO REL");
        toggles_[3].setBounds(box(layout_.bypass));
        toggles_[3].setButtonText("BYP");
        style_.setBounds(box(layout_.style)); character_.setBounds(box(layout_.character));
        charPrePost_.setBounds(box(layout_.routing));
        scToggle_.setBounds(box(layout_.scToggle));
        detailsToggle_.setBounds(box(layout_.detailsToggle));
        triggerSource_.setBounds(box(layout_.trigger)); triggerSource_.setVisible(sidechainOpen_);
        domain_.setBounds(box(layout_.domain)); domain_.setVisible(sidechainOpen_);
        eqQ_.setBounds(box(layout_.q).withTrimmedTop(12)); eqQ_.setVisible(sidechainOpen_);
        preset_.setBounds(box(layout_.preset));
        std::array<juce::TextButton*,4> toolbar{{&undo_,&redo_,&aB_,&copy_}};
        for(int i=0;i<4;++i) toolbar[i]->setBounds(box(layout_.toolbar[i]));
        cleanTiming_.setBounds(box(layout_.settings[0])); vocalCurve_.setBounds(box(layout_.settings[0]));
        oversampling_.setBounds(box(layout_.settings[1])); lookahead_.setBounds(box(layout_.settings[2]));
        curvesDirty_=true;
        canvas_.repaint();
    }

    void panel(juce::Graphics& g,UI::Box b)
    {
        auto r=box(b).toFloat();
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::plate(g,r);
        }
        else
        {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff191a25),r.getTopLeft(),
                              juce::Colour(0xff0c0e16),r.getBottomLeft(),false));
            g.fillRoundedRectangle(r,9.0f);
            g.setColour(juce::Colour(0xff30303e));g.drawRoundedRectangle(r,9.0f,1.0f);
        }
    }
    void text(juce::Graphics& g,const juce::String& t,juce::Rectangle<int> r,
              float size=12.0f,juce::Colour colour=juce::Colour(0xffb9bac5))
    {
        g.setFont(juce::Font(juce::FontOptions(size)));
        g.setColour(colour);g.drawText(t,r,juce::Justification::centredLeft,true);
    }
    void paintSurface(juce::Graphics& g)
    {
        g.fillAll(juce::Colour(0xff090a10));
        text(g,"APEX",box(layout_.brand).withWidth(42),15,juce::Colour(0xffff2691));
        text(g,"Precision C",box(layout_.brand).withTrimmedLeft(46).withWidth(112),
             15.0f,juce::Colour(0xfff2f1f6));
        if(snapshot()!=paintState_ || lastSampleRate_!=processor_.getSampleRate())
        { paintState_=snapshot();lastSampleRate_=processor_.getSampleRate();curvesDirty_=true; }
        if(layout_.showScope){paintScope(g);paintMeter(g);}
        constexpr std::array<const char*,8> names{{"THRESHOLD","RATIO","ATTACK","RELEASE","KNEE","WET GAIN","DRY GAIN","OUTPUT"}};
        if(layout_.showPrimary)for(std::size_t i=0;i<knobs_.size();++i)
        {
            const auto c=layout_.cards[i];
            if (::DAW::graphics::isLite() && !g.clipRegionIntersects(box(c).expanded(1))) continue;
            panel(g,c);
            const auto r=box(c);
            auto label=layout_.portrait?r.withTrimmedLeft(48).withTrimmedTop(29).withHeight(14)
                                      :r.withTrimmedTop(c.h-12).withHeight(10).reduced(4,0);
            if(layout_.portrait&&(i==0||i==3))label.setWidth(c.w-90);
            text(g,names[i],label,9.0f);
        }
        constexpr std::array<const char*,4> secondaryLabels{{"RANGE","HOLD","DRIVE","INPUT"}};
        if(detailsOpen_&&!sidechainOpen_) {panel(g,layout_.secondary);}
        if(detailsOpen_&&!sidechainOpen_) for(int i=0;i<4;++i)
        {
            const auto value=processor_.getC3Parameter(i<3?kMiniParams[i]:Input).getUnits();
            text(g,juce::String(secondaryLabels[i])+"  "+juce::String(value,1),box(layout_.mini[i]).withHeight(18),11.5f);
        }
        panel(g,layout_.voicing);
        text(g,"STYLE",box(layout_.style).translated(0,-12).withHeight(12),9.0f);
        text(g,"CHARACTER",box(layout_.character).translated(0,-12).withHeight(12),9.0f);
        if(sidechainOpen_) paintSidechain(g);
        paintFooter(g);
        if(curvesDirty_) { /* Paths rebuild lazily in paintScope/Sidechain. */ curvesDirty_=false; }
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
            ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options()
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
        const float x=event.position.x;
        const float y=event.position.y;
        if(!box(layout_.eq).expanded(10).toFloat().contains(x,y)) return;
        // Adversarial constraint: clicking an empty EQ region MUST NOT
        // unexpectedly move an arbitrary HP/LP point. Select an actual node.
        const int picked=closestDetectorNode(x,y,22.0f);
        if(picked<0)return;
        activeEqNode_=picked;
        canvas_.setViewportIgnoreDragFlag(true);
        rememberUndo();
        processor_.getC3Parameter(activeEqNode_).beginChangeGesture();
        if(activeEqNode_>=SC1Freq && activeEqNode_<=SC4Freq)
            processor_.getC3Parameter(activeEqNode_+1).beginChangeGesture();
        dragEqNode(x,y);
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if(activeEqNode_<0)return;
        dragEqNode(event.position.x,
                   event.position.y);
    }
    void mouseUp(const juce::MouseEvent&) override { endEqGesture(); }
    void endEqGesture()
    {
        canvas_.setViewportIgnoreDragFlag(false);
        if(activeEqNode_>=0)
        {
            processor_.getC3Parameter(activeEqNode_).endChangeGesture();
            if(activeEqNode_>=SC1Freq && activeEqNode_<=SC4Freq)
                processor_.getC3Parameter(activeEqNode_+1).endChangeGesture();
            activeEqNode_=-1;
        }
    }
    bool handleDetectorWheel(const juce::MouseEvent& event,
                             const juce::MouseWheelDetails& wheel)
    {
        if(!sidechainOpen_||wheel.deltaY==0.0f) return false;
        const float x=event.position.x;
        const float y=event.position.y;
        const int picked=closestDetectorNode(x,y,21.0f);
        if(picked<SC1Freq||picked>SC4Freq) return false;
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
        curvesDirty_=true;canvas_.repaint(box(layout_.sidechain));
        return true;
    }

private:
    static constexpr std::array<int,8> kKnobParams {{
        Threshold,Ratio,Attack,Release,Knee,Wet,DryGainDb,Output
    }};
    static constexpr std::array<int,3> kMiniParams {{
        Range,Hold,Drive
    }};
    static constexpr std::array<int,4> kUtilityParams {{
        StereoLink,SidechainHP,SidechainLP,Input
    }};
    static constexpr std::array<int,4> kToggleParams {{
        AutoThreshold,AutoRelease,AutoGain,Bypass
    }};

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
            if(index==Wet||index==Output)return juce::String(value,1)+" dB";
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
                             juce::Colours::transparentBlack);
            slider.setColour(juce::Slider::textBoxOutlineColourId,
                             juce::Colours::transparentBlack);
            slider.setColour(juce::Slider::textBoxTextColourId,
                             juce::Colour(0xffffd36a));
        }
        else slider.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        slider.setViewportIgnoreDragFlag(true);
        slider.setMouseDragSensitivity(linear?180:220);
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
        canvas_.addAndMakeVisible(slider);
    }

    void paintScope(juce::Graphics& g)
    {
        panel(g,layout_.scope);
        using Scale = UI::ScopeScale;
        const juce::Colour input(0xff8b91a5), output(0xffe5e8f1), reduction(0xffff6689), boost(0xff76dab0);
        auto legend=box(layout_.plot).translated(0,-22).withHeight(18);
        const bool compact=legend.getWidth()<320;
        auto key=[&](const char* label,juce::Colour colour,int width)
        {
            auto item=legend.removeFromLeft(width);
            g.setColour(colour);
            g.fillRoundedRectangle(item.getX()*1.0f,item.getCentreY()-1.0f,9.0f,2.0f,1.0f);
            text(g,label,item.withTrimmedLeft(13),10.5f,colour);
        };
        if(!compact) text(g,"LIVE DSP",legend.removeFromLeft(60),10.5f);
        key(compact?"IN":"INPUT",input,compact?34:58);
        key(compact?"OUT":"OUTPUT",output,compact?44:68);
        key("GR",reduction,40);
        key("UP",boost,40);
        // Keep scale labels out of the traces, including on small phone screens.
        const auto r=box(layout_.plot).withTrimmedRight(23).toFloat().reduced(0.0f,1.0f);
        const float left=r.getX(),right=r.getRight(),top=r.getY(),bottom=r.getBottom();
        const int ticks=Scale::ticks((int)r.getHeight());
        for(int i=0;i<=ticks;++i)
        {
            const float y=top+r.getHeight()*i/(float)ticks;
            g.setColour(juce::Colour(0xff292b38));
            g.drawHorizontalLine(juce::roundToInt(y),left,right);
            g.drawVerticalLine(juce::roundToInt(left+r.getWidth()*i/(float)ticks),top,bottom);
            text(g,juce::String(-(int)Scale::rangeDb*i/ticks),{(int)right+4,(int)y-7,21,14},10.0f);
        }
        const auto levelY=[&](float db){return top+r.getHeight()*Scale::levelY(db);};
        if(curvesDirty_ || transfer_.isEmpty())
        {
            Parameters p;
            p.thresholdDb=processor_.getC3Parameter(Threshold).getUnits();
            p.ratio=processor_.getC3Parameter(Ratio).getUnits();
            p.kneeDb=processor_.getC3Parameter(Knee).getUnits();
            p.rangeDb=processor_.getC3Parameter(Range).getUnits();
            p.style=(int)std::lround(processor_.getC3Parameter(Style).getUnits());
            transfer_.clear();
            for(int i=0;i<=160;++i)
            {
                const float db=-Scale::rangeDb+Scale::rangeDb*i/160.0f;
                const float out=db-(float)precisionStaticReductionDb(db,p.thresholdDb,p);
                const float x=left+r.getWidth()*i/160.0f;
                const float y=top-out*r.getHeight()/Scale::rangeDb;
                if(i==0) transfer_.startNewSubPath(x,y); else transfer_.lineTo(x,y);
            }
        }
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(r.expanded(0.0f,1.0f).toNearestInt());
        const auto count=processor_.meterHistoryCount();
        const auto frames=std::min<std::uint32_t>(count,(std::uint32_t)Processor::kMeterHistoryLength);
        juce::Path inPath,outPath,down,up;
        const auto downY=[&](float db){return top+r.getHeight()*Scale::reductionY(db);};
        const auto upY=[&](float db){return top+r.getHeight()*Scale::boostY(db);};
        float lastX=left,lastGr=0;
        for(std::uint32_t i=0;i<frames;++i)
        {
            float in=-120,out=-120,gr=0;processor_.meterHistoryFrame(count-frames+i,in,out,gr);
            const float x=left+r.getWidth()*i/(float)std::max(1u,frames-1);
            if(i==0){inPath.startNewSubPath(x,levelY(in));outPath.startNewSubPath(x,levelY(out));}
            else
            {
                inPath.lineTo(x,levelY(in));outPath.lineTo(x,levelY(out));
                // A style change can leave both signs in the history. Split at
                // the true crossing instead of connecting opposite zero lines.
                const bool crossing=(lastGr<0 && gr>0)||(lastGr>0 && gr<0);
                const float at=crossing ? lastX+(x-lastX)*std::abs(lastGr)/(std::abs(lastGr)+std::abs(gr)) : x;
                if(lastGr>0 || gr>0)
                {
                    down.startNewSubPath(lastGr<0?at:lastX,downY(lastGr));
                    down.lineTo(gr<0?at:x,downY(gr));
                }
                if(lastGr<0 || gr<0)
                {
                    up.startNewSubPath(lastGr>0?at:lastX,upY(lastGr));
                    up.lineTo(gr>0?at:x,upY(gr));
                }
            }
            lastX=x;lastGr=gr;
        }
        g.setColour(input.withAlpha(0.53f));g.strokePath(inPath,juce::PathStrokeType(1.0f));
        g.setColour(output.withAlpha(0.86f));g.strokePath(outPath,juce::PathStrokeType(1.25f));
        g.setColour(juce::Colour(0xffffd15c));g.strokePath(transfer_,juce::PathStrokeType(2.2f));
        g.setColour(reduction);g.strokePath(down,juce::PathStrokeType(1.9f));
        g.setColour(boost);g.strokePath(up,juce::PathStrokeType(1.9f));
    }
    void paintMeter(juce::Graphics& g)
    {
        using Scale = UI::ScopeScale;
        auto r=box(layout_.meters);
        const float output=processor_.outputLevel(),action=processor_.signedGainAction();
        const float top=(float)layout_.plot.y+1,h=(float)layout_.plot.h-2,bottom=top+h;
        const int col=r.getWidth()/2;
        const bool upward=action<0;
        text(g,upward?"UP":"GR",{r.getX(),r.getY(),col,20},10);
        text(g,"OUT",{r.getX()+col,r.getY(),col,20},10);
        const int barW=layout_.portrait?8:12;
        const float gx=(float)r.getX()+col*0.25f,ox=gx+col;
        g.setColour(juce::Colour(0xff30323e));
        g.fillRect(gx,top,(float)barW,h);g.fillRect(ox,top,(float)barW,h);
        const float outY=top+h*Scale::levelY(output);
        g.setColour(juce::Colour(0xffffce54));g.fillRect(ox,outY,(float)barW,bottom-outY);
        if(output>0)
        {
            g.setColour(juce::Colour(0xffff5366));
            g.fillRect(ox,top,(float)barW,3.0f);
        }
        const float extent=h*Scale::reductionY(std::abs(action));
        g.setColour(upward?juce::Colour(0xff76dab0):juce::Colour(0xffff6689));
        g.fillRect(gx,upward?bottom-extent:top,(float)barW,extent);
        g.setColour(juce::Colour(0xffb9bac5));
        g.setFont(juce::Font(juce::FontOptions(9.0f)));
        auto value=juce::Rectangle<int>(r.getX(),(int)bottom,col,16);
        const auto prefix=action<-.05f?"+":action>=.05f?"-":"";
        g.drawText(juce::String(prefix)+juce::String(std::abs(action),1),value,juce::Justification::centred);
        g.drawText(output < -99 ? "-inf":juce::String(output,1),value.translated(col,0),juce::Justification::centred);
    }
    float freqX(float f) const
    { return layout_.eq.x+layout_.eq.w*(std::log(juce::jlimit(20.0f,20000.0f,f)/20.0f)/std::log(1000.0f)); }
    float freqAtX(float x) const
    { return 20.0f*std::pow(1000.0f,juce::jlimit(0.0f,1.0f,(x-layout_.eq.x)/layout_.eq.w)); }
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
        const auto r=box(layout_.eq).toFloat();
        const float middle=r.getCentreY();
        const float db=(index>=SC1Freq&&index<=SC4Freq)
            ? processor_.getC3Parameter(index+1).getUnits()
            : detectorDbAt(index==SidechainHP?std::max(20.0f,processor_.getC3Parameter(index).getUnits())
                                                :processor_.getC3Parameter(index).getUnits());
        return juce::jlimit(r.getY(),r.getBottom(),middle-db*r.getHeight()/40.0f);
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
                (layout_.eq.y+layout_.eq.h*.5f-y)*40.0f/layout_.eq.h);
            auto& gain=processor_.getC3Parameter(activeEqNode_+1);
            gain.setValueNotifyingHost(gain.toNormalised(db));
        }
        else
        {
            for(int i=0;i<(int)kUtilityParams.size();++i)
                if(kUtilityParams[static_cast<std::size_t>(i)]==activeEqNode_)
                    utilities_[static_cast<std::size_t>(i)].setValue(
                        f,juce::dontSendNotification);
        }
        curvesDirty_=true;canvas_.repaint(box(layout_.sidechain));
    }

    void paintSidechain(juce::Graphics& g)
    {
        panel(g,layout_.sidechain);
        text(g,"TRIGGER",box(layout_.trigger).translated(0,-14).withHeight(12),10);
        text(g,"STEREO DOMAIN",box(layout_.domain).translated(0,-14).withHeight(12),10);
        const auto r=box(layout_.eq).toFloat();
        text(g,"DETECTOR EQ",{(int)r.getX(),(int)r.getY()-22,(int)r.getWidth(),18},10);
        g.setColour(juce::Colour(0xff30323e));
        for(int i=0;i<=4;++i) g.drawHorizontalLine((int)(r.getY()+r.getHeight()*i/4),r.getX(),r.getRight());
        for(float f:{100.0f,1000.0f,10000.0f})
        {
            const int x=(int)freqX(f);g.setColour(juce::Colour(0xff30323e));
            g.drawVerticalLine(x,r.getY(),r.getBottom());
            text(g,f>=1000?juce::String(f/1000,0)+"k":juce::String(f,0),{x-15,(int)r.getBottom()+2,36,16},9);
        }
        if(curvesDirty_ || detectorPath_.isEmpty())
        {
            detectorPath_.clear();
            for(int i=0;i<=180;++i)
            {
                const float x=r.getX()+r.getWidth()*i/180.0f;
                const float y=juce::jlimit(r.getY(),r.getBottom(),r.getCentreY()-detectorDbAt(freqAtX(x))*r.getHeight()/40.0f);
                if(i==0) detectorPath_.startNewSubPath(x,y);else detectorPath_.lineTo(x,y);
            }
        }
        g.setColour(juce::Colour(0xffffcd57));g.strokePath(detectorPath_,juce::PathStrokeType(1.8f));
        constexpr std::array<int,6> params{{SidechainHP,SC1Freq,SC2Freq,SC3Freq,SC4Freq,SidechainLP}};
        constexpr std::array<juce::uint32,6> colours{{0xffff7da9,0xff79da97,0xff65cbe9,0xffd690ed,0xffffce65,0xff9395ef}};
        for(int i=0;i<6;++i)
        {
            const float x=freqX(processor_.getC3Parameter(params[i]).getUnits()),y=nodeY(params[i]);
            const float radius=(i-1)==selectedBell_?8.5f:7;
            g.setColour(juce::Colour(colours[i]));g.fillEllipse(x-radius,y-radius,radius*2,radius*2);
            text(g,i==0?"H":i==5?"L":juce::String(i),{(int)x-4,(int)y-7,12,14},10,juce::Colour(0xff11121a));
        }
        constexpr std::array<const char*,3> labels{{"LINK %","HIGH PASS Hz","LOW PASS Hz"}};
        for(int i=0;i<3;++i)
            text(g,juce::String(labels[i])+" "+juce::String(processor_.getC3Parameter(kUtilityParams[i]).getUnits(),0),
                 box(layout_.utility[i]).withHeight(12),8.5f);
        text(g,"BAND "+juce::String(selectedBell_+1)+" Q",box(layout_.q).withHeight(12),9);
        if(processor_.getC3Parameter(ExternalSidechain).getUnits()>0.5f)
            text(g,processor_.externalSidechainRouted()?"EXT ROUTED":"EXT NOT ROUTED",
                 {layout_.eq.x+layout_.eq.w-116,layout_.eq.y-22,116,18},10,juce::Colour(0xffffbb64));
    }
    void paintFooter(juce::Graphics& g)
    {
        panel(g,layout_.footer);
        constexpr std::array<const char*,3> labels{{"CLEAN TIMING","OVERSAMPLE","LOOKAHEAD"}};
        for(int i=0;i<3;++i)
            text(g,i==0&&processor_.getC3Parameter(Style).getUnits()==10.f?"VOCAL CURVE":labels[i],
                 box(layout_.settings[i]).translated(0,-12).withHeight(12),9.0f);
        if(processor_.isLatencyModePendingStop())
            text(g,"STOP TO APPLY LATENCY CHANGE",box(layout_.footer).withHeight(15),9,juce::Colour(0xffffb75a));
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
        ::DAW::PluginEditScope editBatch;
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
        charPrePost_.setButtonText(pre ? "PRE" : "POST");
        charPrePost_.setColour(juce::TextButton::buttonColourId,
            pre ? juce::Colour(0xff564425) : juce::Colour(0xff302a30));
        charPrePost_.setColour(juce::TextButton::textColourOffId,
            pre ? juce::Colour(0xffffd169) : juce::Colour(0xffd2b879));
    }
    void syncControls()
    {
        for(int i=0;i<(int)knobs_.size();++i)
            knobs_[static_cast<std::size_t>(i)].setValue(
                processor_.getC3Parameter(kKnobParams[static_cast<std::size_t>(i)]).getUnits(),
                juce::dontSendNotification);
        for(int i=0;i<(int)minis_.size();++i)
            minis_[static_cast<std::size_t>(i)].setValue(
                processor_.getC3Parameter(kMiniParams[static_cast<std::size_t>(i)]).getUnits(),
                juce::dontSendNotification);
        for(int i=0;i<(int)utilities_.size();++i)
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
        domain_.setSelectedId(1+(int)std::lround(processor_.getC3Parameter(StereoMode).getUnits()),juce::dontSendNotification);
        eqQ_.setValue(processor_.getC3Parameter(SC1Q+3*selectedBell_).getUnits(),juce::dontSendNotification);
        curvesDirty_=true;
        refreshToggleColours();
        updateCharacterRouting();
    }
    void timerCallback() override
    {
        if(!isShowing()) return;
        visualPhase_ += ::DAW::graphics::analyzerHz(30);
        if (visualPhase_ < 30 && !isMouseButtonDown(true)) return;
        visualPhase_ = 0;
        const auto next=snapshot();
        const bool changed=next!=paintState_ || lastSampleRate_!=processor_.getSampleRate();
        if(changed) { paintState_=next;lastSampleRate_=processor_.getSampleRate();curvesDirty_=true; }

        for(int i=0;i<(int)knobs_.size();++i)
            if(!knobs_[static_cast<std::size_t>(i)].isMouseButtonDown())
                knobs_[static_cast<std::size_t>(i)].setValue(
                    processor_.getC3Parameter(kKnobParams[static_cast<std::size_t>(i)]).getUnits(),
                    juce::dontSendNotification);
        for(int i=0;i<(int)minis_.size();++i)
            if(!minis_[static_cast<std::size_t>(i)].isMouseButtonDown())
                minis_[static_cast<std::size_t>(i)].setValue(
                    processor_.getC3Parameter(kMiniParams[static_cast<std::size_t>(i)]).getUnits(),
                    juce::dontSendNotification);
        for(int i=0;i<(int)utilities_.size();++i)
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
        domain_.setSelectedId(1+(int)std::lround(processor_.getC3Parameter(StereoMode).getUnits()),juce::dontSendNotification);
        if(!eqQ_.isMouseButtonDown()) eqQ_.setValue(processor_.getC3Parameter(SC1Q+3*selectedBell_).getUnits(),juce::dontSendNotification);
        refreshToggleColours(); updateCharacterRouting();
        if(changed) canvas_.repaint();
        else if(layout_.showScope) canvas_.repaint(box(layout_.scope));
    }

    Processor& processor_;
    PrecisionLookAndFeel lookAndFeel_;
    Canvas canvas_{*this};
    juce::Viewport viewport_;
    UI::Layout layout_;
    juce::Path transfer_,detectorPath_;
    bool curvesDirty_=true;
    double lastSampleRate_=0;
    Snapshot paintState_{};
    int visualPhase_ = 30;
    int qGesture_=-1;
    DAW::NativeParameterSlider eqQ_;
    DAW::UI::ApexChoiceBox domain_;
    std::array<DAW::NativeParameterSlider,8> knobs_{};
    std::array<DAW::NativeParameterSlider,3> minis_{};
    std::array<DAW::NativeParameterSlider,4> utilities_{};
    std::array<juce::TextButton,4> toggles_{};
    juce::TextButton detailsToggle_,scToggle_,aB_,copy_,undo_,redo_,charPrePost_;
    DAW::UI::ApexChoiceBox style_,character_,preset_,triggerSource_,lookahead_,oversampling_,cleanTiming_,vocalCurve_;
    std::array<Snapshot,2> snapshots_{};
    Snapshot undoState_{},redoState_{};
    bool hasUndo_=false,hasRedo_=false;
    int activeSnapshot_=0,activeEqNode_=-1,selectedBell_=1;
    bool sidechainOpen_=false,detailsOpen_=false;
};

inline juce::AudioProcessorEditor* Processor::createEditor()
{
    return new Editor(*this);
}
} // namespace APEX::PrecisionC3
