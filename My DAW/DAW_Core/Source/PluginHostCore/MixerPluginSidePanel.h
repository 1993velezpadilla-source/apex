#pragma once
#include "../UICore/GraphicsQuality.h"
#include "ApexLitePluginPaint.h"
#include "UserPresetUI.h"
#include "TrackFreezeButton.h"
#include "../UICore/ApexSelectionSheet.h"
#include <JuceHeader.h>
#include <map>
#include "../UICore/CursorThemeCore.h"
#include "../ThemeCore/Theme.h"
#include "../ThemeCore/ApexPrimitives.h"
#include "../ThemeCore/ApexLivingSeal.h"
#include "../TrackCore/Track.h"
#include "../PluginHostCore/PluginChainCore.h"
#include "../PluginHostCore/PluginHostingProductPolicyCore.h"
#include "../PluginHostCore/PluginScannerCore.h"
#include "../ControlsCore/ModernControls.h"
#include "../CommandCore/CommandManager.h"
#include "../CommandCore/GeneralCommands.h"
#include "../UICore/SlimeSidePanel.h"
#include "../UICore/FxRackGlass.h"
#include "../UICore/KineticScroll.h"
#include "../UICore/ApexPointerPolicy.h"
#include "PluginPickerSheet.h"
#include "../UICore/ClipFxFloatingPanel.h"
#include "../VocalTuneCore/ApexTuneIntegrationCore.h"

namespace DAW {

class MixerPluginSidePanel;

class ScrollForwardingViewport : public juce::Viewport
{
public:
    using juce::Viewport::Viewport;

    std::function<void(const juce::MouseWheelDetails&)> onWheel;

    std::function<void()> onViewChanged;

    void visibleAreaChanged(const juce::Rectangle<int>& area) override
    {
        if (area.getX() != 0)
            setViewPosition(0, area.getY());
        if (onViewChanged) onViewChanged();
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (onWheel)
        {
            onWheel(wheel);
            return; // do NOT call base class — we handle scrolling ourselves
        }
        juce::Viewport::mouseWheelMove(e, wheel);
    }
};

class ContentComponent : public juce::Component
{
public:
    using juce::Component::Component;

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        // Forward wheel events from content children up to the viewport
        if (auto* viewport = findParentComponentOfClass<ScrollForwardingViewport>())
            viewport->mouseWheelMove(e, wheel);
    }
};

