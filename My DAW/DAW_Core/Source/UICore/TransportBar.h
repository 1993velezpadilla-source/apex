#pragma once
#if defined(APEX_LITE) && APEX_LITE
#include "ApexLitePaint.h"
#endif
#include "GraphicsQuality.h"
#include "ApexSelectionSheet.h"
#include "TouchTransportSlider.h"
#include "../StateCore/ProjectKeyName.h"
#include <JuceHeader.h>
#include "../ThemeCore/Theme.h"
#include "../ControlsCore/ModernControls.h"
#include "CursorThemeCore.h"
#include "../TransportCore/TransportController.h"
#include "../ActionCore/ActionManager.h"
#include "../ActionCore/ActionID.h"
#include "ClickToolbarStrip.h"
#include "TempoEntryPanel.h"
#include "MobileTransportPortrait.h"
#include "ApexPhoneToolsVisuals.h"
#include "FloatingGlass.h"
#include "ButtonTapFeedback.h"
#include "ToolbarPress.h"
#include "MobilePanelGeometry.h"
#include "ArrangementHeaderLayout.h"
#include "../CommandCore/CommandManager.h"
#include "../Automation/AutomationSystemCore.h"
#include "../AutomationCore/PluginAutomationRecorderCore.h"

#if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
namespace juce { bool apexAndroidLowMemoryGraphicsEnabled() noexcept; }
#endif

namespace DAW {

// ─── TempoDisplay ──────────────────────────────────────────────────────────
// LED-style BPM readout — drag vertically or scroll wheel to change,
// double click or double tap for exact entry and tap tempo
class TempoDisplay : public juce::Component, private TransportController::Listener
{
public:
    explicit TempoDisplay(TransportController& transport)
        : transport_(transport) { transport_.addListener(this); setSize(140, 44); }
    ~TempoDisplay() override { transport_.removeListener(this); }
    void tempoChanged(double) override { repaint(); }

    void setShowLabel(bool shouldShow) { showLabel_ = shouldShow; repaint(); }
    void setCompactPhoneStyle(bool compact) { if (compactPhone_ != compact) { compactPhone_ = compact; repaint(); } }

    void paint(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        auto& a = t.apex;
        auto b  = getLocalBounds().toFloat().reduced(2.f, 4.f);
        if (compactPhone_)
        {
            auto value = b.removeFromTop(b.getHeight()*0.62f);
            g.setFont(juce::Font(juce::FontOptions(16.f, juce::Font::bold)));
            g.setColour(a.color.textPrimary);
            g.drawFittedText(TempoEntryPanel::formatBpm(transport_.getTempo()), value.toNearestInt(),juce::Justification::centred,1,0.8f);
            g.setColour(a.color.textSecondary);
            g.setFont(juce::Font(juce::FontOptions(10.f)));
            g.drawText("BPM",b,juce::Justification::centred);
            return;
        }

        g.setColour(a.color.deepestB);
        g.fillRoundedRectangle(b, a.metric.radiusControl);
        g.setColour(a.color.borderSoftA);
        g.drawRoundedRectangle(b, a.metric.radiusControl, a.metric.strokeThin);

        // BPM value — cyan signal LED (monospaced tabular numerics)
        auto valArea = b;
        juce::Rectangle<float> labelArea;
        if (showLabel_)
        {
            valArea = b.withTrimmedRight(38.f);
            labelArea = b.removeFromRight(36.f);
        }

        auto tempStr = TempoEntryPanel::formatBpm(transport_.getTempo());
        g.setFont(juce::Font(juce::Font::getDefaultMonospacedFontName(), 18.f, juce::Font::bold));
        g.setColour(a.color.cyan.withAlpha(0.18f));
        g.drawText(tempStr, valArea.translated(0, 1), juce::Justification::centredRight);
        g.setColour(a.color.cyan);
        g.drawText(tempStr, valArea, juce::Justification::centredRight);

        if (showLabel_)
        {
            g.setFont(t.fonts.small);
            g.setColour(a.color.textSecondary);
            g.drawText("BPM", labelArea, juce::Justification::centredLeft);
        }
    }

    void mouseWheelMove(const juce::MouseEvent&,
                        const juce::MouseWheelDetails& w) override
    {
        transport_.setTempo(transport_.getTempo() + (w.deltaY > 0 ? 1.0 : -1.0));
        repaint();
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.source.isTouch())
        {
            if (!tempoTouch_.begin(e.source.getIndex())) return;
        }
        else tempoTouch_.clear();
        dragStartTempo_ = transport_.getTempo();
    }

    void mouseDoubleClick(const juce::MouseEvent&) override
    {
        if (popup_ != nullptr) return;
        juce::Component::SafePointer<TempoDisplay> owner(this);
        auto panel = std::make_unique<TempoEntryPanel>(transport_.getTempo(), [owner](double bpm) {
            if (owner != nullptr)
            {
                owner->transport_.setTempo(bpm);
                owner->repaint();
            }
        });
        auto* parent = getTopLevelComponent();
        auto& popup = juce::CallOutBox::launchAsynchronously(std::move(panel),
            parent->getLocalArea(this, getLocalBounds()), parent);
        popup.setDismissalMouseClicksAreAlwaysConsumed(true);
        popup_ = &popup;
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (popup_ != nullptr || !e.mouseWasDraggedSinceMouseDown()) return;
        int dy = e.getDistanceFromDragStartY();
        if (e.source.isTouch())
        {
            if (tempoTouch_.direction(e.source.getIndex(), float(e.getDistanceFromDragStartX()), float(dy))
                != TouchIntent::Phase::vertical) return;
            dy -= juce::jlimit(-7,7,dy);
        }
        transport_.setTempo(dragStartTempo_ - dy * 0.3);
        repaint();
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (tempoTouch_.owns(e.source.getIndex())) tempoTouch_.clear();
    }
    void visibilityChanged() override { if (!isShowing()) tempoTouch_.clear(); }

private:
    TouchIntent tempoTouch_;
    TransportController& transport_;
    juce::Component::SafePointer<juce::CallOutBox> popup_;
    double dragStartTempo_ = 120.0;
    bool         showLabel_ = true;
    bool         compactPhone_ = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TempoDisplay)
};

class ProjectKeyDisplay : public juce::Component
{
public:
    ~ProjectKeyDisplay() override { keyBox_.setLookAndFeel(nullptr); }
    void setCompactPhoneStyle(bool compact)
    {
        if (compactPhone_ == compact) return;
        compactPhone_ = compact;
        const auto& a = Theme::getInstance().apex;
        keyBox_.setLookAndFeel(compact ? &keyLook_ : nullptr);
        if (compact) keyBox_.setColour(juce::ComboBox::textColourId,a.color.textPrimary);
        else keyBox_.removeColour(juce::ComboBox::textColourId);
        keyBox_.setTextWhenNothingSelected(compact ? "Scale" : (showLabel_ ? "Key" : ""));
        resized(); repaint();
    }
    ProjectKeyDisplay()
    {
        addAndMakeVisible(keyBox_);
        keyBox_.setJustificationType(juce::Justification::centred);
        keyBox_.setTextWhenNothingSelected("Key");

        for (int index=0; index<24; ++index)
            keyBox_.addItem(projectKeyName(index), index+1);

        keyBox_.onChange = [this]()
        {
            if (onKeyChanged)
                onKeyChanged(getSelectedKeyText());
        };
    }

    void paint(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        auto& a = t.apex;
        auto b = getLocalBounds().toFloat().reduced(2.f, 4.f);
        if (compactPhone_)
        {
            g.setColour(a.color.borderSoftB);
            g.fillRect(b.getX(),b.getY()+3.f,1.f,juce::jmax(0.f,b.getHeight()-6.f));
            return;
        }

        g.setColour(a.color.deepestB);
        g.fillRoundedRectangle(b, a.metric.radiusControl);
        g.setColour(a.color.borderSoftA);
        g.drawRoundedRectangle(b, a.metric.radiusControl, a.metric.strokeThin);
    }

    void resized() override
    {
        keyBox_.setBounds(getLocalBounds().reduced(compactPhone_ ? 5 : 8, compactPhone_ ? 2 : 8));
    }

    juce::String getSelectedKeyText() const
    {
        const auto text = keyBox_.getText().trim();
        return text.isEmpty() ? juce::String{} : text;
    }

    void setSelectedKeyText(const juce::String& text)
    {
        const auto wanted = text.trim();
        if (wanted.isEmpty())
        {
            keyBox_.setSelectedId(0, juce::dontSendNotification);
            return;
        }

        for (int i = 0; i < keyBox_.getNumItems(); ++i)
        {
            if (keyBox_.getItemText(i).compareIgnoreCase(wanted) == 0)
            {
                keyBox_.setSelectedId(keyBox_.getItemId(i), juce::dontSendNotification);
                return;
            }
        }

        keyBox_.setText(wanted, juce::dontSendNotification);
    }

    std::function<void(const juce::String&)> onKeyChanged;

    void setShowLabel(bool shouldShow)
    {
        showLabel_ = shouldShow;
        keyBox_.setTextWhenNothingSelected(compactPhone_ ? "Scale" : (showLabel_ ? "Key" : ""));
        repaint();
    }

private:
    phoneui::KeyLook keyLook_;
    ::DAW::UI::ApexChoiceBox keyBox_;
    bool showLabel_ = true;
    bool compactPhone_ = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProjectKeyDisplay)
};

