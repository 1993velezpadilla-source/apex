#include "G10BandFaderComponent.h"
#include "G10LookAndFeel.h"
#include "../G10Core/G10Processor.h"

namespace APEX {
namespace G10 {

namespace
{
// One conventional wheel notch moves 0.1 dB; Shift moves 0.025 dB. Convert
// those product-unit increments into normalized space so the real hosted
// parameter remains the only authority.
constexpr float kWheelSensitivity = 0.1f / (kBandMaxDb - kBandMinDb);
constexpr float kFineWheelSensitivity = 0.025f / (kBandMaxDb - kBandMinDb);

float normalizedWheelDelta (const juce::MouseEvent& e,
                            const juce::MouseWheelDetails& wheel) noexcept
{
    float amount = std::abs (wheel.deltaX) > std::abs (wheel.deltaY)
        ? -wheel.deltaX
        : wheel.deltaY;

    if (wheel.isReversed)
        amount = -amount;

    return amount * (e.mods.isShiftDown() ? kFineWheelSensitivity
                                           : kWheelSensitivity);
}
}

G10BandFaderComponent::G10BandFaderComponent (G10Parameter* param, int bandIndex)
    : param_ (param), bandIndex_ (bandIndex), eye_ (bandIndex)
{
    jassert (param != nullptr);
    jassert (bandIndex >= 0 && bandIndex < kNumBands);

    setViewportIgnoreDragFlag (true);
    addAndMakeVisible (eye_);
    addAndMakeVisible (gainLabel_);
    gainLabel_.setJustificationType (juce::Justification::centred);
    gainLabel_.setFont (G10Fonts::gain());
    gainLabel_.setEditable (false, true, false);
    gainLabel_.setKeyboardType (juce::TextInputTarget::decimalKeyboard);
    gainLabel_.setColour (juce::Label::textColourId, G10Colors::textPrimary());
    gainLabel_.setColour (juce::Label::outlineWhenEditingColourId, G10Colors::bandHalo (bandIndex));
    gainLabel_.onTextChange = [this]
    {
        if (param_ == nullptr) return;
        const auto text = gainLabel_.getText().trim();
        if (text.containsAnyOf ("0123456789"))
        {
            const float db = juce::jlimit (kBandMinDb, kBandMaxDb, text.getFloatValue());
            param_->beginChangeGesture();
            param_->setValueNotifyingHost ((db - kBandMinDb) / (kBandMaxDb - kBandMinDb));
            param_->endChangeGesture();
        }
        refreshFromParameter();
    };
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

G10BandFaderComponent::~G10BandFaderComponent()
{
    // The processor outlives its editor. Close a drag transaction if the host
    // removes the editor before JUCE can deliver the matching mouseUp.
    if (gestureActive_ && param_ != nullptr)
        param_->endChangeGesture();
}

float G10BandFaderComponent::trackTop() const noexcept { return getHeight() < 125 ? 46.0f : 49.0f; }
float G10BandFaderComponent::trackBottom() const noexcept
{
    return juce::jmax (trackTop() + 16.0f, (float) getHeight() - (getHeight() < 125 ? 37.0f : 43.0f));
}

float G10BandFaderComponent::yForDb (float db) const noexcept
{
    const float t = (db - kBandMinDb) / (kBandMaxDb - kBandMinDb);
    return trackBottom() - t * (trackBottom() - trackTop());
}

void G10BandFaderComponent::refreshFromParameter()
{
    if (param_ == nullptr)
        return;

    const float db = param_->getUnitsValue();
    const float y = yForDb (db);

    const int eyeW = juce::jmin (40, getWidth() - 8);
    const int eyeH = getHeight() < 125 ? 24 : 32;
    eye_.setBounds (getWidth() / 2 - eyeW / 2, (int) y - eyeH / 2, eyeW, eyeH);
    if (! gainLabel_.isBeingEdited())
        gainLabel_.setText ((db > 0.0f ? "+" : "") + juce::String (db, 1), juce::dontSendNotification);

    // JUCE invalidates old/new eye bounds and changed label text itself.
    // Between the start and end of a drag, only the gain strip between
    // handle positions can also have changed. Include sub-pixel movement.
    if (lastHandleY_ < 0.0f || lastDragging_ != dragging_)
        repaint();
    else if (lastHandleY_ != y)
    {
        const int top = (int) std::floor (juce::jmin (y, lastHandleY_)) - 2;
        const int bottom = (int) std::ceil (juce::jmax (y, lastHandleY_)) + 2;
        repaint (getWidth() / 2 - 2, top, 4, bottom - top);
    }
    lastHandleY_ = y;
    lastDragging_ = dragging_;
}

void G10BandFaderComponent::resized()
{
    lastHandleY_ = -1.0f;
    gainLabel_.setBounds (1, getHeight() - 25, getWidth() - 2, 24);
    refreshFromParameter();
}

void G10BandFaderComponent::paint (juce::Graphics& g)
{
    const int w = getWidth();
    const int x = w / 2;
    if constexpr (G10Colors::lite)
    {
        const auto bounds = getLocalBounds().reduced (2, 1);
        g.setColour (G10Colors::panel());
        g.fillRect (bounds);
        g.setColour (dragging_ ? G10Colors::bandHalo (bandIndex_) : G10Colors::panelLine());
        g.drawRect (bounds, 1);
        g.setColour (G10Colors::ctlTrack());
        g.fillRect (juce::Rectangle<float> ((float) x - 1.0f, trackTop(), 2.0f,
                                            trackBottom() - trackTop()));
    }
    else
    {
        g.setColour (G10Colors::panel().withAlpha (dragging_ ? 0.95f : 0.6f));
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f, 1.0f), 7.0f);
        if (dragging_)
        {
            g.setColour (G10Colors::bandHalo (bandIndex_).withAlpha (0.38f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2.5f, 1.5f), 7.0f, 1.0f);
        }

        // ---- Track (2px, fino) ---------------------------------------------------
        {
            juce::Path track;
            track.addRoundedRectangle ((float) x - 1.0f, trackTop(),
                                       2.0f, (trackBottom() - trackTop()),
                                       1.0f, 1.0f);
            g.setColour (G10Colors::ctlTrack());
            g.fillPath (track);
        }
    }