class MixerPluginSidePanel : public juce::Component,
                              public juce::DragAndDropContainer,
                              public juce::DragAndDropTarget,
                              public TrackManager::Listener,
                              private juce::Timer
{
public:
    static constexpr int kPreferredWidth  = 240;
    static constexpr int kSlotHeight      = 56;
    static constexpr int kMaxVisibleSlots = 5;

    int presetRow() const noexcept { return getWidth() < 434 ? (getHeight() < 213 ? 32 : 36) : 0; }
    int headerHeight() const noexcept { return getHeight() < 166 ? 34 : getHeight() < 213 ? 40 : 56; }
    int controlsHeight() const noexcept { return getHeight() < 166 ? 30 : getHeight() < 213 ? 34 : 50; }
    int addHeight() const noexcept { return getHeight() < 166 ? 30 : getHeight() < 213 ? 34 : 48; }
    int slotHeight() const noexcept { return juce::jlimit(30,kSlotHeight,viewport_.getHeight()-8); }
    int getViewportTop() const noexcept { return headerHeight() + presetRow() + controlsHeight(); }
    int getMaxViewportH()  const noexcept { return kMaxVisibleSlots * kSlotHeight + 8; }

    std::function<void(const TrackID& srcTrack, int srcSlot,
                       const TrackID& destTrack)> onPluginDragCopy;

    std::function<void(const TrackID&)> onAddPluginRequested;

   #if JUCE_IOS && JUCE_PLUGINHOST_AU
    std::function<void(const TrackID&, int, const juce::PluginDescription&)> onLoadAudioUnitRequested;

    void showLoadedAudioUnit(PluginChainCore& expectedChain, int index)
    {
        if (chain_ != &expectedChain || !chain_->getSlot(index)) return;
        if (auto* row = slotWidgets_[index])
        {
            const auto area = viewport_.getViewArea();
            if (row->getY() < area.getY() || row->getBottom() > area.getBottom())
                viewport_.setViewPosition(0, row->getY());
        }
        openSlotEditor(index);
    }
   #endif

    std::function<void(PluginChainCore&, std::function<void()>, const juce::String&)> onPluginChainEditRequested;
    std::function<void(PluginChainCore&, int, int)> onPluginSlotMoveRequested;

    void requestSlotMove(int fromIndex, int toIndex)
    {
        if (chain_ == nullptr || freezeButton_.locked()) return;
        if (onPluginSlotMoveRequested)
            onPluginSlotMoveRequested(*chain_, fromIndex, toIndex);
        else
            chain_->moveSlot(fromIndex, toIndex);
    }

    std::function<void(PluginInstanceCore* slot, const TrackID& trackId, int slotIndex)> onPluginEditorOpened;

    std::function<void(const TrackID&)> onOpenVocalTune;
    apex::vocaltune::ApexTuneIntegrationCore* tuneIntegration = nullptr;
    std::function<juce::String(const TrackID&, const ClipID&)> tuneClipLabel;
    std::function<void()> onCloseRequested;
    std::function<void()> onDetachToggleRequested;
    std::function<bool()> isSlimeAttached;
    std::function<bool()> isSlimePinned;
    void setPhonePresentation(bool phone) { phonePresentation_ = phone; layoutHeader(); repaint(); }
    std::function<bool()> isRecording;
    std::function<void(const TrackID&)> onFreezeTrackRequested;
    std::function<void(const TrackID&, int)> onFreezeThroughRequested;
    std::function<int(const TrackID&)> frozenThrough;
    std::function<int(const TrackID&)> freezeTrackState; // fxpanel::TrackFreezeButton::Status
    std::function<std::weak_ptr<PluginChainCore>(const TrackID&)> presetChain;
    std::function<void(PluginChainCore&, const juce::ValueTree&, const juce::ValueTree&)> onChainPresetLoaded;
    std::function<void(PluginChainCore&, const juce::ValueTree&, const juce::ValueTree&)> onChainPasted;

    std::function<void(int slotIndex, const juce::ModifierKeys&)> onSlotClickedWithModifiers;

    void setSlotSelected(int index, bool selected)
    {
        for (auto* w : slotWidgets_)
            if (auto* sw = dynamic_cast<SlotWidget*>(w))
                if (sw->getSlotIndex() == index)
                    sw->setSelected(selected);
    }

    void clearSlotSelection()
    {
        for (auto* w : slotWidgets_)
            if (auto* sw = dynamic_cast<SlotWidget*>(w))
                sw->setSelected(false);
    }

    explicit MixerPluginSidePanel(PluginScannerCore& scanner)
        : scanner_(scanner)
    {
        presetButtons_.invoke = [this](juce::Component&, bool save) { showChainPreset(save); };
        addAndMakeVisible(presetButtons_);
        freezeButton_.onClick = [this]
        {
            if (!track_ || !onFreezeTrackRequested) return;
            const int shown = freezeButton_.status();
            syncFreezeState();
            if (!freezeButton_.isEnabled() || shown != freezeButton_.status()) return;
            const auto id = track_->getID();
            juce::Component::SafePointer<MixerPluginSidePanel> panel(this);
            onFreezeTrackRequested(id);
            if (panel) panel->syncFreezeState();
        };
        addAndMakeVisible(freezeButton_);
        // One touch owner across plug-ins, Vocal Tune and the space between
        // rows. Don't let JUCE start a second fling behind the eye rail.
        viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
        content_.addMouseListener(&swipe_, true);
        viewport_.setScrollBarsShown(false, false, true, false);
        viewport_.setViewedComponent(&content_, false);
        viewport_.setRepaintsOnMouseActivity(false);
        viewport_.onViewChanged = [this] { repaint(railBounds_); };
        livingSeal_.setProminence(1.0f);
        viewport_.onWheel = [this](const juce::MouseWheelDetails& wheel)
        {
            if (swipe_.contact.active()) return;
            swipe_.stop();
            auto* viewed = viewport_.getViewedComponent();
            if (!viewed) return;
            const int contentH = viewed->getHeight();
            const int viewH = viewport_.getHeight();
            const int scrollable = contentH - viewH;
            if (scrollable > 0)
            {
                const int curPos = viewport_.getViewPositionY();
                const int newPos = juce::jlimit(0, scrollable,
                    curPos - juce::roundToInt(wheel.deltaY * 80.0f));
                viewport_.setViewPosition(0, newPos);
            }
        };
        addAndMakeVisible(viewport_);
    }

    ~MixerPluginSidePanel() override
    {
        stopTimer();
        content_.removeMouseListener(&swipe_);
        viewport_.onViewChanged = nullptr;
        viewport_.setViewedComponent(nullptr, false);
        if (trackManager_)
            trackManager_->removeListener(this);
        // JUCE unparents child Components during teardown but does not own or
        // delete raw child pointers. Match rebuildSlots() and release AddButton
        // while its parent is still alive.
        if (addBtn_)
        {
            removeChildComponent(addBtn_);
            delete addBtn_;
            addBtn_ = nullptr;
        }
    }

    void setTrackManager(TrackManager* tm)
    {
        if (trackManager_)
            trackManager_->removeListener(this);
        if (trackManager_ != tm) bypassMemory_.clear();
        trackManager_ = tm;
        if (trackManager_)
            trackManager_->addListener(this);
    }

    void trackRemoved(const TrackID& removedId) override
    {
        bypassMemory_.erase(removedId);
        if (!track_ || track_->getID() != removedId) return;

        // The Track and its PluginChain may be destroyed as soon as this
        // notification returns.  Null the non-owning pointers synchronously;
        // defer only child-component rebuilding so an initiating UI callback
        // cannot delete its own component stack.
        track_ = nullptr;
        chain_ = nullptr;
        lastObservedSlotCount_ = -1;
        cachedVisibleStates_.clear();
        updatePollingState();

        juce::Component::SafePointer<MixerPluginSidePanel> safeThis(this);
        juce::MessageManager::callAsync([safeThis]()
        {
            if (safeThis != nullptr)
                safeThis->rebuildSlots();
        });
    }

    // Count loaded insert rows once, including a single aggregate row
    // for per-clip Vocal Tune. Empty slots and the chain mix are not FX.
    struct RackCounts
    {
        int total = 0, bypassed = 0;
        int active() const noexcept { return total-bypassed; }
    };
    RackCounts rackCounts() const noexcept
    {
        RackCounts result;
        if (!track_ || !chain_) return result;
        for (int i=0; i<chain_->getNumSlots(); ++i)
            if (const auto* slot=chain_->getSlot(i))
            {
                ++result.total;
                if (slot->isEffectBypassed()) ++result.bypassed;
            }
        for (auto* row : tuneRows_)
            if (row)
            {
                ++result.total;
                if (row->bypassed) ++result.bypassed;
            }
        return result;
    }

    void setTrack(Track* track, PluginChainCore* chain)
    {
        if (track_ != track || chain_ != chain)
        {
            fxTenths_ = -1600;
            ++presetEpoch_;
            freezeButton_.cancelPress();
        }
        if (track_ != track) viewport_.setViewPosition(0, 0);
        track_ = track;
        chain_ = chain;
        lastObservedSlotCount_ = -1;
        cachedVisibleStates_.clear();
        rebuildSlots();
        updatePollingState();
    }

    void showAddEffectPicker()
    {
        showPluginBrowserForSlot(-1, PluginExecutionMode::InProcess, false);
    }

    void clearTrack()
    {
        ++presetEpoch_;
        track_ = nullptr;
        chain_ = nullptr;
        lastObservedSlotCount_ = -1;
        cachedVisibleStates_.clear();
        updatePollingState();
        rebuildSlots();
    }

    void visibilityChanged() override { updatePollingState(); }
    void parentHierarchyChanged() override { updatePollingState(); }

    static constexpr const char* kPluginDragDesc = "MixerPluginSlotDrag";

    bool isInterestedInDragSource(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        return !freezeButton_.locked() && details.description.toString().startsWith(kPluginDragDesc);
    }

    void itemDragEnter(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        trackReorderDrag(details);
        repaint();
    }

    void itemDragMove(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        trackReorderDrag(details);
        repaint();
    }

    void itemDragExit(const juce::DragAndDropTarget::SourceDetails&) override
    {
        dragAutoScrollActive_ = false;
        reorderDropIndex_ = -1;
        isCrossTrackDrag_ = false;
        repaint();
    }

    void itemDropped(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        dragAutoScrollActive_ = false;
        reorderDropIndex_ = -1;
        isCrossTrackDrag_ = false;

        auto parts = juce::StringArray::fromTokens(details.description.toString(), ":", "");
        if (parts.size() < 3) return;
        auto srcTrackId = parts[1];
        int  srcSlot    = parts[2].getIntValue();
        if (!track_ || freezeButton_.locked()) return;

        if (srcTrackId == track_->getID())
        {
            if (!chain_) return;
            const int count = chain_->getNumSlots();
            if (srcSlot < 0 || srcSlot >= count) return;
            const int insertion = insertionAt(details.localPosition.y);
            const int targetSlot = fxpanel::moveDestination(srcSlot, insertion, count);
            if (targetSlot != srcSlot)
            {
                requestSlotMove(srcSlot, targetSlot);
                rebuildSlots();
            }
        }
        else
        {
            if (onPluginDragCopy)
                onPluginDragCopy(srcTrackId, srcSlot, track_->getID());
        }
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto pink = graphics::isLite() ? ::APEX::LitePluginPaint::rose : juce::Colour(0xffff27a2);
        auto title = titleBounds_.reduced(2, 1);
        const bool compact = headerHeight() < 50;
        auto heading = title.removeFromTop(compact ? 15 : 21);
        if (heading.getWidth() >= 71)
        {
            const auto dots = heading.removeFromRight(14);
            fxglass::grip(g,dots.toFloat().getCentre(),draggingHeader_);
        }
        g.setFont(juce::FontOptions(heading.getWidth() < 63 ? 11.3f : 13.f,juce::Font::bold));
        g.setColour(pink);
        g.drawText(track_ && track_->isMaster() ? "MASTER FX" : "FX CHAIN",heading,
                   juce::Justification::centredLeft,true);
        if (track_)
        {
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(compact ? 17.f : 21.f,juce::Font::bold));
            g.drawFittedText(track_->getName(),title,juce::Justification::centredLeft,1,.78f);
        }
        auto action = [&](juce::Rectangle<int> target, HeaderAction id,
                          const juce::String& label, bool enabled)
        {
            const bool hot = enabled && (hoverAction_ == id || pressedAction_ == id);
            auto pill = target.toFloat().reduced(1.5f,4.f);
            if (pill.isEmpty()) return;
            if (::DAW::graphics::isLite())
            {
                ::APEX::LitePluginPaint::plate(g,pill,::APEX::LitePluginPaint::control,
                                                hot ? pink : ::APEX::LitePluginPaint::edge);
            }
            else
            {
                g.setGradientFill(juce::ColourGradient(juce::Colour(hot ? 0xff603053 : 0xff30243e),
                                  pill.getTopLeft(),juce::Colour(0xff101022),pill.getBottomLeft(),false));
                g.fillRoundedRectangle(pill,8.f);
                g.setColour(hot ? pink : juce::Colour(0xff554462));
                g.drawRoundedRectangle(pill,8.f,.85f);
            }
            g.setColour(juce::Colour(enabled ? 0xfffdf8ff : 0xffb1a8c1));
            g.setFont(juce::FontOptions(target.getWidth() < 43 ? 10.8f : 12.8f));
            g.drawText(label,target,juce::Justification::centred);
        };
        action(copyBounds_,HeaderAction::copy,copied_ ? "Done" : "Copy",canCopy());
        action(pasteBounds_,HeaderAction::paste,"Paste",canPaste());

        const auto close = closeBtnBounds_.toFloat().getCentre();
        if (::DAW::graphics::isLite())
        {
            g.setColour(closeHovered_ ? pink : ::APEX::LitePluginPaint::ink);
        }
        else
        {
            if (closeHovered_) fxglass::bloom(g,close,17.f,pink.withAlpha(.44f));
            g.setColour(juce::Colour(0xfff6eaff));
        }
        g.drawLine(close.x-5.f,close.y-5.f,close.x+5.f,close.y+5.f,1.5f);
        g.drawLine(close.x+5.f,close.y-5.f,close.x-5.f,close.y+5.f,1.5f);
        const bool pinned = phonePresentation_ ? isSlimePinned && isSlimePinned()
                                               : isSlimeAttached && isSlimeAttached();
        const auto pin = detachBtnBounds_.toFloat().getCentre();
        if (detachHovered_ || pinned) fxglass::bloom(g,pin,15.f,pink.withAlpha(.21f));
        juce::Path glyph;
        glyph.startNewSubPath(-5.f,-6.f); glyph.lineTo(5.f,-6.f);
        glyph.startNewSubPath(-3.f,-6.f); glyph.lineTo(-3.f,0.f);
        glyph.lineTo(-5.5f,3.f); glyph.lineTo(5.5f,3.f);
        glyph.lineTo(3.f,0.f); glyph.lineTo(3.f,-6.f);
        glyph.startNewSubPath(0.f,3.f); glyph.lineTo(0.f,8.f);
        if (::DAW::graphics::isLite())
        {
            g.setColour(pinned || detachHovered_ ? pink : ::APEX::LitePluginPaint::ink);
        }
        else
        {
            g.setColour(pinned ? pink : juce::Colour(0xffdfd7ed));
        }
        g.strokePath(glyph,juce::PathStrokeType(1.6f,juce::PathStrokeType::curved,
                     juce::PathStrokeType::rounded),
                     juce::AffineTransform::rotation(pinned ? 0.f : .63f).translated(pin.x,pin.y));

        const float y = float(headerHeight() - 1);
        if (::DAW::graphics::isLite())
        {
            g.setColour(::APEX::LitePluginPaint::edge);
        }
        else
        {
            juce::ColourGradient divider(pink.withAlpha(.58f),4.f,y,juce::Colour(0x445d73ee),float(getWidth()),y,false);
            divider.addColour(.24,juce::Colour(0xffb4bfff));
            divider.addColour(.47,juce::Colour(0x997d49b2));
            g.setGradientFill(divider);
        }
        g.fillRect(4.f,y,float(juce::jmax(0,getWidth()-14)),.9f);
        if (!chain_)
        {
            g.setColour(juce::Colour(0xffaea0c2));
            g.setFont(juce::FontOptions(14.f));
            g.drawText("Select a track",viewport_.getBounds(),juce::Justification::centred);
            return;
        }
        const bool bypass = allEffectsBypassed();
        const auto tint = juce::Colour(bypass ? 0xffff5267 : 0xff02f69b);
        const auto b = bypassBtnBounds_.toFloat().reduced(3.f,compact ? 1.f : 5.f);
        if (::DAW::graphics::isLite())
        {
            ::APEX::LitePluginPaint::plate(g,b,juce::Colour(bypass ? 0xff2a0c1b : 0xff061f1e),
                                            tint.withAlpha(.68f));
        }
        else
        {
            g.setColour(juce::Colour(bypass ? 0xff2a0c1b : 0xff061f1e));
            g.fillRoundedRectangle(b,8.f);
            if (!::DAW::graphics::reduced())
            {
                g.setColour(tint.withAlpha(.09f));
                g.drawRoundedRectangle(b,8.f,4.f);
            }
            g.setColour(tint.withAlpha(.68f));
            g.drawRoundedRectangle(b,8.f,.95f);
        }
        const auto counts = rackCounts();
        auto labels = b.toNearestInt().reduced(3,0);
        auto first = labels.removeFromTop(labels.getHeight()/2);
        const auto fontSize = compact ? 10.7f : 12.3f;
        g.setFont(juce::FontOptions(fontSize,juce::Font::bold));
        g.setColour(juce::Colour(0xfff9f6ff));
        g.drawFittedText(juce::String(counts.total)+" FX  /  "+juce::String(counts.active())+" ON",
                         first,juce::Justification::centred,1,.78f);
        g.setColour(counts.bypassed ? juce::Colour(0xffff879b) : tint);
        g.drawFittedText(juce::String(counts.bypassed)+" BYPASS",labels,juce::Justification::centred,1,.78f);

        auto readout = fxReadout_.reduced(1,compact ? 1 : 4);
        auto caption = readout.removeFromTop(readout.getHeight()/2);
        g.setColour(juce::Colour(0xffbcbed0));
        g.setFont(juce::FontOptions(compact ? 9.f : 10.4f,juce::Font::bold));
        g.drawFittedText("FX OUT",caption,juce::Justification::centred,1,.77f);
        g.setFont(juce::FontOptions(fontSize,juce::Font::bold));
        g.setColour(juce::Colour(fxTenths_>0 ? 0xffff697b : 0xff75ebff));
        const auto peakText = fxTenths_ <= -1600 ? juce::String::fromUTF8("-∞") : juce::String(fxTenths_*.1,1);
        g.drawFittedText(peakText+" dB",readout,juce::Justification::centred,1,.72f);
        auto mix = mixSliderBounds_.toFloat();
        fxglass::wetDial(g,mix.removeFromRight(46.f),chainMixValue_,true);
        if (mix.getWidth() >= 25.f) g.drawText("MIX",mix,juce::Justification::centredRight);
        if (hasRows())
            drawRail(g);
        else
        {
            juce::Graphics::ScopedSaveState saved(g);
            if (!g.reduceClipRegion(railBounds_.getUnion(viewport_.getBounds()))) return;
            livingSeal_.setReducedMotion(::DAW::graphics::reduced());
            if (!livingSeal_.isReducedMotion())
                livingSeal_.setGazeTarget(getMouseXYRelative().toFloat(),isMouseOver(true));
            livingSeal_.paint(g);
        }
    }

    void resized() override
    {
        cancelPress();
        layoutHeader();
        auto body = getLocalBounds();
        body.removeFromTop(headerHeight() + presetRow());
        auto strip = body.removeFromTop(controlsHeight());
        strip.removeFromRight(8);
        bypassBtnBounds_ = strip.removeFromLeft(juce::jlimit(74,103,strip.getWidth()*41/100));
        mixSliderBounds_ = strip.removeFromRight(strip.getWidth() >= 132 ? 78 : 46);
        fxReadout_ = strip;
        body.removeFromBottom(addHeight());
        if (body.getHeight() > getMaxViewportH())
            body = body.withSizeKeepingCentre(body.getWidth(),getMaxViewportH());
        // The original runes occupy 421 of the seal's 620 design units.
        // Let them fill the available height, clipping only peripheral dust.
        livingSeal_.setBounds(body.toFloat().expanded(0.f,body.getHeight()*.13f));
        body.removeFromRight(6);
        railBounds_ = body.removeFromRight(getWidth() < 245 ? 30 : 38);
        viewport_.setBounds(body);
        layoutContent();
        positionAddButton();
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!swipe_.begin(e, false)) return;
        bypassPressed_ = false;
        auto pt = e.position.toInt();
        draggingEye_ = false;
        if (hasRows() && railBounds_.contains(pt))
        {
            const auto rail = eyeRail();
            if (rail.scrollable())
            {
                draggingEye_ = true;
                const float y = e.position.y - float(railBounds_.getY());
                const float delta = y - rail.thumb(viewport_.getViewPositionY());
                // Preserve where the eye was grabbed. Pressing the track jumps to that point.
                eyeOffset_ = std::abs(delta) <= 16.f ? delta : 0.f;
                viewport_.setViewPosition(0,rail.scrollFor(y - eyeOffset_));
                repaint(railBounds_);
            }
            return;
        }

        auto headerArea = getLocalBounds().removeFromTop(headerHeight());
        if (headerArea.contains(pt))
        {
            pressedAction_ = headerActionAt(pt);
            draggingHeader_ = pressedAction_ == HeaderAction::none;
            if (draggingHeader_)
                if (auto* slime = findParentComponentOfClass<SlimeSidePanel>())
                    slime->getDragger().startDraggingComponent(slime, e);
            repaint(headerArea);
            return;
        }

        auto controlsArea = getLocalBounds().removeFromTop(getViewportTop()).withTrimmedTop(headerHeight() + presetRow());
        if (controlsArea.contains(pt))
        {
            if (chain_ == nullptr || freezeButton_.locked()) return;

            if (bypassBtnBounds_.contains(pt))
            {
                bypassPressed_ = true;
                return;
            }

            if (mixSliderBounds_.contains(pt))
            {
                draggingHeaderMix_ = true;
                headerMixMoving_ = !ApexPointerPolicy::isDirect(e);
                dragStartPos_ = e.getScreenPosition();
                syncHeaderMixFromChain();
                dragStartValue_ = chainMixValue_;
                return;
            }
            return;
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!swipe_.owns(e)) return;
        if (draggingEye_)
        {
            viewport_.setViewPosition(0,eyeRail().scrollFor(e.position.y - railBounds_.getY() - eyeOffset_));
            return;
        }
        if (e.getDistanceFromDragStart()>=8) bypassPressed_ = false;
        if (pressedAction_ != HeaderAction::none && e.getDistanceFromDragStart() >= 8)
        {
            pressedAction_ = HeaderAction::none;
            repaint(getLocalBounds().removeFromTop(headerHeight()));
        }
        if (draggingHeader_)
        {
            if (auto* slime = findParentComponentOfClass<SlimeSidePanel>())
            {
                if (e.getDistanceFromDragStart() >= 8)
                {
                    // A pinned desktop FX panel follows its mixer until explicitly unpinned.
                    if (slime->isAttached()) return;
                    slime->getDragger().dragComponent(slime, e, nullptr);
                    slime->constrainToPlacementArea();
                }
            }
            return;
        }
        if (!draggingHeaderMix_ || chain_ == nullptr) return;
        const auto delta = dragStartPos_ - e.getScreenPosition();
        if (!headerMixMoving_)
        {
            if (std::abs(delta.y) < 5 || std::abs(delta.x) > std::abs(delta.y)) return;
            headerMixMoving_ = true;
        }
        const float newValue = fxpanel::wetAfterDrag(dragStartValue_, -float(delta.y));
        if (newValue != chainMixValue_) applyChainMixValue(newValue);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!swipe_.end(e)) return;
        if (draggingEye_)
        {
            draggingEye_ = false;
            repaint(railBounds_);
            return;
        }
        const auto pressed = pressedAction_;
        pressedAction_ = HeaderAction::none;
        if (pressed != HeaderAction::none)
        {
            repaint(getLocalBounds().removeFromTop(headerHeight()));
            if (e.getDistanceFromDragStart() < 8 && headerActionAt(e.position.toInt()) == pressed)
            {
                if (pressed == HeaderAction::close) { if (onCloseRequested) onCloseRequested(); }
                else if (pressed == HeaderAction::pin) { if (onDetachToggleRequested) onDetachToggleRequested(); }
                else handleClipboard(pressed);
            }
            return;
        }
        const bool toggle = bypassPressed_ && e.getDistanceFromDragStart()<8
                            && bypassBtnBounds_.contains(e.position.toInt());
        bypassPressed_ = false;
        if (toggle && chain_) toggleAllEffects();
        if (draggingHeader_) repaint(titleBounds_);
        draggingHeader_ = false;
        draggingHeaderMix_ = false;
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (ApexPointerPolicy::isDirect(e) && (e.mouseWasDraggedSinceMouseDown() || e.getDistanceFromDragStart() >= 5)) return;
        if (chain_ && !swipe_.contact.active() && mixSliderBounds_.contains(e.position.toInt()))
        {
            float defaultValue = 1.0f;
            applyChainMixValue(defaultValue);
        }
    }

    void mouseEnter(const juce::MouseEvent& e) override { mouseMove(e); }
    void mouseMove(const juce::MouseEvent& e) override
    {
        bool newCloseHover = closeBtnBounds_.contains(e.position.toInt());
        bool newDetachHover = detachBtnBounds_.contains(e.position.toInt());
        const auto action = headerActionAt(e.position.toInt());
        const auto* panel = findParentComponentOfClass<SlimeSidePanel>();
        const bool grip = e.y < headerHeight() && action == HeaderAction::none
            && panel != nullptr && !panel->isAttached();
        const bool scroll = hasRows() && railBounds_.contains(e.getPosition()) && eyeRail().scrollable();
        setMouseCursor(grip || scroll ? DAW::CursorThemeCore::getHand() : DAW::CursorThemeCore::getDefaultArrow());
        if (action != hoverAction_ || newCloseHover != closeHovered_ || newDetachHover != detachHovered_)
        {
            hoverAction_ = action;
            closeHovered_ = newCloseHover;
            detachHovered_ = newDetachHover;
            repaint(getLocalBounds().removeFromTop(headerHeight()));
        }
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (closeHovered_ || detachHovered_ || hoverAction_ != HeaderAction::none)
        {
            hoverAction_ = HeaderAction::none;
            closeHovered_ = false;
            detachHovered_ = false;
            repaint(getLocalBounds().removeFromTop(headerHeight()));
        }
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (viewport_.onWheel)
            viewport_.onWheel(w);
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        auto& a = t.apex;

        if (freezeButton_.locked())
        {
            // Keep the eye rail and the scrollable rack readable for inspection.
            g.setColour(juce::Colour(0x68060813));
            if (frozenPrefix_ <= 0)
                g.fillRect(viewport_.getBounds());
            else
            {
                const auto bounds = viewport_.getBounds();
                auto edge = bounds.getY();
                if (auto* slot = slotWidgets_[frozenPrefix_-1])
                    edge = getLocalArea(slot, slot->getLocalBounds()).getBottom();
                g.fillRect(bounds.withBottom(juce::jlimit(bounds.getY(), bounds.getBottom(), edge)));
                if (edge >= bounds.getY() && edge < bounds.getBottom())
                {
                    g.setColour(juce::Colour(0xff72e8ff));
                    g.fillRect(bounds.getX(),edge,bounds.getWidth(),1);
                }
                g.setColour(juce::Colour(0x68060813));
            }
            g.fillRect(0,headerHeight()+presetRow(),getWidth(),controlsHeight());
        }
        if (reorderDropIndex_ >= 0 && !isCrossTrackDrag_)
        {
            juce::Graphics::ScopedSaveState clip(g);
            g.reduceClipRegion(viewport_.getBounds());
            const int indicatorY = viewport_.getY() + 4 + (tuneRows_.size() + reorderDropIndex_) * slotHeight() - viewport_.getViewPositionY();
            g.setColour(a.color.magenta);
            g.fillRect(viewport_.getX() + 4, indicatorY - 1, viewport_.getWidth() - 8, 2);
        }

        if (isCrossTrackDrag_)
        {
            g.setColour(a.color.magenta.withAlpha(0.12f));
            g.fillRect(getLocalBounds().withTrimmedTop(getViewportTop()));
            g.setColour(a.color.magenta.withAlpha(0.50f));
            g.drawRect(getLocalBounds().withTrimmedTop(getViewportTop()).toFloat(), 1.5f);
        }

    }