// ─── TransportBar ──────────────────────────────────────────────────────────
class TransportBar : public juce::Component,
                     public juce::TooltipClient,
                     public juce::Timer
{
public:
    /** Quick-access callbacks for panels — wired from MainComponent */
    std::function<void()> onQuickAccessSidePanel;
    std::function<void()> onQuickAccessFxBrowser;
    std::function<void()> onOpenFloatingMixer;
    std::function<void()> onOpenBubblegumSends;
    struct PhoneToolEntry
    {
        juce::String label;
        std::function<void()> action;
        bool keepOpen = false;
        bool enabled = true;
        bool available() const { return enabled && static_cast<bool>(action); }
    };
    void setPhoneZoomButtonsVisible(bool visible)
    {
        if (phoneZoomButtonsVisible_ == visible) return;
        phoneZoomButtonsVisible_ = visible;
        if (phoneToolsOverlay_) phoneToolsOverlay_->setVisible(false);
    }
    std::function<std::vector<PhoneToolEntry>()> phoneEditingTools;
    std::function<void()> onToggleMultipleSelect;
    std::function<juce::String()> phoneActiveTool;
    std::function<std::vector<PhoneToolEntry>()> phoneTransportTools;

    void setPhoneLayout(bool enabled)
    {
        if (phoneLayout_ == enabled) return;
        phoneLayout_ = enabled;
        resized();
        repaint();
    }

    // The header is a sibling of the bottom deck, never an overlay on the arranger.
    void setPremiumPhoneHeader(juce::Component& parent, juce::Rectangle<int> bounds,
                               bool landscape = false, bool fullscreen = false,
                               int leftInset = 0, int rightInset = 0, int bottomInset = 0)
    {
        // These are only the insets inside this component. A safe-area
        // parent can already have removed one or both side margins.
        if (bounds.isEmpty()) leftInset = rightInset = bottomInset = 0;
        if (leftInset != deckLeft_ || rightInset != deckRight_ || bottomInset != deckBottom_)
        {
            phoneLauncherTap_.invalidate();
            launcherFeedback_.clear();
            launcherPress_.cancel();
            headerHint_.dismiss();
            position_.cancelTouch();
            deckLeft_ = leftInset;
            deckRight_ = rightInset;
            deckBottom_ = bottomInset;
        }
        landscapePhone_ = landscape;
        mixerFullscreen_ = fullscreen;
        const bool upperHistory = landscape && !fullscreen;
        juce::Component& historyParent = upperHistory ? parent : *this;
        for (auto* button : {&undoBtn_, &redoBtn_})
            if (button->getParentComponent() != &historyParent)
            {
                // During rotation the header already has the right z-order.
                // Insert at its level instead of covering open dialogs with
                // newly reparented undo/redo buttons. On the initial layout
                // the header is added immediately after both buttons.
                const int layer = upperHistory ? parent.getIndexOfChildComponent(&phoneHeader_) : -1;
                historyParent.addChildComponent(*button, layer);
            }
        if (upperHistory)
        {
            auto slots = juce::Rectangle<int>(parent.getWidth() - deckRight_ - mobile::historyStripWidth, bounds.getBottom(), mobile::historyStripWidth, 44);
            undoBtn_.setBounds(slots.removeFromLeft(mobile::historyKeyWidth));
            redoBtn_.setBounds(slots);
        }
        if (bounds.isEmpty())
        {
            premiumPhone_ = false;
            gestureBand_.setVisible(false);
            if (phoneToolsOverlay_) phoneToolsOverlay_->setVisible(false);
            if (phoneHeader_.getParentComponent())
                phoneHeader_.getParentComponent()->removeChildComponent(&phoneHeader_);
            if (tempo_.getParentComponent() != this) addAndMakeVisible(tempo_);
            if (projectKey_.getParentComponent() != this) addAndMakeVisible(projectKey_);
            tempo_.setCompactPhoneStyle(false);
            projectKey_.setCompactPhoneStyle(false);
            tempo_.setShowLabel(false);
            if (!phoneLayout_) resized();
            return;
        }
        premiumPhone_ = true;
        tempo_.setCompactPhoneStyle(true);
        projectKey_.setCompactPhoneStyle(true);
        if (phoneHeader_.getParentComponent() != &parent)
            parent.addAndMakeVisible(phoneHeader_);
        if (tempo_.getParentComponent() != &phoneHeader_) phoneHeader_.addAndMakeVisible(tempo_);
        if (projectKey_.getParentComponent() != &phoneHeader_) phoneHeader_.addAndMakeVisible(projectKey_);
        if (multiSelect_.getParentComponent() != &phoneHeader_) phoneHeader_.addAndMakeVisible(multiSelect_);
        if (phoneTools_.getParentComponent() != &phoneHeader_) phoneHeader_.addAndMakeVisible(phoneTools_);
        if (phoneToolsOverlay_ && (phoneHeader_.getBounds() != bounds || phoneToolsParentBounds_ != parent.getLocalBounds())) phoneToolsOverlay_->setVisible(false);
        phoneHeader_.setBounds(bounds);
        phoneHeader_.setVisible(!fullscreen);
        layoutPremiumHeader();
        layoutPremiumDeck();
        phoneHeader_.repaint();
    }

    int phoneHeaderBottom() const noexcept { return premiumPhone_ && phoneHeader_.isVisible() ? phoneHeader_.getBottom() : 0; }

    /** Fired when the user picks a new project key. Wired from MainComponent. */
    std::function<void(const juce::String&)> onProjectKeyChanged;

    /** Current device/project sample rate used to convert the transport's
     *  sample position into seconds for the playhead clock. Wired from
     *  MainComponent; falls back to 44100 when unset. */
    std::function<double()> sampleRateProvider;
    std::function<void()> onRestoreMixer;
    SamplePosition arrangementEnd = 0;
    SamplePosition songPositionEnd() const
    {
        const auto end = juce::jmax(arrangementEnd, transport_.getLoopRange().second);
        const auto fallback = (SamplePosition)(30.0 * (sampleRateProvider ? sampleRateProvider() : 44100.0));
        return juce::jmax((SamplePosition)1, end > 0 ? end : fallback, transport_.getPosition());
    }

    // Transport retains ownership, seek callbacks and the playback timer.
    // Moving the existing control avoids a second scrubber or transport state.
    void setMixerPositionHost(juce::Component* host)
    {
        auto* target = host ? host : this;
        if (position_.getParentComponent() == target) return;
        dragEnd_ = 0;
        position_.setVisible(false);
        target->addChildComponent(position_);
        if (host)
        {
            position_.setBounds(host->getLocalBounds());
            position_.setVisible(true);
            updateSongPosition();
        }
        else resized();
    }

    /** Programmatically set the displayed project key (no callback fired). */
    void setProjectKeyText(const juce::String& keyText)
    {
        projectKey_.setSelectedKeyText(keyText);
    }

    explicit TransportBar(TransportController& transport, ClickStateModel* clickState = nullptr)
        : transport_(transport), tempo_(transport), clickState_(clickState)
    {
        auto& t = Theme::getInstance();
        auto* skipBtn = addBtn("<<", t.apex.color.textSecondary,  TransportIcon::SkipBack,
               [this]{ ActionManager::getInstance().dispatch(ActionID::TransportJumpStart); });
        skipBtn->tooltipText = "Skip to Start\nJump the playhead to the beginning of the project.";

        // PLAY carries the primary creative-energy accent: strong APEX magenta,
        // visible even at idle (primary action must be findable without search).
        playBtn_  = addBtn(">",  t.apex.color.magenta,   TransportIcon::Play,
               []{ ActionManager::getInstance().dispatch(ActionID::TransportPlayStop); });
        playBtn_->setIdentityAccent(true);
        playBtn_->tooltipText = "Play / Stop\nStart or stop playback from the current playhead position.";

        auto* stopBtn = addBtn("[]", t.apex.color.textMuted,  TransportIcon::Stop,
               [lastStop = juce::uint32(0), waiting = false]() mutable
               {
                   const auto now = juce::Time::getMillisecondCounter();
                   const bool twice = waiting && now - lastStop <= (juce::uint32) juce::MouseEvent::getDoubleClickTimeout();
                   lastStop = now;
                   waiting = !twice;
                   ActionManager::getInstance().dispatch(ActionID::TransportStop);
                   if (twice) ActionManager::getInstance().dispatch(ActionID::TransportJumpStart);
               });
        stopBtn->tooltipText = "Stop\nStop playback or recording. Double tap or double click to return to 0:00.";

        recBtn_   = addBtn("O",  t.colors.transportRecord, TransportIcon::Record,
               []{ ActionManager::getInstance().dispatch(ActionID::TransportRecord); });
        recBtn_->tooltipText = "Record\nStart recording on all armed tracks. Press again to stop.";

        loopBtn_  = addBtn("~",  t.apex.color.violet,          TransportIcon::Loop,
               []{ ActionManager::getInstance().dispatch(ActionID::TransportToggleLoop); });
        loopBtn_->tooltipText = "Loop\nToggle loop mode. Playback loops between the left and right locators.";

        returnBtn_ = addBtn(juce::String(juce::CharPointer_UTF8("↩")),  t.apex.color.cyan, TransportIcon::Return,
               [this]{ transport_.setReturnToLastPosition(!transport_.shouldReturnToLastPosition()); });
        returnBtn_->tooltipText = "Return to Start\nToggle return-to-start. Playhead returns to its last start position on stop.";

        addAndMakeVisible(tempo_);
        addAndMakeVisible(projectKey_);
        tempo_.setShowLabel(false);
        projectKey_.setShowLabel(false);
        projectKey_.onKeyChanged = [this](const juce::String& newKey)
        {
            if (onProjectKeyChanged)
                onProjectKeyChanged(newKey);
        };
        if (clickState != nullptr)
        {
            clickStrip_ = std::make_unique<ClickToolbarStrip>(*clickState);
            addAndMakeVisible(clickStrip_.get());
        }
        // ===== Automation record-arm button =================================
        automArmBtn_.setButtonText (juce::String (juce::CharPointer_UTF8 ("A\u2022REC")));
        automArmBtn_.setColour (juce::TextButton::buttonColourId,    t.apex.color.panelC);
        automArmBtn_.setColour (juce::TextButton::buttonOnColourId,  t.apex.color.magentaDeep);
        automArmBtn_.setColour (juce::TextButton::textColourOffId,   t.apex.color.textSecondary);
        automArmBtn_.setColour (juce::TextButton::textColourOnId,    t.apex.color.textPrimary);
        automArmBtn_.setClickingTogglesState (true);
        apex::automation::AutomationSystem::getInstance().armRecording(false);
        apex::automation::AutomationSystem::getInstance().setAutoCreateLaneOnTouch(false);
        DAW::PluginAutomationRecorderCore::setGlobalMode(DAW::AutomationWriteMode::Read);
        automArmBtn_.onClick = [this]
        {
            const bool armed = automArmBtn_.getToggleState();
            apex::automation::AutomationSystem::getInstance().armRecording(armed);
            apex::automation::AutomationSystem::getInstance().setAutoCreateLaneOnTouch(armed);
            DAW::PluginAutomationRecorderCore::setGlobalMode(
                armed ? DAW::AutomationWriteMode::Touch
                      : DAW::AutomationWriteMode::Read);
        };
        addAndMakeVisible (automArmBtn_);
        // ===== End automation arm button ====================================
        undoBtn_.setFlatPhoneStyle(true);
        redoBtn_.setFlatPhoneStyle(true);
        undoBtn_.tooltipText = "Undo\nUndo the last edit.";
        redoBtn_.tooltipText = "Redo\nReapply the last undone edit.";
        undoBtn_.onClick = []{ if (CommandManager::getInstance().canUndo()) ActionManager::getInstance().dispatch(ActionID::EditUndo); };
        redoBtn_.onClick = []{ if (CommandManager::getInstance().canRedo()) ActionManager::getInstance().dispatch(ActionID::EditRedo); };
        restoreMixer_.onClick = [this] { if (onRestoreMixer) onRestoreMixer(); };
        addChildComponent(restoreMixer_);
        position_.setName("Song position");
        position_.setTooltip("Song position");
        position_.setSliderStyle(juce::Slider::LinearHorizontal);
        position_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        position_.setRange(0.0, 1.0);
        position_.setColour(juce::Slider::trackColourId, juce::Colour(0xffff168d));
        position_.onDragStart = [this] { dragEnd_ = songPositionEnd(); };
        position_.onDragEnd = [this] { dragEnd_ = 0; };
        position_.onValueChange = [this]
        {
            if (transport_.isRecording()) return;
            const auto end = dragEnd_ > 0 ? dragEnd_ : songPositionEnd();
            transport_.setPosition((SamplePosition)std::llround(position_.getValue() * (double)end));
        };
        addChildComponent(position_);
        addChildComponent(undoBtn_);
        addChildComponent(redoBtn_);
        // No controls or commands in the gesture area. Allow the native
        // OS gesture recognizer to handle a swipe starting at this edge.
        gestureBand_.setAccessible(false);
        gestureBand_.setAlwaysOnTop(true);
        addChildComponent(gestureBand_);
        multiSelect_.onClick = [this] {
            if (!multiSelect_.allowCommand()) return;
            if (onToggleMultipleSelect) onToggleMultipleSelect();
            multiSelect_.setToggleState(phoneActiveTool && phoneActiveTool() == "Multiple Select", juce::dontSendNotification);
        };
        phoneTools_.setButtonText("Tools");
        phoneTools_.compactHeader = true;
        multiSelect_.onHint = [this](const auto& title, const auto& text)
        {
            headerHint_.showFor(multiSelect_, multiSelect_.getLocalBounds(), title, text);
        };
        phoneTools_.onHint = [this](const auto& title, const auto& text)
        {
            headerHint_.showFor(phoneTools_, phoneTools_.getLocalBounds(), title, text);
        };
        phoneTools_.onClick = [this]{ if (phoneTools_.allowCommand()) openPhoneTools(); };
        phoneHeader_.draw = [this](juce::Graphics& g)
        {
            const auto& a = Theme::getInstance().apex;
            g.fillAll(a.color.deepestB);
            g.setColour(a.color.borderSoftB);
            g.fillRect(0, phoneHeader_.getHeight() - 1, phoneHeader_.getWidth(), 1);
            paintPosition(g, headerClockBounds_, true);
        };
        updateVisualRate();
    }

    void paint(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        auto& a = t.apex;
        auto  b = getLocalBounds().toFloat();

#if defined(APEX_LITE) && APEX_LITE
        g.setColour(a.color.deepestB);
#else
       #if JUCE_ANDROID
        if (graphics::quality() == graphics::Quality::Low)
            g.setColour(a.color.deepestB);
        else
       #endif
            g.setGradientFill(juce::ColourGradient(a.color.deepestB, 0, 0,
                                                   a.color.deepestA, 0, b.getBottom(), false));
#endif
        g.fillRect(b);

        // Keep a continuous background through the system gesture band.
        if (!premiumPhone_ || deckBottom_ <= 0)
        {
            g.setColour(a.color.borderSoftB);
            g.fillRect(0.f, b.getBottom() - 2.f, b.getWidth(), 2.f);
        }

        if (!premiumPhone_) paintPosition(g, posReadoutBounds_, false);

        if (phoneLayout_)
        {
            const auto paintAction = [&](juce::Rectangle<int> r, const juce::String& label, juce::Colour tint)
            {
                if (r.isEmpty() || !g.clipRegionIntersects(r)) return;
                g.setColour(tint.withAlpha(0.20f));
                g.fillRoundedRectangle(r.toFloat().reduced(2.f), 7.f);
                g.setColour(tint.withAlpha(0.65f));
                g.drawRoundedRectangle(r.toFloat().reduced(2.f), 7.f, 1.f);
                g.setColour(a.color.textPrimary);
                g.setFont(juce::Font(juce::FontOptions(12.f, juce::Font::bold)));
                g.drawText(label, r, juce::Justification::centred);
            };
            if (premiumPhone_)
            {
                g.setColour(a.color.borderSoftB);
                if (landscapePhone_)
                    g.fillRect(0, 0, getWidth(), 1);
                else
                    g.fillRect(0, mobileMixerBounds_.getY(), getWidth(), 1);
                const auto nav = [&](juce::Rectangle<int> bounds, const juce::String& name, phoneui::Glyph glyph)
                {
                    if (bounds.isEmpty()) return;
                    const auto ink = mobile::navigationInk(
                        {bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight()},
                        getHeight(), deckBottom_);
                    if (ink.width <= 0) return;
                   #if JUCE_ANDROID
                    // Small button invalidations do not need three more icon paths and text runs.
                    if (!g.clipRegionIntersects(juce::Rectangle<int>(ink.x, ink.y, ink.width, ink.height).expanded(4))) return;
                   #endif
                    auto r = juce::Rectangle<int>(ink.x, ink.y, ink.width, ink.height).toFloat();
                   #if defined(APEX_LITE) && APEX_LITE
                    const auto inkColour = glyph == phoneui::Glyph::Sends ? lite::rose
                        : glyph == phoneui::Glyph::Fx ? lite::mint : lite::ink;
                    phoneui::drawGlyph(g, glyph, r.removeFromTop(22.f).withSizeKeepingCentre(19.f,19.f), inkColour);
                   #else
                    phoneui::drawGlyph(g, glyph, r.removeFromTop(22.f).withSizeKeepingCentre(19.f,19.f), a.color.textPrimary);
                   #endif
                    g.setColour(a.color.textSecondary);
                    g.setFont(juce::Font(juce::FontOptions(10.f)));
                    g.drawText(name, r, juce::Justification::centred);
                };
                nav(mobileMixerBounds_, mixerFullscreen_ ? "Restore" : "Mixer", phoneui::Glyph::Mixer);
                nav(fxBtnBounds_, "FX", phoneui::Glyph::Fx);
                nav(mobileSendsBounds_, "Sends", phoneui::Glyph::Sends);
            }
            else
            {
                paintAction(mobileMixerBounds_, "MIXER", a.color.violet);
                paintAction(mobileSendsBounds_, "SENDS", a.color.magenta);
            }
        }

        // Quick-access panel buttons with icons — shared control-state language
        auto mouse = getMouseXYRelative().toFloat();
        // FX Chain / Side Panel icon — chain links
        if (!premiumPhone_ && !fxBtnBounds_.isEmpty() && g.clipRegionIntersects(fxBtnBounds_.expanded(8)))
        {
            auto r = fxBtnBounds_.toFloat();
            bool hov = r.contains(mouse);
            g.setColour(hov ? a.color.violet.withAlpha(a.state.selectedStrength)
                            : a.color.panelB.withAlpha(0.45f));
            g.fillRoundedRectangle(r, a.metric.radiusControl);
            g.setColour(hov ? a.color.violet.withAlpha(0.7f)
                            : a.color.borderSoftA.withAlpha(0.6f));
            g.drawRoundedRectangle(r, a.metric.radiusControl, a.metric.strokeThin);
            g.setColour(hov ? a.color.violetBright
                            : a.color.textSecondary.withAlpha(0.8f));
            auto c = r.getCentre();
            // Chain-link icon: two interlocked rounded rects
            g.drawRoundedRectangle(c.x - 7.f, c.y - 3.f, 9.f, 6.f, 2.f, 1.6f);
            g.drawRoundedRectangle(c.x - 2.f, c.y - 3.f, 9.f, 6.f, 2.f, 1.6f);
        }
        // FX Browser icon — magnifying glass
        if (!brBtnBounds_.isEmpty() && g.clipRegionIntersects(brBtnBounds_.expanded(8)))
        {
            auto r = brBtnBounds_.toFloat();
            bool hov = r.contains(mouse);
            g.setColour(hov ? a.color.violet.withAlpha(a.state.selectedStrength)
                            : a.color.panelB.withAlpha(0.45f));
            g.fillRoundedRectangle(r, a.metric.radiusControl);
            g.setColour(hov ? a.color.violet.withAlpha(0.7f)
                            : a.color.borderSoftA.withAlpha(0.6f));
            g.drawRoundedRectangle(r, a.metric.radiusControl, a.metric.strokeThin);
            g.setColour(hov ? a.color.violetBright
                            : a.color.textSecondary.withAlpha(0.8f));
            auto c = r.getCentre();
            // Magnifying glass: circle + handle line
            g.drawEllipse(c.x - 5.f, c.y - 5.f, 8.f, 8.f, 1.6f);
            g.drawLine(c.x + 2.f, c.y + 2.f, c.x + 5.5f, c.y + 5.5f, 1.6f);
        }
        launcherFeedback_.paint(g);
        launcherPress_.paint(g);
    }

    void resized() override
    {
        // A rotation or resized Transport invalidates an in-flight launcher tap.
        phoneLauncherTap_.invalidate();
        launcherFeedback_.clear();
        launcherPress_.cancel();
        headerHint_.dismiss();
        if (premiumPhone_ && phoneLayout_)
        {
            layoutPremiumDeck();
            return;
        }
        gestureBand_.setVisible(false);
        restoreMixer_.setVisible(false);
        if (position_.getParentComponent() == this) position_.setVisible(false);
        undoBtn_.setVisible(false);
        redoBtn_.setVisible(false);
        for (auto* btn : buttons_) if (btn) btn->setFlatPhoneStyle(false);
        if (clickStrip_) clickStrip_->setVisible(true);
        if (phoneLayout_)
        {
            // Portrait-first layout: every important transport action stays visible.
            // Three rows on a tall phone, two on a short landscape phone.
            const int w = juce::jmax(0, getWidth());
            const int h = juce::jmax(0, getHeight());
            const bool portrait = h >= 144;
            const int margin = 6;
            const int gap = 3;
            const int rowH = juce::jmax(0, (h - (portrait ? 4 : 3) * margin)
                                        / (portrait ? 3 : 2));
            const int topY = margin;
            const int keysWidth = juce::jmax(54, juce::jmin(95, w / 5));
            const int bpmWidth = juce::jmax(54, juce::jmin(85, w / 5));
            const int clockWidth = juce::jmax(82, juce::jmin(130, w / 4));
            auto pos = juce::Rectangle<int>(margin, topY,
                                            juce::jmax(0, w - 2 * margin), rowH);
            projectKey_.setBounds(pos.removeFromLeft(juce::jmin(keysWidth, pos.getWidth())));
            pos.removeFromLeft(gap);
            tempo_.setBounds(pos.removeFromLeft(juce::jmin(bpmWidth, pos.getWidth())));
            pos.removeFromLeft(gap);
            posReadoutBounds_ = pos.removeFromLeft(juce::jmin(clockWidth, pos.getWidth()));
            pos.removeFromLeft(gap);
            automArmBtn_.setBounds(pos.removeFromLeft(juce::jmin(72, pos.getWidth())).reduced(1, 2));
            pos.removeFromLeft(juce::jmin(gap, pos.getWidth()));
            projectKey_.setVisible(true);
            tempo_.setVisible(true);

            auto actions = juce::Rectangle<int>(margin, topY + rowH + margin,
                                                juce::jmax(0, w - 2 * margin), rowH);
            const int buttonCount = (int) buttons_.size() + 2;
            const int buttonW = juce::jmax(1,
                (actions.getWidth() - gap * (buttonCount - 1)) / buttonCount);
            for (auto* btn : buttons_)
            {
                if (btn == nullptr) continue;
                btn->setBounds(actions.removeFromLeft(buttonW).reduced(1, 0));
                btn->setVisible(true);
                actions.removeFromLeft(juce::jmin(gap, actions.getWidth()));
            }
            fxBtnBounds_ = actions.removeFromLeft(buttonW);
            actions.removeFromLeft(juce::jmin(gap, actions.getWidth()));
            brBtnBounds_ = actions.removeFromLeft(juce::jmax(0, actions.getWidth()));
            mobileMixerBounds_ = {};
            mobileSendsBounds_ = {};

            if (portrait)
            {
                // Eight controls cannot all provide 44-unit targets on a
                // 360-unit phone. Keep six transport buttons in the action
                // row and move FX/Browser to the bottom beside Mixer/Sends.
                const auto readouts = mobile::portraitReadoutLayout(w, h);
                const auto readoutRect = [](mobile::PortraitTransportBounds b)
                {
                    return juce::Rectangle<int>(b.x, b.y, b.width, b.height);
                };
                projectKey_.setBounds(readoutRect(readouts.key));
                tempo_.setBounds(readoutRect(readouts.tempo));
                posReadoutBounds_ = readoutRect(readouts.clock);
                automArmBtn_.setBounds(readoutRect(readouts.automation));
                projectKey_.setVisible(readouts.key.width > 0);
                tempo_.setVisible(readouts.tempo.width > 0);
                automArmBtn_.setVisible(readouts.automation.width > 0);
                const auto layout = mobile::portraitTransportLayout(w, h);
                const auto asRect = [](mobile::PortraitTransportBounds b)
                {
                    return juce::Rectangle<int>(b.x, b.y, b.width, b.height);
                };
                for (int i = 0; i < (int)buttons_.size() && i < 6; ++i)
                    if (auto* btn = buttons_[(size_t)i])
                        btn->setBounds(asRect(layout.transport[i]));
                fxBtnBounds_ = asRect(layout.fx);
                brBtnBounds_ = asRect(layout.browser);
                mobileMixerBounds_ = asRect(layout.mixer);
                mobileSendsBounds_ = asRect(layout.sends);
                if (clickStrip_)
                    clickStrip_->setBounds(asRect(layout.click));
            }
            else
            {
                // Short portrait and landscape: two 44+ unit rows at h >= 94.
                // Reserve Mixer/Sends instead of allowing readouts to crowd them.
                const auto layout = mobile::compactPhoneTransportLayout(w, h);
                const auto asRect = [](mobile::PortraitTransportBounds b)
                {
                    return juce::Rectangle<int>(b.x, b.y, b.width, b.height);
                };
                for (int i = 0; i < (int)buttons_.size() && i < 6; ++i)
                    if (auto* btn = buttons_[(size_t)i])
                        btn->setBounds(asRect(layout.transport[i]));
                fxBtnBounds_ = asRect(layout.fx);
                brBtnBounds_ = asRect(layout.browser);
                mobileMixerBounds_ = asRect(layout.mixer);
                mobileSendsBounds_ = asRect(layout.sends);
                projectKey_.setBounds(asRect(layout.key));
                tempo_.setBounds(asRect(layout.tempo));
                posReadoutBounds_ = asRect(layout.clock);
                automArmBtn_.setBounds(asRect(layout.automation));
                if (clickStrip_)
                    clickStrip_->setBounds(asRect(layout.click));
                projectKey_.setVisible(layout.key.width > 0);
                tempo_.setVisible(layout.tempo.width > 0);
                // Restore Automation visibility after portrait/landscape resize.
                automArmBtn_.setVisible(layout.automation.width > 0);
            }
            repaint();
            return;
        }

        const int totalW = getWidth();
        const int totalH = getHeight();
        const int padX   = 8;
        const int padY   = 6;

        // ── Right-side block: [Key] [BPM] [Position] ────────────────────────
        // These live bottom-right per requested layout.
        constexpr int keyW   = 100;
        constexpr int tempoW = 100;
        constexpr int posW   = 104;
        constexpr int sepW   =   6;

        int rx = totalW - padX;
        const int blockH = totalH - padY * 2;
        const int y = totalH - padY - blockH;

        auto makeR = [&](int w) -> juce::Rectangle<int>
        {
            rx -= w;
            auto r = juce::Rectangle<int>(rx, y, w, blockH);
            rx -= sepW;
            return r;
        };

        // Bottom-right placement (stacked to the right, aligned to bottom)
        posReadoutBounds_ = makeR(posW);
        tempo_.setBounds  (makeR(tempoW));
        projectKey_.setBounds(makeR(keyW));
        projectKey_.setVisible(true);
        tempo_.setVisible(true);

        // ── Left-side block: transport buttons (bottom-left) ────────────────
        auto b = juce::Rectangle<int>(padX, y, rx - padX, blockH);

        // Bottom-left: show ALL transport controls as requested.
        for (int i = 0; i < (int)buttons_.size(); ++i)
        {
            auto* btn = buttons_[(size_t)i];
            if (btn == nullptr)
                continue;

            btn->setVisible(true);
            btn->setBounds(b.removeFromLeft(34));
            b.removeFromLeft(3);
        }

        if (clickStrip_)
        {
            b.removeFromLeft(6);
            clickStrip_->setBounds(b.removeFromLeft(132));
        }

        b.removeFromLeft(8);
        fxBtnBounds_ = b.removeFromLeft(26).reduced(0, 3);
        b.removeFromLeft(4);
        brBtnBounds_ = b.removeFromLeft(26).reduced(0, 3);
        b.removeFromLeft(6);
        automArmBtn_.setBounds(b.removeFromLeft(50).reduced(0, 3));
        restoreMixer_.setVisible(mixerFullscreen_);
        if (mixerFullscreen_) restoreMixer_.setBounds(b.removeFromRight(64).reduced(1, 3));
        if (position_.getParentComponent() == this)
        {
            position_.setBounds(b.removeFromRight(juce::jmin(260, b.getWidth())).reduced(4, 0));
            position_.setVisible(position_.getWidth() >= 36);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const auto hit = phoneLauncherAt(e.position);
        if (phoneLayout_ || ApexPointerPolicy::isDirect(e))
            phoneLauncherTap_.begin(static_cast<int>(hit.id), e.source.getIndex());
        if (ApexPointerPolicy::isDirect(e))
        {
            if (!phoneLauncherTap_.eligible) { launcherPress_.cancel(); return; }
            switch (hit.id)
            {
                case PhoneLauncher::Mixer:
                    launcherPress_.begin(e, hit.bounds, mixerFullscreen_ ? "Restore" : "Mixer",
                                         mixerFullscreen_ ? "Return to the previous mixer size." : "Open the floating mixer.");
                    break;
                case PhoneLauncher::Sends: launcherPress_.begin(e, hit.bounds, "Sends", "Open the send routing panel."); break;
                case PhoneLauncher::SidePanel: launcherPress_.begin(e, hit.bounds, "FX Mixer", "Open the track effects panel."); break;
                case PhoneLauncher::Browser: launcherPress_.begin(e, hit.bounds, "FX Browser", "Browse and search available plug-ins."); break;
                case PhoneLauncher::None: launcherPress_.cancel(); break;
            }
            return;
        }
        if (phoneLayout_)
        {
            // The preview is immediate, but swiping the deck must not open a panel.
            if (phoneLauncherTap_.eligible) launcherFeedback_.press(hit.bounds.toFloat());
            else launcherFeedback_.clear();
            return;
        }

        // Desktop mouse keeps immediate quick access.
        launcherFeedback_.press(hit.bounds.toFloat());
        launcherFeedback_.release(true);
        activatePhoneLauncher(hit.id);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!phoneLayout_ && !ApexPointerPolicy::isDirect(e)) return;
        phoneLauncherTap_.move(e.source.getIndex(),
            e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
        if (!phoneLauncherTap_.eligible)
        {
            launcherFeedback_.clear();
            launcherPress_.cancel();
        }
        else if (ApexPointerPolicy::isDirect(e)) launcherPress_.move(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!phoneLayout_ && !ApexPointerPolicy::isDirect(e)) return;
        const auto hit = phoneLauncherAt(e.position);
        bool accepted = phoneLauncherTap_.release(e.source.getIndex(),
            static_cast<int>(hit.id), e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
        if (ApexPointerPolicy::isDirect(e))
            accepted = launcherPress_.release(e) && accepted;
        else launcherFeedback_.release(accepted);
        if (accepted) activatePhoneLauncher(hit.id);
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        if (fxBtnBounds_.toFloat().contains(e.position) || brBtnBounds_.toFloat().contains(e.position))
        {
            setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::PointingHandCursor));
            repaint();
        }
        else
        {
            setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor));
        }

        // Update tooltip for transport buttons
        juce::String tip;
        for (int i = 0; i < (int)buttons_.size(); ++i)
        {
            auto* btn = buttons_[(size_t)i];
            if (btn != nullptr && btn->getBounds().contains(e.getPosition()))
            {
                switch (btn->getIcon())
                {
                case TransportIcon::SkipBack:  tip = "Skip to Start\nJump the playhead to the beginning of the project."; break;
                case TransportIcon::Play:      tip = transport_.isPlaying() ? "Stop\nStop playback and return playhead to start (if return mode is on)." : "Play\nStart playback from the current playhead position."; break;
                case TransportIcon::Stop:      tip = "Stop\nStop playback or recording. Double tap or double click to return to 0:00."; break;
                case TransportIcon::Record:    tip = "Record\nStart recording on all armed tracks. Press again to stop recording."; break;
                case TransportIcon::Loop:      tip = "Loop\nToggle loop mode. When enabled, playback loops between the left and right locators."; break;
                case TransportIcon::Return:    tip = "Return to Start\nToggle return-to-start. When enabled, the playhead returns to its last start position on stop."; break;
                default: break;
                }
                break;
            }
        }

        if (tip.isEmpty() && fxBtnBounds_.toFloat().contains(e.position))
            tip = "FX Mixer\nOpen the mixer panel to add, remove, and reorder audio effects on this track.";
        else if (tip.isEmpty() && brBtnBounds_.toFloat().contains(e.position))
            tip = "FX Browser\nBrowse and search available plugins by name, category, or manufacturer.";
        else if (tip.isEmpty() && automArmBtn_.getBounds().contains(e.getPosition()))
            tip = "Automation Record Arm\nArm all tracks for automation recording. Parameter changes will be captured as Touch-mode data.";

        transportTooltip_ = tip;
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        transportTooltip_ = {};
        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor));
    }

    juce::String getTooltip() override { return transportTooltip_; }

    void updatePhoneHistoryState()
    {
        const auto& cm = CommandManager::getInstance();
        undoBtn_.setEnabled(cm.canUndo());
        redoBtn_.setEnabled(cm.canRedo());
    }

    void updateVisualRate()
    {
        const int hz = graphics::visualHz(lowMemoryGraphics_ ? 30 : 60);
        if (visualHz_ == hz) return;
        visualHz_ = hz;
        phoneToolsRefreshTick_ = 0;
        lastReadout_ = {};
        startTimerHz(hz);
    }

    void timerCallback() override
    {
        updateVisualRate();
        if (premiumPhone_)
        {
            updatePhoneHistoryState();
            multiSelect_.setToggleState(phoneActiveTool && phoneActiveTool() == "Multiple Select", juce::dontSendNotification);
            if (phoneActiveTool) phoneTools_.setActiveToolLabel(landscapePhone_ ? "Transport" : phoneActiveTool());
            if (phoneToolsOverlay_ && phoneToolsOverlay_->isVisible()
                && ++phoneToolsRefreshTick_ >= (unsigned)(visualHz_ / 5))
            { phoneToolsRefreshTick_ = 0; phoneToolsOverlay_->refreshLabels(); }
        }
        if (position_.isVisible()) updateSongPosition();
        if (playBtn_)  playBtn_->setActive(transport_.isPlaying());
        if (recBtn_)   recBtn_->setActive(transport_.isRecording());
        if (loopBtn_)  loopBtn_->setActive(transport_.isLooping());
        if (returnBtn_) returnBtn_->setActive(transport_.shouldReturnToLastPosition());
        const auto readout = readoutPosition();
        if (!(readout == lastReadout_))
        {
            if (premiumPhone_)
            {
                auto dirty = headerClockBounds_;
                if (visualHz_ <= 30 && readout.bar == lastReadout_.bar
                    && readout.beat == lastReadout_.beat)
                {
                    // The upper line is unchanged. Leave a margin above the
                    // lower line for antialiasing and the cyan glow.
                    const int split = (int)((dirty.getHeight() - 2) * barBeatFraction);
                    dirty = dirty.withTrimmedTop(juce::jmax(0, split - 1));
                }
                phoneHeader_.repaint(dirty);
            }
            else repaint(posReadoutBounds_);
            lastReadout_ = readout;
        }
    }