    // ---- Gain fill (0 dB -> handle, sutil, color de banda) -------------------
    {
        const float db = param_ != nullptr ? param_->getUnitsValue() : 0.0f;
        const float yHandle = yForDb (db);
        const float yZero = yForDb (0.0f);
        const float top = juce::jmin (yHandle, yZero);
        const float hgt = std::abs (yHandle - yZero);
        if (hgt > 0.5f)
        {
            const auto core = G10Colors::bandCore (bandIndex_);
            g.setColour (G10Colors::lite
                ? (core.getPerceivedBrightness() > 0.6f ? core : G10Colors::bandHalo (bandIndex_))
                : core.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> ((float) x - 1.0f, top, 2.0f, hgt));
        }
    }

    // ---- Scale lines + labels (+12 / 0 / -12) -------------------------------
    {
        g.setColour (G10Colors::panelLine());
        for (int db = -12; db <= 12; db += 6)
        {
            const float y = yForDb ((float) db);
            g.drawHorizontalLine ((int) y, (float) x - 8.0f, (float) x + 8.0f);
        }

        // Small ticks carry the scale without colliding with the band names.
        if (getWidth() >= 85 && (bandIndex_ == 0 || bandIndex_ == 5))
        {
            g.setFont (G10Fonts::db());
            g.setColour (G10Colors::textSecondary());
            g.drawText ("+12", 4, (int) trackTop() - 5, 20, 12, juce::Justification::centredLeft);
            g.drawText ("-12", 4, (int) trackBottom() - 5, 20, 12, juce::Justification::centredLeft);
        }
    }