private:
    PluginScannerCore& scanner_;
    TrackManager*     trackManager_ = nullptr;
    Track*            track_ = nullptr;
    PluginChainCore*  chain_ = nullptr;
    ScrollForwardingViewport viewport_;
    ContentComponent         content_;

    struct RackSwipe final : juce::MouseListener
    {
        explicit RackSwipe(juce::Viewport& view) : viewport(view) {}

        void stop()
        {
            scroll.stop();
            contact.clear();
            braking = dragging = false;
        }

        bool begin(const juce::MouseEvent& e, bool inList)
        {
            if (!contact.begin(e.source.getIndex(), e.source.isTouch())) return false;
            pointerKind = ApexPointerPolicy::kind(e);
            braking = inList && ApexPointerPolicy::isDirect(e) && scroll.active();
            dragging = false;
            scroll.stop();
            if (inList && ApexPointerPolicy::isDirect(e))
            {
                startY = e.getScreenPosition().y;
                startView = viewport.getViewPositionY();
                scroll.begin(startView, juce::Time::getMillisecondCounterHiRes());
            }
            return true;
        }

        bool owns(const juce::MouseEvent& e) const noexcept
        {
            return pointerKind == ApexPointerPolicy::kind(e)
                && contact.owns(e.source.getIndex(), e.source.isTouch());
        }

        bool end(const juce::MouseEvent& e)
        {
            if (!owns(e) || !contact.release(e.source.getIndex(), e.source.isTouch())) return false;
            if (dragging && ApexPointerPolicy::shouldKineticPan(e)) scroll.release(juce::Time::getMillisecondCounterHiRes());
            else scroll.stop();
            braking = dragging = false;
            return true;
        }

        // Slot handlers capture first. This listener picks up the gaps.
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (ApexPointerPolicy::isDirect(e) && !contact.active()) begin(e, true);
        }

        void mouseDrag(const juce::MouseEvent& e) override
        {
            // Row handlers get the event first. A wet/dry edit or a deliberate
            // grip reorder retains the ignore flag for the entire gesture.
            if (!ApexPointerPolicy::isDirect(e) || !owns(e) || e.eventComponent->getViewportIgnoreDragFlag()) return;
            if (!dragging && e.getDistanceFromDragStart() < 8) return;
            dragging = true;
            viewport.setViewPosition(0, startView + startY - e.getScreenPosition().y);
            scroll.sample(viewport.getViewPositionY(), juce::Time::getMillisecondCounterHiRes());
        }

        void mouseUp(const juce::MouseEvent& e) override { end(e); }

        void stopCoasting() { scroll.stop(); }

        void advance(int limit)
        {
            if (!scroll.active()) return;
            const auto y = scroll.advance(viewport.getViewPositionY(), 0, limit,
                                          juce::Time::getMillisecondCounterHiRes());
            viewport.setViewPosition(0, juce::roundToInt(y));
        }

        fxpanel::Contact contact;
        ApexPointerPolicy::Kind pointerKind = ApexPointerPolicy::Kind::Mouse;
        bool braking = false;
    private:
        juce::Viewport& viewport;
        KineticScroll scroll;
        int startY = 0, startView = 0;
        bool dragging = false;
    } swipe_{viewport_};

    // The seal animates only when the rack is empty.
    ApexLivingSeal livingSeal_;
    bool           sealWasVisible_ = false;
    juce::uint32   lastSealTick_ = 0;
    juce::OwnedArray<juce::Component> slotWidgets_;
    juce::OwnedArray<ClipFxPluginRow> tuneRows_;
    juce::uint32 lastTuneRefresh_ = 0;
    juce::Component* addBtn_ = nullptr;

    struct SlotVisualState
    {
        bool hasPlugin = false;
        bool bypassed = false;
        float wet = 1.f;
        bool sandboxed = false;
        bool selected = false;
        bool hovered = false;
        juce::String name;

        bool operator==(const SlotVisualState& other) const noexcept
        {
            return hasPlugin == other.hasPlugin
                && bypassed == other.bypassed
                && wet == other.wet
                && sandboxed == other.sandboxed
                && selected == other.selected
                && hovered == other.hovered
                && name == other.name;
        }

        bool operator!=(const SlotVisualState& other) const noexcept
        {
            return !(*this == other);
        }
    };

    int hoveredSlot_       = -1;
    int dragSlot_          = -1;
    int reorderDropIndex_  = -1;
    bool isCrossTrackDrag_ = false;
    bool dragAutoScrollActive_ = false;
    juce::Point<int> dragPointer_;
    juce::String dragDescription_;
    int lastObservedSlotCount_ = -1;
    int visualPhase_ = 60;
    bool bypassPressed_ = false, lastAllBypassed_ = false;
    bool draggingHeaderMix_ = false, headerMixMoving_ = false;
    bool draggingHeader_ = false;
    bool closeHovered_ = false;
    bool detachHovered_ = false;
    bool phonePresentation_ = false;

    enum class HeaderAction { none, copy, paste, pin, close };
    HeaderAction pressedAction_ = HeaderAction::none, hoverAction_ = HeaderAction::none;
    juce::Rectangle<int> titleBounds_, copyBounds_, pasteBounds_;
    PluginChainCore::ChainClipboard clipboard_;
    TrackID copiedFrom_;
    bool copied_ = false;

    void layoutHeader()
    {
        // Keep the action strip inside the sloping glass shoulder.
        auto row = getLocalBounds().removeFromTop(headerHeight());
        row.removeFromRight(juce::jlimit(18,48,getWidth()/6));
        const int icon = juce::jmin(35,row.getWidth()/7);
        const int label = juce::jmin(47,row.getWidth()/5);
        auto take = [&](int width)
        {
            auto r = row.removeFromRight(width);
            return r.withTrimmedTop(headerHeight() < 50 ? 7 : 16).withTrimmedBottom(2);
        };
        closeBtnBounds_ = take(icon);
        detachBtnBounds_ = take(icon);
        if (presetRow() != 0)
        {
            auto presetsArea = getLocalBounds().withTrimmedTop(headerHeight()).removeFromTop(presetRow());
            presetsArea.removeFromRight(juce::jlimit(18,48,getWidth()/6));
            freezeButton_.setBounds(fxpanel::TrackFreezeButton::takeFrom(presetsArea));
            presetButtons_.setBounds(presetsArea.removeFromRight(190));
        }
        else
        {
            auto presetsArea = take(row.getWidth() >= 402 ? 228 : 142);
            freezeButton_.setBounds(fxpanel::TrackFreezeButton::takeFrom(presetsArea));
            presetButtons_.setBounds(presetsArea);
        }
        pasteBounds_ = take(label);
        copyBounds_ = take(label);
        titleBounds_ = row;
    }

    HeaderAction headerActionAt(juce::Point<int> pt) const
    {
        if (copyBounds_.contains(pt)) return HeaderAction::copy;
        if (pasteBounds_.contains(pt)) return HeaderAction::paste;
        if (detachBtnBounds_.contains(pt)) return HeaderAction::pin;
        if (closeBtnBounds_.contains(pt)) return HeaderAction::close;
        return HeaderAction::none;
    }

    bool canCopy() const { return !freezeButton_.locked() && track_ && chain_ && chain_->getNumSlots() > 0; }
    bool canPaste() const
    {
        return !freezeButton_.locked() && track_ && chain_ && !clipboard_.inserts.empty() && copiedFrom_ != track_->getID();
    }

    presets::Buttons presetButtons_;
    std::uint64_t presetEpoch_ = 0;
    fxpanel::TrackFreezeButton freezeButton_;

    // A partial freeze only replaces [0, frozenPrefix_). Keep the live
    // suffix editable but prevent restructuring or changing the whole rack.
    int frozenPrefix_ = 0;
    bool slotLocked(int index) const noexcept
    {
        return freezeButton_.locked() && (frozenPrefix_ <= 0 || index < frozenPrefix_);
    }

    void syncFreezeState()
    {
        const int next = track_ && freezeTrackState && onFreezeTrackRequested
            ? freezeTrackState(track_->getID()) : fxpanel::TrackFreezeButton::unavailable;
        const int prefix = next == fxpanel::TrackFreezeButton::frozen && frozenThrough
            ? frozenThrough(track_->getID()) : 0;
        if (next == freezeButton_.status() && prefix == frozenPrefix_) return;
        frozenPrefix_ = prefix;
        freezeButton_.setFreezeState(next);
        const bool locked = freezeButton_.locked();
        if (locked)
        {
            ++presetEpoch_; // Reject a pending preset load, including staged Audio Units.
            cancelPress();
            dragAutoScrollActive_ = isCrossTrackDrag_ = false;
            reorderDropIndex_ = -1;
        }
        presetButtons_.setEnabled(!locked);
        // The content owns finger scrolling even above locked slots.
        for (auto* row : tuneRows_)
            row->setInterceptsMouseClicks(!locked, !locked);
        for (int i = 0; i < slotWidgets_.size(); ++i)
        {
            const bool live = !slotLocked(i);
            slotWidgets_[i]->setInterceptsMouseClicks(live, live);
        }
        repaint();
    }

    void showChainPreset(bool save)
    {
        if (freezeButton_.locked() || !track_ || !chain_ || !presetChain) return;
        if (isRecording && isRecording()) { presets::error(*this,"Stop recording to manage FX presets."); return; }
        juce::String reason;
        if (!chain_->canCapturePreset(reason)) { presets::error(*this,reason); return; }
        if (save)
        {
            juce::ValueTree state;
            if (!chain_->captureStateForPersistence(state,reason)) { presets::error(*this,reason); return; }
            if (!state.getNumChildren()) { presets::error(*this,"Add an effect before saving an FX preset."); return; }
            for (auto slot : state) slot.removeProperty("pluginInstanceId",nullptr);
            presets::save(*this,"FX",state);
            return;
        }
        const auto weak = presetChain(track_->getID());
        const auto epoch = ++presetEpoch_;
        juce::Component::SafePointer<MixerPluginSidePanel> panel(this);
        presets::load(*this,"FX",[panel,weak,epoch](juce::ValueTree state)
        {
            auto live = weak.lock();
            if (!panel || !live || live.get() != panel->chain_ || epoch != panel->presetEpoch_) return;
            if (panel->isRecording && panel->isRecording()) return;
            if (!state.getNumChildren()) { presets::error(*panel,"Empty FX preset."); return; }
            int index = 0;
            for (auto slot : state)
            {
                if (!slot.hasType("Slot") || !slot.getChildWithName("Description").isValid())
                { presets::error(*panel,"Invalid FX preset."); return; }
                slot.setProperty("index",index++,nullptr);
                slot.setProperty("pluginInstanceId",juce::Uuid().toString(),nullptr);
            }
            auto staged = std::make_shared<PluginChainCore>();
            staged->prepare(live->getPreparedSampleRate(),live->getPreparedBlockSize());
            juce::String failure;
            if (!staged->restoreState(state,panel->scanner_.getFormatManager(),failure))
            {
                presets::error(*panel,failure.isEmpty() ? "Could not load every plugin." : failure);
                return;
            }
            panel->finishPreset(weak,staged,epoch,juce::Time::getMillisecondCounterHiRes()+60000.);
        });
    }

    void finishPreset(std::weak_ptr<PluginChainCore> weak, std::shared_ptr<PluginChainCore> staged,
                      std::uint64_t epoch, double deadline)
    {
        auto live = weak.lock();
        if (!isShowing() || !live || live.get() != chain_ || epoch != presetEpoch_) return;
        if (isRecording && isRecording()) { presets::error(*this,"FX load cancelled while recording."); return; }
        if (staged->pendingPresetUnits())
        {
            if (juce::Time::getMillisecondCounterHiRes() >= deadline)
            { presets::error(*this,"Audio Unit timed out. Your chain was left unchanged."); return; }
            juce::Component::SafePointer<MixerPluginSidePanel> panel(this);
            juce::Timer::callAfterDelay(50,[panel,weak,staged,epoch,deadline]
            {
                if (panel) panel->finishPreset(weak,staged,epoch,deadline);
            });
            return;
        }
        juce::ValueTree before, after;
        juce::String reason;
        if (!live->commitPreparedPreset(*staged,before,after,reason))
        { presets::error(*this,reason); return; }
        if (onChainPresetLoaded) onChainPresetLoaded(*live,before,after);
        rebuildSlots();
    }

    void handleClipboard(HeaderAction action)
    {
        if (action == HeaderAction::copy ? !canCopy() : !canPaste()) return;
        auto* const target = chain_;
        juce::String error;
        if (isRecording && isRecording())
            error = "Stop recording before copying or pasting effects.";
        else if (action == HeaderAction::copy)
        {
            copied_ = false;
            if (chain_->copyChain(clipboard_, error))
            {
                copiedFrom_ = track_->getID();
                copied_ = true;
                juce::Component::SafePointer<MixerPluginSidePanel> panel(this);
                juce::Timer::callAfterDelay(1000, [panel]
                {
                    if (panel) { panel->copied_ = false; panel->repaint(panel->copyBounds_); }
                });
                return;
            }
        }
        else
        {
            juce::ValueTree before, after;
            if (target->pasteChain(clipboard_, scanner_.getFormatManager(), before, after, error))
            {
                if (onChainPasted) onChainPasted(*target, before, after);
                rebuildSlots();
                return;
            }
        }
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "FX Chain", error);
    }

    juce::Rectangle<int> closeBtnBounds_;
    juce::Rectangle<int> detachBtnBounds_;
    RackCounts lastCounts_;
    int fxTenths_ = -1600;
    juce::Rectangle<int> fxReadout_;
    juce::Rectangle<int> bypassBtnBounds_;
    juce::Rectangle<int> mixSliderBounds_;
    juce::Point<int> dragStartPos_;
    float dragStartValue_ = 1.0f;
    float chainMixValue_ = 1.0f;
    std::unordered_map<int, SlotVisualState> cachedVisibleStates_;

    bool hasRows() const noexcept { return !slotWidgets_.isEmpty() || !tuneRows_.isEmpty(); }

    fxpanel::EyeRail eyeRail() const noexcept
    {
        return {viewport_.getHeight(),content_.getHeight()};
    }

    void drawRail(juce::Graphics& g) const
    {
        const auto rail = eyeRail();
        const auto b = railBounds_.toFloat();
        if (b.getHeight() < 10.f) return;
        const float x = b.getCentreX(), y = b.getY() + rail.thumb(viewport_.getViewPositionY());
        const auto top = b.getY()+7.f, bottom = b.getBottom()-7.f;
        const auto pink = juce::Colour(0xffff228b), purple = juce::Colour(0xff9553ff);
        if (::DAW::graphics::isLite())
        {
            g.setColour(::APEX::LitePluginPaint::edge);
        }
        else
        {
            g.setGradientFill(juce::ColourGradient(pink,x,top,purple,x,bottom,false));
        }
        g.drawLine(x,top,x,bottom,1.5f);
        for (const auto point : {juce::Point<float>{x,top},juce::Point<float>{x,bottom}})
        {
            const auto colour = point.y == top ? pink : purple;
            fxglass::bloom(g,point,7.f,colour.withAlpha(.54f));
            g.setColour(colour);
            g.fillEllipse(x-2.9f,point.y-2.9f,5.8f,5.8f);
        }
        const float w = juce::jmin(b.getWidth()-2.f,draggingEye_ ? 36.f : 32.f);
        fxglass::bloom(g,{x,y},w*.56f,juce::Colour(draggingEye_ ? 0xca9223ff : 0x859223ff));
        fxglass::eye(g,{x-w*.50f,y-w*.20f,w,w*.40f});
    }

    juce::Rectangle<int> railBounds_;
    bool draggingEye_ = false;
    float eyeOffset_ = 0.f;

    struct RackSelection
    {
        juce::StringArray inserts, clips;
    };
    std::map<TrackID, RackSelection> bypassMemory_;
