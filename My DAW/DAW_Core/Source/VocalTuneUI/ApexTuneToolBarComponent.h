// =============================================================================
//  ApexTuneToolBarComponent.h
//  Top toolbar: macro sliders + action buttons + bypass toggle.
//
//  Drop-in: Source/VocalTuneUI/ApexTuneToolBarComponent.h
//  Depends on: JUCE.
//  Touches:    nothing else in the APEX codebase.
//
//  Five direct slider controls above the scale, action and zoom row.
//  The toolbar emits std::function callbacks; the ApexTuneEditorComponent
//  binds them to clipState mutations + repaint requests.
// =============================================================================

#pragma once

#include <JuceHeader.h>
#include "ApexTuneHoldHint.h"

namespace apex { namespace vocaltune {

class ApexTuneToolBarComponent
    : public juce::Component
    , private juce::Slider::Listener
    , private juce::Button::Listener
    , private juce::ComboBox::Listener
{
public:
    ApexTuneToolBarComponent();
    ~ApexTuneToolBarComponent() override;

    // ---- Callbacks (caller binds these) ------------------------------------
    std::function<void (float,float,float)> onPreset;
    std::function<void (float)> onCorrectionChanged;     // 0..1
    std::function<void (float)> onDriftChanged;          // 0..1
    std::function<void (float)> onModulationChanged;     // 0..1
    std::function<void (float)> onFormantChanged;        // -12..+12 semitones
    std::function<void (float)> onGainChanged;           // -24..+12 dB
    std::function<void ()>      onFollowProject;
    std::function<void ()>      onSnapToScaleClicked;
    void setFollowProject(bool linked) { projectButton_.setToggleState(linked,juce::dontSendNotification); }
    std::function<void ()>      onRenderClicked;
    void setReplaceClipAction(std::function<void()> action)
    {
        replaceButton_.onClick = std::move(action);
        replaceButton_.setVisible(bool(replaceButton_.onClick));
        resized();
    }
    void setWritingClip(bool busy)
    {
        replaceButton_.setEnabled(!busy);
        resized();
    }
    std::function<void (bool)>  onBypassToggled;
    std::function<void ()>      onGestureStarted;
    std::function<void ()>      onGestureEnded;
    std::function<void (juce::String, juce::String)> onScaleChanged;

    // ---- Programmatic setters (do not fire callbacks by default) -----------
    void setCorrectionValue (float v, juce::NotificationType nt = juce::dontSendNotification);
    void setDriftValue      (float v, juce::NotificationType nt = juce::dontSendNotification);
    void setModulationValue (float v, juce::NotificationType nt = juce::dontSendNotification);
    void setFormantValue    (float v, juce::NotificationType nt = juce::dontSendNotification);
    void setGainValue       (float v, juce::NotificationType nt = juce::dontSendNotification);
    void setScale (const juce::String& root, const juce::String& type,
                   juce::NotificationType nt = juce::dontSendNotification);

    void setMixedValues(const std::array<bool, 5>&);
    void setBypassed (bool b);
    bool isBypassed() const;

    // ---- juce::Component ---------------------------------------------------
    void paint   (juce::Graphics&) override;
    void resized() override;
    juce::Rectangle<int> zoomArea() const
    {
        return getLocalBounds().reduced(6, 2).removeFromBottom(getWidth()>=540 && getHeight()>=94 ? 38 : 36)
            .removeFromRight(juce::jlimit(152, 216, getWidth()/4));
    }

private:
    void sliderValueChanged (juce::Slider*) override;
    void sliderDragStarted (juce::Slider*) override;
    void sliderDragEnded   (juce::Slider*) override;
    void buttonClicked      (juce::Button*) override;
    void comboBoxChanged    (juce::ComboBox*) override;

    class ParameterSkin : public juce::LookAndFeel_V4
    {
    public:
        void drawComboBox(juce::Graphics&,int,int,bool,int,int,int,int,juce::ComboBox&) override;
        void positionComboBoxText(juce::ComboBox&,juce::Label&) override;
        juce::Slider::SliderLayout getSliderLayout(juce::Slider&) override;
        juce::Label* createSliderTextBox(juce::Slider&) override;
        void drawLinearSlider(juce::Graphics&, int, int, int, int, float, float, float,
                              juce::Slider::SliderStyle, juce::Slider&) override;
    } parameterSkin_;
    class Parameter final : public juce::Slider
    {
        bool moved = false;
        TuneHoldHint hint;
        void mouseDown(const juce::MouseEvent& e) override
        {
            moved = false;
            hint.begin(*this,e,getTooltip());
            juce::Slider::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (e.source.isTouch() && !moved && e.getDistanceFromDragStart() <= 8) return;
            moved = true;
            hint.drag(e);
            juce::Slider::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            hint.cancel();
            juce::Slider::mouseUp(e);
        }
    };
    Parameter correctionSlider_;
    Parameter driftSlider_;
    Parameter modulationSlider_;
    Parameter formantSlider_;
    Parameter gainSlider_;

    juce::Label  correctionLabel_;
    juce::Label  driftLabel_;
    juce::Label  modulationLabel_;
    juce::Label  formantLabel_;
    juce::Label  gainLabel_;
    juce::Label  rootLabel_;
    juce::Label  scaleLabel_;

    class ScaleChoice : public juce::ComboBox
    {
    public:
        void showPopup() override;
    private:
        TuneHoldHint hint;
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (e.source.isTouch()) hint.begin(*this,e,getTooltip());
            else juce::ComboBox::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (e.source.isTouch()) hint.drag(e);
            else juce::ComboBox::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            if (!e.source.isTouch()) juce::ComboBox::mouseUp(e);
            else if (hint.finish(e) && isEnabled()) showPopup();
        }
    };
    ScaleChoice rootBox_, scaleBox_;

    class Action final : public TuneHintButton
    {
    public:
        using TuneHintButton::TuneHintButton;
        void paintButton(juce::Graphics&,bool,bool) override;
    };
    Action projectButton_ { "Project" };
    Action presetButton_ { "Presets" };
    Action snapButton_   { "Snap" };
    Action renderButton_ { "Render" };
    Action replaceButton_ { "Replace Clip" };
    Action bypassButton_ { "Bypass" };

    void styleParameter (juce::Slider& s, double min, double max, double def, juce::String suffix);
    void styleLabel  (juce::Label& l, const juce::String& text, juce::Component& attachTo);
    void styleCombo  (juce::ComboBox& box);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexTuneToolBarComponent)
};

}} // namespace apex::vocaltune