    // ---- Frequency + musical name + gain ------------------------------------
    if (g.clipRegionIntersects ({ 0, 4, w, 29 }))
    {
        const G10BandInfo& info = kBandInfos[bandIndex_];
        const juce::Colour core = G10Colors::bandCore (bandIndex_);
        const juce::Colour halo = G10Colors::bandHalo (bandIndex_);

        g.setFont (G10Fonts::freq());
        g.setColour (core.getPerceivedBrightness() > 0.6f ? core : halo);
        g.drawText (info.frequencyLabel,
                    juce::Rectangle<int> (0, 5, w, 14),
                    juce::Justification::centred);

        g.setFont (G10Fonts::bandName());
        g.setColour (G10Colors::textSecondary());
        g.drawText (info.musicalName,
                    juce::Rectangle<int> (0, 21, w, 11),
                    juce::Justification::centred);
    }
}

void G10BandFaderComponent::mouseDown (const juce::MouseEvent& e)
{
    // JUCE sends mouseDown before mouseDoubleClick on the second click. Do not
    // arm a drag for that click; the dedicated reset handler owns the edit.
    if (owner_ || ! isEnabled()) return;
    owner_ = e.source;
    const auto start = e.getScreenPosition().toFloat();
    motion_.start(start.x, start.y, DAW::TouchParameterMotion::Axis::vertical);
    if (e.getNumberOfClicks() > 1)
    {
        dragging_ = false;
        return;
    }

    // A plain click must NOT modify the parameter. Only a drag edits it;
    // the value is first adopted in mouseDrag when the pointer moves.
    dragging_ = true;
    lastDragY_ = e.getPosition().y;
    dragStartDb_ = param_ != nullptr ? param_->getUnitsValue() : 0.0f;
    refreshFromParameter();
}

void G10BandFaderComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging_ || param_ == nullptr || ! owner_ || *owner_ != e.source)
        return;

    const auto point = e.getScreenPosition().toFloat();
    const float step = e.source.isTouch() ? motion_.move(point.x, point.y)
                                          : (float) (lastDragY_ - e.getPosition().y);
    if (e.source.isTouch() ? step == 0.f : std::abs(step) < 2.f)
        return;

    // Proper host gesture semantics: begin once, notify during the drag.
    if (! gestureActive_)
    {
        param_->beginChangeGesture();
        gestureActive_ = true;
    }

    // Relative motion prevents a jump when a finger lands beside the eye.
    // Keep precision useful even in a short landscape host.
    const float travel = juce::jmax (120.0f, trackBottom() - trackTop());
    const float sensitivity = (kBandMaxDb - kBandMinDb) / travel
                              * (e.mods.isShiftDown() ? 0.25f : 1.0f);
    const float db = juce::jlimit (kBandMinDb, kBandMaxDb,
        dragStartDb_ + step * sensitivity);
    param_->setValueNotifyingHost ((db - kBandMinDb) / (kBandMaxDb - kBandMinDb));
    dragStartDb_ = db;
    lastDragY_ = e.getPosition().y;
    refreshFromParameter();
}

void G10BandFaderComponent::mouseUp (const juce::MouseEvent& e)
{
    if (owner_ && *owner_ == e.source) finishDrag();
}

void G10BandFaderComponent::finishDrag()
{
    if (! owner_) return;
    owner_.reset();
    if (gestureActive_)
    {
        param_->endChangeGesture();
        gestureActive_ = false;
    }
    dragging_ = false;
    refreshFromParameter();
}

void G10BandFaderComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if ((owner_ && *owner_ != e.source) || ! isEnabled()) return;
    if (e.source.isTouch() && motion_.active()) return;
    if (param_ == nullptr)
        return;

    if (gestureActive_)
    {
        param_->endChangeGesture();
        gestureActive_ = false;
    }

    dragging_ = false;

    // Reset to the product's exact unity value, independently of any future
    // change to the parameter's general-purpose default policy.
    constexpr float unityNormalized = (0.0f - kBandMinDb) / (kBandMaxDb - kBandMinDb);
    if (param_->getValue() == unityNormalized)
    {
        refreshFromParameter();
        return;
    }

    param_->beginChangeGesture();
    param_->setValueNotifyingHost (unityNormalized);
    param_->endChangeGesture();
    refreshFromParameter();
}

void G10BandFaderComponent::mouseWheelMove (const juce::MouseEvent& e,
                                            const juce::MouseWheelDetails& wheel)
{
    if (param_ == nullptr || gestureActive_ || owner_ || e.mods.isAnyMouseButtonDown())
        return;

    const float oldValue = param_->getValue();
    const float newValue = juce::jlimit (0.0f, 1.0f,
                                         oldValue + normalizedWheelDelta (e, wheel));
    if (newValue == oldValue)
        return;

    // One wheel event is one complete, balanced host edit. This cannot leave
    // a gesture open if inertial scrolling ends or the editor is destroyed.
    param_->beginChangeGesture();
    param_->setValueNotifyingHost (newValue);
    param_->endChangeGesture();
    refreshFromParameter();
}

} // namespace G10
} // namespace APEX