public:
    bool rackIsBypassed(Track& track) const
    {
        auto* chain = track.getPluginChain();
        if (!chain) return false;
        bool any = chain->getNumActiveSlots() > 0;
        if (any && !chain->areAllActiveSlotsBypassed()) return false;
        if (tuneIntegration && tuneClipLabel)
            for (const auto& id : tuneIntegration->trackTuneClips())
                if (tuneClipLabel(track.getID(),id).isNotEmpty())
                {
                    any = true;
                    if (!tuneIntegration->isBypassedForClip(id)) return false;
                }
        return any;
    }

    void toggleRackFor(Track& track)
    {
        if (freezeTrackState && freezeTrackState(track.getID()) > 0) return;
        auto* chain = track.getPluginChain();
        if (!chain) return;
        const auto trackId = track.getID();
        const bool bypass = !rackIsBypassed(track);
        const auto saved = bypassMemory_.find(trackId);
        const bool restore = !bypass && saved != bypassMemory_.end();
        RackSelection changed;
        struct Insert { juce::String id; bool previous, mix; };
        std::vector<Insert> inserts;
        for (int i=0; i<chain->getNumSlots(); ++i)
            if (auto* slot = chain->getSlot(i); slot && slot->isEffectBypassed()!=bypass)
            {
                const auto id = slot->getPluginInstanceId();
                if (restore && !saved->second.inserts.contains(id)) continue;
                inserts.push_back({id,slot->isBypassed(),slot->getSlotMixBypass()});
                changed.inserts.add(id);
            }
        if (tuneIntegration && tuneClipLabel)
            for (const auto& id : tuneIntegration->trackTuneClips())
                if (tuneClipLabel(trackId,id).isNotEmpty() && tuneIntegration->isBypassedForClip(id)!=bypass
                    && (!restore || saved->second.clips.contains(id))) changed.clips.add(id);
        if (inserts.empty() && changed.clips.isEmpty())
        {
            bypassMemory_.erase(trackId);
            return;
        }
        juce::Component::SafePointer<MixerPluginSidePanel> panel(this);
        auto apply = [panel,trackId,bypass,changed,inserts](bool undo)
        {
            if (!panel || !panel->trackManager_) return false;
            auto* target = panel->trackManager_->getTrack(trackId);
            auto* rack = target ? target->getPluginChain() : nullptr;
            if (!rack) return false;
            std::vector<int> indices;
            for (const auto& item : inserts)
            {
                int i = 0;
                for (;i<rack->getNumSlots();++i)
                    if (auto* slot=rack->getSlot(i); slot && slot->getPluginInstanceId()==item.id) break;
                if (i==rack->getNumSlots()) return false;
                indices.push_back(i);
            }
            auto* tune = panel->tuneIntegration;
            for (const auto& id : changed.clips)
                if (!tune || !panel->tuneClipLabel || panel->tuneClipLabel(trackId,id).isEmpty()
                    || !tune->trackTuneClips().contains(id)) return false;
            for (size_t i=0; i<indices.size(); ++i)
            {
                rack->setSlotBypassed(indices[i],undo ? inserts[i].previous : bypass);
                if (undo) rack->setSlotMixBypass(indices[i],inserts[i].mix);
            }
            for (const auto& id : changed.clips) tune->setBypassedForClip(id,undo ? !bypass : bypass);
            if (bypass != undo) panel->bypassMemory_[trackId]=changed;
            else panel->bypassMemory_.erase(trackId);
            if (target == panel->track_)
            {
                panel->refreshTuneRows();
                panel->syncBypassHeader();
                panel->repaintVisibleSlotWidgets();
            }
            return true;
        };
        CommandManager::getInstance().executeChecked(std::make_unique<TuneBypassCommand>(
            bypass ? "Bypass Track Effects" : "Restore Track Effects",std::move(apply)));
    }
