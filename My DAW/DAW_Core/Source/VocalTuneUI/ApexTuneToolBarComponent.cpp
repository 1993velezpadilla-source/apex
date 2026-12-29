// =============================================================================
//  ApexTuneToolBarComponent.cpp
//  Full toolbar implementation.
//
//  Drop-in: Source/VocalTuneUI/ApexTuneToolBarComponent.cpp
// =============================================================================

#include "../UICore/GraphicsQuality.h"
#include "ApexTuneToolBarComponent.h"
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include "ApexTuneColors.h"
#include "../UICore/ApexSelectionSheet.h"
#include "../VocalTuneCore/ApexScaleSnapCore.h"

namespace apex { namespace vocaltune {

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::ScaleChoice::showPopup()
{
    auto* parent = findParentComponentOfClass<ApexTuneToolBarComponent>();
    if (!parent || !parent->getParentComponent()) return;
    auto* editor = parent->getParentComponent();
    const bool roots = getNumItems() == 12;
    const int columns = roots ? 4 : 3;
    const int rows = (getNumItems() + columns - 1) / columns;
    const int w = juce::jmin(roots ? 332 : 342, editor->getWidth() - 30) / columns;
    const int h = juce::jlimit(26, 44, (editor->getHeight() - 52) / rows);
    class Grid final : public juce::Component
    {
    public:
        juce::OwnedArray<juce::ToggleButton> cells;
    };
    auto grid = std::make_unique<Grid>();
    grid->setSize(columns*w, rows*h);
    for (int i = 0; i < getNumItems(); ++i)
    {
        const int id = getItemId(i);
        const auto label = getItemText(i).replace("Pentatonic", " pent.").replace("HarmonicMinor", "Harmonic minor")
                                         .replace("MelodicMinor", "Melodic minor");
        auto* cell = grid->cells.add(new juce::ToggleButton(label));
        cell->setClickingTogglesState(false);
        cell->setToggleState(id==getSelectedId(),juce::dontSendNotification);
        cell->setBounds((i%columns)*w+1,(i/columns)*h+1,w-2,h-2);
        cell->onClick = [safe=juce::Component::SafePointer<ScaleChoice>(this), cell, id] {
            if (auto* box = cell->findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
            if (safe) safe->setSelectedId(id, juce::sendNotificationSync);
        };
        grid->addAndMakeVisible(cell);
    }
    juce::CallOutBox::launchAsynchronously(std::move(grid), editor->getLocalArea(this, getLocalBounds()), editor);
}

void ApexTuneToolBarComponent::Action::paintButton(juce::Graphics& g,bool over,bool down)
{
    auto r=getLocalBounds().toFloat().reduced(.5f);
    const bool snap = getButtonText()=="Snap";
    const bool on = getToggleState() || snap;
    const bool bypass = getButtonText()=="Bypass" && getToggleState();
    const auto accent=juce::Colour(bypass ? 0xffffc082 : snap ? 0xffff71ae : 0xff7fe6dc);
    g.setColour(on ? accent.withAlpha(down ? .32f : .15f) : juce::Colour(over || down ? 0xff392c48 : 0xff221c30));
    g.fillRoundedRectangle(r,8.f);
    g.setColour(on ? accent.withAlpha(.65f) : juce::Colour(0xff473853));
    g.drawRoundedRectangle(r.reduced(.5f),8.f,1.f);
    g.setColour(on ? accent : juce::Colour(0xffede5f3));
    g.setFont(juce::FontOptions(getWidth()>=60 ? 13.f : 11.5f,juce::Font::bold));
    g.drawFittedText(getButtonText(),getLocalBounds().reduced(2,0),juce::Justification::centred,1);
}

ApexTuneToolBarComponent::ApexTuneToolBarComponent()
{
    styleParameter (correctionSlider_, 0.0,   1.0,  1.0,   {});
    styleParameter (driftSlider_,      0.0,   2.0,  1.0,   {});
    styleParameter (modulationSlider_, 0.0,   2.0,  1.0,   {});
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

    correctionSlider_.setTooltip("Blend the detected pitch toward the target. 100% reaches the target. Double-tap to reset.");
    driftSlider_.setTooltip("Adjust slow pitch movement. 100% keeps the original drift. Lower values steady sustained notes.");
    modulationSlider_.setTooltip("Control vibrato depth. 100% keeps the original movement. Increase it to add emphasis.");
    formantSlider_.setTooltip("Shift the vocal tone in semitones without moving the note. Double-tap to reset to zero.");
    gainSlider_.setTooltip("Adjust note level in dB. Double-tap for unity gain. With no selection, edits affect the clip.");
    rootBox_.setTooltip("Choose this clip's root note. Project restores the link to the song key.");
    scaleBox_.setTooltip("Choose which notes are in key. Use Snap to move notes into the scale.");
    presetButton_.setTooltip("Apply correction, drift and vibrato together to selected notes or the whole clip.");
    renderButton_.setTooltip("Render the current pitch edits for this take.");
    bypassButton_.setTooltip("Compare the original and tuned audio without losing your edits.");

    static const char* roots[] = { "C / B#", "C# / Db", "D", "D# / Eb", "E / Fb", "F / E#", "F# / Gb", "G", "G# / Ab", "A", "A# / Bb", "B / Cb" };
    for (int i = 0; i < 12; ++i)
        rootBox_.addItem (roots[i], i + 1);

    static const char* scales[] = { "Chromatic", "Major", "Minor", "HarmonicMinor", "MelodicMinor",
                                    "MajorPentatonic", "MinorPentatonic", "Blues", "Dorian",
                                    "Phrygian", "Lydian", "Mixolydian", "Locrian" };
    for (int i = 0; i < 13; ++i)
        scaleBox_.addItem (scales[i], i + 1);

    rootBox_.setSelectedId (1, juce::dontSendNotification);
    scaleBox_.setText ("Chromatic", juce::dontSendNotification);
    rootBox_.addListener (this);
    scaleBox_.addListener (this);

    addAndMakeVisible(projectButton_);
    projectButton_.setTooltip("Follow the project key. Choose a root or scale to override this clip.");
    projectButton_.onClick=[this]{ if (onFollowProject) onFollowProject(); };
    bypassButton_.setClickingTogglesState(true);
    snapButton_.setTooltip("Snap selected notes to the scale. With no selection, snap the clip.");
    addAndMakeVisible (presetButton_);
    presetButton_.setColour(juce::TextButton::buttonColourId, Col::VocalTune::panelDivider());
    presetButton_.setColour(juce::TextButton::textColourOffId, Col::VocalTune::text());
    presetButton_.onClick = [this] {
        struct Recipe { const char* name; float correction, drift, vibrato; };
        static constexpr Recipe recipes[] = {
            {"Original Pitch",0,1,1}, {"Gentle Touch",.28f,.95f,1},
            {"Natural Lead",.48f,.82f,1}, {"Smooth Ballad",.55f,.65f,1},
            {"Straight Verse",.72f,.55f,.88f}, {"Polished Hook",.84f,.42f,.82f},
            {"Tight Doubles",.92f,.27f,.6f}, {"Hard Tune",1,0,0},
            {"Steady Sustain",.68f,.2f,1}, {"Vibrato Lift",.4f,.9f,1.18f}
        };
        std::vector<DAW::UI::ApexSelectionSheet::Choice> rows;
        for (int i=0; i<(int)std::size(recipes); ++i)
            rows.push_back({i+1, recipes[i].name, juce::String(juce::roundToInt(recipes[i].correction*100))
                +"% tune   "+juce::String(juce::roundToInt(recipes[i].drift*100))
                +"% drift   "+juce::String(juce::roundToInt(recipes[i].vibrato*100))+"% vibrato", true});
        juce::Component::SafePointer<ApexTuneToolBarComponent> safe(this);
        DAW::UI::ApexSelectionSheet::show(presetButton_, "Vocal Tune presets",std::move(rows),
            [safe](int id) {
                if (!safe || !safe->onPreset || id<1 || id>(int)std::size(recipes)) return;
                const auto& r=recipes[id-1];
                safe->onPreset(r.correction,r.drift,r.vibrato);
            });
    };
    addAndMakeVisible (snapButton_);
    addAndMakeVisible (renderButton_);
    // Only project clip sessions can commit a source. A transfer plug-in
    // or the standalone editor has no arrangement clip to replace.
    addChildComponent(replaceButton_);
    replaceButton_.setTooltip("Replace this clip with its tuned audio and remove its live tuning. Undo restores both.");
    addAndMakeVisible (bypassButton_);

    snapButton_  .addListener (this);
    renderButton_.addListener (this);
    bypassButton_.addListener (this);


}

// -----------------------------------------------------------------------------
ApexTuneToolBarComponent::~ApexTuneToolBarComponent() = default;

// -----------------------------------------------------------------------------
juce::Label* ApexTuneToolBarComponent::ParameterSkin::createSliderTextBox(juce::Slider& s)
{
    auto* box=juce::LookAndFeel_V4::createSliderTextBox(s);
    box->setFont(juce::FontOptions(s.getWidth()<132 ? 11.5f : 13.f,juce::Font::bold));
    box->setBorderSize(juce::BorderSize<int>(0));
    box->setJustificationType(juce::Justification::centred);
    return box;
}

juce::Slider::SliderLayout ApexTuneToolBarComponent::ParameterSkin::getSliderLayout(juce::Slider& s)
{
    auto r = s.getLocalBounds().reduced(5, 2);
    if (s.getWidth()<92) r.removeFromTop(15);
    auto top = r.removeFromTop(s.getWidth()<92?16:19);
    juce::Slider::SliderLayout layout;
    layout.textBoxBounds = s.getWidth()<92? top : top.removeFromRight(juce::jmin(top.getWidth()/2, 66));
    layout.sliderBounds = r.reduced(s.getWidth()<92 ? 4 : 7, 0);
    return layout;
}

void ApexTuneToolBarComponent::ParameterSkin::drawLinearSlider(juce::Graphics& g, int x, int y, int width,
    int height, float thumb, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const float mid = y + height * .5f;
    const auto accent = s.findColour(juce::Slider::trackColourId);
    g.setColour(juce::Colour(0xff454458));
    g.fillRoundedRectangle((float)x, mid-2, (float)width, 4, 2);
    // A dash in the value box and a dotted rail indicate a mixed selection.
    // Never show a stale thumb from the last note as a common value.
    if ((bool)s.getProperties().getWithDefault("mixed",false) && !s.isMouseButtonDown())
    {
        g.setColour(accent.withAlpha(.75f));
        for (int px=x+3;px<x+width-2;px+=7) g.fillEllipse((float)px-1,mid-1,2.f,2.f);
        return;
    }
    const double neutral = s.getDoubleClickReturnValue();
    const float ref = x + width * (float)s.valueToProportionOfLength(s.getMinimum() < 0 ? 0. : s.getMinimum());
    g.setColour(accent); g.fillRoundedRectangle(std::min(ref,thumb),mid-2,std::abs(thumb-ref),4,2);
    const float mark = x + width * (float)s.valueToProportionOfLength(neutral);
    g.setColour(juce::Colour(0xffc7bcd2)); g.drawVerticalLine(juce::roundToInt(mark),mid-5,mid+5);
    const float radius = s.isMouseButtonDown() ? 7.f : 5.75f;
    g.setColour(accent.withAlpha(.16f));
    g.fillEllipse(thumb-radius-3,mid-radius-3,2*radius+6,2*radius+6);
    g.setColour(accent);
    g.fillEllipse(thumb-radius,mid-radius,2*radius,2*radius);
    g.setColour(juce::Colour(0xff191222));
    g.fillEllipse(thumb-2.5f,mid-2.5f,5.f,5.f);
}

void ApexTuneToolBarComponent::setMixedValues(const std::array<bool, 5>& mixed)
{
    size_t i = 0;
    for (auto* s : {&correctionSlider_, &driftSlider_, &modulationSlider_, &formantSlider_, &gainSlider_})
    {
        if ((bool)s->getProperties().getWithDefault("mixed", false) != mixed[i])
        {
            s->getProperties().set("mixed", mixed[i]);
            s->updateText();
            s->repaint();
        }
        ++i;
    }
}

void ApexTuneToolBarComponent::styleParameter (juce::Slider& s,
                                            double min, double max, double def,
                                            juce::String suffix)
{
    addAndMakeVisible (s);
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 22);
    s.setLookAndFeel(&parameterSkin_);
    s.setSliderSnapsToMousePosition(false);
    // Relative drag across the entire slider, including the title. Only
    // the editable number intercepts input; touching the rail never jumps.
    s.setMouseDragSensitivity(160);
    s.setVelocityBasedMode(false);
    s.setRange(min, max, .01);
    const bool percent = suffix.isEmpty();
    s.textFromValueFunction = [&s, percent, suffix](double value) {
        if ((bool)s.getProperties().getWithDefault("mixed", false)) return juce::String::fromUTF8("—");
        return percent ? juce::String(juce::roundToInt(value * 100)) + "%"
                       : juce::String(value, 1) + suffix;
    };
    s.valueFromTextFunction = [percent](const juce::String& text) {
        return text.retainCharacters("0123456789+-.").getDoubleValue() / (percent ? 100. : 1.);
    };
    s.setNumDecimalPlacesToDisplay(2);
    s.setDoubleClickReturnValue(true, def);
    s.setValue (def, juce::dontSendNotification);


    s.setColour (juce::Slider::trackColourId,    (&s == &gainSlider_ || &s == &formantSlider_) ? juce::Colour(0xff73dfd4) : juce::Colour(0xffff70ad));
    s.setColour (juce::Slider::backgroundColourId, Col::VocalTune::panelDivider());
    s.setColour (juce::Slider::thumbColourId,               Col::VocalTune::text());
    s.setColour (juce::Slider::textBoxTextColourId, s.findColour(juce::Slider::trackColourId).brighter(.22f));
    s.setColour (juce::Slider::textBoxOutlineColourId,      juce::Colours::transparentBlack);
    s.setColour (juce::Slider::textBoxBackgroundColourId,   juce::Colours::transparentBlack);

    s.addListener (this);
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::styleLabel (juce::Label& l,
                                           const juce::String& text,
                                           juce::Component& attachTo)
{
    attachTo.setTitle(text);
    addAndMakeVisible (l);
    l.setText (text, juce::dontSendNotification);
    l.setBorderSize(juce::BorderSize<int>(0));
    l.setJustificationType (juce::Justification::centredLeft);
    l.setFont (juce::Font (juce::FontOptions(11.5f, juce::Font::bold)));
    l.setColour (juce::Label::textColourId, juce::Colour(0xffece3f4));
    l.setInterceptsMouseClicks (false, false);
}

void ApexTuneToolBarComponent::ParameterSkin::drawComboBox(juce::Graphics& g,int w,int h,bool down,
    int,int,int,int,juce::ComboBox& box)
{
    const auto face=box.getLocalBounds().toFloat().reduced(.75f);
    g.setColour(juce::Colour(down?0xff313249:0xff1d1e31));
    g.fillRoundedRectangle(face,7.f);
    g.setColour(juce::Colour(box.isMouseOver(true)||box.hasKeyboardFocus(true)?0xffac9fca:0xff484860));
    g.drawRoundedRectangle(face,7.f,1.f);
    const float x=(float)w-11.f,y=.5f*h;
    g.setColour(juce::Colour(0xffc4bcd9));
    g.drawLine(x-4,y-1.5f,x,y+2,1.65f);
    g.drawLine(x,y+2,x+4,y-1.5f,1.65f);
}
void ApexTuneToolBarComponent::ParameterSkin::positionComboBoxText(juce::ComboBox& box,juce::Label& label)
{
    label.setInterceptsMouseClicks(false,false);
    label.setBorderSize(juce::BorderSize<int>(0));
    label.setBounds(5,0,juce::jmax(0,box.getWidth()-23),box.getHeight());
    label.setFont(juce::FontOptions(box.getWidth()>=88 ? 13.f:11.5f,juce::Font::bold));
}
void ApexTuneToolBarComponent::styleCombo (juce::ComboBox& box)
{
    addAndMakeVisible (box);
    box.setLookAndFeel(&parameterSkin_);
    box.setColour (juce::ComboBox::backgroundColourId, Col::VocalTune::panelDivider());
    box.setColour (juce::ComboBox::textColourId, Col::VocalTune::text());
    box.setColour (juce::ComboBox::outlineColourId, Col::VocalTune::panelDivider());
    box.setColour (juce::ComboBox::arrowColourId, Col::VocalTune::text());
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour(0xff100f1c));

    for (auto* s : {&correctionSlider_, &driftSlider_, &modulationSlider_, &formantSlider_, &gainSlider_})
    {
        auto face = s->getBounds().toFloat();
        if (::DAW::graphics::isLite())
        {
            if(!g.clipRegionIntersects(s->getBounds().expanded(1))) continue;
            ::APEX::LitePluginPaint::plate(g,face,::APEX::LitePluginPaint::control);
        }
        else
        {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff222336),face.getTopLeft(),
                                juce::Colour(0xff171725),face.getBottomLeft(),false));
            g.fillRoundedRectangle(face, 7.f);
            g.setColour(juce::Colour(0xff383950));
            g.drawRoundedRectangle(face.reduced(.5f),7.f,1.f);
        }
        auto pill=parameterSkin_.getSliderLayout(*s).textBoxBounds.toFloat()
            .translated(face.getX(),face.getY()).reduced(0.f,1.f);
        const auto accent=s->findColour(juce::Slider::trackColourId);
        g.setColour(accent.withAlpha(.125f));
        g.fillRoundedRectangle(pill,5.f);
        if (s->isMouseButtonDown())
        {
            g.setColour(accent.withAlpha(.75f));
            g.drawRoundedRectangle(face.reduced(.75f),7.f,1.25f);
        }
    }
    // Bottom hairline divider.
    g.setColour (Col::VocalTune::panelDivider());
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
}

