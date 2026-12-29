#pragma once
#include "../UICore/GraphicsQuality.h"
#include "../UICore/VisualRepaint.h"
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include "../CommandCore/PluginEditScope.h"
#include "../BubblegumKnobCore/NativeParameterSlider.h"
// APEX Bubblegum Limiter. Original JUCE implementation, visually inspired by
// the professional limiter WORKFLOW, not FabFilter branding or proprietary art.
// The UI never enters the realtime audio callback. All graph data comes from
// atomically published DSP readings; there are no simulated meter values.
#include "../UICore/ApexSelectionSheet.h"
#include <JuceHeader.h>
#include "ApexLimiterProcessor.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <memory>
#include <functional>
#include <utility>

namespace APEX { namespace Limiter {

class LimiterLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LimiterLookAndFeel()
    {
        setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff141419));
        setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff44404b));
        setColour(juce::ComboBox::textColourId,juce::Colour(0xfff1edf3));
        setColour(juce::TextButton::buttonColourId,juce::Colour(0xff242129));
        setColour(juce::TextButton::buttonOnColourId,juce::Colour(0xff502a5b));
        setColour(juce::TextButton::textColourOffId,juce::Colour(0xffe7e2eb));
        setColour(juce::TextButton::textColourOnId,juce::Colour(0xfff4b6fd));
        setColour(juce::PopupMenu::backgroundColourId,juce::Colour(0xff1c1b21));
        setColour(juce::PopupMenu::textColourId,juce::Colour(0xfff1edf3));
    }

    juce::Label* createSliderTextBox(juce::Slider& slider) override
    {
        auto* value = LookAndFeel_V4::createSliderTextBox(slider);
        // The centred readout covers most of the dial on phones and is the
        // entire visible Output control on desktop. Keep native tap-to-type.
        value->addMouseListener(&slider, false);
        const bool primary = slider.getName()=="GAIN" || slider.getName()=="OUTPUT";
        value->setFont(juce::Font(juce::FontOptions(primary && slider.getTextBoxHeight()>=23 ? 18.0f : 11.0f,
                                                  primary ? juce::Font::bold : juce::Font::plain)));
        return value;
    }

    static constexpr int captionHeight = 15;

    juce::Slider::SliderLayout getSliderLayout(juce::Slider& slider) override
    {
        auto layout = LookAndFeel_V4::getSliderLayout(slider);
        if (!slider.isRotary()) return layout;

        // Include the caption in the hit area. At minimum phone sizes a
        // stacked label used to leave just 6 px for the editable number.
        auto body = slider.getLocalBounds().withTrimmedTop(captionHeight);
        if ((bool)slider.getProperties().getWithDefault("centreValue",false))
        {
            layout.sliderBounds = body;
            layout.textBoxBounds = body.withSizeKeepingCentre(
                juce::jmin(body.getWidth(),102),juce::jmin(body.getHeight(),slider.getTextBoxHeight()));
        }
        else if (slider.getTextBoxPosition() == juce::Slider::TextBoxBelow
                 && body.getHeight() < slider.getTextBoxHeight() + 24)
        {
            layout.sliderBounds = body.removeFromLeft(juce::jmin(26,body.getHeight(),body.getWidth()/3));
            layout.textBoxBounds = body;
        }
        else
        {
            layout.sliderBounds.removeFromTop(captionHeight);
            if (slider.getTextBoxPosition() == juce::Slider::TextBoxRight)
                layout.textBoxBounds.setCentre(layout.textBoxBounds.getCentreX(),body.getCentreY());
        }
        return layout;
    }

    void drawToggleButton(juce::Graphics& g,juce::ToggleButton& button,bool hover,bool down) override
    {
        const auto r = button.getLocalBounds().toFloat();
        const auto bright = juce::Colour(0xffe381f5);
        const auto dim = juce::Colour(0xffb4aebc);
        const bool active = button.getToggleState();
        const auto text = button.getButtonText();
        g.setColour(active || hover || down ? bright : dim);
        if (text=="BYPASS")
        {
            g.setColour(active ? dim : bright);
            const auto c = r.getCentre();
            juce::Path arc;
            arc.addCentredArc(c.x,c.y,8,8,0,0.64f,juce::MathConstants<float>::twoPi-0.64f,true);
            g.strokePath(arc,juce::PathStrokeType(1.6f));
            g.drawLine(c.x,c.y-10,c.x,c.y-2,1.6f);
            return;
        }
        g.setFont(juce::Font(juce::FontOptions(10.5f)));
        if (text=="AUTO")
        {
            const auto pill = r.reduced(2,5);
            if (active)
            {
                g.setColour(juce::Colour(0xff4b2657));
                g.fillRoundedRectangle(pill,10);
                g.setColour(bright);
            }
            g.drawRoundedRectangle(pill,10,1);
            g.drawText(text,r,juce::Justification::centred);
            return;
        }
        const auto dot = juce::Rectangle<float>{r.getX()+6,r.getCentreY()-4,8,8};
        if (active) g.fillEllipse(dot);
        else g.drawEllipse(dot,1);
        g.drawText(text,r.withTrimmedLeft(19),juce::Justification::centredLeft);
    }

    void drawButtonText(juce::Graphics& g,juce::TextButton& button,bool hover,bool down) override
    {
        if (button.getButtonText()!="COPY")
        {
            LookAndFeel_V4::drawButtonText(g,button,hover,down);
            return;
        }
        const auto icon = button.getLocalBounds().toFloat().withSizeKeepingCentre(15,15);
        g.setColour(juce::Colour(0xfff1edf3));
        g.drawRoundedRectangle(icon.withSize(11,11),2,1.2f);
        g.drawRoundedRectangle(icon.translated(4,4).withSize(11,11),2,1.2f);
    }

    void drawLinearSlider(juce::Graphics& g,int x,int y,int w,int h,float pos,float min,float max,
                          juce::Slider::SliderStyle style,juce::Slider& slider) override
    {
        if (style!=juce::Slider::LinearVertical)
        {
            LookAndFeel_V4::drawLinearSlider(g,x,y,w,h,pos,min,max,style,slider);
            return;
        }
        const float rail = x+w*0.72f, bottom = (float)(y+h);
        g.setColour(juce::Colour(0xff0f0e14));
        g.fillRoundedRectangle(rail-4,(float)y,8,(float)h,4);
        g.setColour(juce::Colour(0xff44404b));
        g.drawRoundedRectangle(rail-4,(float)y,8,(float)h,4,1);
        g.setColour(juce::Colour(0xffe381f5));
        g.fillRoundedRectangle(rail-1.5f,pos,3,juce::jmax(0.0f,bottom-pos),1.5f);
        g.setColour(juce::Colour(0xffefc3f7));
        g.fillEllipse(rail-7,pos-7,14,14);
        g.setColour(juce::Colour(0xffb4aebc));
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        for (int tick=0;tick<=30;tick+=6)
            g.drawText((tick==0 ? "" : "+")+juce::String(tick),x,juce::roundToInt(slider.getPositionOfValue(tick))-7,
                       juce::roundToInt(rail)-x-11,14,juce::Justification::centredRight);
    }

    void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,
                          float position,float start,float end,juce::Slider& slider) override
    {
        if ((bool)slider.getProperties().getWithDefault("readoutOnly",false) || juce::jmin(w,h)<12) return;
        const float radius = juce::jmin(w,h)*0.5f-5.0f;
        const float cx = x+w*0.5f, cy = y+h*0.5f;
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::dial(g,cx,cy,radius,start,end,position,juce::Colour(0xffe381f5));
        }
        else
        {
            const float angle = start+position*(end-start);
            const auto face = juce::Rectangle<float>(radius*2,radius*2).withCentre({cx,cy});
            g.setColour(juce::Colours::black.withAlpha(0.48f));
            g.fillEllipse(face.expanded(2).translated(0,2));
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff303037),cx,face.getY(),
                                                   juce::Colour(0xff121216),cx,face.getBottom(),false));
            g.fillEllipse(face);
            juce::Path rail,active;
            rail.addCentredArc(cx,cy,radius,radius,0,start,end,true);
            active.addCentredArc(cx,cy,radius,radius,0,start,angle,true);
            const float thickness = radius>30 ? 3.5f : 2.0f;
            g.setColour(juce::Colour(0xff403843));
            g.strokePath(rail,juce::PathStrokeType(thickness));
            g.setColour(juce::Colour(0xffe381f5));
            g.strokePath(active,juce::PathStrokeType(thickness));
            g.setColour(juce::Colour(0xfff1edf3));
            const juce::Point<float> direction{std::sin(angle),-std::cos(angle)};
            const juce::Point<float> centre{cx,cy};
            g.drawLine({centre+direction*(radius*0.75f),centre+direction*(radius-1)},2);
        }
    }
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor(Processor& p) : juce::AudioProcessorEditor(&p), processor_(p)
    {
        setOpaque(true);
        setLookAndFeel(&skin_);
        setup(gain_,Gain,"GAIN",0,30,0.01,true);
        setup(ceiling_,Ceiling,"OUTPUT",-30,0,0.01,false);
        setup(lookahead_,Lookahead,"LOOKAHEAD",0.1,20,0.1,false);
        setup(attack_,Attack,"ATTACK",0.01,1000,0.01,false);
        setup(release_,Release,"RELEASE",10,3000,1,false);
        release_.setTooltip("Manual release time. AUTO enables signal-adaptive release.");
        setup(link_,ChannelLink,"LINK",0,100,1,false);
        setup(releaseLink_,ChannelLinkRelease,"RELEASE LINK",0,100,1,false);

        gain_.textFromValueFunction = [](double db) {
            const int decimals = std::abs(db*10-std::round(db*10))>0.001 ? 2 : 1;
            return (db>0 ? "+" : "")+juce::String(db,decimals);
        };
        ceiling_.textFromValueFunction = [](double db) {
            return juce::String(db,std::abs(db*10-std::round(db*10))>0.001 ? 2 : 1);
        };
        gain_.setTextValueSuffix(" dB");
        ceiling_.setTextValueSuffix(" dB");
        lookahead_.setTextValueSuffix(" ms");
        attack_.setTextValueSuffix(" ms");
        release_.setTextValueSuffix(" ms");
        link_.setTextValueSuffix(" %");
        releaseLink_.setTextValueSuffix(" %");
        attack_.setSkewFactorFromMidPoint(10.0);
        release_.setSkewFactorFromMidPoint(250.0);

        preset_.setName("Factory presets");
        preset_.addItemList({"Factory Default","Modern Vocal Master","Punchy Mix Bus","Clean Peak Control",
                              "Vocal Safety","Drum Snap","Bass Glue","Warm Lead","Bright Pop",
                              "Parallel Crush","Streaming Headroom","Smooth Ballad"},1);
        preset_.setTextWhenNothingSelected("Custom");
        preset_.onChange = [this] { applyPreset(preset_.getSelectedId()); };
        addAndMakeVisible(preset_);
        configureButton(previousPreset_,"<",[this] {
            const int current = preset_.getSelectedId();
            applyPreset(current<=1 ? preset_.getNumItems() : current-1);
        });
        previousPreset_.setTooltip("Previous factory preset.");

        style_.addItemList({"Transparent","Punchy","Dynamic","Allround",
                            "Aggressive","Modern","Bus","Safe"},1);
        style_.setTooltip("Eight distinct APEX limiting profiles.");
        style_.setSelectedId(static_cast<int>(param(LimitingStyle).units())+1,
                             juce::dontSendNotification);
        style_.onChange=[this] { selectParameter(LimitingStyle,style_.getSelectedId()-1); };
        addAndMakeVisible(style_);

        // This is inter-sample DETECTOR quality, not full audio oversampling.
        detector_.addItemList({"1x","2x","4x","8x"},1);
        detector_.setTooltip("ISP detector only (1x–8x). AUDIO OS is a separate experimental high-rate DSP path.");
        detector_.setSelectedId(static_cast<int>(param(DetectorQuality).units())+1,
                                juce::dontSendNotification);
        detector_.onChange=[this] { selectParameter(DetectorQuality,detector_.getSelectedId()-1); };
        addAndMakeVisible(detector_);
        audioOs_.addItemList({"1x","2x","4x","8x","16x","32x"},1);
        audioOs_.setTooltip("Experimental REAL audio oversampling. Audio engine restart required for fixed PDC. At 16x/32x, DSP CPU usage is high: multiple instances can MISS 128-sample realtime deadlines. Use 32x only for offline/high-buffer rendering until hardware-tested. Final dither is applied once after decimation.");
        audioOs_.setSelectedId(static_cast<int>(param(AudioOversampling).units())+1,
                               juce::dontSendNotification);
        audioOs_.onChange=[this] {selectParameter(AudioOversampling,audioOs_.getSelectedId()-1);};
        addAndMakeVisible(audioOs_);
        dither_.addItemList({"Off","TPDF","Shaped"},1);
        dither_.setTooltip("Final 16/24-bit triangular dither or bounded first-order noise shaping.");
        dither_.setSelectedId(static_cast<int>(param(DitherMode).units())+1,juce::dontSendNotification);
        dither_.onChange=[this] {selectParameter(DitherMode,dither_.getSelectedId()-1);};
        addAndMakeVisible(dither_);
        bits_.addItemList({"16","24"},1);
        bits_.setTooltip("Target word length for optional final dither.");
        bits_.setSelectedId(static_cast<int>(param(DitherBits).units())+1,juce::dontSendNotification);
        bits_.onChange=[this]{selectParameter(DitherBits,bits_.getSelectedId()-1);};
        addAndMakeVisible(bits_);

        setupToggle(tp_,TruePeak,"ISP","Inter-sample peak estimator; not certified true peak.");
        setupToggle(bypass_,Bypass,"BYPASS","Click-free latency-compensated bypass.");
        setupToggle(unity_,UnityGain,"UNITY","Audition with gain-compensation.");
        setupToggle(audition_,Audition,"DELTA","Listen to the difference signal.");
        setupToggle(dc_,DcFilter,"DC","High-pass DC-offset filter.");
        setupToggle(autoRelease_,AutoRelease,"AUTO","Signal-adaptive release.");
        copy_.setTooltip("Copy the current settings to the other A/B bank.");
        resetMeter_.setTooltip("Reset L/R peak holds.");

        configureButton(bankA_,"A",[this]{ switchBank(0); });
        configureButton(bankB_,"B",[this]{ switchBank(1); });
        configureButton(copy_,"COPY",[this]{
            banks_[static_cast<size_t>(1-activeBank_)]=snapshot();
            updateBankButtons();
        });
        configureButton(resetMeter_,"RESET",[this]{
            processor_.clearDisplayPeaks();
            heldOutput_.fill(0.0f);
            repaint();
        });
        configureButton(advanced_,"SETUP",[this]{
            expanded_=!expanded_;
            resized();
            repaint();
        });
        for(int b=0;b<2;++b) banks_[static_cast<size_t>(b)]=snapshot();
        updateBankButtons();
        setResizable(true,true);
        setResizeLimits(320,300,1840,1440);
        setSize(isMobile() ? 390 : 1060,isMobile() ? 680 : 640);
        reflectPreset();
        processor_.clearDisplayPeaks();
        startTimerHz(30);
    }
    ~Editor() override
    {
        for (auto* control : {&gain_,&ceiling_,&lookahead_,&attack_,&release_,&link_,&releaseLink_})
            control->finishTouch();
        stopTimer();
        setLookAndFeel(nullptr);
    }

    juce::Rectangle<int> getGraphRegionForTest() const noexcept { return plot_; }
    juce::Rectangle<int> getMeterRegionForTest() const noexcept { return meters_; }
    juce::Rectangle<int> getAdvancedRegionForTest() const noexcept { return controls_; }
    juce::Rectangle<int> getPeakReadoutRegionForTest() const noexcept { return meterBars_; }
    juce::Rectangle<int> getLoudnessReadoutRegionForTest() const noexcept { return loudness_; }

    void resized() override
    {
        using juce::Slider;
        const int w = getWidth(), h = getHeight();
        portrait_ = w < 560 || (w <= h && (isMobile() || w < 700));
        desktop_ = !portrait_ && !isMobile() && h >= 440 && w >= 700;
        const bool compact = h < (portrait_ ? 480 : 355);
        const int gap = compact ? 5 : 8;
        auto area = getLocalBounds().reduced(compact ? 6 : 10);
        header_ = area.removeFromTop(desktop_ ? 45 : 38);
        auto tools = header_;
        bypass_.setBounds(tools.removeFromRight(42));
        if (portrait_) tools = area.removeFromTop(compact ? 32 : 42);
        else tools = tools.removeFromRight(juce::jlimit(245, 460, w/2));
        copy_.setBounds(tools.removeFromRight(40));
        bankB_.setBounds(tools.removeFromRight(39));
        bankA_.setBounds(tools.removeFromRight(39));
        previousPreset_.setBounds(tools.removeFromLeft(33));
        preset_.setBounds(tools.reduced(3,4));
        area.removeFromTop(gap);

        footer_ = area.removeFromBottom(compact ? 32 : 41);
        auto footer = footer_.reduced(4,0);
        advanced_.setBounds(footer.removeFromRight(56));
        advanced_.setButtonText(expanded_ ? "DONE" : "SETUP");
        advanced_.setToggleState(expanded_,juce::dontSendNotification);
        const int switchWidth = portrait_ ? footer.getWidth()/3 : 69;
        for (auto* toggle : {&tp_, &unity_, &audition_})
            toggle->setBounds(footer.removeFromLeft(switchWidth));

        const bool quickQuality = !portrait_ && !expanded_ && footer.getWidth() >= 166;
        detector_.setVisible(expanded_ || quickQuality);
        dither_.setVisible(expanded_ || quickQuality);
        if (quickQuality)
        {
            detector_.setBounds(footer.removeFromLeft(60).reduced(2,4));
            dither_.setBounds(footer.removeFromRight(64).reduced(1,4));
        }

        for (auto* c : std::array<juce::Component*,5>{&style_,&lookahead_,&attack_,&release_,&autoRelease_})
            c->setVisible(!expanded_);
        for (auto* c : std::array<juce::Component*,5>{&releaseLink_,&audioOs_,&bits_,&dc_,&resetMeter_})
            c->setVisible(expanded_);
        link_.setVisible(desktop_ || expanded_);
        area.removeFromBottom(gap);
        loudness_ = {};
        styleCaption_ = {};
        ceiling_.getProperties().set("readoutOnly",desktop_);
        if (desktop_)
        {
            controls_ = area.removeFromBottom(expanded_ ? 104 : 83);
            area.removeFromBottom(gap);
            auto gain = area.removeFromLeft(juce::jlimit(91,135,w/9));
            area.removeFromLeft(gap);
            auto output = area.removeFromRight(juce::jlimit(105,148,w/8));
            area.removeFromRight(gap);
            layoutSlider(gain_,gain.reduced(5,4),Slider::LinearVertical,Slider::TextBoxAbove,26);
            layoutSlider(ceiling_,output.removeFromTop(54),Slider::RotaryVerticalDrag,Slider::TextBoxBelow,26,true);
            meters_ = output;
            loudness_ = meters_.withTrimmedTop(juce::jmax(0,meters_.getHeight()-46)).reduced(3,1);
        }
        else if (portrait_)
        {
            const int shape = compact ? juce::jlimit(52,100,h/5) : juce::jlimit(100,156,h/5);
            controls_ = area.removeFromBottom(expanded_ ? juce::jmax(75,shape) : shape);
            auto primary = area.removeFromBottom(compact ? juce::jlimit(49,90,h/5) : juce::jlimit(86,154,h*18/100));
            layoutPrimary(primary);
            area.removeFromBottom(gap);
            meters_ = area.removeFromRight(compact ? 45 : 53);
        }
        else
        {
            auto side = area.removeFromRight(juce::jlimit(215,420,w*34/100));
            area.removeFromRight(gap);
            layoutPrimary(side.removeFromTop(juce::jlimit(57,143,side.getHeight()*43/100)));
            controls_ = side;
            meters_ = area.removeFromRight(51);
        }

        plot_ = area;
        const auto trace = traceBounds();
        meterBars_ = meters_.withTop(juce::jlimit(meters_.getY(),meters_.getBottom(),juce::roundToInt(trace.getY())))
            .withBottom(desktop_ ? loudness_.getY()-3
                : juce::jlimit(meters_.getY(),meters_.getBottom(),juce::roundToInt(trace.getBottom())));
        if (expanded_) layoutSetup();
        else layoutShape(compact);
    }

    void paint(juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::plate(g,getLocalBounds().toFloat());
            if(g.clipRegionIntersects(header_)) paintTitle(g);
        }
        else
        {
            g.fillAll(juce::Colour(0xff141417));
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff222125),0,0,
                                                   juce::Colour(0xff121216),0,r.getBottom(),false));
            g.fillRoundedRectangle(r,9);
            g.setColour(juce::Colour(0xff56525b));
            g.drawRoundedRectangle(r,9,1);
            paintTitle(g);
        }
        g.setColour(juce::Colour(0xff45414b));
        g.drawHorizontalLine(header_.getBottom(),8,r.getRight()-8);
        g.drawHorizontalLine(footer_.getY()-3,8,r.getRight()-8);

        const auto panel = desktop_ ? plot_ : plot_.getUnion(meters_);
        g.setColour(juce::Colour(0xff0f1015));
        g.fillRoundedRectangle(panel.toFloat(),8);
        g.setColour(juce::Colour(0xff35313d));
        g.drawRoundedRectangle(panel.toFloat(),8,1);
        if (g.clipRegionIntersects(plot_.expanded(2))) paintPlot(g);
        if (g.clipRegionIntersects(meters_.expanded(2))) paintMeters(g);
        for (auto* slider : {&gain_,&ceiling_,&lookahead_,&attack_,&release_,&link_,&releaseLink_})
            if (slider->isVisible())
                caption(g,slider->getName(),*slider,slider==&gain_ || slider==&ceiling_,slider->isRotary());
        draw(g,"STYLE",styleCaption_.toFloat(),10,muted);
        if (expanded_)
        {
            caption(g,"ISP DETECTOR",detector_);
            caption(g,processor_.audioOversamplingChangePending() ? "OS RESTART" : "AUDIO OS",audioOs_);
            caption(g,"DITHER",dither_);
            caption(g,"BITS",bits_);
        }
        else if (dither_.isVisible())
            draw(g,"DITHER",dither_.getBounds().translated(-42,0).withWidth(40).toFloat(),9,muted);
    }

