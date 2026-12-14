// =============================================================================
//  ApexTuneToolBarComponent.cpp
//  Full toolbar implementation.
//
//  Drop-in: Source/VocalTuneUI/ApexTuneToolBarComponent.cpp
// =============================================================================

#include "ApexTuneToolBarComponent.h"
#include "ApexTuneColors.h"

namespace apex { namespace vocaltune {

// -----------------------------------------------------------------------------
ApexTuneToolBarComponent::ApexTuneToolBarComponent()
{
    styleParameter (correctionSlider_, 0.0,   1.0,  1.0,   {});
    styleParameter (driftSlider_,      0.0,   1.0,  1.0,   {});
    styleParameter (modulationSlider_, 0.0,   1.0,  1.0,   {});
    styleParameter (formantSlider_,   -12.0, 12.0,  0.0,   " st");
    styleParameter (gainSlider_,      -24.0, 12.0,  0.0,   " dB");

    styleLabel (correctionLabel_, "Correction", correctionSlider_);
    styleLabel (driftLabel_,      "Drift",      driftSlider_);
    styleLabel (modulationLabel_, "Vibrato", modulationSlider_);
    styleLabel (formantLabel_,    "Formant",    formantSlider_);
    styleLabel (gainLabel_,       "Gain",       gainSlider_);
    styleLabel (rootLabel_,       "Root",       rootBox_);
    styleLabel (scaleLabel_,      "Scale",      scaleBox_);

    styleCombo (rootBox_);
    styleCombo (scaleBox_);

    static const char* roots[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    for (int i = 0; i < 12; ++i)
        rootBox_.addItem (roots[i], i + 1);

    static const char* scales[] = { "Chromatic", "Major", "Minor", "HarmonicMinor", "MelodicMinor",
                                    "MajorPentatonic", "MinorPentatonic", "Blues", "Dorian",
                                    "Phrygian", "Lydian", "Mixolydian", "Locrian" };
    for (int i = 0; i < 13; ++i)
        scaleBox_.addItem (scales[i], i + 1);

    rootBox_.setText ("C", juce::dontSendNotification);
    scaleBox_.setText ("Chromatic", juce::dontSendNotification);
    rootBox_.addListener (this);
    scaleBox_.addListener (this);

    addAndMakeVisible (snapButton_);
    addAndMakeVisible (renderButton_);
    addAndMakeVisible (bypassButton_);

    snapButton_  .addListener (this);
    renderButton_.addListener (this);
    bypassButton_.addListener (this);

    snapButton_  .setColour (juce::TextButton::buttonColourId,   Col::VocalTune::panelDivider());
    renderButton_.setColour (juce::TextButton::buttonColourId,   Col::VocalTune::panelDivider());
    snapButton_  .setColour (juce::TextButton::textColourOnId,   Col::VocalTune::text());
    renderButton_.setColour (juce::TextButton::textColourOnId,   Col::VocalTune::text());
    snapButton_  .setColour (juce::TextButton::textColourOffId,  Col::VocalTune::text());
    renderButton_.setColour (juce::TextButton::textColourOffId,  Col::VocalTune::text());

    bypassButton_.setColour (juce::ToggleButton::textColourId,         Col::VocalTune::text());
    bypassButton_.setColour (juce::ToggleButton::tickColourId,         Col::VocalTune::noteSlight());
    bypassButton_.setColour (juce::ToggleButton::tickDisabledColourId, Col::VocalTune::textDim());
}

// -----------------------------------------------------------------------------
ApexTuneToolBarComponent::~ApexTuneToolBarComponent() = default;

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::styleParameter (juce::Slider& s,
                                            double min, double max, double def,
                                            juce::String suffix)
{
    addAndMakeVisible (s);
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 22);
    s.setRange (min, max, 0.0);
    s.setNumDecimalPlacesToDisplay(2);
    s.setDoubleClickReturnValue(true, def);
    s.setValue (def, juce::dontSendNotification);
    s.setTextValueSuffix (suffix);

    s.setColour (juce::Slider::trackColourId,    Col::VocalTune::noteInTune());
    s.setColour (juce::Slider::backgroundColourId, Col::VocalTune::panelDivider());
    s.setColour (juce::Slider::thumbColourId,               Col::VocalTune::text());
    s.setColour (juce::Slider::textBoxTextColourId,         Col::VocalTune::text());
    s.setColour (juce::Slider::textBoxOutlineColourId,      juce::Colours::transparentBlack);
    s.setColour (juce::Slider::textBoxBackgroundColourId,   juce::Colours::transparentBlack);

    s.addListener (this);
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::styleLabel (juce::Label& l,
                                           const juce::String& text,
                                           juce::Component& /*attachTo*/)
{
    addAndMakeVisible (l);
    l.setText (text, juce::dontSendNotification);
    l.setJustificationType (juce::Justification::centred);
    l.setFont (juce::Font (12.0f, juce::Font::plain));
    l.setColour (juce::Label::textColourId, Col::VocalTune::textDim());
    l.setInterceptsMouseClicks (false, false);
}

void ApexTuneToolBarComponent::styleCombo (juce::ComboBox& box)
{
    addAndMakeVisible (box);
    box.setColour (juce::ComboBox::backgroundColourId, Col::VocalTune::panelDivider());
    box.setColour (juce::ComboBox::textColourId, Col::VocalTune::text());
    box.setColour (juce::ComboBox::outlineColourId, Col::VocalTune::panelDivider());
    box.setColour (juce::ComboBox::arrowColourId, Col::VocalTune::text());
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::paint (juce::Graphics& g)
{
    g.fillAll (Col::VocalTune::toolbarBg());

    // Bottom hairline divider.
    g.setColour (Col::VocalTune::panelDivider());
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::resized()
{
    if (getWidth() <= 0 || getHeight() <= 0) return;

    auto area = getLocalBounds().reduced(6,2);
    auto lower = area.removeFromBottom(36);
    auto parameters = area.reduced(1,0);
    const int width = parameters.getWidth()/5;
    auto place = [&](juce::Slider& slider, juce::Label& label)
    {
        auto bounds = parameters.removeFromLeft(width).reduced(2,0);
        label.setBounds(bounds.removeFromTop(16));
        slider.setBounds(bounds);
    };
    place(correctionSlider_, correctionLabel_); place(driftSlider_, driftLabel_);
    place(modulationSlider_, modulationLabel_); place(formantSlider_, formantLabel_); place(gainSlider_, gainLabel_);

    lower.removeFromRight(zoomArea().getWidth());
    const int actionWidth = juce::jmin(76, lower.getWidth()/6);
    bypassButton_.setBounds(lower.removeFromRight(actionWidth + 5));
    renderButton_.setBounds(lower.removeFromRight(actionWidth).reduced(2,1));
    snapButton_.setBounds(lower.removeFromRight(actionWidth).reduced(2,1));
    rootLabel_.setVisible(false);
    scaleLabel_.setVisible(false);
    rootBox_.setTitle("Scale root");
    scaleBox_.setTitle("Pitch scale");
    rootBox_.setBounds(lower.removeFromLeft(juce::jmin(72,lower.getWidth()/3)).reduced(2,1));
    scaleBox_.setBounds(lower.reduced(2,1));
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::sliderValueChanged (juce::Slider* s)
{
    if (s == &correctionSlider_  && onCorrectionChanged) onCorrectionChanged ((float) s->getValue());
    else if (s == &driftSlider_      && onDriftChanged)      onDriftChanged      ((float) s->getValue());
    else if (s == &modulationSlider_ && onModulationChanged) onModulationChanged ((float) s->getValue());
    else if (s == &formantSlider_    && onFormantChanged)    onFormantChanged    ((float) s->getValue());
    else if (s == &gainSlider_       && onGainChanged)       onGainChanged       ((float) s->getValue());
}

void ApexTuneToolBarComponent::comboBoxChanged (juce::ComboBox*)
{
    if (onScaleChanged)
        onScaleChanged (rootBox_.getText(), scaleBox_.getText());
}

void ApexTuneToolBarComponent::sliderDragStarted (juce::Slider*)
{
    if (onGestureStarted) onGestureStarted();
}

void ApexTuneToolBarComponent::sliderDragEnded (juce::Slider*)
{
    if (onGestureEnded) onGestureEnded();
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::buttonClicked (juce::Button* b)
{
    if (b == &snapButton_      && onSnapToScaleClicked) onSnapToScaleClicked();
    else if (b == &renderButton_    && onRenderClicked)      onRenderClicked();
    else if (b == &bypassButton_    && onBypassToggled)      onBypassToggled (bypassButton_.getToggleState());
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::setCorrectionValue (float v, juce::NotificationType nt)
{
    correctionSlider_.setValue ((double) v, nt);
}
void ApexTuneToolBarComponent::setDriftValue (float v, juce::NotificationType nt)
{
    driftSlider_.setValue ((double) v, nt);
}
void ApexTuneToolBarComponent::setModulationValue (float v, juce::NotificationType nt)
{
    modulationSlider_.setValue ((double) v, nt);
}
void ApexTuneToolBarComponent::setFormantValue (float v, juce::NotificationType nt)
{
    formantSlider_.setValue ((double) v, nt);
}

void ApexTuneToolBarComponent::setGainValue (float v, juce::NotificationType nt)
{
    gainSlider_.setValue ((double) v, nt);
}

void ApexTuneToolBarComponent::setScale (const juce::String& root,
                                         const juce::String& type,
                                         juce::NotificationType nt)
{
    rootBox_.setText (root, nt);
    scaleBox_.setText (type, nt);
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::setBypassed (bool b)
{
    bypassButton_.setToggleState (b, juce::dontSendNotification);
}

bool ApexTuneToolBarComponent::isBypassed() const
{
    return bypassButton_.getToggleState();
}

}} // namespace apex::vocaltune