private:
    // Keep the existing transport artwork and mouse behavior. Finger and pen
    // share the same long-press gate as the editing toolbar.
    class DeckButton final : public TransportButton
    {
    public:
        using TransportButton::TransportButton;
        void paintOverChildren(juce::Graphics& g) override { press_.paint(g); }
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (!ApexPointerPolicy::isDirect(e)) return TransportButton::mouseDown(e);
            press_.begin(e, getLocalBounds(), tooltipText.upToFirstOccurrenceOf("\n", false, false),
                         tooltipText.fromFirstOccurrenceOf("\n", false, false));
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (!ApexPointerPolicy::isDirect(e)) return TransportButton::mouseDrag(e);
            press_.move(e);
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            if (!ApexPointerPolicy::isDirect(e)) return TransportButton::mouseUp(e);
            if (press_.release(e) && onClick) onClick();
        }
        void visibilityChanged() override
        {
            TransportButton::visibilityChanged();
            if (!isShowing()) press_.cancel();
        }
        void moved() override { press_.cancel(); }
        void resized() override { press_.cancel(); }
    private:
        phoneui::ToolbarPress press_{*this};
    };

    class PhoneHeader final : public juce::Component
    {
    public:
        std::function<void(juce::Graphics&)> draw;
        void paint(juce::Graphics& g) override { if (draw) draw(g); }
    };

    // Native APEX controls; no stock JUCE tab, window or callout chrome.
    class PhoneToolsPage final : public juce::Component
    {
    public:
        explicit PhoneToolsPage(bool editing) : editing_(editing)
        {
            addAndMakeVisible(viewport_);
            viewport_.setViewedComponent(&content_, false);
            viewport_.setScrollBarsShown(true, false);
            viewport_.setScrollBarThickness(4);
            hint_.setAlwaysOnTop(true);
            hint_.onDismiss = [this] { hintAnchor_ = nullptr; };
            viewport_.onVisibleAreaChanged = [this] { updateHintAnchor(); };
            viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::all);
            const auto& a = Theme::getInstance().apex;
            viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, a.color.cyan.withAlpha(.75f));
            viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::backgroundColourId, juce::Colours::transparentBlack);
        }
        ~PhoneToolsPage() override
        {
            viewport_.onVisibleAreaChanged = {};
            hint_.onDismiss = {};
            viewport_.setViewedComponent(nullptr, false);
            for (auto& item : controls_) item.component->setLookAndFeel(nullptr);
        }
        void attachHintHost(juce::Component& host)
        {
            clearHint();
            host.addChildComponent(hint_);
        }
        std::function<void(bool)> onCommand;
        void setDynamicEntries(std::function<std::vector<PhoneToolEntry>()> source)
        {
            dynamicStart_ = controls_.size();
            dynamicSource_ = std::move(source);
            if (dynamicSource_) for (const auto& entry : dynamicSource_()) addCommand(entry);
            dynamicCount_ = controls_.size() - dynamicStart_;
        }
        void refreshDynamicLabels()
        {
            if (!dynamicSource_ || !isShowing()) return;
            const auto entries = dynamicSource_();
            if (entries.size() != dynamicCount_) return;
            for (std::size_t i=0; i<entries.size(); ++i)
            {
                auto* button = static_cast<phoneui::ToolButton*>(controls_[dynamicStart_+i].component.get());
                if (button->getButtonText() != entries[i].label) button->setButtonText(entries[i].label);
                const bool available = entries[i].available();
                if (button->commandAvailable != available) { button->commandAvailable = available; button->repaint(); }
            }
        }
        void addCommand(const PhoneToolEntry& entry)
        {
            add(entry.label, [this, action = entry.action, keepOpen = entry.keepOpen](juce::TextButton&)
            {
                if (!action) return;
                juce::Component::SafePointer<PhoneToolsPage> safe(this);
                if (onCommand) onCommand(keepOpen);
                action();
                if (safe) safe->refreshDynamicLabels();
            });
            static_cast<phoneui::ToolButton*>(controls_.back().component.get())->commandAvailable = entry.available();
        }
        void add(const juce::String& label, std::function<void(juce::TextButton&)> action)
        {
            auto button = std::make_unique<phoneui::ToolButton>(label);
            button->editingGrid = editing_;
            button->toolsPanelGlass = true;
            auto* ptr = button.get();
            ptr->commandAvailable = static_cast<bool>(action);
            ptr->onHint = [this, ptr](const juce::String& title, const juce::String& description)
            {
                hintAnchor_ = ptr;
                if (!positionHint()) { clearHint(); hintAnchor_ = nullptr; return; }
                hint_.show(title, description);
                hint_.toFront(false);
            };
            ptr->onClick = [this, ptr, action = std::move(action)]
            {
                if (!ptr->allowCommand() || !action) return;
                clearHint();
                action(*ptr);
            };
            content_.addAndMakeVisible(*ptr);
            controls_.push_back({std::move(button), false});
        }
        void addReadout(const juce::String& text)
        {
            add(text, {});
            static_cast<phoneui::ToolButton*>(controls_.back().component.get())->commandAvailable = false;
        }
        void addVolume(double value, std::function<void(double)> onChange)
        {
            auto slider = std::make_unique<TouchTransportSlider>();
            slider->setLookAndFeel(&volumeLook_);
            slider->setRange(0.0, 100.0, 1.0);
            slider->setValue(value, juce::dontSendNotification);
            slider->setName("Metronome volume");
            auto* ptr = slider.get();
            ptr->onValueChange = [ptr, onChange = std::move(onChange)] { if (onChange) onChange(ptr->getValue()); };
            content_.addAndMakeVisible(*ptr);
            controls_.push_back({std::move(slider), true});
        }
        void resized() override
        {
            viewport_.setBounds(getLocalBounds());
            const int columns = mobile::premiumPhoneToolsColumns(getWidth(), editing_);
            const int cellH = editing_ ? 60 : 50;
            int row = 0, col = 0;
            for (const auto& item : controls_)
            {
                if (item.fullWidth) { if (col != 0) { ++row; col = 0; } ++row; }
                else if (++col == columns) { ++row; col = 0; }
            }
            const int contentH = (row + (col != 0 ? 1 : 0)) * cellH + 8;
            const int contentW = juce::jmax(0, getWidth() - (contentH > viewport_.getHeight() ? viewport_.getScrollBarThickness() : 0));
            content_.setSize(contentW, juce::jmax(viewport_.getHeight(), contentH));
            const int cellW = juce::jmax(0, (contentW - 8) / columns);
            row = col = 0;
            for (auto& item : controls_)
            {
                if (item.fullWidth)
                {
                    if (col != 0) { ++row; col = 0; }
                    item.component->setBounds(4, 4 + row * cellH, juce::jmax(0,contentW - 8),cellH);
                    ++row;
                }
                else
                {
                    item.component->setBounds(4 + col * cellW,4 + row * cellH,cellW,cellH);
                    if (++col == columns) { ++row; col = 0; }
                }
            }
            updateHintAnchor();
        }
        void clearHint() { hint_.dismiss(); }
    private:
        bool positionHint()
        {
            auto* host = hint_.getParentComponent();
            if (!host || !hintAnchor_ || !isShowing() || !hintAnchor_->isShowing()) return false;
            const auto anchor = host->getLocalArea(hintAnchor_, hintAnchor_->getLocalBounds());
            const auto grid = host->getLocalArea(&viewport_, viewport_.getLocalBounds());
            if (!grid.contains(anchor)) return false;
            const auto fit = mobile::phoneFloatingToolHint(host->getWidth(), host->getHeight(),
                {anchor.getX(), anchor.getY(), anchor.getWidth(), anchor.getHeight()});
            if (fit.bounds.height <= 0) return false;
            hint_.setBounds(fit.bounds.x, fit.bounds.y, fit.bounds.width, fit.bounds.height);
            hint_.setAnchor(fit.tipX);
            return true;
        }
        void updateHintAnchor()
        {
            if (hint_.isVisible() && !positionHint()) clearHint();
        }
        class HintViewport final : public juce::Viewport
        {
        public:
            std::function<void()> onVisibleAreaChanged;
            void visibleAreaChanged(const juce::Rectangle<int>&) override
            {
                if (onVisibleAreaChanged) onVisibleAreaChanged();
            }
        };
        phoneui::ToolHintCard hint_;
        juce::Component* hintAnchor_ = nullptr;
        struct Item { std::unique_ptr<juce::Component> component; bool fullWidth; };
        phoneui::VolumeLook volumeLook_;
        juce::Component content_;
        HintViewport viewport_;
        std::vector<Item> controls_;
        bool editing_;
        std::function<std::vector<PhoneToolEntry>()> dynamicSource_;
        std::size_t dynamicStart_ = 0, dynamicCount_ = 0;
    };

    class PhoneToolsOverlay final : public juce::Component
    {
    public:
        explicit PhoneToolsOverlay(bool pinned, bool startOnTransport, std::function<void(bool)> onPinChanged)
            : pinned_(pinned), onPinChanged_(std::move(onPinChanged))
        {
            addAndMakeVisible(edit_);
            addChildComponent(transport_);
            addAndMakeVisible(editTab_);
            addAndMakeVisible(transportTab_);
            addAndMakeVisible(close_);
            addAndMakeVisible(pin_);
            pin_.toolsPanelGlass = close_.toolsPanelGlass = true;
            pin_.compactHeader = true;
            pin_.setButtonText(pinned_ ? "Pinned" : "Pin");
            pin_.onClick = [this]
            {
                pinned_ = !pinned_;
                edit_.clearHint(); transport_.clearHint();
                pin_.setButtonText(pinned_ ? "Pinned" : "Pin");
                if (onPinChanged_) onPinChanged_(pinned_);
                repaint();
            };
            close_.setButtonText("Close");
            close_.compactHeader = true;
            editTab_.setButtonText("Editing");
            transportTab_.setButtonText("Transport");
            editTab_.onClick = [this] { showTransport(false); };
            transportTab_.onClick = [this] { showTransport(true); };
            close_.onClick = [this] { setVisible(false); };
            edit_.onCommand = [this](bool keepOpen)
            { if (mobile::smartToolsAutoClose(true,pinned_,keepOpen,true)) setVisible(false); };
            transport_.onCommand = [](bool) {};
            showTransport(startOnTransport);
        }
        void visibilityChanged() override
        {
            if (!isVisible()) { edit_.clearHint(); transport_.clearHint(); }
        }
        void attachHintHost(juce::Component& host)
        {
            edit_.attachHintHost(host);
            transport_.attachHintHost(host);
        }
        PhoneToolsPage& editPage() noexcept { return edit_; }
        PhoneToolsPage& transportPage() noexcept { return transport_; }
        void paint(juce::Graphics& g) override
        {
            if (!pinned_) g.fillAll(juce::Colours::black.withAlpha(0.26f));
            if (panel_.isEmpty()) return;
            const auto b = panel_.toFloat();
            // The viewport reaches to within 3 px of the frame. Keep the
            // glass inside that margin so it never overlaps the scrollbar.
            floatingglass::frame(g, b, 3.f);
            floatingglass::header(g, b.reduced(3.f).withHeight(41.f));
            floatingglass::rim(g, b, 3.f);
        }
        void resized() override
        {
            const auto fit = mobile::premiumPhoneToolsPanel(getWidth(),getHeight());
            panel_ = {fit.x,fit.y,fit.width,fit.height};
            auto tabs = panel_.withHeight(44).reduced(5,0);
            close_.setBounds(tabs.removeFromRight(44));
            pin_.setBounds(tabs.removeFromRight(40));
            editTab_.setBounds(tabs.removeFromLeft(tabs.getWidth()/2));
            transportTab_.setBounds(tabs);
            auto page = panel_.withTrimmedTop(46).reduced(3,3);
            edit_.setBounds(page); transport_.setBounds(page);
        }
        bool hitTest(int x, int y) override
        {
            return panel_.contains(x,y) || mobile::smartToolsInterceptOutside(pinned_);
        }
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (!panel_.contains(e.getPosition()) && !pinned_) setVisible(false);
        }
        void refreshLabels() { edit_.refreshDynamicLabels(); transport_.refreshDynamicLabels(); }
    private:
        class Tab final : public juce::TextButton
        {
        public:
            bool selected = false;
            void paintButton(juce::Graphics& g,bool hover,bool down) override
            {
                const auto& a = Theme::getInstance().apex;
                const auto face = getLocalBounds().toFloat().reduced(2.f,5.f);
                floatingglass::button(g, face, selected, hover || down);
                if (selected && face.getWidth() >= 104.f)
                    floatingglass::title(g,face,getButtonText());
                else
                {
                    g.setColour(selected ? a.color.magentaBright : a.color.textPrimary);
                    g.setFont(juce::FontOptions(13.f,juce::Font::bold));
                    g.drawFittedText(getButtonText(),face.toNearestInt(),juce::Justification::centred,1,.75f);
                }
            }
        };
        void showTransport(bool on)
        {
            edit_.clearHint(); transport_.clearHint();
            edit_.setVisible(!on); transport_.setVisible(on);
            editTab_.selected = !on; transportTab_.selected = on;
            editTab_.repaint(); transportTab_.repaint(); repaint();
        }
        PhoneToolsPage edit_{true}, transport_{false};
        Tab editTab_, transportTab_;
        phoneui::ToolButton close_, pin_;
        juce::Rectangle<int> panel_;
        bool pinned_ = false;
        std::function<void(bool)> onPinChanged_;
    };

    void layoutPremiumHeader()
    {
        auto b = phoneHeader_.getLocalBounds().reduced(3, 0);
        phoneTools_.setBounds(b.removeFromRight(juce::jmin(52, b.getWidth())));
        const bool showMulti = phoneHeader_.getWidth() >= 315;
        multiSelect_.setVisible(showMulti);
        if (showMulti) multiSelect_.setBounds(b.removeFromRight(40));
        const int clockW = juce::jmin(112, juce::jmax(0, b.getWidth() / 2));
        headerClockBounds_ = b.removeFromLeft(clockW);
        tempo_.setBounds(b.removeFromLeft(b.getWidth() / 2));
        projectKey_.setBounds(b);
        tempo_.setVisible(true);
        projectKey_.setVisible(true);
    }

    void updateSongPosition()
    {
        position_.setEnabled(!transport_.isRecording());
        if (dragEnd_ == 0)
            position_.setValue((double)transport_.getPosition() / (double)songPositionEnd(),
                               juce::dontSendNotification);
    }

    void layoutPremiumDeck()
    {
        restoreMixer_.setVisible(false);
        const int w = getWidth(), h = getHeight();
        if (phoneToolsOverlay_ && phoneToolsOverlay_->isVisible())
        {
            auto* host = phoneHeader_.getParentComponent();
            const int top = phoneHeader_.getBottom();
            // A normal arranger repaint/resize must not unpin the panel.
            // Only a changed host or invalid safe band closes it.
            if (!host || phoneToolsOverlay_->getParentComponent() != host || getY() <= top)
                phoneToolsOverlay_->setVisible(false);
            else
                phoneToolsOverlay_->setBounds(deckLeft_, top,
                    juce::jmax(0, host->getWidth() - deckLeft_ - deckRight_), getY() - top);
        }
        posReadoutBounds_ = {};
        brBtnBounds_ = {};
        automArmBtn_.setVisible(false);
        if (clickStrip_) clickStrip_->setVisible(false);
        for (auto* btn : buttons_)
            if (btn) { btn->setFlatPhoneStyle(true); btn->setVisible(false); btn->setBounds({}); }
        const auto deck = mobile::screenPhoneDeck(w, h, landscapePhone_, mixerFullscreen_,
                                                  deckLeft_, deckRight_, deckBottom_);
        gestureBand_.setBounds(getLocalBounds().removeFromBottom(juce::jlimit(0, h, deckBottom_)));
        gestureBand_.setVisible(deckBottom_ > 0);
        const auto rect = [](mobile::PortraitTransportBounds r) { return juce::Rectangle<int>(r.x, r.y, r.width, r.height); };
        const auto place = [&](TransportButton* button, mobile::PortraitTransportBounds r)
        {
            if (!button) return;
            button->setBounds(rect(r));
            button->setVisible(r.width > 0 && r.height > 0);
        };
        if (landscapePhone_ && !mixerFullscreen_)
        {
            undoBtn_.setVisible(true);
            redoBtn_.setVisible(true);
        }
        else
        {
            place(&undoBtn_, deck.undo);
            place(&redoBtn_, deck.redo);
        }
        if (position_.getParentComponent() == this)
        {
            position_.setBounds(rect(deck.position));
            position_.setVisible(!position_.getBounds().isEmpty());
        }
        if (buttons_.size() >= 6)
        {
            place(buttons_[0], deck.skip);
            place(buttons_[1], deck.play);
            place(buttons_[2], deck.stop);
            place(buttons_[3], deck.record);
            place(buttons_[4], deck.loop);
        }
        mobileMixerBounds_ = rect(deck.mixer);
        fxBtnBounds_ = rect(deck.fx);
        mobileSendsBounds_ = rect(deck.sends);
        updatePhoneHistoryState();
        repaint();
    }

    void openPhoneTools()
    {
        if (!premiumPhone_) return;
        if (phoneToolsOverlay_ && phoneToolsOverlay_->isVisible())
        {
            phoneToolsOverlay_->setVisible(false);
            return;
        }
        auto* parent = phoneHeader_.getParentComponent();
        if (!parent) return;
        const juce::Component::SafePointer<TransportBar> pinOwner(this);
        auto overlay = std::make_unique<PhoneToolsOverlay>(phoneToolsPinned_, landscapePhone_, [pinOwner](bool pinned)
        { if (pinOwner) pinOwner->phoneToolsPinned_ = pinned; });
        auto* edit = &overlay->editPage();
        auto* transport = &overlay->transportPage();
        const auto dispatch = [](ActionID id)
        {
            return [id](juce::TextButton&) { ActionManager::getInstance().dispatch(id); };
        };
        edit->setDynamicEntries(phoneEditingTools);
        edit->addCommand({"Select all", []{ ActionManager::getInstance().dispatch(ActionID::EditSelectAll); }, true});
        edit->addCommand({"Duplicate clip", []{ ActionManager::getInstance().dispatch(ActionID::ClipDuplicate); }, true});
        edit->addCommand({"Delete clip", []{ ActionManager::getInstance().dispatch(ActionID::ClipDelete); }});
        if (phoneZoomButtonsVisible_)
        {
            edit->addCommand({"Zoom in", []{ ActionManager::getInstance().dispatch(ActionID::ZoomIn); }, true});
            edit->addCommand({"Zoom out", []{ ActionManager::getInstance().dispatch(ActionID::ZoomOut); }, true});
        }
        const juce::Component::SafePointer<TransportBar> self(this);
        transport->add("Go to start", dispatch(ActionID::TransportJumpStart));
        transport->add(transport_.isLooping() ? "Loop: On" : "Loop: Off", [self](juce::TextButton& b)
        {
            if (!self) return;
            ActionManager::getInstance().dispatch(ActionID::TransportToggleLoop);
            b.setButtonText(self->transport_.isLooping() ? "Loop: On" : "Loop: Off");
        });
        transport->add(transport_.shouldReturnToLastPosition() ? "Return: On" : "Return: Off", [self](juce::TextButton& b)
        {
            if (!self) return;
            self->transport_.setReturnToLastPosition(!self->transport_.shouldReturnToLastPosition());
            b.setButtonText(self->transport_.shouldReturnToLastPosition() ? "Return: On" : "Return: Off");
        });
        transport->add(automArmBtn_.getToggleState() ? "Automation: On" : "Automation: Off", [self](juce::TextButton& b)
        {
            if (!self) return;
            self->automArmBtn_.setToggleState(!self->automArmBtn_.getToggleState(), juce::dontSendNotification);
            if (self->automArmBtn_.onClick) self->automArmBtn_.onClick();
            b.setButtonText(self->automArmBtn_.getToggleState() ? "Automation: On" : "Automation: Off");
        });
        transport->addReadout("Time signature: 4/4");
        if (clickState_)
        {
            const auto clickLabel = [](ClickStateModel& state) -> juce::String
            {
                switch (state.getActiveMode())
                {
                    case ClickActiveMode::OnDuringRecord: return "Click: Record";
                    case ClickActiveMode::Off: return "Click: Off";
                    default: return "Click: All";
                }
            };
            transport->add(clickLabel(*clickState_), [self, clickLabel](juce::TextButton& b)
            {
                if (!self || !self->clickState_) return;
                auto& state = *self->clickState_;
                state.activeMode.store(((int)state.getActiveMode() + 1) % 3, std::memory_order_relaxed);
                b.setButtonText(clickLabel(state));
            });
            const auto countInLabel = [](int bars) { return bars == 0 ? juce::String("Count-in: Off") : "Count-in: " + juce::String(bars) + (bars == 1 ? " bar" : " bars"); };
            transport->add(countInLabel((int)clickState_->getCountInBars()), [self, countInLabel](juce::TextButton& b)
            {
                if (!self || !self->clickState_) return;
                auto& state = *self->clickState_;
                const int current = (int)state.getCountInBars();
                const int next = current == 0 ? 1 : current == 1 ? 2 : current == 2 ? 4 : 0;
                state.countInBars.store(next, std::memory_order_relaxed);
                b.setButtonText(countInLabel(next));
            });
            transport->add(clickState_->muted.load() ? "Metronome mute: On" : "Metronome mute: Off", [self](juce::TextButton& b)
            {
                if (!self || !self->clickState_) return;
                auto& muted = self->clickState_->muted;
                muted.store(!muted.load(std::memory_order_relaxed), std::memory_order_relaxed);
                b.setButtonText(muted.load() ? "Metronome mute: On" : "Metronome mute: Off");
            });
        }
        if (clickState_)
        {
            transport->addVolume(clickState_->volumeLinear.load(std::memory_order_relaxed) * 100.0,
                [self](double percent)
                {
                    if (self && self->clickState_)
                        self->clickState_->volumeLinear.store((float)(percent / 100.0), std::memory_order_relaxed);
                });
        }
        transport->setDynamicEntries(phoneTransportTools);
        transport->addCommand({"FX Browser", [self]{ if (self && self->onQuickAccessFxBrowser) self->onQuickAccessFxBrowser(); }});
        const int top = phoneHeader_.getBottom();
        const int bottom = getY();
        if (bottom <= top) return;
        phoneToolsParentBounds_ = parent->getLocalBounds();
        phoneToolsOverlay_ = std::move(overlay);
        parent->addAndMakeVisible(*phoneToolsOverlay_);
        phoneToolsOverlay_->attachHintHost(*parent);
        phoneToolsOverlay_->setBounds(deckLeft_, top,
            juce::jmax(0, parent->getWidth() - deckLeft_ - deckRight_), bottom - top);
        phoneToolsOverlay_->toFront(false);
    }

    void paintPosition(juce::Graphics& g, juce::Rectangle<int> bounds, bool compact)
    {
        const auto& a = Theme::getInstance().apex;
        if (!bounds.isEmpty() && g.clipRegionIntersects(bounds))
        {
            // Position readout — dark well, hairline border.
            // Line 1: bars:beats (musical position). Line 2: the playhead clock
            // (HH:MM:SS.mmm) so the user always sees the song time in seconds,
            // synced to the same transport position — like every DAW.
            auto tb = bounds.toFloat().reduced(0, compact ? 1.f : 4.f);
            if (!compact)
            {
                g.setColour(a.color.deepestA);
                g.fillRoundedRectangle(tb, a.metric.radiusControl);
                g.setColour(a.color.borderSoftA);
                g.drawRoundedRectangle(tb, a.metric.radiusControl, a.metric.strokeThin);
            }

            // Paint both lines from the snapshot used for partial invalidation.
            const auto readout = compact && visualHz_ <= 30 && lastReadout_.milliseconds >= 0
                ? lastReadout_ : readoutPosition();

            const float readoutH = tb.getHeight();
            auto barBeatArea = tb.removeFromTop(readoutH * barBeatFraction);

            // Skip untouched text layout when only the clock line is dirty.
            const bool shadow = graphics::quality() != graphics::Quality::Low;
            if (g.clipRegionIntersects(barBeatArea.expanded(0.f, 2.f).getSmallestIntegerContainer()))
            {
                static const juce::Font barBeatFont(juce::Font::getDefaultMonospacedFontName(), 13.f, juce::Font::bold);
                g.setFont(barBeatFont);
                const auto posStr = juce::String::formatted("%03d : %d", readout.bar, readout.beat);
                if (shadow)
                {
                    g.setColour(a.color.magentaBright.withAlpha(0.20f));
                    g.drawText(posStr, barBeatArea.translated(0, 1), juce::Justification::centred);
                }
                g.setColour(a.color.magentaBright);
                g.drawText(posStr, barBeatArea, juce::Justification::centred);
            }

            if (!g.clipRegionIntersects(tb.expanded(0.f, 2.f).getSmallestIntegerContainer())) return;
            // Playhead clock — HH:MM:SS.mmm, cyan signal LED, monospaced tabular
            const auto totalMs = readout.milliseconds;
            const int hh = (int) (totalMs / 3600000);
            const int mm = (int) ((totalMs / 60000) % 60);
            const int ss = (int) ((totalMs / 1000) % 60);
            const int ms = (int) (totalMs % 1000);
            const auto clockStr = juce::String::formatted("%02d:%02d:%02d.%03d", hh, mm, ss, ms);

            static const juce::Font clockFont(juce::Font::getDefaultMonospacedFontName(), 14.f, juce::Font::bold);
            // Keep every digit visible on the narrow phone deck.
            const auto width = juce::GlyphArrangement::getStringWidth(clockFont, clockStr);
            const float scale = juce::jmin(1.f, tb.getWidth() / juce::jmax(1.f, (float)width),
                                            tb.getHeight() / 14.f);
            g.setFont(clockFont.withHeight(juce::jmax(1.f, 14.f * scale)));
            if (shadow)
            {
                g.setColour(a.color.cyan.withAlpha(0.20f));
                g.drawText(clockStr, tb.translated(0, 1), juce::Justification::centred);
            }
            g.setColour(a.color.cyan);
            g.drawText(clockStr, tb, juce::Justification::centred);
        }

    }

    struct PositionReadout
    {
        int bar = 0;
        int beat = 0;
        int64_t milliseconds = -1;

        bool operator==(const PositionReadout& other) const noexcept
        {
            return bar == other.bar && beat == other.beat && milliseconds == other.milliseconds;
        }
    };

    PositionReadout readoutPosition() const
    {
        const auto samples = transport_.getPosition();
        const auto sampleRate = sampleRateProvider ? sampleRateProvider() : 44100.0;
        const auto clock = mobile::transportClockReadout(samples, sampleRate, transport_.getTempo());
        return {clock.bar, clock.beat, clock.milliseconds};
    }

    static constexpr float barBeatFraction = 13.f / 27.f;
   #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
    const bool lowMemoryGraphics_ = juce::apexAndroidLowMemoryGraphicsEnabled();
   #else
    static constexpr bool lowMemoryGraphics_ = false;
   #endif
    PositionReadout lastReadout_;
    TransportController& transport_;
    TempoDisplay         tempo_;
    ProjectKeyDisplay    projectKey_;
    juce::OwnedArray<TransportButton> owned_;
    std::vector<TransportButton*>     buttons_;
    std::unique_ptr<ClickToolbarStrip> clickStrip_;
    bool phoneLayout_ = false;
    bool premiumPhone_ = false;
    bool landscapePhone_ = false;
    bool mixerFullscreen_ = false;
    int deckLeft_ = 0, deckRight_ = 0, deckBottom_ = 0;
    juce::Component gestureBand_;
    phoneui::ToolbarButton restoreMixer_{"Restore", "Return to the previous mixer size."};
    TouchTransportSlider position_;
    SamplePosition dragEnd_ = 0;
    ClickStateModel* clickState_ = nullptr;
    PhoneHeader phoneHeader_;
    phoneui::MultipleSelectButton multiSelect_;
    phoneui::ToolButton phoneTools_;
    std::unique_ptr<PhoneToolsOverlay> phoneToolsOverlay_;
    bool phoneToolsPinned_ = false, phoneZoomButtonsVisible_ = false;
    int visualHz_ = 0;
    unsigned phoneToolsRefreshTick_ = 0;
    juce::Rectangle<int> phoneToolsParentBounds_;
    DeckButton undoBtn_{"Undo", juce::Colours::white, TransportIcon::Undo};
    DeckButton redoBtn_{"Redo", juce::Colours::white, TransportIcon::Redo};
    juce::Rectangle<int> headerClockBounds_;
    juce::Rectangle<int> mobileMixerBounds_, mobileSendsBounds_;

    enum class PhoneLauncher { None, Mixer, Sends, SidePanel, Browser };
    mobile::PhoneTransportTapState phoneLauncherTap_;

    ButtonTapFeedback launcherFeedback_{*this};
    phoneui::ToolbarPress launcherPress_{*this};
    phoneui::ToolHintCard headerHint_;
    struct LauncherHit { PhoneLauncher id; juce::Rectangle<int> bounds; };

    LauncherHit phoneLauncherAt(juce::Point<float> p) const noexcept
    {
        const auto safe = getLocalBounds().withTrimmedBottom(deckBottom_);
        if (!safe.toFloat().contains(p)) return {};
        if (phoneLayout_ && mobileMixerBounds_.toFloat().contains(p))
            return {PhoneLauncher::Mixer, safe.getIntersection(mobileMixerBounds_)};
        if (phoneLayout_ && mobileSendsBounds_.toFloat().contains(p))
            return {PhoneLauncher::Sends, safe.getIntersection(mobileSendsBounds_)};
        if (fxBtnBounds_.toFloat().contains(p))
            return {PhoneLauncher::SidePanel, safe.getIntersection(fxBtnBounds_)};
        if (brBtnBounds_.toFloat().contains(p))
            return {PhoneLauncher::Browser, safe.getIntersection(brBtnBounds_)};
        return {};
    }

    void activatePhoneLauncher(PhoneLauncher target)
    {
        switch (target)
        {
            case PhoneLauncher::Mixer:
                if (onOpenFloatingMixer) onOpenFloatingMixer();
                break;
            case PhoneLauncher::Sends:
                if (onOpenBubblegumSends) onOpenBubblegumSends();
                break;
            case PhoneLauncher::SidePanel:
                if (onQuickAccessSidePanel) onQuickAccessSidePanel();
                break;
            case PhoneLauncher::Browser:
                if (onQuickAccessFxBrowser) onQuickAccessFxBrowser();
                break;
            case PhoneLauncher::None:
                break;
        }
    }
    TransportButton* playBtn_  = nullptr;
    TransportButton* recBtn_   = nullptr;
    TransportButton* loopBtn_  = nullptr;
    TransportButton* returnBtn_ = nullptr;
    juce::Rectangle<int> posReadoutBounds_;
    juce::Rectangle<int> fxBtnBounds_;
    juce::Rectangle<int> brBtnBounds_;
    phoneui::ToolbarButton automArmBtn_{"Automation"};
    juce::String         transportTooltip_;

    TransportButton* addBtn(const juce::String& lbl, juce::Colour col,
                            TransportIcon icon,
                            std::function<void()> cb)
    {
        auto* b  = new DeckButton(lbl, col, icon);
        b->onClick = std::move(cb);
        addAndMakeVisible(b);
        buttons_.push_back(b);
        owned_.add(b);
        return b;
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TransportBar)
};

} // namespace DAW