private:
    using Snapshot = std::array<float,Count>;
    static constexpr juce::uint32 ink = 0xfff1edf3, muted = 0xffb4aebc, accent = 0xffe381f5;
    static constexpr juce::uint32 blue = 0xff8dd4ff, inputBlue = 0xff4185bc, yellow = 0xfff2d26b;
    static constexpr std::array<int,11> ticks{0,-3,-6,-9,-12,-15,-18,-24,-30,-36,-48};

    static bool isMobile() noexcept
    {
#if JUCE_ANDROID || JUCE_IOS
        return true;
#else
        return false;
#endif
    }
    static void draw(juce::Graphics& g,const juce::String& text,juce::Rectangle<float> r,
                     float size,juce::uint32 colour,juce::Justification align = juce::Justification::centredLeft,
                     bool bold = false)
    {
        if (r.isEmpty()) return;
        g.setColour(juce::Colour(colour));
        g.setFont(juce::Font(juce::FontOptions(size,bold ? juce::Font::bold : juce::Font::plain)));
        g.drawFittedText(text,r.toNearestInt(),align,1,0.7f);
    }

    void layoutSlider(juce::Slider& slider, juce::Rectangle<int> cell, juce::Slider::SliderStyle style,
                      juce::Slider::TextEntryBoxPosition pos, int textHeight, bool centred = false)
    {
        if (style == juce::Slider::LinearVertical) cell.removeFromTop(LimiterLookAndFeel::captionHeight);
        slider.setSliderStyle(style);
        slider.getProperties().set("centreValue",centred);
        const int textWidth = juce::jmin(104,pos==juce::Slider::TextBoxRight ? cell.getWidth()/2 : cell.getWidth());
        slider.setTextBoxStyle(pos,false,textWidth,juce::jmin(textHeight,cell.getHeight()));
        slider.setBounds(cell);
    }

    void layoutPrimary(juce::Rectangle<int> area)
    {
        using juce::Slider;
        auto left = area.removeFromLeft(area.getWidth()/2);
        layoutSlider(gain_,left,Slider::RotaryVerticalDrag,Slider::TextBoxBelow,25,true);
        layoutSlider(ceiling_,area,Slider::RotaryVerticalDrag,Slider::TextBoxBelow,25,true);
    }

    void layoutShape(bool compact)
    {
        using juce::Slider;
        auto row = controls_;
        if (desktop_)
        {
            auto style = row.removeFromLeft(row.getWidth()/5).reduced(7,3);
            styleCaption_ = style.removeFromTop(17);
            style_.setBounds(style.removeFromTop(37));
            layoutSlider(link_,row.removeFromRight(row.getWidth()/4).reduced(2,3),
                         Slider::RotaryVerticalDrag,Slider::TextBoxRight,22);
        }
        else
        {
            auto style = row.removeFromTop(compact ? 24 : 33).reduced(3,0);
            styleCaption_ = style.removeFromLeft(47);
            style_.setBounds(style.reduced(0,1));
        }
        auto autoCell = row.removeFromRight(desktop_ ? 59 : 45);
        autoRelease_.setBounds(autoCell.withSizeKeepingCentre(autoCell.getWidth(),juce::jmin(34,row.getHeight())));
        const int width = row.getWidth()/3;
        for (auto* slider : {&lookahead_,&attack_,&release_})
            layoutSlider(*slider,row.removeFromLeft(width),Slider::RotaryVerticalDrag,
                         desktop_ ? Slider::TextBoxRight : Slider::TextBoxBelow,compact ? 13 : 22);
    }

    void layoutSetup()
    {
        using juce::Slider;
        const std::array<juce::Component*,8> items{&detector_,&audioOs_,&dither_,&bits_,&link_,&releaseLink_,&dc_,&resetMeter_};
        const int columns = controls_.getWidth() >= 620 ? 8 : 4;
        const int rows = 8/columns;
        for (int i=0;i<(int)items.size();++i)
        {
            const int col = i%columns, row = i/columns;
            const auto at = controls_.getTopLeft();
            auto cell = juce::Rectangle<int>::leftTopRightBottom(
                at.x+controls_.getWidth()*col/columns,at.y+controls_.getHeight()*row/rows,
                at.x+controls_.getWidth()*(col+1)/columns,at.y+controls_.getHeight()*(row+1)/rows).reduced(2,0);
            if (i==4 || i==5)
                layoutSlider(*static_cast<Slider*>(items[i]),cell,Slider::RotaryVerticalDrag,Slider::TextBoxBelow,15);
            else
            {
                if (i<4) cell.removeFromTop(14);
                items[i]->setBounds(cell.withSizeKeepingCentre(cell.getWidth(),juce::jmin(34,cell.getHeight())));
            }
        }
    }

    void caption(juce::Graphics& g,const juce::String& text,const juce::Component& c,
                 bool primary = false, bool inside = false)
    {
        constexpr int h = LimiterLookAndFeel::captionHeight;
        draw(g,text,c.getBounds().translated(0,inside ? 0 : -h).withHeight(h).toFloat(),primary ? 12.0f : 10.0f,
             primary ? ink : muted,juce::Justification::centred,primary);
    }

    void paintTitle(juce::Graphics& g)
    {
        const float x = header_.getX()+7.0f, y = header_.getCentreY()-10.0f;
        juce::Path mark;
        mark.startNewSubPath(x,y+20);
        mark.lineTo(x+11,y);
        mark.lineTo(x+22,y+20);
        mark.lineTo(x+16,y+20);
        mark.lineTo(x+11,y+11);
        mark.lineTo(x+6,y+20);
        mark.closeSubPath();
        if (::DAW::graphics::isLite())
        {
            g.setColour(juce::Colour(0xffe381f5));
        }
        else
        {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xffef99fc),x,y,juce::Colour(0xff8540ae),x+16,y+20,false));
        }
        g.fillPath(mark);
        const float right = (float)(portrait_ ? bypass_.getX() : previousPreset_.getX());
        auto title = header_.toFloat().withLeft(x+29).withRight(right-4);
        draw(g,"A P E X",title.removeFromLeft(juce::jmin(64.0f,title.getWidth())),16,ink,juce::Justification::centredLeft,true);
        draw(g,"L I M I T E R",title,15,ink);
    }

    juce::Rectangle<float> traceBounds() const
    {
        auto trace = plot_.toFloat().reduced(7,0);
        trace.removeFromLeft(26);
        trace.removeFromTop(plot_.getHeight()>115 ? 35.0f : 20.0f);
        trace.removeFromBottom(plot_.getHeight()>105 ? 19.0f : 12.0f);
        return trace;
    }

    static float toDb(float value) noexcept
    {
        return 20.0f*std::log10(juce::jmax(1.0e-8f,value));
    }

    static float levelY(juce::Rectangle<float> r, float db)
    {
        for (size_t i=1;i<ticks.size();++i)
            if (db>=ticks[i])
                return r.getY()+r.getHeight()*((i-1)+(ticks[i-1]-juce::jmin(0.0f,db))
                    /static_cast<float>(ticks[i-1]-ticks[i]))/(ticks.size()-1);
        return r.getBottom();
    }

    void paintPlot(juce::Graphics& g)
    {
        const auto trace = traceBounds();
        if (trace.isEmpty()) return;
        for (size_t i=0;i<ticks.size();++i)
        {
            if (trace.getHeight()<160 && i%2!=0) continue;
            const auto y = levelY(trace,(float)ticks[i]);
            g.setColour(juce::Colour(0xff282b34));
            g.drawHorizontalLine(juce::roundToInt(y),trace.getX(),trace.getRight());
            draw(g,juce::String(ticks[i]),{trace.getX()-28,y-6,23,12},9,muted,juce::Justification::centredRight);
        }
        const auto end = processor_.displayFramesPublished();
        const int steps = trace.getWidth()>440 ? 5 : 2;
        const float seconds = (Processor::kDisplayHistory-1)*processor_.displayFrameSeconds();
        for (int i=0;i<=steps;++i)
        {
            const float x = trace.getX()+trace.getWidth()*i/steps;
            g.setColour(juce::Colour(0xff282b34));
            g.drawVerticalLine(juce::roundToInt(x),trace.getY(),trace.getBottom());
            const auto age = seconds*(1.0f-static_cast<float>(i)/steps);
            draw(g,i==steps ? juce::String("0 s") : "-"+juce::String(age,1)+" s",
                 {juce::jlimit(trace.getX(),juce::jmax(trace.getX(),trace.getRight()-30),x-15),trace.getBottom()+1,30,11},
                 8.5f,muted,juce::Justification::centred);
        }
        {
            juce::Graphics::ScopedSaveState clip(g);
            if (g.reduceClipRegion(trace.toNearestInt().expanded(1)))
            {
                juce::Path input,output,reduction;
                input.startNewSubPath(trace.getBottomLeft());
                output.startNewSubPath(trace.getBottomLeft());
                constexpr int count = (int)Processor::kDisplayHistory;
                for (int i=0;i<count;++i)
                {
                    const auto frame = processor_.displayFrame(count-i-1,end);
                    const float x = trace.getX()+i*trace.getWidth()/(count-1);
                    input.lineTo(x,levelY(trace,toDb(frame.input)));
                    output.lineTo(x,levelY(trace,toDb(frame.output)));
                    const float y = levelY(trace,-frame.reduction);
                    if (i==0) reduction.startNewSubPath(x,y);
                    else reduction.lineTo(x,y);
                }
                for (auto* path : {&input,&output})
                {
                    path->lineTo(trace.getBottomRight());
                    path->closeSubPath();
                    const bool wet = path==&output;
                    g.setGradientFill(juce::ColourGradient(juce::Colour(wet ? blue : inputBlue),0,trace.getY(),
                        juce::Colour(wet ? 0xff214372 : 0xff1e2a48).withAlpha(0.55f),0,trace.getBottom(),false));
                    g.fillPath(*path);
                }
                const float ceiling = levelY(trace,(float)ceiling_.getValue());
                g.setColour(juce::Colour(yellow));
                g.drawLine(trace.getX(),ceiling,trace.getRight(),ceiling,1.2f);
                g.setColour(juce::Colour(0xfff567dc));
                g.strokePath(reduction,juce::PathStrokeType(1.15f));
            }
        }

        auto bar = plot_.toFloat().reduced(7,0).withHeight(trace.getY()-plot_.getY());
        auto ceiling = bar.removeFromRight(bar.getWidth()>260 ? 104.0f : 67.0f);
        g.setColour(juce::Colour(yellow));
        g.fillRoundedRectangle(ceiling.getX(),ceiling.getCentreY()-1,12,2,1);
        draw(g,(ceiling.getWidth()>100 ? "CEILING  " : "")+juce::String(ceiling_.getValue(),1)+" dB",
             ceiling.withTrimmedLeft(16),9.5f,ink);
        if (bar.getWidth()>290)
        {
            const auto legend = [&](const char* text,juce::uint32 colour,float width)
            {
                auto label = bar.removeFromLeft(width);
                g.setColour(juce::Colour(colour));
                g.fillRoundedRectangle(label.getX(),label.getCentreY()-2,8,4,1);
                draw(g,text,label.withTrimmedLeft(11),9.5f,muted);
            };
            legend("INPUT",inputBlue,53);
            legend("OUTPUT",blue,59);
            legend("GAIN REDUCTION",accent,102);
        }
        auto badge = bar.removeFromLeft(juce::jmin(104.0f,bar.getWidth()));
        badge = badge.withSizeKeepingCentre(badge.getWidth(),juce::jmin(22.0f,badge.getHeight()));
        g.setColour(juce::Colour(0xff261727));
        g.fillRoundedRectangle(badge,5);
        g.setColour(juce::Colour(0xff5d3561));
        g.drawRoundedRectangle(badge,5,1);
        draw(g,"GR  "+juce::String(processor_.meterReduction(),1)+" dB",badge,11,accent,juce::Justification::centred,true);
    }

    void paintMeters(juce::Graphics& g)
    {
        if (meterBars_.isEmpty()) return;
        auto strip = meterBars_.toFloat().reduced(3,0);
        auto scale = desktop_ ? strip.removeFromRight(21) : juce::Rectangle<float>{};
        const float width = strip.getWidth()/2;
        for (size_t ch=0;ch<displayOutput_.size();++ch)
        {
            const auto bar = strip.removeFromLeft(width).reduced(desktop_ ? 4.0f : 2.0f,0);
            draw(g,ch==0 ? "L" : "R",bar.translated(0,-14).withHeight(13),10,muted,juce::Justification::centred);
            g.setColour(juce::Colour(0xff0a0b0f));
            g.fillRoundedRectangle(bar,2);
            g.setColour(juce::Colour(0xff33313d));
            g.drawRoundedRectangle(bar,2,1);
            const auto fill = bar.withTop(levelY(bar,toDb(displayOutput_[ch])));
            g.setGradientFill(juce::ColourGradient(juce::Colour(blue),0,bar.getY(),
                                                   juce::Colour(0xff346ea5),0,bar.getBottom(),false));
            if (!fill.isEmpty()) g.fillRect(fill.reduced(1,0));
            if (heldOutput_[ch]>0.004f)
            {
                g.setColour(juce::Colour(yellow));
                g.fillRect(bar.getX()+1,levelY(bar,toDb(heldOutput_[ch])),bar.getWidth()-2,2.0f);
            }
        }
        if (!desktop_) return;
        for (size_t i=0;i<ticks.size();++i)
        {
            if (scale.getHeight()<170 && i%2!=0) continue;
            draw(g,juce::String(ticks[i]),scale.withY(levelY(scale,(float)ticks[i])-5).withHeight(10),
                 9,muted,juce::Justification::centredRight);
        }
        const auto r = loudness_.toFloat();
        g.setColour(juce::Colour(0xff19191f));
        g.fillRoundedRectangle(r,5);
        g.setColour(juce::Colour(0xff44404b));
        g.drawRoundedRectangle(r,5,1);
        const float lufs = processor_.meterIntegratedLufs();
        draw(g,(lufs<=-119 ? juce::String("--") : juce::String(lufs,1))+" LUFS",
             r.withHeight(25),14,ink,juce::Justification::centred,true);
        draw(g,"LRA  "+juce::String(processor_.meterLoudnessRange(),1),r.withTrimmedTop(23),
             10,muted,juce::Justification::centred);
    }

    Snapshot factoryPreset(int id)
    {
        Snapshot state{};
        for (int i=0;i<Count;++i) state[(size_t)i] = param(i).getDefaultValue();
        if (id==2) state[Gain] = param(Gain).toNormal(6.0f);
        if (id==3)
        {
            state[LimitingStyle] = param(LimitingStyle).toNormal(1.0f);
            state[Gain] = param(Gain).toNormal(3.0f);
            state[Release] = param(Release).toNormal(90.0f);
        }
        if (id==4)
        {
            state[LimitingStyle] = param(LimitingStyle).toNormal(0.0f);
            state[Gain] = param(Gain).toNormal(1.5f);
            state[AutoRelease] = 1.0f;
        }
        if (id >= 5)
        {
            struct Recipe { float style, gain, ceiling, attack, release; };
            static constexpr Recipe extra[] = {
                {0,1,-2,.15f,80}, {1,4,-1,3,65}, {3,3,-1,.8f,240},
                {4,2,-1.5f,1,150}, {5,4,-1,.3f,100}, {2,8,-1,2,70},
                {0,2,-2,.5f,180}, {6,2.5f,-1.2f,1.5f,320}
            };
            if (id - 5 < (int)std::size(extra))
            {
                const auto& r = extra[id-5];
                state[LimitingStyle] = param(LimitingStyle).toNormal(r.style);
                state[Gain] = param(Gain).toNormal(r.gain);
                state[Ceiling] = param(Ceiling).toNormal(r.ceiling);
                state[Attack] = param(Attack).toNormal(r.attack);
                state[Release] = param(Release).toNormal(r.release);
            }
        }
        return state;
    }

    void applyPreset(int id)
    {
        if (id<1 || id>preset_.getNumItems()) return;
        preset_.setSelectedId(id,juce::dontSendNotification);
        recall(factoryPreset(id));
    }

    void reflectPreset()
    {
        const auto current = snapshot();
        for (int id=1;id<=preset_.getNumItems();++id)
            if (current==factoryPreset(id))
            {
                preset_.setSelectedId(id,juce::dontSendNotification);
                return;
            }
        preset_.setSelectedId(0,juce::dontSendNotification);
    }

    LimiterHostedParameter& param(int i) noexcept { return processor_.getLimiterParameter(i); }

    void setup(juce::Slider& slider,int index,const juce::String& name,
               double low,double high,double interval,bool vertical)
    {
        slider.setName(name);
        slider.setTooltip(name+" (drag up/down or scroll to adjust, tap the value to type)");
        slider.setScrollWheelEnabled(true);
        slider.setViewportIgnoreDragFlag(true);
        slider.setMouseDragSensitivity(180);
        slider.setDoubleClickReturnValue(true,param(index).toUnits(param(index).getDefaultValue()));
        slider.setSliderStyle(vertical?juce::Slider::LinearVertical
                                      :juce::Slider::RotaryVerticalDrag);
        slider.setTextBoxStyle(juce::Slider::TextBoxBelow,false,73,23);
        slider.setRange(low,high,interval);
        slider.setColour(juce::Slider::thumbColourId,juce::Colour(0xffee87bb));
        slider.setColour(juce::Slider::trackColourId,juce::Colour(0xffed70ac));
        slider.setColour(juce::Slider::backgroundColourId,juce::Colour(0xff373e51));
        slider.setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xfff6eff5));
        slider.setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);
        slider.setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
        slider.setValue(param(index).units(),juce::dontSendNotification);
        slider.onDragStart=[this,index]{param(index).beginChangeGesture();};
        slider.onValueChange=[this,index,&slider]{
            param(index).setValueNotifyingHost(
                 param(index).toNormal(static_cast<float>(slider.getValue())));
        };
        slider.onDragEnd=[this,index]{param(index).endChangeGesture();};
        addAndMakeVisible(slider);
    }
    void setupToggle(juce::ToggleButton& button,int index,
                     const juce::String& title,const juce::String& hint)
    {
        button.setButtonText(title);
        button.setTooltip(hint);
        button.setColour(juce::ToggleButton::textColourId,juce::Colour(0xffd2d9e7));
        button.setColour(juce::ToggleButton::tickColourId,juce::Colour(0xfff27bad));
        button.setToggleState(param(index).units()>0.5f,juce::dontSendNotification);
        button.onClick=[this,index,&button]{
            param(index).beginChangeGesture();
            param(index).setValueNotifyingHost(button.getToggleState()?1.0f:0.0f);
            param(index).endChangeGesture();
        };
        addAndMakeVisible(button);
    }
    void configureButton(juce::TextButton& b,const char* name,
                         std::function<void()> callback)
    {
        b.setButtonText(name);
        b.onClick=std::move(callback);
        addAndMakeVisible(b);
    }
    Snapshot snapshot() noexcept
    {
        Snapshot state{};
        for(int i=0;i<Count;++i)state[static_cast<size_t>(i)]=param(i).getValue();
        return state;
    }
    void recall(const Snapshot& state)
    {
        ::DAW::PluginEditScope editBatch;
        for(int i=0;i<Count;++i)
        {
            auto& p=param(i);
            p.beginChangeGesture();
            p.setValueNotifyingHost(state[static_cast<size_t>(i)]);
            p.endChangeGesture();
        }
    }
    void switchBank(int next)
    {
        if(next==activeBank_)return;
        banks_[static_cast<size_t>(activeBank_)]=snapshot();
        activeBank_=next;
        recall(banks_[static_cast<size_t>(next)]);
        updateBankButtons();
    }
    void updateBankButtons()
    {
        bankA_.setToggleState(activeBank_==0,juce::dontSendNotification);
        bankB_.setToggleState(activeBank_==1,juce::dontSendNotification);
    }
    void selectParameter(int index,int value)
    {
        auto& p=param(index);
        p.beginChangeGesture();
        p.setValueNotifyingHost(p.toNormal(static_cast<float>(value)));
        p.endChangeGesture();
    }
    void timerCallback() override
    {
        // Detached editors can still render host previews and follow automation.
        if (getParentComponent() != nullptr && !isShowing()) return;
        auto reflect=[this](juce::Slider& slider,int i){
            if (slider.isMouseButtonDown(true)) return;
            for (auto* child : slider.getChildren())
                if (auto* label = dynamic_cast<juce::Label*>(child); label && label->isBeingEdited())
                    return;
            slider.setValue(param(i).units(),juce::dontSendNotification);
        };
        reflect(gain_,Gain);reflect(ceiling_,Ceiling);
        reflect(lookahead_,Lookahead);reflect(attack_,Attack);
        reflect(release_,Release);reflect(link_,ChannelLink);
        reflect(releaseLink_,ChannelLinkRelease);
        style_.setSelectedId(static_cast<int>(param(LimitingStyle).units())+1,
                             juce::dontSendNotification);
        dither_.setSelectedId(static_cast<int>(param(DitherMode).units())+1,
                              juce::dontSendNotification);
        bits_.setSelectedId(static_cast<int>(param(DitherBits).units())+1,
                            juce::dontSendNotification);
        detector_.setSelectedId(static_cast<int>(param(DetectorQuality).units())+1,
                                juce::dontSendNotification);
        audioOs_.setSelectedId(static_cast<int>(param(AudioOversampling).units())+1,
                               juce::dontSendNotification);
        auto reflectToggle=[this](juce::ToggleButton& b,int i){
            b.setToggleState(param(i).units()>0.5f,juce::dontSendNotification);
        };
        reflectToggle(tp_,TruePeak);reflectToggle(bypass_,Bypass);
        reflectToggle(unity_,UnityGain);reflectToggle(audition_,Audition);
        reflectToggle(dc_,DcFilter);
        reflectToggle(autoRelease_,AutoRelease);
        reflectPreset();
        if (!paintClock_.due() && !isMouseButtonDown(true)) return;
        const double now = juce::Time::getMillisecondCounterHiRes();
        const auto elapsed = float((now-lastOutputMs_)*.001);
        lastOutputMs_ = now;
        std::array<float,2> peaks{};
        float seconds = 0.f;
        const bool fresh = processor_.consumeDisplayPeaks(peaks[0],peaks[1],seconds);
        for (size_t ch=0;ch<displayOutput_.size();++ch)
        {
            outputEnvelope_[ch].advance(elapsed,fresh,peaks[ch],seconds);
            displayOutput_[ch] = outputEnvelope_[ch].level;
            heldOutput_[ch] = juce::jmax(heldOutput_[ch],peaks[ch]);
        }
        const auto end = processor_.displayFramesPublished();
        const auto ceiling = ceiling_.getValue();
        const auto reduction = processor_.meterReduction();
        if (end != paintedEnd_ || ceiling != paintedCeiling_ || reduction != paintedReduction_)
        {
            paintedEnd_ = end;
            paintedCeiling_ = ceiling;
            paintedReduction_ = reduction;
            repaint(plot_);
        }
        const auto lufs = processor_.meterIntegratedLufs();
        const auto range = processor_.meterLoudnessRange();
        if (paintedOutput_ != displayOutput_ || paintedHold_ != heldOutput_
            || lufs != paintedLufs_ || range != paintedRange_)
        {
            paintedOutput_ = displayOutput_;
            paintedHold_ = heldOutput_;
            paintedLufs_ = lufs;
            paintedRange_ = range;
            repaint(meters_);
        }
        const auto pending = processor_.audioOversamplingChangePending();
        if (pending != paintedPending_)
        {
            paintedPending_ = pending;
            if (expanded_) repaint(controls_);
        }
    }

    DAW::graphics::VisualRepaint paintClock_;
    uint32_t paintedEnd_ = 0;
    double paintedCeiling_ = 0.0;
    float paintedReduction_ = 0, paintedLufs_ = 0, paintedRange_ = 0;
    bool paintedPending_ = false;
    std::array<float,2> paintedOutput_{}, paintedHold_{};
    Processor& processor_;
    LimiterLookAndFeel skin_;
    DAW::NativeParameterSlider gain_,ceiling_,lookahead_,attack_,release_,link_,releaseLink_;
    ::DAW::UI::ApexChoiceBox style_,detector_,audioOs_,dither_,bits_,preset_;
    juce::ToggleButton tp_,bypass_,unity_,audition_,dc_,autoRelease_;
    juce::TextButton bankA_,bankB_,copy_,resetMeter_,advanced_,previousPreset_;
    std::array<Snapshot,2> banks_{};
    int activeBank_=0;
    bool expanded_=false, portrait_=false, desktop_=false;
    juce::Rectangle<int> header_,footer_,plot_,meters_,meterBars_,loudness_,controls_,styleCaption_;
    std::array<DAW::MixerPeakEnvelope,2> outputEnvelope_{};
    double lastOutputMs_ = 0.;
    std::array<float,2> displayOutput_{},heldOutput_{};
};

inline juce::AudioProcessorEditor* Processor::createEditor(){return new Editor(*this);}

}} // namespace APEX::Limiter