// -----------------------------------------------------------------------------
void ApexTuneToolBarComponent::resized()
{
    if (getWidth() <= 0 || getHeight() <= 0) return;

    auto area = getLocalBounds().reduced(6,2);
    auto lower = area.removeFromBottom(zoomArea().getHeight());
    const bool narrow=getWidth()<540;
    auto choices=narrow?area.removeFromBottom(36):juce::Rectangle<int>{};
    auto parameters = area.reduced(1,0);
    const int width = parameters.getWidth()/5;
    auto place = [&](juce::Slider& slider, juce::Label& label)
    {
        auto bounds = parameters.removeFromLeft(&slider==&gainSlider_ ? parameters.getWidth() : width).reduced(2,0);
        slider.setBounds(bounds.reduced(0, 2));
        auto title = slider.getBounds().reduced(5, 2).removeFromTop(19);
        const bool compact=title.getWidth()<121;
        label.setFont(juce::FontOptions(compact ? 11.f : 13.f,juce::Font::bold));
        if (&slider==&correctionSlider_) label.setText(compact ? "Correct" : "Correction",juce::dontSendNotification);
        if (slider.getWidth()<92)
        {
            title.setHeight(15);
            label.setJustificationType(juce::Justification::centred);
        }
        else
        {
            title.removeFromRight(juce::jmin(title.getWidth()/2,66));
            label.setJustificationType(juce::Justification::centredLeft);
        }
        label.setBounds(title);
    };
    place(correctionSlider_, correctionLabel_); place(driftSlider_, driftLabel_);
    place(modulationSlider_, modulationLabel_); place(formantSlider_, formantLabel_); place(gainSlider_, gainLabel_);

    lower.removeFromRight(zoomArea().getWidth());
    const bool canReplace = replaceButton_.isVisible();
    const int actionWidth = narrow ? lower.getWidth()/4 : juce::jlimit(40,83,lower.getWidth()/(canReplace ? 9 : 8));
    if (!narrow) projectButton_.setBounds(lower.removeFromLeft(actionWidth).reduced(2,1));
    bypassButton_.setBounds(lower.removeFromRight(actionWidth).reduced(2,1));
    if (canReplace && !narrow)
        replaceButton_.setBounds(lower.removeFromRight(actionWidth + actionWidth/3).reduced(2,1));
    renderButton_.setBounds(lower.removeFromRight(actionWidth).reduced(2,1));
    snapButton_.setBounds(lower.removeFromRight(actionWidth).reduced(2,1));
    presetButton_.setBounds(lower.removeFromRight(actionWidth).reduced(2,1));
    if (narrow)
    {
        lower=choices;
        projectButton_.setBounds(lower.removeFromLeft(juce::jmin(90,getWidth()/4)).reduced(2,1));
        if (canReplace)
            replaceButton_.setBounds(lower.removeFromRight(juce::jmin(108, getWidth()/4)).reduced(2,1));
    }
    if (canReplace)
        replaceButton_.setButtonText(!replaceButton_.isEnabled() ? "Writing..." :
                                     replaceButton_.getWidth() < 86 ? "Replace" : "Replace Clip");
    rootLabel_.setVisible(false);
    scaleLabel_.setVisible(false);
    rootBox_.setTitle("Scale root");
    scaleBox_.setTitle("Pitch scale");
    rootBox_.setBounds(lower.removeFromLeft(juce::jmin(110,lower.getWidth()*2/5)).reduced(2,1));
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
        onScaleChanged (rootBox_.getText().upToFirstOccurrenceOf(" ",false,false), scaleBox_.getText());
}

void ApexTuneToolBarComponent::sliderDragStarted (juce::Slider*)
{
    repaint();
    if (onGestureStarted) onGestureStarted();
}

void ApexTuneToolBarComponent::sliderDragEnded (juce::Slider*)
{
    repaint();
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
    const int pitchClass = ApexScaleSnapCore::pitchClassFromRoot(root);
    if (pitchClass >= 0) rootBox_.setSelectedId(pitchClass + 1, nt);
    else rootBox_.setText(root, nt);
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