private:
    bool allEffectsBypassed() const
    {
        return track_ && rackIsBypassed(*track_);
    }

    void syncBypassHeader()
    {
        const bool current = allEffectsBypassed();
        const auto counts=rackCounts();
        if (current == lastAllBypassed_ && counts.total==lastCounts_.total
            && counts.bypassed==lastCounts_.bypassed) return;
        lastCounts_=counts;
        lastAllBypassed_ = current;
        repaint(bypassBtnBounds_);
    }

    // Track Vocal Tune is stored per clip, outside the insert chain. One click
    // must still restore both the tune clips and the original mixed rack state.
    class TuneBypassCommand final : public Command
    {
    public:
        TuneBypassCommand(juce::String description, std::function<bool(bool)> apply)
            : description_(std::move(description)), apply_(std::move(apply)) {}
        juce::String getDescription() const override { return description_; }
        juce::String getCategory() const override { return "Plugin"; }
        void execute() override { (void)tryExecute(); }
        void undo() override { (void)tryUndo(); }
        bool tryExecute() override { return apply_(false); }
        bool tryUndo() override { return apply_(true); }

    private:
        juce::String description_;
        std::function<bool(bool)> apply_;
    };

    void editRackBypass(bool bypass, bool includeInserts)
    {
        if (!track_ || !chain_ || freezeButton_.locked()) return;
        juce::StringArray changedClips;
        for (const auto& id : tuneClipsOnTrack())
            if (tuneIntegration->isBypassedForClip(id) != bypass)
                changedClips.add(id);

        if (changedClips.isEmpty())
        {
            if (includeInserts) chain_->editAllActiveSlotsBypassed(bypass);
            return;
        }

        struct InsertState { juce::String id; bool bypassed, mixBypassed; };
        std::vector<InsertState> inserts;
        if (includeInserts)
            for (int i = 0; i < chain_->getNumSlots(); ++i)
                if (auto* slot = chain_->getSlot(i); slot && slot->isEffectBypassed() != bypass)
                    inserts.push_back({slot->getPluginInstanceId(), slot->isBypassed(), slot->getSlotMixBypass()});

        juce::Component::SafePointer<MixerPluginSidePanel> panel(this);
        auto apply = [panel, trackId = track_->getID(), bypass, changedClips, inserts = std::move(inserts)](bool undo)
        {
            // Resolve the original track, even when another track is selected.
            // Validate every target before mutating any part of the group.
            if (!panel || !panel->trackManager_ || !panel->tuneIntegration || !panel->tuneClipLabel) return false;
            auto* track = panel->trackManager_->getTrack(trackId);
            auto* chain = track ? track->getPluginChain() : nullptr;
            if (!chain) return false;
            auto* tune = panel->tuneIntegration;
            const auto liveClips = tune->trackTuneClips();
            for (const auto& id : changedClips)
                if (!liveClips.contains(id) || panel->tuneClipLabel(trackId, id).isEmpty()) return false;

            std::vector<int> indices;
            for (const auto& insert : inserts)
            {
                int index = 0;
                for (; index < chain->getNumSlots(); ++index)
                    if (auto* slot = chain->getSlot(index); slot && slot->getPluginInstanceId() == insert.id)
                        break;
                if (index == chain->getNumSlots()) return false;
                indices.push_back(index);
            }

            // Raw setters here replay the command without recording sub-edits.
            for (size_t i = 0; i < inserts.size(); ++i)
            {
                chain->setSlotBypassed(indices[i], undo ? inserts[i].bypassed : bypass);
                if (undo) chain->setSlotMixBypass(indices[i], inserts[i].mixBypassed);
            }
            for (const auto& id : changedClips)
                tune->setBypassedForClip(id, undo ? !bypass : bypass);
            return true;
        };

        juce::String description = bypass ? "Bypass " : "Enable ";
        description += includeInserts ? "Track Effects" : "Vocal Tune";
        CommandManager::getInstance().executeChecked(std::make_unique<TuneBypassCommand>(description, std::move(apply)));
    }

    void toggleAllEffects()
    {
        if (track_) toggleRackFor(*track_);
        refreshTuneRows();
        syncBypassHeader();
        repaint(bypassBtnBounds_);
        repaintVisibleSlotWidgets();
    }

    void repaintVisibleSlotWidgets()
    {
        for (auto* widget : slotWidgets_)
            if (auto* slotWidget = dynamic_cast<SlotWidget*>(widget))
                slotWidget->repaint();
    }

    void syncHeaderMixFromChain()
    {
        const float current = chain_ ? chain_->getChainOutputMix() : 1.0f;
        if (chainMixValue_ == current) return;
        chainMixValue_ = current;
        repaint(mixSliderBounds_);
    }

    void applyChainMixValue(float newValue)
    {
        if (chain_ == nullptr || freezeButton_.locked()) return;
        chain_->editChainOutputMix(juce::jlimit(0.0f, 1.0f, newValue));
        syncHeaderMixFromChain();
    }

    int insertionAt(int panelY) const
    {
        return fxpanel::insertionIndex(panelY - tuneRows_.size()*slotHeight(), viewport_.getY(), viewport_.getViewPositionY(),
                                       chain_ ? chain_->getNumSlots() : 0, slotHeight());
    }

    void trackReorderDrag(const juce::DragAndDropTarget::SourceDetails& details)
    {
        swipe_.stopCoasting();
        dragPointer_ = details.localPosition;
        dragDescription_ = details.description.toString();
        dragAutoScrollActive_ = true;
        updateReorderIndicator();
    }

    void updateReorderIndicator()
    {
        auto parts = juce::StringArray::fromTokens(dragDescription_, ":", "");
        if (parts.size() < 3 || !track_ || !chain_)
        {
            reorderDropIndex_ = -1;
            isCrossTrackDrag_ = false;
            return;
        }
        isCrossTrackDrag_ = parts[1] != track_->getID();
        reorderDropIndex_ = isCrossTrackDrag_ ? -1 : insertionAt(dragPointer_.y);
    }

    void advanceDragAutoScroll()
    {
        if (!dragAutoScrollActive_) return;
        if (!isDragAndDropActive())
        {
            dragAutoScrollActive_ = false;
            reorderDropIndex_ = -1;
            isCrossTrackDrag_ = false;
            repaint(viewport_.getBounds());
            return;
        }
        const int step = fxpanel::edgeScrollStep(dragPointer_.y - viewport_.getY(), viewport_.getHeight());
        const int before = viewport_.getViewPositionY();
        const int after = juce::jlimit(0, juce::jmax(0, content_.getHeight() - viewport_.getHeight()), before + step);
        if (after == before) return;
        viewport_.setViewPosition(0, after);
        updateReorderIndicator(); // held pointer is converted through the new scroll position
        repaint(viewport_.getBounds());
    }

    // Selecting an already open slot raises the current editor. Closing and
    // minimizing are explicit header actions, independent of row selection.
    void openSlotEditor(int slotIndex)
    {
        if (!chain_ || slotLocked(slotIndex)) return;
        auto* slot = chain_->getSlot(slotIndex);
        if (!slot) return;

        if (slot->isEditorOpen() || slot->isEditorMinimized())
        {
            slot->showEditor();
            return;
        }

        slot->openEditor(getTopLevelComponent());
        if (slot->isEditorCreated() && onPluginEditorOpened && track_)
            onPluginEditorOpened(slot, track_->getID(), slotIndex);
    }

    void cancelPress()
    {
        swipe_.stop();
        draggingEye_ = draggingHeader_ = draggingHeaderMix_ = false;
        bypassPressed_ = false;
        pressedAction_ = HeaderAction::none;
    }

    void rebuildSlots()
    {
        cancelPress();
        copied_ = false;
        tuneRows_.clear();
        slotWidgets_.clear();
        content_.removeAllChildren();
        if (addBtn_) { removeChildComponent(addBtn_); delete addBtn_; addBtn_ = nullptr; }
        cachedVisibleStates_.clear();
        lastObservedSlotCount_ = chain_ ? chain_->getNumSlots() : -1;
        syncHeaderMixFromChain();

        if (!chain_) { layoutContent(); positionAddButton(); repaint(); return; }

        refreshTuneRows();
        lastAllBypassed_ = allEffectsBypassed();
        int count = chain_->getNumSlots();
        for (int i = 0; i < count; ++i)
        {
            auto* w = new SlotWidget(*this, i);
            if (slotLocked(i)) w->setInterceptsMouseClicks(false,false);
            slotWidgets_.add(w);
            content_.addAndMakeVisible(w);
        }
        addBtn_ = new AddButton(*this);
        addAndMakeVisible(addBtn_);

        layoutContent();
        positionAddButton();
        repaint();
    }

    juce::StringArray tuneClipsOnTrack(bool includeLocal = false) const
    {
        juce::StringArray clips;
        if (track_ && tuneIntegration && tuneClipLabel)
            for (const auto& id : tuneIntegration->trackTuneClips(includeLocal))
                if (tuneClipLabel(track_->getID(), id).isNotEmpty()) clips.add(id);
        return clips;
    }

    void refreshTuneRows()
    {
        const auto clips = tuneClipsOnTrack(true);
        if (clips.isEmpty())
        {
            if (tuneRows_.isEmpty()) return;
            cancelPress();
            tuneRows_.clear();
            repaint();
            layoutContent();
            return;
        }
        if (tuneRows_.isEmpty())
        {
            repaint();
            auto* row = tuneRows_.add(new ClipFxPluginRow);
            if (freezeButton_.locked()) row->setInterceptsMouseClicks(false,false);
            content_.addAndMakeVisible(row);
            row->name = "Vocal Tune";
            row->format = "Track";
            row->beginRackPress = [this](const juce::MouseEvent& e)
            {
                return swipe_.begin(e, true);
            };
            row->endRackPress = [this](const juce::MouseEvent& e)
            {
                const bool braking = swipe_.braking;
                return swipe_.end(e) && !braking;
            };
            row->onOpen = [this] { if (track_ && !freezeButton_.locked() && onOpenVocalTune) onOpenVocalTune(track_->getID()); };
            row->onToggleBypass = [this]
            {
                const auto current = tuneClipsOnTrack();
                bool allBypassed = !current.isEmpty();
                for (const auto& id : current)
                    allBypassed = allBypassed && tuneIntegration->isBypassedForClip(id);
                editRackBypass(!allBypassed, false);
                refreshTuneRows();
                syncBypassHeader();
            };
            row->onRemove = [this]
            {
                if (freezeButton_.locked()) return;
                const auto current = tuneClipsOnTrack(true);
                for (const auto& id : current) tuneIntegration->removeTuneSource(id,false);
                refreshTuneRows();
                syncBypassHeader();
            };
        }
        auto& row = *tuneRows_[0];
        row.instanceId = track_->getID();
        row.manufacturer = juce::String(clips.size()) + (clips.size()==1 ? " clip" : " clips");
        row.bypassed = true;
        for (const auto& id : clips)
            row.bypassed = row.bypassed && (tuneIntegration->localTuneStatus(id)==1 || tuneIntegration->isBypassedForClip(id));
        row.repaint();
        layoutContent();
    }

    void layoutContent()
    {
        const int width = viewport_.getWidth();
        int y = 4;
        for (auto* row : tuneRows_)
        {
            row->setBounds(0, y, width, slotHeight());
            y += slotHeight();
        }
        for (auto* w : slotWidgets_)
        {
            w->setBounds(0, y, width, slotHeight());
            y += slotHeight();
        }
        content_.setSize(width, juce::jmax(y + 4, viewport_.getHeight()));
        repaint(railBounds_);
        viewport_.setViewPosition(0, viewport_.getViewPositionY());
    }

    void positionAddButton()
    {
        if (!addBtn_) return;
        auto b = getLocalBounds();
        b.removeFromTop(getViewportTop());
        auto bottomArea = b.removeFromBottom(addHeight());
        addBtn_->setBounds(bottomArea.reduced(getWidth()/8,0));
    }

    void timerCallback() override
    {
        if (chain_ == nullptr)
        {
            if (track_ && isShowing()) syncFreezeState();
            else stopTimer();
            return;
        }

        if (!isShowing()) return;

        // FX OUT is after inserts but before the channel fader, pan and
        // master ceiling. Its peak window is independent of the mixer UI.
        if (track_)
        {
            const auto db=track_->readFxOutputDb();
            const int next=std::isfinite(db) ? juce::roundToInt(juce::jlimit(-160.f,160.f,db)*10.f) : -1600;
            if (next != fxTenths_) { fxTenths_=next; repaint(fxReadout_); }
        }
        // Keep kinetic scrolling and drag feedback on the original clock.
        swipe_.advance(eyeRail().limit);
        advanceDragAutoScroll();
        visualPhase_ += ::DAW::graphics::analyzerHz(60);
        if (visualPhase_ < 60 && !swipe_.contact.active() && !dragAutoScrollActive_
            && !draggingHeaderMix_ && chain_->getNumSlots() == lastObservedSlotCount_)
            return;
        visualPhase_ = 0;

        const auto now = juce::Time::getMillisecondCounter();
        if (now - lastTuneRefresh_ >= 350)
        {
            lastTuneRefresh_ = now;
            syncFreezeState();
            refreshTuneRows();
        }
        syncBypassHeader();
        syncHeaderMixFromChain();

        // No animated background or idle repaints beneath an occupied rack.
        // Idle shimmer needs fewer frames than the opening or drag feedback.
        const bool stationary = ::DAW::graphics::reduced();
        if (livingSeal_.isReducedMotion() != stationary)
        {
            livingSeal_.setReducedMotion(stationary);
            if (!hasRows()) repaint(railBounds_.getUnion(viewport_.getBounds()));
        }
        const auto elapsed = now - lastSealTick_;
        const bool idle = livingSeal_.getPhase() == ApexLivingSeal::Phase::Idle;
        if (!hasRows() && livingSeal_.needsRepaint() && elapsed >= (idle ? 48u : 30u))
        {
            lastSealTick_ = now;
            livingSeal_.update(juce::jmin(elapsed,100u) * .001f);
            repaint(railBounds_.getUnion(viewport_.getBounds()));
        }

        const int currentSlotCount = chain_->getNumSlots();
        if (currentSlotCount != lastObservedSlotCount_)
        {
            rebuildSlots();
            return;
        }

        const auto viewArea = viewport_.getViewArea();
        const int viewTop = viewArea.getY() - tuneRows_.size()*slotHeight();
        const int viewBottom = viewArea.getBottom() - tuneRows_.size()*slotHeight();
        const int visibleStart = juce::jlimit(0, juce::jmax(0, currentSlotCount - 1), viewTop / slotHeight());
        const int visibleEnd = juce::jlimit(0, juce::jmax(0, currentSlotCount - 1), juce::jmax(0, (viewBottom - 1) / slotHeight()));

        for (auto it = cachedVisibleStates_.begin(); it != cachedVisibleStates_.end();)
        {
            const int index = it->first;
            if (index < visibleStart || index > visibleEnd)
                it = cachedVisibleStates_.erase(it);
            else
                ++it;
        }

        for (auto* widget : slotWidgets_)
        {
            auto* slotWidget = dynamic_cast<SlotWidget*>(widget);
            if (slotWidget == nullptr) continue;

            const int index = slotWidget->getSlotIndex();
            if (index < visibleStart || index > visibleEnd) continue;

            const auto currentState = slotWidget->captureVisualState();
            auto found = cachedVisibleStates_.find(index);
            if (found == cachedVisibleStates_.end() || found->second != currentState)
            {
                cachedVisibleStates_[index] = currentState;
                slotWidget->repaint();
            }
        }
    }

    void updatePollingState()
    {
        syncFreezeState();
        const bool sealVisible = (chain_ != nullptr && isShowing());

        // Living Seal opening animation fires on EVERY hidden→visible
        // transition of the FX panel — never on track switches, repaints,
        // or plugin edits while the panel stays open.
        if (sealVisible && ! sealWasVisible_)
        {
            visualPhase_ = 60;
            lastSealTick_ = juce::Time::getMillisecondCounter();
            livingSeal_.startOpening();
        }
        sealWasVisible_ = sealVisible;

        if (sealVisible)
            startTimerHz(60);
        else
        {
            cancelPress();
            dragAutoScrollActive_ = false;
            reorderDropIndex_ = -1;
            isCrossTrackDrag_ = false;
            // Tracks without a rack still need completion and thaw feedback.
            if (track_ && isShowing()) startTimerHz(4);
            else stopTimer();
        }
    }

    // ── Slot Widget ─────────────────────────────────────────────────────

    class SlotWidget : public juce::Component
    {
    public:
        SlotWidget(MixerPluginSidePanel& owner, int index)
            : owner_(owner), index_(index) {}

        int  getSlotIndex() const noexcept { return index_; }
        void setSelected(bool s) { if (selected_ != s) { selected_ = s; repaint(); } }
        bool isSelected()  const noexcept { return selected_; }

        SlotVisualState captureVisualState() const
        {
            SlotVisualState state;
            state.selected = selected_;
            state.hovered = hovered_;

            auto* chain = owner_.chain_;
            if (chain == nullptr) return state;

            if (auto* slot = chain->getSlot(index_))
            {
                state.hasPlugin = true;
                state.bypassed = slot->isEffectBypassed();
                state.wet = slot->getSlotMixNormalized();
                state.sandboxed = slot->isSandboxed();
                state.name = slot->getName();
            }
           #if JUCE_IOS && JUCE_PLUGINHOST_AU
            else if (chain->isRecoveryDeferredSlot(index_))
                state.name = chain->getDeferredSlotName(index_);
           #endif
            return state;
        }

        void paint(juce::Graphics& g) override
        {
            auto* chain = owner_.chain_;
            auto* slot = chain ? chain->getSlot(index_) : nullptr;
            if (slot)
                fxglass::slot(g,getLocalBounds(),slot->getName(),slot->isEffectBypassed(),
                              chain->getSlotMix(index_),selected_,hovered_);
           #if JUCE_IOS && JUCE_PLUGINHOST_AU
            else if (chain && chain->isRecoveryDeferredSlot(index_))
            {
                g.setColour(juce::Colours::lightgrey);
                g.setFont(juce::Font(juce::FontOptions(13.0f)));
                g.drawText("Inactive  /  " + chain->getDeferredSlotName(index_),
                           getLocalBounds().reduced(10, 0), juce::Justification::centredLeft, true);
            }
           #endif
        }

        void mouseMove(const juce::MouseEvent& e) override
        {
            const auto target = targetAt(e.getPosition());
            const bool handle = target == fxpanel::Target::Handle && !owner_.freezeButton_.locked() && owner_.chain_ && owner_.chain_->hasPlugin(index_);
            setMouseCursor(handle ? DAW::CursorThemeCore::getHand() : DAW::CursorThemeCore::getDefaultArrow());
        }
        void mouseEnter(const juce::MouseEvent& e) override { mouseMove(e); hovered_ = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown(const juce::MouseEvent& e) override
        {
            auto* chain = owner_.chain_;
            auto* slot = chain ? chain->getSlot(index_) : nullptr;
            if (owner_.slotLocked(index_) || !slot || !chain->hasPlugin(index_) || !owner_.swipe_.begin(e, true)) return;
            pressedId_ = slot->getPluginInstanceId();
            dragMode_ = DragMode::None;
            clickedForToggle_ = false;
            dragStarted_ = false;
            touchInput_ = ApexPointerPolicy::isDirect(e);
            touchStartView_ = owner_.viewport_.getViewPositionY();
            dragStartPos_ = e.getScreenPosition();
            touchGesture_.begin(targetAt(e.position.toInt()), owner_.swipe_.braking);
            const auto target = touchGesture_.target();
            setViewportIgnoreDragFlag(touchInput_ && (target == fxpanel::Target::Handle || target == fxpanel::Target::Mix));
            if (touchInput_)
            {
                dragStartMix_ = chain->getSlotMix(index_);
                return; // actions commit on release, after swipe/tap arbitration
            }

            if (target == fxpanel::Target::None || target == fxpanel::Target::Menu ||
                target == fxpanel::Target::Bypass)
                return; // same press/release rule for mouse and emulated touch

            if (target == fxpanel::Target::Mix)
            {
                dragMode_ = DragMode::Wet;
                dragStartPos_ = e.getScreenPosition();
                dragStartMix_ = chain->getSlotMix(index_);
                return;
            }

            if (e.mods.isPopupMenu())
            {
                owner_.swipe_.end(e);
                showContextMenu();
                return;
            }

            if (owner_.onSlotClickedWithModifiers)
                owner_.onSlotClickedWithModifiers(index_, e.mods);

            clickedForToggle_ = target == fxpanel::Target::Body;
        }

        void mouseUp(const juce::MouseEvent& e) override
        {
            mouseMove(e);
            // Release before dispatch. Opening an editor can destroy the row
            // before JUCE sends the matching event to the parent listener.
            if (!owner_.swipe_.end(e)) return;
            setViewportIgnoreDragFlag(false);
            if (!samePlugin()) return;
            const auto target = touchGesture_.target();
            if (touchInput_ || target == fxpanel::Target::Bypass || target == fxpanel::Target::Menu)
            {
                touchInput_ = false;
                if (!touchGesture_.canTap(targetAt(e.position.toInt()), e.getDistanceFromDragStart())
                    || owner_.viewport_.getViewPositionY() != touchStartView_) return;
                auto* chain = owner_.chain_;
                if (!chain || !chain->hasPlugin(index_)) return;
                if (target == fxpanel::Target::Menu)
                {
                    showContextMenu();
                    return;
                }
                if (target == fxpanel::Target::Bypass)
                {
                    toggleBypass();
                    return;
                }
                if (target != fxpanel::Target::Body) return;
                if (owner_.onSlotClickedWithModifiers) owner_.onSlotClickedWithModifiers(index_, e.mods);
                owner_.openSlotEditor(index_);
                return;
            }
            if (dragMode_ != DragMode::None)
            {
                dragMode_ = DragMode::None;
                clickedForToggle_ = false;
                return;
            }

            if (clickedForToggle_ && e.getDistanceFromDragStart() < 8
                && targetAt(e.position.toInt()) == fxpanel::Target::Body)
                owner_.openSlotEditor(index_);
            clickedForToggle_ = false;
        }

        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (!owner_.swipe_.owns(e) || !samePlugin()) return;
            auto* chain = owner_.chain_;
            if (touchInput_ || touchGesture_.target() == fxpanel::Target::Bypass
                            || touchGesture_.target() == fxpanel::Target::Menu)
            {
                const auto delta = e.getScreenPosition() - dragStartPos_;
                const auto motion = touchGesture_.update((float)delta.x, (float)delta.y, e.getLengthOfMousePress());
                if (motion == fxpanel::Motion::Pending) return;
                if (motion == fxpanel::Motion::Scroll)
                {
                    setViewportIgnoreDragFlag(false);
                    return;
                }
                if (motion == fxpanel::Motion::Mix)
                {
                    if (chain && chain->hasPlugin(index_))
                    {
                        const auto value = fxpanel::wetAfterDrag(dragStartMix_, float(delta.y));
                        if (chain->getSlotMix(index_) != value)
                        {
                            chain->editSlotMix(index_, value);
                            repaint();
                        }
                    }
                    return;
                }
            }
            if (dragMode_ != DragMode::None)
            {
                if (!chain || !chain->hasPlugin(index_)) return;
                const auto wet = fxpanel::wetAfterDrag(dragStartMix_, float(e.getScreenPosition().y - dragStartPos_.y));
                if (chain->getSlotMix(index_) == wet) return;
                chain->editSlotMix(index_, wet);
                repaint();
                clickedForToggle_ = false;
                return;
            }

            if (touchGesture_.target()!=fxpanel::Target::Handle &&
                touchGesture_.target()!=fxpanel::Target::Body) return;
            if (owner_.freezeButton_.locked() || dragStarted_ || e.getDistanceFromDragStart() < 8) return;
            if (!chain || !chain->hasPlugin(index_)) return;
            if (!owner_.track_) return;

            auto* slot = chain->getSlot(index_);
            setMouseCursor(DAW::CursorThemeCore::getDraggingHand());
            juce::String pluginName = slot ? slot->getName() : "Plugin";

            juce::String dragDesc = juce::String(kPluginDragDesc) + ":" +
                                   owner_.track_->getID() + ":" +
                                   juce::String(index_);

            int ghostW = juce::jmax(140, getWidth());
            int ghostH = getHeight();
            juce::Image ghost(juce::Image::ARGB, ghostW, ghostH, true);
            {
                juce::Graphics gg(ghost);
                auto& t = Theme::getInstance();
                gg.setColour(t.colors.accent.withAlpha(0.85f));
                gg.fillRoundedRectangle(0.f, 0.f, (float)ghostW, (float)ghostH, 6.f);
                gg.setColour(juce::Colours::white);
                gg.setFont(juce::Font(10.f, juce::Font::bold));
                gg.drawText(pluginName, 8, 0, ghostW - 16, ghostH, juce::Justification::centredLeft, true);
            }
            dragStarted_ = true;
            clickedForToggle_ = false;
            owner_.startDragging(dragDesc, this, juce::ScaledImage(ghost), true, nullptr, &e.source);
        }

        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            // Forward to viewport scroll
            if (owner_.viewport_.onWheel)
                owner_.viewport_.onWheel(w);
        }

    private:
        void toggleBypass()
        {
            auto* chain = owner_.chain_;
            if (!chain) return;
            if (auto* slot = chain->getSlot(index_))
            {
                chain->editSlotBypassed(index_, !slot->isEffectBypassed());
                owner_.syncBypassHeader();
                repaint();
            }
        }

        fxpanel::Target targetAt(juce::Point<int> point) const
        {
            if (!getLocalBounds().contains(point)) return fxpanel::Target::None;
            return fxpanel::RowLayout(getWidth()).hit(point.x);
        }
        bool samePlugin() const
        {
            auto* slot = owner_.chain_ ? owner_.chain_->getSlot(index_) : nullptr;
            return !owner_.slotLocked(index_) && slot && slot->getPluginInstanceId() == pressedId_;
        }
        juce::String pressedId_;
        bool touchInput_ = false;
        bool dragStarted_ = false;
        int touchStartView_ = 0;
        fxpanel::TouchGesture touchGesture_;
        MixerPluginSidePanel& owner_;
        int  index_;
        bool hovered_ = false;
        bool clickedForToggle_ = false;
        bool selected_ = false;
        juce::Point<int> dragStartPos_;
        float dragStartMix_ = 1.0f;

        enum class DragMode { None, Wet };
        DragMode dragMode_ = DragMode::None;

        void showContextMenu()
        {
            auto* chain = owner_.chain_;
            auto* slot = chain ? chain->getSlot(index_) : nullptr;
            if (!slot) return;

            const auto* track = owner_.track_;
            if (!track) return;
            const auto role = track->getRole();
            const bool bus = role == TrackRole::Bus || role == TrackRole::Aux || role == TrackRole::FolderBus;
            const int boundary = index_ + 1;
            const int total = chain->getNumActiveSlots();
            const bool partial = chain->hasInsertAfter(boundary);
            int included = 0;
            for (int i = 0; i < boundary; ++i)
                if (chain->getSlot(i)) ++included;

            juce::PopupMenu menu;
            ::DAW::UI::ApexMenuHint hint;
            if (owner_.freezeButton_.locked())
            {
                menu.addItem(31, "Unfreeze Track");
                hint = {31, "Restore live processing for the entire track so you can edit all its effects again."};
            }
            else
            {
                const bool available = owner_.freezeButton_.isEnabled() && owner_.onFreezeThroughRequested
                                    && chain->canFreezeThrough(boundary);
                const juce::String scope = total == 1 ? juce::String("1 Effect")
                    : !partial ? "All " + juce::String(total) + " Effects"
                    : included == 1 ? juce::String("First Effect")
                    : "First " + juce::String(included) + " Effects";
                menu.addItem(30, "Freeze Track (" + scope + ")", available);
                const juce::String material = bus ? "Renders the bus audio" : "Renders every clip on this track";
                const juce::String span = !partial ? " with the full chain to save CPU. "
                    : " up to and including this effect. Later effects stay live. ";
                hint = {30, available ? material + span + "Use the snowflake to unfreeze."
                    : juce::String("Freeze needs a compatible audio track or bus. Check the source and effects in this chain.")};
            }
            menu.addItem(1, "Open Editor");
            menu.addItem(2, slot->isEffectBypassed() ? "Enable" : "Bypass");
            if (!owner_.freezeButton_.locked())
            {
                menu.addSeparator();
                menu.addItem(3, "Move Up",   index_ > 0);
                menu.addItem(4, "Move Down", index_ < chain->getNumSlots() - 1);
                menu.addSeparator();
                const bool keepModeAllowed =
                    PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled
                    || slot->getExecutionMode() != PluginExecutionMode::Sandboxed;
                menu.addItem(20, "Replace (Keep Mode)", keepModeAllowed);
                menu.addItem(21, "Replace In Process");
                if (PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
                    menu.addItem(22, "Replace Sandboxed");
                menu.addSeparator();
                menu.addItem(10, "Remove Plugin");
            }

            juce::Component::SafePointer<SlotWidget> safeThis(this);
            ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options().withTargetComponent(this),
                [safeThis, expectedId = slot->getPluginInstanceId(), trackId = track->getID(), total, partial](int r)
                {
                     if (!safeThis || !r) return;
                     auto& rack = safeThis->owner_;
                     rack.syncFreezeState();
                     if (!safeThis || rack.slotLocked(safeThis->index_)) return;
                     if (rack.freezeButton_.locked() && r != 1 && r != 2 && r != 31) return;
                     auto* chain = safeThis->owner_.chain_;
                     if (!chain) return;
                     auto* slot = chain->getSlot(safeThis->index_);
                     if (!slot || slot->getPluginInstanceId() != expectedId) return;

                     if (r == 30 || r == 31)
                     {
                         if (!rack.track_ || rack.track_->getID() != trackId || !rack.freezeButton_.isEnabled()) return;
                         const auto id = trackId;
                         const int through = safeThis->index_ + 1;
                         // A delayed selection must never turn a partial freeze into a full one.
                         if (r == 30 && (chain->getNumActiveSlots() != total
                             || chain->hasInsertAfter(through) != partial)) return;
                         juce::Component::SafePointer<MixerPluginSidePanel> panel(&rack);
                         if (r == 30 && rack.onFreezeThroughRequested && chain->canFreezeThrough(through))
                             rack.onFreezeThroughRequested(id, through);
                         else if (r == 31 && rack.frozenPrefix_ > 0 && rack.onFreezeTrackRequested)
                             rack.onFreezeTrackRequested(id);
                         if (panel) panel->syncFreezeState();
                         return;
                     }
                     if (r == 1) safeThis->owner_.openSlotEditor(safeThis->index_);
                     else if (r == 20)
                         safeThis->owner_.showPluginBrowserForSlot(
                             safeThis->index_, PluginExecutionMode::InProcess, true);
                     else if (r == 21)
                         safeThis->owner_.showPluginBrowserForSlot(
                             safeThis->index_, PluginExecutionMode::InProcess, false);
                      else if (r == 22
                               && PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
                      {
                          safeThis->owner_.showPluginBrowserForSlot(
                              safeThis->index_, PluginExecutionMode::Sandboxed, false);
                      }
                     else if (r == 2) safeThis->toggleBypass();
                    else if (r == 3) { safeThis->owner_.requestSlotMove(safeThis->index_, safeThis->index_ - 1); safeThis->owner_.rebuildSlots(); }
                    else if (r == 4) { safeThis->owner_.requestSlotMove(safeThis->index_, safeThis->index_ + 1); safeThis->owner_.rebuildSlots(); }
                    else if (r == 10) { if (safeThis->owner_.onPluginChainEditRequested) safeThis->owner_.onPluginChainEditRequested(*chain, [chain, safeThis]() { chain->removePlugin(safeThis->index_); }, "Remove Plugin"); else chain->removePlugin(safeThis->index_); safeThis->owner_.rebuildSlots(); }
                }, std::move(hint));
        }
    };

    void showPluginBrowserForSlot(int capturedSlot,
                                  PluginExecutionMode requestedMode,
                                  bool preserveCurrentMode)
    {
        if (freezeButton_.locked()) return;
        if (requestedMode == PluginExecutionMode::Sandboxed
            && ! PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon,
                "Plugin Hosting Unavailable",
                PluginHostingProductPolicyCore::kSandboxDisabledMessage);
            return;
        }

        if (!chain_)
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon, "No Track Selected",
                "Select a track first to add or replace effects.");
            return;
        }

        const auto finalVisibleCount = scanner_.ensureBrowserVisibleDataReady(
            "MixerPluginSidePanel::showPluginBrowserForSlot");
        auto& known = scanner_.getKnownPlugins();
        const auto& list = known.getTypes();
        if (list.isEmpty() && !(capturedSlot < 0 && track_ && !track_->isMaster() && onOpenVocalTune))
        {
            PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "MixerPluginSidePanel::showPluginBrowserForSlot noPluginsPopup"
                    " scannerId=0x"
                    + juce::String::toHexString(
                        (juce::int64) reinterpret_cast<uintptr_t>(&scanner_))
                    + " cacheCount=" + juce::String(scanner_.getCache().getCount())
                    + " knownCount=" + juce::String(scanner_.getKnownPlugins().getNumTypes())
                    + " browserFeedCount=" + juce::String(finalVisibleCount)
                    + " scanRunning=" + juce::String(scanner_.isScanning() ? 1 : 0));
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon, "No Plugins",
                "No plugins found. Go to Settings to scan for plugins.");
            return;
        }

        const auto* expectedChain=chain_;
        const auto expectedTrack=track_?track_->getID():TrackID();
        const auto expectedSlot=capturedSlot>=0&&chain_->getSlot(capturedSlot)
            ?chain_->getSlot(capturedSlot)->getPluginInstanceId():juce::String();
        juce::Component::SafePointer<MixerPluginSidePanel> safePanel(this);
        std::function<void()> openVocal;
        if (capturedSlot < 0 && track_ && !track_->isMaster() && onOpenVocalTune)
            openVocal = [safePanel, expectedTrack]
            {
                if (safePanel && !safePanel->freezeButton_.locked() && safePanel->track_ && safePanel->track_->getID() == expectedTrack)
                    safePanel->onOpenVocalTune(expectedTrack);
            };
        PluginPickerSheet::show(*this,list,
            [safePanel,expectedChain,expectedTrack,expectedSlot,capturedSlot,requestedMode,
             preserveCurrentMode](const juce::PluginDescription& description)
            {
                if(!safePanel||safePanel->freezeButton_.locked()||safePanel->chain_!=expectedChain||!safePanel->track_
                   ||safePanel->track_->getID()!=expectedTrack)return;
                auto* chain=safePanel->chain_;
                int targetSlot=capturedSlot;
                if(expectedSlot.isNotEmpty())
                {
                    targetSlot=-1;
                    for(int i=0;i<chain->getNumSlots();++i)
                        if(auto* slot=chain->getSlot(i);slot&&slot->getPluginInstanceId()==expectedSlot){targetSlot=i;break;}
                    if(targetSlot<0)return;
                }
               #if JUCE_IOS && JUCE_PLUGINHOST_AU
                if (PluginChainCore::isAudioUnit(description))
                {
                    if (safePanel->onLoadAudioUnitRequested)
                        safePanel->onLoadAudioUnitRequested(expectedTrack, targetSlot, description);
                    return;
                }
               #endif
                PluginInsertOptions insertOptions;
                insertOptions.executionMode = requestedMode;
                if (preserveCurrentMode)
                    if (auto* current = chain->getSlot(targetSlot))
                        insertOptions.executionMode = current->getExecutionMode();

                juce::String error;
                if (insertOptions.executionMode == PluginExecutionMode::Sandboxed
                    && ! PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
                {
                    juce::AlertWindow::showMessageBoxAsync(
                        juce::MessageBoxIconType::WarningIcon,
                        "Plugin Hosting Unavailable",
                        PluginHostingProductPolicyCore::kSandboxDisabledMessage);
                    return;
                }
                int slotIndex = -1;
                auto insert = [&]
                {
                    if (targetSlot >= 0)
                    {
                        if (chain->loadPlugin(targetSlot, description, insertOptions,
                                              safePanel->scanner_.getFormatManager(), error))
                            slotIndex = targetSlot;
                    }
                    else
                    {
                        slotIndex = chain->appendPlugin(
                            description, insertOptions,
                            safePanel->scanner_.getFormatManager(), error);
                    }
                };
                if (safePanel->onPluginChainEditRequested)
                    safePanel->onPluginChainEditRequested(*chain, insert, targetSlot >= 0 ? "Replace Plugin" : "Add Plugin");
                else
                    insert();

                if(!safePanel||safePanel->chain_!=expectedChain)return;
                safePanel->rebuildSlots();
                if (slotIndex >= 0)
                    if (auto* loaded = chain->getSlot(slotIndex); loaded != nullptr
                        && !loaded->isSandboxed())
                        safePanel->openSlotEditor(slotIndex);

                if (error.isNotEmpty())
                    juce::AlertWindow::showMessageBoxAsync(
                        juce::MessageBoxIconType::WarningIcon,
                        "Plugin Load Error", error);
            }, std::move(openVocal), PluginPickerSheet::trackReload(*this, scanner_));
    }

    // ── Add Button ──────────────────────────────────────────────────────

    class AddButton : public juce::Component
    {
    public:
        AddButton(MixerPluginSidePanel& owner) : owner_(owner) {}

        void paint(juce::Graphics& g) override
        {
            if (owner_.freezeButton_.locked())
            {
                const bool busy = owner_.freezeButton_.status() == fxpanel::TrackFreezeButton::rendering;
                g.setColour(juce::Colour(busy ? 0xffffbf72 : 0xff72e8ff));
                g.setFont(juce::FontOptions(13.f,juce::Font::bold));
                const bool exporting = owner_.freezeButton_.status() == fxpanel::TrackFreezeButton::exporting;
                const auto label = owner_.frozenPrefix_ > 0
                    ? (owner_.frozenPrefix_ == 1 ? juce::String("First effect frozen")
                        : "First " + juce::String(owner_.frozenPrefix_) + " effects frozen")
                    : juce::String(exporting ? "Export in progress" : busy ? "Freezing track..." : "Unfreeze to edit FX");
                g.drawFittedText(label, getLocalBounds(),
                                 juce::Justification::centred, 1);
                return;
            }
            fxglass::addEffect(g,getLocalBounds().toFloat(),hovered_);
        }

        void mouseEnter(const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown(const juce::MouseEvent& e) override { owner_.swipe_.begin(e, false); }

        void mouseUp(const juce::MouseEvent& e) override
        {
            if (!owner_.swipe_.end(e)) return;
            if(!e.mouseWasDraggedSinceMouseDown()&&getLocalBounds().toFloat().contains(e.position))showPluginBrowser();
        }

    private:
        MixerPluginSidePanel& owner_;
        bool hovered_ = false;

        void showPluginBrowser()
        { owner_.showAddEffectPicker(); }

    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MixerPluginSidePanel)
};

} // namespace DAW
