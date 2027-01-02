#include "UICore/GraphicsQuality.h"
#include "UICore/BootAudioHandoff.h"
#include "UICore/MixerOverlayStackingCore.h"
#include "Bubblegum/BubblegumSendLevelCommand.h"
#include "UICore/ApexSelectionSheet.h"
#include "UICore/GraphicsQualitySettings.h"
#include "UICore/ProjectBrowser.h"
#include "PluginHostCore/AndroidPluginFullscreen.h"
#include "PluginHostCore/PluginInstanceCore.h"
#include "MainComponent.h"
#include "CommandCore/ClipPluginEdit.h"
#include "SelectionCore/TrackSelectionGesture.h"
#include "DeviceCore/DeviceCapabilityCore.h"
#if JUCE_IOS
 #include "DeviceCore/IOSMicrophone.h"
#endif
#include "LinkAudio/Converter.h"
#include "AutoKeyCore/LiveTuneTracksPanel.h"
#include "StartupProgressCore.h"
#include "KeyBindingCore/GlobalTransportSpaceHook.h"
#include "AutomationSequence/AutomationSequenceDialogComponent.h"
#include "Automation/AutomationSystemCore.h"
#include "Automation/AutomationTransportStateCore.h"
#include "PluginScanCore/PluginScanAuditLogCore.h"
#include "PluginHostCore/PluginHostingProductPolicyCore.h"
#include "PluginSafetyCore/PluginCrashGuardCore.h"
#include "PluginSafetyCore/PluginSehGuardCore.h"
#include "Bubblegum/BubblegumAppearanceSettings.h"
#include "Bubblegum/BubblegumFolderProjectionCore.h"
#include "ThemeCore/Theme.h"
#include "MidiCore/MidiClip.h"
#include "CommandCore/CommandManager.h"
#include "CommandCore/GeneralCommands.h"
#include "UICore/DuplicateTrackChoice.h"
#include "RenderCore/ExportProgressWindow.h"
#include "UICore/CrashRecoveryDialogComponent.h"
#include "UICore/BeatMakingFeaturePolicy.h"
#include "TrackCore/TrackReorderCore.h"
#include "UICore/CursorThemeCore.h"
#include "UICore/ApexContextMenuStyle.h"
#include "AutomationCore/LastTouchedPluginParameterCore.h"
#include "DeviceCore/SafeAsioDeviceTypeCore.h"
#include "DeviceCore/AudioDeviceBlockAdapterCore.h"
#include "VocalTuneCore/ApexTuneIntegrationCore.h"
#include "RecordingCore/RecordingInputValidityCore.h"
#include "UICore/QuickSendPopup.h"
#include "UICore/MobilePanelGeometry.h"
#include "ProjectCore/ProjectDocumentIO.h"
#include "ProjectCore/ProjectPackageWriter.h"
#include "ProjectCore/ProjectShare.h"
#include "ProjectCore/PortableProjectCore.h"
#include "UICore/ApexMessageDialog.h"
#include <set>
#include <algorithm>
#include <cstdlib>
#if JUCE_ANDROID
 #include <android/log.h>
 #if defined(APEX_OBOE_STANDARD_GROUP)
  #include "../../../Android/Source/ApexOboePlayback.h"
 #endif
#endif

namespace
{
    // Android, iPhone and iPad share the orientation-aware mobile mixer.
    // Windows and macOS retain the desktop presentation.
    static bool usesPhoneMixerPresentation()
    {
       #if JUCE_ANDROID || JUCE_IOS
        return true;
       #else
        return false;
       #endif
    }

    // FX floats independently on phones and tablets. Touch on Windows
    // still uses desktop pins.
    static constexpr bool usesMobileFxPresentation() noexcept
    {
       #if JUCE_ANDROID || JUCE_IOS
        return true;
       #else
        return false;
       #endif
    }

   #if JUCE_ANDROID
    // Android's JUCE/Oboe device exposes the OS-negotiated route. Request a
    // modest channel count rather than asking a phone for 64 inputs; USB
    // class-compliant devices still expose their actual granted channels.
    static constexpr int kMaxHardwareInputChannels = 2;

    // Message thread only. Keep the verified timing independently of any
    // plugged-in USB endpoint. A stale device ID must not break startup.
    static juce::File androidTimingFile()
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("DAW_Core").getChildFile("android-audio-v1.xml");
    }

    static juce::AudioDeviceManager::AudioDeviceSetup androidPreferredTiming()
    {
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        // Zero asks Oboe for its native rate and the APEX live default.
        if (auto xml = juce::XmlDocument::parse(androidTimingFile()))
        {
            const int block = xml->getIntAttribute("block");
            const int rate = xml->getIntAttribute("rate");
            if (xml->hasTagName("ApexAndroidAudio") && block >= 16 && block <= 32768
                && rate >= 8000 && rate <= 384000)
            {
                // Preserve the saved sample rate when migrating an old 16-frame preference.
                setup.bufferSize = juce::jmax(DAW::DeviceCapability::minimumBufferSize, block);
                setup.sampleRate = (double)rate;
            }
        }
        return setup;
    }

    static void saveAndroidTiming(juce::AudioDeviceManager& manager)
    {
        if (auto* device = manager.getCurrentAudioDevice(); device && device->isOpen()
            && manager.getCurrentAudioDeviceType().containsIgnoreCase("Oboe"))
        {
            juce::XmlElement xml("ApexAndroidAudio");
            xml.setAttribute("block", device->getCurrentBufferSizeSamples());
            xml.setAttribute("rate", juce::roundToInt(device->getCurrentSampleRate()));
            const auto file = androidTimingFile();
            if (file.getParentDirectory().createDirectory().failed()
                || !file.replaceWithText(xml.toString()))
                juce::Logger::writeToLog("[APEX-ANDROID-AUDIO] Could not persist device timing");
        }
    }
   #else
    // Preserve desktop multi-input ASIO recording support on Windows.
    static constexpr int kMaxHardwareInputChannels = 64;
   #endif

    class RealtimeDeviceCallbackGuard
    {
    public:
        explicit RealtimeDeviceCallbackGuard(DAW::ApplicationCore& app) noexcept
            : app_(app.beginRealtimeDeviceCallback() ? &app : nullptr)
        {
        }

        ~RealtimeDeviceCallbackGuard() noexcept
        {
            if (app_ != nullptr)
                app_->endRealtimeDeviceCallback();
        }

        bool wasAdmitted() const noexcept { return app_ != nullptr; }

    private:
        DAW::ApplicationCore* app_ = nullptr;
    };

    static void clearBackendOutput(float* const* outputChannelData,
                                   int numOutputChannels,
                                   int numSamples) noexcept
    {
        if (outputChannelData == nullptr || numSamples <= 0)
            return;

        for (int channel = 0; channel < juce::jmax(0, numOutputChannels); ++channel)
            if (outputChannelData[channel] != nullptr)
                juce::FloatVectorOperations::clear(outputChannelData[channel], numSamples);
    }

    static void appendMainStartupTrace(const juce::String& stage)
    {
        // We log stage-to-stage elapsed time instead of only whole-second
        // timestamps. The first body marker precedes GUI wiring; the Main.cpp
        // outer marker also measures expensive member construction.
        const auto nowUs = (juce::int64) (juce::Time::getMillisecondCounterHiRes() * 1000.0);
        static const juce::int64 firstUs = nowUs;
        static std::atomic<juce::int64> previousUs { nowUs };
        const auto stepMs = (nowUs - previousUs.exchange(nowUs)) / 1000.0;
        const auto elapsedMs = (nowUs - firstUs) / 1000.0;

        auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("DAW_Core");
        dir.createDirectory();

        auto file = dir.getChildFile("startup_trace.log");
        auto line = juce::Time::getCurrentTime().toString(true, true)
            + " [MainComponent] +" + juce::String(elapsedMs, 1)
            + "ms step=" + juce::String(stepMs, 1)
            + "ms " + stage + "\n";
        file.appendText(line, false, false, "\n");
    }
}

using DAW::AddClipCommand;
using DAW::AddTrackCommand;
using DAW::ClipPropertyChangeCommand;
using DAW::CommandManager;
using DAW::DeleteClipCommand;
using DAW::DeleteTrackCommand;
using DAW::DuplicateClipCommand;
using DAW::ImportAudioFilesCommand;
using DAW::PluginChainStateCommand;
using DAW::ProjectTopologyStateCommand;
using DAW::TrackPropertyChangeCommand;
using DAW::TrackReorderCommand;
using DAW::TrackRole;

namespace
{
    static constexpr bool kUseLegacyDevicePanel = false;
}

class TimelineZoomScrollBar final : public juce::ScrollBar
{
public:
    explicit TimelineZoomScrollBar(bool isVertical) : juce::ScrollBar(isVertical) {}

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        g.fillAll(juce::Colours::transparentBlack);

        g.setColour(juce::Colour(0xFF17151B));
        g.fillRect(bounds);

        auto thumb = calcThumbBounds().toFloat();
        if (thumb.isEmpty())
            return;

        const bool hovered = isMouseOverOrDragging();
        const auto thumbColour = juce::Colour(0xFF53C7F4).withAlpha(hovered ? 0.95f : 0.88f);
        const auto glowColour = juce::Colour(0xFF8BE7FF).withAlpha(hovered ? 0.20f : 0.10f);

        g.setColour(glowColour);
        g.fillRoundedRectangle(thumb.expanded(isVertical() ? 1.0f : 0.0f, isVertical() ? 0.0f : 1.0f), 4.0f);

        g.setColour(thumbColour);
        g.fillRoundedRectangle(thumb.reduced(1.0f), 4.0f);
    }

    // Filled once at mouseDown, then sent unchanged on every mouseDrag event.
    struct EdgeDragInfo
    {
        bool  isVertical   = false;
        bool  isStartEdge  = false;   // top/left edge; false = bottom/right edge
        int   trackStartPixels  = 0;
        int   trackSizePixels   = 0;
        int   minThumbSizePixels = 0;
        float initialThumbStartPixels = 0.0f;
        float initialThumbSizePixels  = 0.0f;
        float dragStartPosPixels = 0.0f;
        float currentPosPixels   = 0.0f;
        // Stable reference values captured once at mouseDown
        double referencePixelsPerSecond = 100.0;
        double referenceLaneHeight      = 60.0;
        int    referenceViewX           = 0;
        int    referenceViewY           = 0;
        int    referenceContentWidth    = 1;
        int    referenceContentHeight   = 1;
    };

    // Callbacks set by TimelineViewport
    std::function<void(const EdgeDragInfo&)> onThumbEdgeDragged;
    std::function<double()> getPixelsPerSecond;
    std::function<double()> getLaneHeight;
    std::function<juce::Point<int>()> getViewPosition;
    std::function<juce::Point<int>()> getContentSize;
    std::function<int()> getVisibleSpan;

private:
    enum class DragMode { None, ThumbMove, StartEdgeZoom, EndEdgeZoom };
    static constexpr int kEdgeZone = 12;

    // ------------------------------------------------------------------ helpers
    int axisPos(const juce::MouseEvent& e) const noexcept
    {
        return isVertical() ? e.y : e.x;
    }

    int thumbLength(const juce::Rectangle<int>& tb) const noexcept
    {
        return isVertical() ? tb.getHeight() : tb.getWidth();
    }

    int thumbStart(const juce::Rectangle<int>& tb) const noexcept
    {
        return isVertical() ? tb.getY() : tb.getX();
    }

    int thumbEnd(const juce::Rectangle<int>& tb) const noexcept
    {
        return isVertical() ? tb.getBottom() : tb.getRight();
    }

    juce::Rectangle<int> calcThumbBounds()
    {
        const int length = isVertical() ? getHeight() : getWidth();
        auto& laf = getLookAndFeel();
        const int minSz  = laf.getMinimumScrollbarThumbSize(*this);
        const bool hasBtns = laf.areScrollbarButtonsVisible();
        const int btnSz  = hasBtns ? juce::jmin(laf.getScrollbarButtonSize(*this), length / 2) : 0;

        if (length < 32 + minSz) return {};

        const int areaStart = btnSz;
        const int areaSize  = length - 2 * btnSz;
        if (areaSize <= 0) return {};

        const auto contentSize = getContentSize ? getContentSize() : juce::Point<int>{ 1, 1 };
        const auto viewPos = getViewPosition ? getViewPosition() : juce::Point<int>{};
        const int contentSpan = juce::jmax(1, isVertical() ? contentSize.y : contentSize.x);
        const int visibleSpan = juce::jmax(1, getVisibleSpan ? getVisibleSpan() : 1);

        if (contentSpan <= visibleSpan)
        {
            return isVertical() ? juce::Rectangle<int>(0, areaStart, getWidth(), areaSize)
                                : juce::Rectangle<int>(areaStart, 0, areaSize, getHeight());
        }

        int sz = juce::roundToInt(((double)visibleSpan * (double)areaSize) / (double)contentSpan);
        sz = juce::jlimit(juce::jmin(minSz, areaSize - 1), areaSize, sz);

        const int maxScroll = juce::jmax(1, contentSpan - visibleSpan);
        const int scrollPos = juce::jlimit(0, maxScroll, isVertical() ? viewPos.y : viewPos.x);
        int start = areaStart;
        if (areaSize > sz)
            start += juce::roundToInt(((double)scrollPos * (double)(areaSize - sz)) / (double)maxScroll);

        return isVertical() ? juce::Rectangle<int>(0, start, getWidth(), sz)
                            : juce::Rectangle<int>(start, 0, sz, getHeight());
    }

    juce::MouseCursor edgeCursor() const
    {
        return DAW::CursorThemeCore::getStandard(
            isVertical() ? juce::MouseCursor::UpDownResizeCursor
                         : juce::MouseCursor::LeftRightResizeCursor);
    }

    bool isEdgePoint(int pos) const
    {
        auto tb = const_cast<TimelineZoomScrollBar*>(this)->calcThumbBounds();
        if (tb.isEmpty()) return false;
        const int ts = thumbStart(tb), te = thumbEnd(tb);
        const int ez = juce::jmin(kEdgeZone, juce::jmax(4, thumbLength(tb) / 3));
        return pos >= ts && pos <= te && (pos <= ts + ez || pos >= te - ez);
    }

    bool isBodyPoint(int pos) const
    {
        auto tb = const_cast<TimelineZoomScrollBar*>(this)->calcThumbBounds();
        if (tb.isEmpty()) return false;
        const int ts = thumbStart(tb), te = thumbEnd(tb);
        const int ez = juce::jmin(kEdgeZone, juce::jmax(4, thumbLength(tb) / 3));
        return pos >= ts && pos <= te && pos > ts + ez && pos < te - ez;
    }

    void refreshCursor(const juce::MouseEvent& e)
    {
        if (dragMode_ == DragMode::StartEdgeZoom || dragMode_ == DragMode::EndEdgeZoom)
        { setMouseCursor(edgeCursor()); return; }
        if (dragMode_ == DragMode::ThumbMove)
        { setMouseCursor(DAW::CursorThemeCore::getDraggingHand()); return; }
        const int p = axisPos(e);
        if (isEdgePoint(p))
            setMouseCursor(edgeCursor());
        else if (isBodyPoint(p))
            setMouseCursor(DAW::CursorThemeCore::getHand());
        else
            setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor));
    }

    // ---------------------------------------------------------------- overrides
    void mouseMove(const juce::MouseEvent& e) override { refreshCursor(e); juce::ScrollBar::mouseMove(e); }
    void mouseEnter(const juce::MouseEvent& e) override { refreshCursor(e); juce::ScrollBar::mouseEnter(e); }
    void mouseExit(const juce::MouseEvent& e) override
    {
        if (dragMode_ == DragMode::None) setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor));
        juce::ScrollBar::mouseExit(e);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        dragMode_ = DragMode::None;

        const int pos = axisPos(e);
        const auto tb = calcThumbBounds();
        if (!tb.isEmpty())
        {
            const int ts = thumbStart(tb), te = thumbEnd(tb);
            const int ez = juce::jmin(kEdgeZone, juce::jmax(4, thumbLength(tb) / 3));
            if (pos >= ts && pos <= te)
            {
                if (pos <= ts + ez)       dragMode_ = DragMode::StartEdgeZoom;
                else if (pos >= te - ez)  dragMode_ = DragMode::EndEdgeZoom;
                else                      dragMode_ = DragMode::ThumbMove;
            }
        }

        if (dragMode_ == DragMode::StartEdgeZoom || dragMode_ == DragMode::EndEdgeZoom)
        {
            // Capture everything ONCE here; never re-read during drag
            const auto tb2 = calcThumbBounds();
            cachedThumbStart_ = (float)thumbStart(tb2);
            cachedThumbSize_  = (float)thumbLength(tb2);
            cachedDragStart_  = (float)pos;
            cachedRefPps_     = getPixelsPerSecond ? getPixelsPerSecond() : 100.0;
            cachedRefLaneH_   = getLaneHeight       ? getLaneHeight()      : 60.0;
            const auto vp = getViewPosition ? getViewPosition() : juce::Point<int>{};
            cachedRefViewX_   = vp.x;
            cachedRefViewY_   = vp.y;
            const auto cs = getContentSize ? getContentSize() : juce::Point<int>{1,1};
            cachedRefContentW_ = juce::jmax(1, cs.x);
            cachedRefContentH_ = juce::jmax(1, cs.y);
            setMouseCursor(edgeCursor());
            return;
        }

        refreshCursor(e);
        juce::ScrollBar::mouseDown(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (dragMode_ == DragMode::StartEdgeZoom || dragMode_ == DragMode::EndEdgeZoom)
        {
            setMouseCursor(edgeCursor());
            if (onThumbEdgeDragged)
            {
                const int length = isVertical() ? getHeight() : getWidth();
                auto& laf = getLookAndFeel();
                const bool hasBtns = laf.areScrollbarButtonsVisible();
                const int btnSz = hasBtns ? juce::jmin(laf.getScrollbarButtonSize(*this), length / 2) : 0;

                EdgeDragInfo info;
                info.isVertical             = isVertical();
                info.isStartEdge            = (dragMode_ == DragMode::StartEdgeZoom);
                info.trackStartPixels       = btnSz;
                info.trackSizePixels        = length - 2 * btnSz;
                info.minThumbSizePixels     = laf.getMinimumScrollbarThumbSize(*this);
                info.initialThumbStartPixels = cachedThumbStart_;
                info.initialThumbSizePixels  = cachedThumbSize_;
                info.dragStartPosPixels      = cachedDragStart_;
                info.currentPosPixels        = (float)axisPos(e);
                info.referencePixelsPerSecond = cachedRefPps_;
                info.referenceLaneHeight      = cachedRefLaneH_;
                info.referenceViewX           = cachedRefViewX_;
                info.referenceViewY           = cachedRefViewY_;
                info.referenceContentWidth    = cachedRefContentW_;
                info.referenceContentHeight   = cachedRefContentH_;
                onThumbEdgeDragged(info);
            }
            return;
        }
        juce::ScrollBar::mouseDrag(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        dragMode_ = DragMode::None;
        refreshCursor(e);
        if (dragMode_ == DragMode::None)
            juce::ScrollBar::mouseUp(e);
    }

    // ------------------------------------------------------------------ state
    DragMode dragMode_      = DragMode::None;
    float cachedThumbStart_ = 0.0f;
    float cachedThumbSize_  = 0.0f;
    float cachedDragStart_  = 0.0f;
    double cachedRefPps_    = 100.0;
    double cachedRefLaneH_  = 60.0;
    int    cachedRefViewX_  = 0;
    int    cachedRefViewY_  = 0;
    int    cachedRefContentW_ = 1;
    int    cachedRefContentH_ = 1;
};

// Small square zoom button docked where the two timeline scrollbars meet
// (pro-DAW style corner zoom controls).
class TimelineCornerZoomButton final : public juce::Button
{
public:
    explicit TimelineCornerZoomButton(bool isPlus)
        : juce::Button(isPlus ? "zoomIn" : "zoomOut"), plus_(isPlus)
    {
        setRepaintsOnMouseActivity(true);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced(1.0f);
        const auto base = juce::Colour(0xFF17171B);
        g.setColour(down ? base.brighter(0.30f) : over ? base.brighter(0.15f) : base);
        g.fillRoundedRectangle(r, 3.0f);
        g.setColour(juce::Colours::white.withAlpha(over ? 0.35f : 0.18f));
        g.drawRoundedRectangle(r, 3.0f, 1.0f);

        // Crisp +/- glyph
        g.setColour(juce::Colours::white.withAlpha(over || down ? 0.95f : 0.75f));
        const auto c   = r.getCentre();
        const float arm = juce::jmin(r.getWidth(), r.getHeight()) * 0.26f;
        const float th  = 1.6f;
        g.fillRoundedRectangle(c.x - arm, c.y - th * 0.5f, arm * 2.0f, th, th * 0.5f);
        if (plus_)
            g.fillRoundedRectangle(c.x - th * 0.5f, c.y - arm, th, arm * 2.0f, th * 0.5f);
    }

private:
    bool plus_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TimelineCornerZoomButton)
};

class TimelineViewport final : public juce::Viewport
{
public:
    explicit TimelineViewport(const juce::String& name = {}) : juce::Viewport(name)
    {
        // JUCE enables drag-to-scroll by default for non-hover (touch) input,
        // which made a one-finger drag scroll the timeline instead of ever
        // reaching the clip — so clips could not be moved by touch at all.
        // Navigation is handled explicitly by the arrangement view.
        setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);

        recreateScrollbars();

        for (auto* b : { &hZoomOutBtn_, &hZoomInBtn_, &vZoomOutBtn_, &vZoomInBtn_ })
            addAndMakeVisible(*b);

        hZoomInBtn_.onClick  = [this] { if (onZoomButton) onZoomButton(false, true);  };
        hZoomOutBtn_.onClick = [this] { if (onZoomButton) onZoomButton(false, false); };
        vZoomInBtn_.onClick  = [this] { if (onZoomButton) onZoomButton(true,  true);  };
        vZoomOutBtn_.onClick = [this] { if (onZoomButton) onZoomButton(true,  false); };

        // JUCE's Viewport re-lays-out the scrollbars internally whenever the
        // visible area changes, so listen to their bounds and re-dock the
        // corner buttons + shrink the tracks each time.
        barListener_.owner = this;
        getHorizontalScrollBar().addComponentListener(&barListener_);
        getVerticalScrollBar().addComponentListener(&barListener_);
    }

    ~TimelineViewport() override
    {
        getHorizontalScrollBar().removeComponentListener(&barListener_);
        getVerticalScrollBar().removeComponentListener(&barListener_);
    }

    std::function<void(const TimelineZoomScrollBar::EdgeDragInfo&)> onThumbEdgeDragged;
    std::function<double()> getPixelsPerSecond;
    std::function<double()> getLaneHeight;

    /** (isVertical, zoomIn) — fired by the corner zoom buttons. */
    std::function<void(bool, bool)> onZoomButton;
    std::function<void()> onVisibleAreaChanged;
    std::function<bool(const juce::MouseEvent&, const juce::MouseWheelDetails&)> onZoomWheel;

    void setPhonePresentation(bool phone)
    {
        const auto chrome = DAW::mobile::timelineViewportChrome(phone);
        phonePresentation_ = phone;
        wheelCarry_.reset();
        // JUCE must explicitly allow scrolling when its scrollbars are hidden.
        // Arrangement still drives setViewPosition() for touch navigation.
        setScrollBarsShown(chrome.showVerticalBar, chrome.showHorizontalBar,
                           chrome.allowVerticalScrollWithoutBar,
                           chrome.allowHorizontalScrollWithoutBar);
        layoutCornerZoomButtons();
    }

    void resized() override
    {
        // A rotation or viewport resize changes the pixels-per-wheel-unit scale.
        wheelCarry_.reset();
        juce::Viewport::resized();
        layoutCornerZoomButtons();
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (onZoomWheel && onZoomWheel(e, wheel))
            return;
        const auto* content = getViewedComponent();
        if (content == nullptr)
            return;

        const int contentW = content->getWidth();
        const int contentH = content->getHeight();
        wheelCarry_.observeContentSize(contentW, contentH);
        wheelCarry_.observeContentScale(getPixelsPerSecond ? getPixelsPerSecond() : 0.0,
                                        getLaneHeight ? getLaneHeight() : 0.0);

        auto scrollAxis = [&](int position, int extent, int view, float delta, double& carry)
        {
            if (DAW::mobile::timelinePhoneWheelBlockedAtEdge(position, extent, view, delta))
            {
                carry = 0.0;
                return position;
            }
            const auto movement = phonePresentation_
                ? DAW::mobile::timelinePhoneWheelPixelMotion(view, delta, carry)
                : DAW::mobile::timelineWheelPixelMotion(120.0, delta, carry);
            const int next = DAW::mobile::timelineWheelClampedPosition(position, extent, view, movement.pixels);
            carry = DAW::mobile::timelinePhoneWheelBlockedAtEdge(next, extent, view, delta)
                ? 0.0 : movement.remainder;
            return next;
        };

        const auto start = getViewPosition();
        auto next = start;
        const bool shift = e.mods.isShiftDown();
        if (phonePresentation_ || shift)
        {
            const auto intent = DAW::mobile::timelinePhoneWheelIntent(shift, wheel.deltaX, wheel.deltaY);
            if (intent.horizontal)
                next.x = scrollAxis(start.x, contentW, getViewWidth(), intent.delta, wheelCarry_.x);
            else
                next.y = scrollAxis(start.y, contentH, getViewHeight(), intent.delta, wheelCarry_.y);
        }
        else
        {
            next.x = scrollAxis(start.x, contentW, getViewWidth(), wheel.deltaX, wheelCarry_.x);
            next.y = scrollAxis(start.y, contentH, getViewHeight(), wheel.deltaY, wheelCarry_.y);
        }
        if (next != start)
            setViewPosition(next);
    }

protected:
    void visibleAreaChanged(const juce::Rectangle<int>&) override
    {
        if (onVisibleAreaChanged)
            onVisibleAreaChanged();
    }

    juce::ScrollBar* createScrollBarComponent(bool isVertical) override
    {
        auto* bar = new TimelineZoomScrollBar(isVertical);
        bar->onThumbEdgeDragged = [this](const TimelineZoomScrollBar::EdgeDragInfo& info)
        {
            if (onThumbEdgeDragged)
                onThumbEdgeDragged(info);
        };
        bar->getPixelsPerSecond = [this]() -> double
        {
            return getPixelsPerSecond ? getPixelsPerSecond() : 100.0;
        };
        bar->getLaneHeight = [this]() -> double
        {
            return getLaneHeight ? getLaneHeight() : 60.0;
        };
        bar->getViewPosition = [this]() -> juce::Point<int>
        {
            return getViewPosition();
        };
        bar->getContentSize = [this]() -> juce::Point<int>
        {
            if (auto* c = getViewedComponent())
                return { c->getWidth(), c->getHeight() };
            return { 1, 1 };
        };
        bar->getVisibleSpan = [this, isVertical]() -> int
        {
            return isVertical ? getViewHeight() : getViewWidth();
        };
        return bar;
    }

private:
    // ── Corner zoom buttons (bottom-right, where the two scrollbars meet) ──
    struct BarListener final : juce::ComponentListener
    {
        TimelineViewport* owner = nullptr;

        void componentMovedOrResized(juce::Component&, bool, bool) override
        {
            // Re-dock whenever the viewport repositions its scrollbars.
            if (owner != nullptr && !owner->layoutGuard_)
                owner->layoutCornerZoomButtons();
        }
    };

    void layoutCornerZoomButtons()
    {
        if (layoutGuard_)
            return;

        const juce::ScopedValueSetter<bool> svs(layoutGuard_, true);

        auto& hBar = getHorizontalScrollBar();
        auto& vBar = getVerticalScrollBar();

        const bool hVisible = hBar.isVisible();
        const bool vVisible = vBar.isVisible();

        const int th = getScrollBarThickness();
        const int btn = th; // square buttons matching scrollbar thickness

        const bool showButtons = !phonePresentation_ && hVisible && vVisible
            && getWidth() > btn * 6 && getHeight() > btn * 6;

        hZoomInBtn_.setVisible(showButtons);
        hZoomOutBtn_.setVisible(showButtons);
        vZoomInBtn_.setVisible(showButtons);
        vZoomOutBtn_.setVisible(showButtons);

        if (!showButtons)
            return;

        // Steal 2 button widths from the end of the horizontal bar, and
        // 2 button heights from the end of the vertical bar. The four
        // buttons stack into the corner block:
        //   [-][+] on the horizontal axis, [-][+] above the corner vertically.
        auto hb = hBar.getBounds();
        auto vb = vBar.getBounds();

        const int hBtnSpace = btn * 2;
        const int vBtnSpace = btn * 2;

        if (hb.getWidth() > hBtnSpace * 2)
            hBar.setBounds(hb.withWidth(hb.getWidth() - hBtnSpace));

        if (vb.getHeight() > vBtnSpace * 2)
            vBar.setBounds(vb.withHeight(vb.getHeight() - vBtnSpace));

        hb = hBar.getBounds();
        vb = vBar.getBounds();

        // Horizontal zoom pair: docked at the right end of the H bar.
        hZoomOutBtn_.setBounds(hb.getRight(),        hb.getY(), btn, btn);
        hZoomInBtn_.setBounds (hb.getRight() + btn,  hb.getY(), btn, btn);

        // Vertical zoom pair: docked at the bottom end of the V bar.
        vZoomOutBtn_.setBounds(vb.getX(), vb.getBottom(),       btn, btn);
        vZoomInBtn_.setBounds (vb.getX(), vb.getBottom() + btn, btn, btn);

        for (auto* b : { (juce::Component*)&hZoomOutBtn_, (juce::Component*)&hZoomInBtn_,
                         (juce::Component*)&vZoomOutBtn_, (juce::Component*)&vZoomInBtn_ })
            b->toFront(false);
    }

    TimelineCornerZoomButton hZoomInBtn_  { true  };
    TimelineCornerZoomButton hZoomOutBtn_ { false };
    TimelineCornerZoomButton vZoomInBtn_  { true  };
    TimelineCornerZoomButton vZoomOutBtn_ { false };
    BarListener barListener_;
    bool layoutGuard_ = false;
    bool phonePresentation_ = false;
    DAW::mobile::TimelinePhoneWheelCarryState wheelCarry_{};
};

class TimelineTrackHeightHandle final : public juce::Component
{
public:
    TimelineTrackHeightHandle()
    {
        setRepaintsOnMouseActivity(true);
    }

    std::function<void(float deltaSteps)> onDragged;

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        const auto glow = juce::Colour(0xFFFF7ACF).withAlpha(isMouseOverOrDragging() ? 0.28f : 0.14f);
        g.setColour(glow);
        g.fillRoundedRectangle(bounds.expanded(isMouseOverOrDragging() ? 2.0f : 1.0f, 2.0f), 7.0f);

        g.setColour(juce::Colour(0xFF20151E).withAlpha(0.96f));
        g.fillRoundedRectangle(bounds, 6.0f);

        g.setColour(juce::Colour(0xFFFFB4E5).withAlpha(isMouseOverOrDragging() ? 0.92f : 0.72f));
        const float centreX = bounds.getCentreX();
        g.drawLine(centreX, bounds.getY() + 8.0f, centreX, bounds.getBottom() - 8.0f, 1.6f);
        g.fillEllipse(centreX - 2.2f, bounds.getCentreY() - 2.2f, 4.4f, 4.4f);
    }

    void mouseEnter(const juce::MouseEvent&) override { setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::UpDownResizeCursor)); }
    void mouseExit(const juce::MouseEvent&) override  { if (!dragging_) setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor)); }

    void mouseDown(const juce::MouseEvent& e) override
    {
        dragging_ = true;
        lastScreenY_ = e.getScreenPosition().y;
        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::UpDownResizeCursor));
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        const int currentScreenY = e.getScreenPosition().y;
        const int deltaY = currentScreenY - lastScreenY_;
        lastScreenY_ = currentScreenY;

        if (onDragged != nullptr && deltaY != 0)
            onDragged((float)-deltaY);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        dragging_ = false;
        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::UpDownResizeCursor));
    }

private:
    bool dragging_ = false;
    int lastScreenY_ = 0;
};

namespace
{
    constexpr int kFolderDropModeAsk = 0;
    constexpr int kFolderDropModeAlwaysCreateFolderBus = 1;
    constexpr int kFolderDropModeAlwaysConvertDestinationTrack = 2;

    float sequenceValueToAutomationValue(const juce::String& parameterId, float normalisedValue) noexcept
    {
        const float norm = juce::jlimit(0.0f, 1.0f, normalisedValue);
        if (parameterId == DAW::AutomationLaneCore::trackPanParameterId)
            return norm * 2.0f - 1.0f;

        if (parameterId == DAW::AutomationLaneCore::trackTapeStopParameterId)
            return norm;

        if (parameterId.startsWith("clip.") && parameterId.endsWith(DAW::AutomationLaneCore::clipPitchSuffix))
            return norm * 72.0f - 36.0f;

        if (parameterId.startsWith("clip.") && parameterId.endsWith(DAW::AutomationLaneCore::clipStretchSuffix))
            return 0.1f + norm * 3.9f;

        return norm;
    }

    class LiveColourSelector final : public juce::ColourSelector,
                                     private juce::ChangeListener
    {
    public:
        LiveColourSelector()
            : juce::ColourSelector(juce::ColourSelector::showAlphaChannel
                                 | juce::ColourSelector::showColourAtTop
                                 | juce::ColourSelector::showSliders
                                 | juce::ColourSelector::showColourspace)
        {
            addChangeListener(this);
        }

        ~LiveColourSelector() override
        {
            removeChangeListener(this);
        }

        std::function<void(juce::Colour)> onColourChanged;

    private:
        void changeListenerCallback(juce::ChangeBroadcaster*) override
        {
            if (onColourChanged)
                onColourChanged(getCurrentColour());
        }
    };

    juce::Colour parseStoredColour(const juce::var& value, juce::Colour fallback)
    {
        auto text = value.toString().trim();
        if (text.isEmpty())
            return fallback;

        auto parsed = static_cast<uint32_t>(text.getHexValue64());
        return parsed == 0 ? fallback : juce::Colour(parsed);
    }

    class ClipRegionPluginWindow final : public juce::DocumentWindow
    {
    public:
        ClipRegionPluginWindow(const juce::String& title, DAW::TransportController& transport,
                               juce::Component* ownerComponent, juce::Component* workspace)
            : juce::DocumentWindow(title,
                                   juce::Colour(0xFF202020),
                                   juce::DocumentWindow::minimiseButton | juce::DocumentWindow::maximiseButton | juce::DocumentWindow::closeButton,
                                   workspace == nullptr),
              transport_(transport),
              ownerComponent_(ownerComponent)
        {
            // The preset controls belong to the title bar, outside the owned editor.
            juce::Component::addAndMakeVisible(userPresets);
            // Clip effects own a separate editor, without the track Mix and
            // automation strip. Reserve the same draggable title area here.
            setUsingNativeTitleBar(false);
            setTitleBarButtonsRequired(minimiseButton | maximiseButton | closeButton, false);
            setTitleBarHeight(DAW::editorfit::HeaderLayout::height);
            setDraggable(true);
            setResizable(true, false);
            setResizeLimits(240, 160, 3200, 1800);
            if (auto* limits = getConstrainer())
                limits->setMinimumOnscreenAmounts(0x10000, 0x10000,
                    DAW::editorfit::HeaderLayout::height + 10, DAW::editorfit::HeaderLayout::minGrip + 10);
            setDropShadowEnabled(true);
            if (workspace)
            {
                workspace->addChildComponent(*this);
               #if JUCE_ANDROID
                setAlwaysOnTop(true);
               #endif
            }
        }

        DAW::presets::Buttons userPresets;

        void resized() override
        {
            juce::DocumentWindow::resized();
            auto bar = getTitleBarArea();
            for (auto* b : { getMinimiseButton(), getMaximiseButton(), getCloseButton() })
                if (b && b->isVisible()) bar.setRight(juce::jmin(bar.getRight(), b->getX()));
            const int w = bar.getWidth() >= 256 ? 184 : bar.getWidth() >= 170 ? 98 : 60;
            userPresets.setBounds(bar.removeFromRight(w));
        }

        void fitWorkspace()
        {
            if (auto* workspace = getParentComponent())
            {
                const auto area = DAW::PluginInstanceCore::PluginEditorWindow::workspaceArea(*workspace);
                if (area.isEmpty()) return;
                const auto b = maximized_ || isFullScreen() ? area : getBounds().constrainedWithin(area);
                if (getBounds() != b) setBounds(b);
            }
        }

        void parentSizeChanged() override
        {
            juce::DocumentWindow::parentSizeChanged();
            if (isVisible()) fitWorkspace();
        }

        void paint(juce::Graphics& g) override
        {
            juce::ResizableWindow::paint(g);
            auto grip = getTitleBarArea();
            if (grip.isEmpty()) return;
            DAW::PluginInstanceCore::PluginEditorWindow::paintHostFrame(g, getLocalBounds(), getBorderThickness().getLeft());
            DAW::floatingglass::header(g, grip.toFloat());
            for (auto* b : { getMinimiseButton(), getMaximiseButton(), getCloseButton() })
                if (b && b->isVisible()) grip.setRight(juce::jmin(grip.getRight(), b->getX()));
            grip.setRight(juce::jmin(grip.getRight(),userPresets.getX()));
            DAW::PluginInstanceCore::PluginEditorWindow::paintHeaderGrip(g, grip.toFloat(), getName());
        }

        std::function<void()> onCloseRequested;

        void closeButtonPressed() override
        {
            closeRequestedByUser_ = true;
           #if JUCE_ANDROID
            mobileFullscreen_.leave(*this);
           #endif
            if (onCloseRequested) onCloseRequested();
        }

        void minimiseButtonPressed() override
        {
           #if JUCE_ANDROID
            mobileFullscreen_.leave (*this);
           #endif
            minimiseRequestedByUser_ = true;
            setVisible(false);
            if (onMinimizeRequested) onMinimizeRequested();
        }

        void visibilityChanged() override
        {
            juce::DocumentWindow::visibilityChanged();

            if (isVisible())
            {
                // The workspace may have rotated while the clip was minimized.
                // Restore from either a slot or a bubble with the header in reach.
                fitWorkspace();
                // Shown (initial open or restored from minimize): clear intent
                // flags so the re-show guard below covers the full lifetime.
                closeRequestedByUser_    = false;
                minimiseRequestedByUser_ = false;
                DAW::patchPluginEditorWindowExStyle(this, ownerComponent_.getComponent());
            }
            else if (!closeRequestedByUser_ && !minimiseRequestedByUser_)
            {
                // Hidden by something other than the user (e.g. Windows hiding
                // an owned window). Force it back — but only while the DAW is
                // the foreground process so we never fight an OS-level minimize
                // or alt-tab away from the app.
                juce::Component::SafePointer<ClipRegionPluginWindow> safeWin(this);
                juce::MessageManager::callAsync([safeWin]
                {
                    if (safeWin != nullptr && !safeWin->isVisible()
                        && !safeWin->closeRequestedByUser_
                        && !safeWin->minimiseRequestedByUser_
                        && juce::Process::isForegroundProcess())
                    {
                        safeWin->setVisible(true);
                        safeWin->toFront(false);
                    }
                });
            }
        }

        void addToDesktop(int styleFlags, void* nativeParent) override
        {
            juce::DocumentWindow::addToDesktop(styleFlags, nativeParent);
            DAW::patchPluginEditorWindowExStyle(this, ownerComponent_.getComponent());
        }

        int getDesktopWindowStyleFlags() const override
        {
            // Do NOT include windowIsTemporary - that flag tells Windows to
            // auto-close the window whenever the parent window is focused,
            // which is exactly what causes plugin windows to vanish unexpectedly.
            return (DocumentWindow::getDesktopWindowStyleFlags()
                    & ~juce::ComponentPeer::windowIsTemporary)
                & ~juce::ComponentPeer::windowAppearsOnTaskbar;
        }

        bool keyPressed(const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::spaceKey)
            {
                // Route through the single canonical action so behavior
                // is identical to the main component spacebar handler.
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportPlayStop);
                return true;
            }

            return juce::DocumentWindow::keyPressed(key);
        }

        void maximiseButtonPressed() override
        {
           #if JUCE_ANDROID
            mobileFullscreen_.toggle (*this);
            fitWorkspace();
            return;
           #endif
            if (getParentComponent())
            {
                if (!maximized_) restoreBounds_ = getBounds();
                maximized_ = !maximized_;
                if (!maximized_) setBounds(restoreBounds_);
                fitWorkspace();
                return;
            }
            if (!maximized_)
            {
                restoreBounds_ = getBounds();
                auto displays = juce::Desktop::getInstance().getDisplays();
                auto* display = displays.getDisplayForPoint(getBounds().getCentre());
                if (display == nullptr)
                    display = displays.getPrimaryDisplay();

                if (display != nullptr)
                    setBounds(display->userArea);

                maximized_ = true;
            }
            else
            {
                if (!restoreBounds_.isEmpty())
                    setBounds(restoreBounds_);

                maximized_ = false;
            }
        }

        std::function<void()> onMinimizeRequested;

    private:
        DAW::TransportController& transport_;
        juce::Component::SafePointer<juce::Component> ownerComponent_;
        juce::Rectangle<int> restoreBounds_;
        #if JUCE_ANDROID
        DAW::AndroidPluginFullscreen mobileFullscreen_;
       #endif
        bool maximized_ = false;
        bool closeRequestedByUser_    = false;
        bool minimiseRequestedByUser_ = false;
    };
}

//==============================================================================
void MainComponent::syncTrackSelectionVisuals()
{
    std::vector<DAW::TrackID> ids;
    for (const auto& target : multiSelection_.getSelected(DAW::SelectionKind::Track))
        if (target.trackId.isNotEmpty())
            ids.push_back(target.trackId);

    const auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
    const DAW::TrackID primaryId = primary.isValid() ? primary.trackId : DAW::TrackID{};

    if (trackList_)
        trackList_->applyMultiSelectionVisual(ids, primaryId);
    if (mixerPanel_)
        mixerPanel_->setTrackSelectionVisual(ids, primaryId);
}

std::vector<DAW::TrackID> MainComponent::getSelectedTrackIdsInProjectOrder() const
{
    std::vector<DAW::TrackID> ids;
    const auto& selection = multiSelection_.getSelected(DAW::SelectionKind::Track);
    const auto& tm = appCore_.getTrackManager();
    ids.reserve(selection.size());

    for (auto* track : tm.getAllTracks())
    {
        if (track == nullptr)
            continue;

        const auto id = track->getID();
        if (std::find_if(selection.begin(), selection.end(),
                         [&id](const DAW::SelectionTarget& target)
                         {
                             return target.trackId == id;
                         }) != selection.end())
            ids.push_back(id);
    }

    if (tm.hasMasterTrack())
    {
        if (auto* master = tm.getMasterTrack())
        {
            const auto id = master->getID();
            if (std::find_if(selection.begin(), selection.end(),
                             [&id](const DAW::SelectionTarget& target)
                             {
                                 return target.trackId == id;
                             }) != selection.end())
                ids.push_back(id);
        }
    }

    return ids;
}

void MainComponent::handleTrackSelection(const DAW::TrackID& id,
                                         const juce::ModifierKeys& mods)
{
    if (id.isEmpty())
        return;

    std::vector<DAW::SelectionTarget> orderedTargets;
    if (mods.isShiftDown() && !mods.isPopupMenu() && trackList_)
    {
        const auto ordered = trackList_->getVisibleTrackIds();
        orderedTargets.reserve(ordered.size());
        for (const auto& orderedId : ordered)
            orderedTargets.push_back(DAW::SelectionTarget::track(orderedId));
    }
    DAW::TrackSelectionGesture::apply(multiSelection_, DAW::SelectionTarget::track(id), mods, orderedTargets);

    const auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
    const DAW::TrackID primaryId = primary.isValid() ? primary.trackId : DAW::TrackID{};
    appCore_.getState().selectedTrackID.setValue(primaryId);
    syncTrackSelectionVisuals();

    auto& bgV2 = appCore_.getBubblegumV2();
    syncBubblegumSourceSelection(primaryId);

    if (pluginSidePanel_)
    {
        auto* track = primaryId.isNotEmpty()
            ? appCore_.getTrackManager().getTrack(primaryId) : nullptr;
        auto* chain = track ? appCore_.getPluginChain(primaryId) : nullptr;
        if (track) pluginSidePanel_->setTrack(track, chain);
        else       pluginSidePanel_->clearTrack();
    }

    if (bgV2.isActive())
    {
        if (mixerPanel_)
            mixerPanel_->repaint();
        if (bubblegumPanel_ && bubblegumPanel_->isVisible())
            bubblegumPanel_->refresh();
        refreshBubblegumFeedback();
    }
    refreshBubblegumOffscreenState();
    cableOverlay_.notifyMotion();
    cableOverlay_.repaint();

    updateQuickSendUI();
}

void MainComponent::syncBubblegumSourceSelection(const DAW::TrackID& trackId)
{
    if (quickSendMode_.isActive() || trackId.isEmpty())
        return;

    // Legacy cable presentation refreshes through the timer/polling path.
    appCore_.getBubblegumV2().onTrackSelected(trackId);
    cableOverlay_.notifyMotion();
}

MainComponent::MainComponent()
{
    appendMainStartupTrace("ctor.begin");
    DAW::graphics::restoreQuality();
    projectDocumentWorkers_.addJob([] { DAW::ProjectShare::removeExpired(); });
   #if JUCE_ANDROID
    __android_log_print(ANDROID_LOG_INFO, "APEX_PROFILE", "ramMiB=%d selected=%d effective=%s",
        juce::SystemStats::getMemorySizeInMegabytes(), DAW::graphics::selectedId(),
        DAW::graphics::name(DAW::graphics::quality()));
   #endif
    DAW::StartupProgressCore::reach(8);
    // Global spacebar -> transport authority. Installed here (message thread)
    // so space toggles play/stop no matter which window has focus — including
    // native plugin editor HWNDs whose keys never reach JUCE's keyPressed
    // dispatch. Routes through KeyBindingManager, same as the timeline.
    DAW::GlobalTransportSpaceHook::install();
    setWantsKeyboardFocus(true);
    DAW::ShortcutEngineCore::getInstance().restorePersistedState();
    addKeyListener(this);  // Mixer selection + Arrange/Timeline zoom policy

    // Install VEH crash guard EARLY — before any plugin operations.
    // This catches access violations from misbehaving plugins at the OS level.
    DAW::PluginCrashGuardCore::install();

    DAW::CommandManager::getInstance();
    setSize(1280, 800);

    // Global tooltip window — auto-registers with desktop for global mouse
    // tracking and must be in the component tree for tooltip painting.
    addAndMakeVisible(tooltipWindow_);

    appCore_.initialize();
    appendMainStartupTrace("ctor.after-appCore-initialize");
    DAW::StartupProgressCore::reach(30);

    // ?? Wire autosave status callbacks into UI ????????????????????????????????
    appCore_.openRecoveryDocument = [this](const juce::File& file, bool recovered)
    {
        juce::Component::SafePointer<MainComponent> safe(this);
        openProjectFileWithOverlay(file, "Session Recovery", [safe, recovered, file](bool loaded)
        {
            if (!safe || !loaded) return;
            if (!recovered)
            {
                // Open Original was explicitly chosen and successfully loaded.
                // A second interruption must not repeat the same offer. The
                // checkpoint itself stays on disk, and failed opens keep it indexed.
                safe->appCore_.getRecoverySession().dismissPreviousRecovery();
               #if JUCE_ANDROID || JUCE_IOS
                if (auto origin = DAW::ProjectDocumentIO::recallOrigin(file))
                {
                    safe->projectDocumentURL_ = std::make_unique<juce::URL>(std::move(*origin));
                    safe->projectDocumentLocalFile_ = file;
                    safe->projectNeedsLocation_ = false;
                }
               #endif
                return;
            }
            safe->appCore_.adoptRecoveredProject(file);
            safe->recoveryBannerVisible_ = true;
            safe->repaint();
        });
    };
    appCore_.getAutosaveManager().onAutosaveSucceeded = [this](const juce::String& timeStr)
    {
        // Message thread - safe to update UI state
        autosaveStatusText_  = "Autosaved " + timeStr;
        // If this was a recovered project, the autosave is a new write - banner stays
        // until user does Save As. We don't clear recoveryBannerVisible_ here.
        if (transportBar_) transportBar_->repaint();
        repaint();
    };

    appCore_.getAutosaveManager().onAutosaveFailed = [this](const juce::String& /*reason*/)
    {
        auto now = juce::Time::getCurrentTime();
        if ((now - lastAutosaveFailToastTime_).inSeconds() >= kAutosaveFailToastIntervalSec)
        {
            lastAutosaveFailToastTime_ = now;
            DBG("[Autosave] FAILED - check disk permissions");
            autosaveStatusText_ = "Autosave FAILED " + now.formatted("%I:%M %p") + " - check disk";
            repaint();
        }
    };

    // Subscribe to routing graph changes for real-time Bubblegum updates
    appCore_.getRoutingGraph().addListener(this);
    appendMainStartupTrace("ctor.after-routing-listener");

    // Subscribe to project manager for save/load events
    appCore_.getProjectManager().addListener(this);
    appendMainStartupTrace("ctor.after-project-listener");

    // Unified undo history: refresh menu/toolbar state on every change and
    // block undo/redo while a take is rolling (a structural undo mid-take
    // would corrupt the recording - same protection as the major DAWs).
    DAW::CommandManager::getInstance().addListener(this);
    // Undo/redo protection: only block while the transport is actively in
    // record mode (a take is rolling).  We intentionally do NOT check
    // RecordingEngine::isRecording() here because it includes the
    // finalizing_ flag which stays true AFTER the user stops the transport
    // until the async clip-creation callback completes.  Blocking undo
    // during that window causes Bug #2: the user presses Undo after
    // stopping, the undo is silently swallowed, and the just-recorded
    // clips remain live — triggering a false overwrite warning on the
    // next record and ghost audio on play.
    DAW::CommandManager::getInstance().setUndoRedoBlockedQuery([this]
    {
        // The transport REC flag may drop before the writer has finished
        // flushing and publishing its take/history entry. Export also owns
        // the render state until the message-thread completion is delivered.
        return activeExportLifecycleGeneration_ != 0
            || appCore_.getTransport().isRecording()
            || appCore_.getRecordingEngine().isRecording();
    });
    appendMainStartupTrace("ctor.after-command-listener");

    // Subscribe to track manager for real-time Bubblegum/offscreen refresh
    appCore_.getTrackManager().addListener(this);
    appendMainStartupTrace("ctor.after-track-listener");

    // Subscribe to transport position changes so the timeline content extent
    // can grow when the playhead moves past the current material (scrub/loop).
    appCore_.getTransport().addListener(this);
   #if JUCE_ANDROID
    appCore_.getRecordingEngine().setTakeBoundaryCallback(
        [this](bool starting) { observeTakeBoundary(starting); });
    appCore_.getRecordingEngine().setTakeWriteStatsCallback([this](auto stats)
    {
        lastTake_.padded = stats.paddedFrames;
        lastTake_.rejected = stats.rejectedFrames;
        lastTake_.missing = stats.missingFrames;
        lastTake_.jumps = stats.jumps;
        lastTake_.firstJump = stats.firstJump;
        lastTake_.signalPaths = stats.signalPaths;
        lastTake_.dsp = stats.dsp;
        if (stagedAudioDevicePanel_) stagedAudioDevicePanel_->setLastTake(lastTake_);
    });
   #endif
    appendMainStartupTrace("ctor.after-transport-listener");

    // Ensure master track exists before any UI is built
    appCore_.getTrackManager().createMasterTrack();
    appendMainStartupTrace("ctor.after-master-track");
    DAW::StartupProgressCore::reach(38);

    inputTrimPanelManager_ = std::make_unique<DAW::InputTrimPanelManager>(appCore_.getTrackManager(), this);

    quitSafetyDialog_ = std::make_unique<DAW::QuitSafetyDialog>();
    quitSafetyDialog_->setVisible(false);
    quitSafetyDialog_->callbacks.onCancel = [this] { dismissQuitDialog(); };
   #if JUCE_IOS
    quitSafetyDialog_->setAlwaysOnTop(true);
    quitSafetyDialog_->callbacks.onQuitWithoutSaving = [this]
    {
        if (!quitSafetyDialogOpen_) return;
        dismissQuitDialog();
        queueConfirmedIOSExit(true);
    };
    quitSafetyDialog_->callbacks.onSaveAndQuit = [this]
    {
        // Release the modal before presenting Files or a save error. Only
        // successful provider AND local publication invokes this continuation.
        if (!quitSafetyDialogOpen_) return;
        dismissQuitDialog();
        if (!canCloseCurrentProject()) return;
        saveCurrentProject([safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe) safe->queueConfirmedIOSExit(false);
        });
    };
   #else
    quitSafetyDialog_->callbacks.onQuitWithoutSaving = [this]
    {
        appCore_.getAutosaveManager().onProjectLoaded(); // explicitly discard pending recovery
        quitSafetyDialogOpen_ = false;
        if (quitSafetyDialog_) quitSafetyDialog_->setVisible(false);
        juce::JUCEApplication::getInstance()->quit();
    };
    quitSafetyDialog_->callbacks.onSaveAndQuit = [this]
    {
        saveCurrentProject([this]
        {
            quitSafetyDialogOpen_ = false;
            if (quitSafetyDialog_) quitSafetyDialog_->setVisible(false);
            juce::JUCEApplication::getInstance()->quit();
        });
    };
   #endif
    addChildComponent(quitSafetyDialog_.get());

    // Add several demo tracks
    appCore_.getTrackManager().createTrack("Drums");
    appCore_.getTrackManager().createTrack("Bass");
    appCore_.getTrackManager().createTrack("Keys");

    // Menu bar
    menuBar_ = std::make_unique<DAW::DAWMenuBar>();
    // APEX phone gets its own 50-unit touch header instead of the desktop
    // File/Edit/... bar and Windows minimize/maximize/close controls.
    menuBar_->setPhoneMode(usesPhoneMixerPresentation());
    appendMainStartupTrace("ctor.menu-bar.created");
    menuBar_->setMenuAction("Track", "Add Audio Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackAddAudio);
    });
    menuBar_->setMenuAction("Track", "Add MIDI Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackAddMIDI);
    });
    menuBar_->setMenuAction("Track", "Duplicate Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackDuplicate);
    });
    menuBar_->setMenuAction("Track", "Delete Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackDeleteSelected);
    });
    menuBar_->setMenuAction("Track", "Arm Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackArmSelected);
    });
    menuBar_->setMenuAction("Track", "Monitor Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackMuteSelected); // Placeholder, should be monitor
    });
    menuBar_->setMenuAction("Track", "Mute Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackMuteSelected);
    });
    menuBar_->setMenuAction("Track", "Solo Track", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackSoloSelected);
    });
    menuBar_->setMenuAction("Track", "Track Color", [this]
    {
        // Placeholder for color picker
    });
    menuBar_->setMenuAction("Track", "Track Rename", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TrackRenameSelected);
    });
    menuBar_->setMenuAction("View", "Mixer", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleMixer);
    });
    menuBar_->setMenuAction("View", "Piano Roll", [this]
    {
        if (!DAW::BeatMakingFeaturePolicy::kPianoRollEnabled)
            return; // Historical binding retained; audio-first release.
        auto selectedId = appCore_.getState().selectedClipID.getValue().toString();
        if (selectedId.isNotEmpty())
        {
            if (auto* clip = appCore_.getClipManager().getClip(selectedId))
                if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(clip))
                    openPianoRollForClip(*midiClip);
        }
    });
    menuBar_->setMenuAction("View", "Track List", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleTrackList);
    });
    menuBar_->setMenuAction("View", "Full Screen", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleFullScreen);
    });
    menuBar_->setMenuAction("Edit", "Undo", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::EditUndo);
    });
    menuBar_->setMenuAction("Edit", "Redo", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::EditRedo);
    });
    const auto bindEdit = [this](const juce::String& label, DAW::ActionID id)
    {
        menuBar_->setMenuItemActionID("Edit", label, id);
        menuBar_->setMenuAction("Edit", label, [id] { DAW::ActionManager::getInstance().dispatch(id); });
    };
    bindEdit("Cut", DAW::ActionID::ClipCut);
    bindEdit("Copy", DAW::ActionID::ClipCopy);
    bindEdit("Paste", DAW::ActionID::ClipPaste);
    bindEdit("Deselect", DAW::ActionID::ClipDeselect);
    menuBar_->setMenuAction("Edit", "Duplicate", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ClipDuplicate);
    });
    menuBar_->setMenuAction("Edit", "Delete", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ClipDelete);
    });
    menuBar_->setMenuAction("Edit", "Select All", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::EditSelectAll);
    });
    menuBar_->setMenuAction("Clip", "Vocal Tune", [this]
    {
        openVocalTuneForSelectedClip();
    });
    menuBar_->setMenuAction("Edit", "History...", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleHistory);
    });
    menuBar_->setMenuAction("File", "Exit APEX", [this]
    {
       #if JUCE_IOS
        requestQuitFromWindowClose();
       #else
        if (requestQuitFromWindowClose())
            juce::JUCEApplication::getInstance()->quit();
       #endif
    });
    menuBar_->setMenuAction("File", "Notes", [this]
    {
        if (!songwriter_)
        {
            songwriter_ = std::make_unique<DAW::SongwriterNotepad>(appCore_.getProjectManager());
            songwriter_->onLyricsEdited = [this] { appCore_.markProjectDirty("songwriter_lyrics"); };
            const auto recording = [this]
            {
                return appCore_.getTransport().isRecording() || appCore_.getRecordingEngine().isRecording();
            };
            songwriter_->onHome = [recording]
            {
                if (!recording())
                    DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportJumpStart);
            };
            songwriter_->onPlay = [recording]
            {
                if (!recording())
                    DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportPlayStop);
            };
            songwriter_->onRecord = []
            {
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportRecord);
            };
            songwriter_->onStop = []
            {
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportStop);
            };
            songwriter_->bindTimeline([this, recording]
            {
                auto& transport = appCore_.getTransport();
                const double rate = appCore_.getCurrentSampleRate();
                return DAW::NotesRuler::Timeline {
                    rate > 0 ? double(transport.getPosition()) / rate : 0.0,
                    lastTimelineContentLengthSeconds_, transport.getTempo(),
                    transport.isPlaying(), recording()
                };
            }, [this, recording](double seconds)
            {
                const double rate = appCore_.getCurrentSampleRate();
                if (!recording() && rate > 0)
                    appCore_.getTransport().seekFromEditor(
                        static_cast<DAW::SamplePosition>(std::llround(seconds * rate)));
            });
            addChildComponent(*songwriter_);
        }
        auto area = getLocalBounds().reduced(8).withTrimmedTop(52).withTrimmedBottom(64);
        songwriter_->setPhonePresentation(usesPhoneMixerPresentation());
        songwriter_->restoreIfMinimized();
        if (usesPhoneMixerPresentation()) songwriter_->setBounds(mobileSafeBounds());
        else songwriter_->setBounds(area.removeFromTop(juce::jmin(350, area.getHeight()))
                                   .removeFromRight(juce::jmin(460, area.getWidth())));
        songwriter_->setVisible(true);
        songwriter_->toFront(false);
    });
    menuBar_->setMenuAction("File", "New Project", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectNew);
    });
    menuBar_->setMenuAction("File", "Open Project", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectOpen);
    });
    menuBar_->setMenuAction("File", "File Manager", [this] { showProjectBrowser(); });
    menuBar_->setMenuAction("File", "Save Project", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectSave);
    });
    menuBar_->setMenuAction("File", "Save As...", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectSaveAs);
    });
    menuBar_->setMenuAction("File", "Import Audio...", []
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ImportFiles);
    });
    menuBar_->setMenuAction("File", "Share Project...", [this] { beginProjectWrite(ProjectAction::share); });
    menuBar_->setMenuAction("File", "Save a Copy...", [this] { beginProjectWrite(ProjectAction::copy); });
    menuBar_->setMenuAction("File", "Export Audio / Stems...", [this]
    {
        showExportAudioDialog();
    });

    // Settings menu wiring
    linkAudio_.converter = DAW::LinkAudio::convert;
    addChildComponent(linkAudio_);
    linkAudio_.onAdd = [this](juce::URL url) { chooseLinkTrack(url); };
    menuBar_->setMenuAction("Settings", "Link Converter", [this] {
        linkAudio_.setVisible(true);
        linkAudio_.toFront(true);
    });
    menuBar_->setMenuAction("Settings", "Audio Device...", [this]
    {
        showAudioDevicePanel();
    });
    menuBar_->setMenuAction("Settings", "Graphics Quality...", [this]
    {
        const int current = DAW::graphics::selectedId();
        using Sheet = DAW::UI::ApexSelectionSheet;
        std::vector<Sheet::Choice> choices;
       #if JUCE_ANDROID || JUCE_IOS
        const auto automatic = juce::String("Auto (") + DAW::graphics::name(DAW::graphics::deviceDefault()) + ")";
       #if JUCE_ANDROID
        const auto model = DAW::graphics::deviceModel();
       #else
        const auto model = juce::SystemStats::getDeviceDescription();
       #endif
        choices.push_back({ DAW::graphics::autoId, automatic,
            model.isEmpty() ? juce::String("Device default") : model + " (device default)",
            false, true, current == DAW::graphics::autoId });
       #endif
        choices.push_back({DAW::graphics::liteId, "Lite", "Lightweight mixer and timeline, full audio quality",
                           false, true, current == DAW::graphics::liteId});
        choices.push_back({1, "Low", "Simple visuals, minimal animation", false, true, current == 1});
        choices.push_back({2, "Medium", "Reduced animation", false, true, current == 2});
        choices.push_back({3, "High", "Full detail", false, true, current == 3});
        juce::Component::SafePointer<MainComponent> safe(this);
        Sheet::show(*this, "Graphics Quality", std::move(choices),
            [safe](int id)
            {
                if (!safe || id < 1) return;
                if (id > DAW::graphics::autoId && id != DAW::graphics::liteId) return;
                const bool saved = DAW::graphics::applyPreference(id);
                if (safe->trackList_) safe->trackList_->graphicsQualityChanged();
                if (safe->mixerPanel_) safe->mixerPanel_->graphicsQualityChanged();
                if (safe->pluginSidePanel_) safe->pluginSidePanel_->repaint();
               #if JUCE_ANDROID
                __android_log_print(ANDROID_LOG_INFO, "APEX_PROFILE", "selected=%d effective=%s saved=%d",
                    DAW::graphics::selectedId(), DAW::graphics::name(DAW::graphics::quality()), int(saved));
               #endif
                safe->repaint();
                if (!saved)
                    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                        "Graphics Quality", "Applied for this session only. Could not save the preference.");
            }, current, false, true);
    });
    menuBar_->setMenuAction("Settings", "Control Room / Monitor...", [this]
    {
        bool vis = !controlRoomPanel_->isVisible();
        controlRoomPanel_->setVisible(vis);
        if (vis) { controlRoomPanel_->setBounds(getWidth()/2-180, 100, 360, 480); controlRoomPanel_->toFront(true); }
    });
    menuBar_->setMenuAction("Settings", "Interface: Standard", []
    {
        DAW::Theme::getInstance().depthMode = DAW::Theme::InterfaceDepthMode::Standard;
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::None); // trigger repaint
        if (auto* mc = dynamic_cast<juce::Component*>(
                juce::Desktop::getInstance().getComponent(0)))
            mc->repaint();
    });
    menuBar_->setMenuAction("Settings", "Interface: Immersive 3D", []
    {
        DAW::Theme::getInstance().depthMode = DAW::Theme::InterfaceDepthMode::Immersive3D;
        if (auto* mc = dynamic_cast<juce::Component*>(
                juce::Desktop::getInstance().getComponent(0)))
            mc->repaint();
    });
    menuBar_->setMenuAction("Settings", "Keyboard Shortcuts", [this]
    {
        if (!settingsPanel_) return;
        fitSettingsWindow();
        settingsPanel_->setVisible(true);
        settingsPanel_->toFront(false);
        settingsPanel_->showKeyboardShortcuts();
    });
    menuBar_->setMenuAction("Settings", "Preferences...", [this]
    {
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleSettings);
    });
    menuBar_->setMenuAction("Settings", "Tools: Show Zoom In / Out", [this]
    {
        if (transportBar_) transportBar_->setPhoneZoomButtonsVisible(true);
    });
    menuBar_->setMenuAction("Settings", "Tools: Hide Zoom In / Out", [this]
    {
        if (transportBar_) transportBar_->setPhoneZoomButtonsVisible(false);
    });
    // Directly accessible from Settings, not buried in the Preferences window.
    menuBar_->setMenuAction("Settings", "Right-click Menu: Radial Wheel", []
    {
        DAW::ApexContextMenuStyle::get().setMode(DAW::ApexContextMenuStyle::Mode::Radial);
    });
    menuBar_->setMenuAction("Settings", "Right-click Menu: Classic Windows", []
    {
        DAW::ApexContextMenuStyle::get().setMode(DAW::ApexContextMenuStyle::Mode::Classic);
    });
    menuBar_->setMenuAction("Settings", "Reset Project...", [this]
    {
        resetCurrentProjectToRawMix();
    });
    menuBar_->setMenuAction("Settings", "Upgrade Project...", [this]
    {
        juce::Component::SafePointer<MainComponent> safeThis(this);
        auto chooser = std::make_shared<juce::FileChooser>(
            "Select the project file to upgrade",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.dawproj");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis, chooser](const juce::FileChooser& fc)
            {
                if (auto* self = safeThis.getComponent())
                {
                    auto file = fc.getResult();
                    if (file.existsAsFile())
                        self->upgradeProjectFile(file);
                }
            });
    });
    menuBar_->setMenuAction("Settings", "Forensic Audit Log...", [this]
    {
        if (!forensicWindow_)
            forensicWindow_ = std::make_unique<DAW::ForensicAuditWindow>();
        forensicWindow_->setVisible(true);
        forensicWindow_->toFront(true);
    });

    // Assign ActionIDs for shortcut hints in menus
    menuBar_->setMenuItemActionID("File",  "New Project",       DAW::ActionID::ProjectNew);
    menuBar_->setMenuItemActionID("File",  "Open Project",      DAW::ActionID::ProjectOpen);
    menuBar_->setMenuItemActionID("File",  "Save Project",      DAW::ActionID::ProjectSave);
    menuBar_->setMenuItemActionID("File",  "Save As...",        DAW::ActionID::ProjectSaveAs);
    menuBar_->setMenuItemActionID("File",  "Import Audio...",   DAW::ActionID::ImportFiles);
    menuBar_->setMenuItemActionID("File",  "Export Audio / Stems...", DAW::ActionID::RenderExportMix);
    menuBar_->setMenuItemActionID("Edit",  "Undo",              DAW::ActionID::EditUndo);
    menuBar_->setMenuItemActionID("Edit",  "Redo",              DAW::ActionID::EditRedo);
    menuBar_->setMenuItemActionID("Edit",  "Select All",        DAW::ActionID::EditSelectAll);
    menuBar_->setMenuItemActionID("Edit",  "History...",        DAW::ActionID::ViewToggleHistory);
    menuBar_->setMenuItemActionID("Edit",  "Duplicate",         DAW::ActionID::ClipDuplicate);
    menuBar_->setMenuItemActionID("View",  "Mixer",             DAW::ActionID::ViewToggleMixer);
    menuBar_->setMenuItemActionID("View",  "Track List",        DAW::ActionID::ViewToggleTrackList);
    menuBar_->setMenuItemActionID("View",  "Full Screen",       DAW::ActionID::ViewToggleFullScreen);
    menuBar_->setMenuItemActionID("Track", "Add Audio Track",   DAW::ActionID::TrackAddAudio);
    menuBar_->setMenuItemActionID("Track", "Add MIDI Track",    DAW::ActionID::TrackAddMIDI);
    menuBar_->setMenuItemActionID("Track", "Add MIDI Track",    DAW::ActionID::TrackAddMIDI);
    menuBar_->setMenuItemActionID("Track", "Duplicate Track",   DAW::ActionID::TrackDuplicate);
    menuBar_->setMenuItemActionID("Track", "Delete Track",      DAW::ActionID::TrackDeleteSelected);
    menuBar_->setMenuItemActionID("Track", "Arm Track",         DAW::ActionID::TrackArmSelected);
    menuBar_->setMenuItemActionID("Track", "Mute Track",        DAW::ActionID::TrackMuteSelected);
    menuBar_->setMenuItemActionID("Track", "Solo Track",        DAW::ActionID::TrackSoloSelected);
    addAndMakeVisible(menuBar_.get());

    // Transport bar
    // Use the single authoritative click state from ApplicationCore.
    clickState_ = &appCore_.getClickState();
    transportBar_ = std::make_unique<DAW::TransportBar>(appCore_.getTransport(), clickState_);
   #if JUCE_ANDROID || JUCE_IOS
    transportBar_->setPhoneLayout(true);
   #endif
    appendMainStartupTrace("ctor.transport-bar.created");
    addAndMakeVisible(transportBar_.get());

    // Playhead clock: convert transport sample position to seconds at the
    // current device/project sample rate.
    transportBar_->sampleRateProvider = [this]() { return appCore_.getCurrentSampleRate(); };

    // Project Key: persist through ApplicationState (serialized with the project).
    appCore_.getState().onProjectKeyChanged = [safe = juce::Component::SafePointer<MainComponent>(this)](juce::String text) {
        if (!safe) return;
        if (safe->transportBar_) safe->transportBar_->setProjectKeyText(text);
        if (auto* tune = safe->appCore_.getVocalTuneIntegrationPtr()) tune->setProjectKey(text);
    };
    transportBar_->onProjectKeyChanged = [this](const juce::String& newKey)
    {
        appCore_.getState().projectKey.setValue(newKey);
        appCore_.markProjectDirty("Project key changed");
    };
    transportBar_->setProjectKeyText(appCore_.getState().projectKey.getValue().toString());
    if (auto* tune = appCore_.getVocalTuneIntegrationPtr())
        tune->setProjectKey(appCore_.getState().projectKey.getValue().toString());

    // Tempo changes must update MIDI clip timing so clips follow the musical grid.
    appCore_.getState().onTempoChanged = [this](double bpm)
    {
        const double sr = appCore_.getCurrentSampleRate();
        auto& cm = appCore_.getClipManager();
        for (auto* clip : cm.getAllClips())
        {
            if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(clip))
            {
                midiClip->setSampleRate(sr);
                midiClip->setTempo(bpm);
                midiClip->syncLengthFromModel();
                midiClip->notifyStateRestored();
            }
        }

        if (arrangement_)
        {
            arrangement_->requestClipRemirror();
        }
    };

    // Track list (headers on left)
    trackList_ = std::make_unique<DAW::TrackList>(appCore_.getTrackManager());
    appendMainStartupTrace("ctor.track-list.created");
    trackList_->onToggleHeaderWidth = [this]
    {
        phoneTrackHeadersFolded_ = !phoneTrackHeadersFolded_;
        resized();
    };
    trackList_->onWidthDrag = [this](int deltaX)
    {
        trackListW_ = juce::jlimit(kTrackListMin, kTrackListMax, trackListW_ + deltaX);
        resized();
    };
    trackList_->onRowHeightChanged = [this](const DAW::TrackID& id, int travel, bool begin)
    {
        if (arrangement_ && arrangement_->getCore())
            arrangement_->getCore()->resizeTrackLanes(id, begin ? getSelectedTrackIdsInProjectOrder()
                                                               : std::vector<DAW::TrackID>{}, travel, begin);
    };
    trackList_->onTrackSelected = [this](const DAW::TrackID& id)
    {
        handleTrackSelection(id, {});
    };

    trackList_->multipleSelectActive = [this]
    {
        return arrangement_ && arrangement_->getCore()
            && arrangement_->getCore()->getToolState().getActiveTool() == ArrangementEditor::EditorTool::MultiSelect;
    };
    trackList_->onTrackSelectedWithModifiers = [this](const DAW::TrackID& id, const juce::ModifierKeys& mods)
    {
        handleTrackSelection(id, mods);
    };
    trackList_->onOpenPianoRollRequested = [this](const DAW::TrackID& id)
    {
        for (auto* clip : appCore_.getClipManager().getClipsOnTrack(id))
        {
            if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(clip))
            {
                openPianoRollForClip(*midiClip);
                return;
            }
        }
    };
    // One-click WAV selector in TrackRow. All lanes share the existing track
    // plugins/fader/routing; only clip playlist membership changes.
    trackList_->onOpenPlaylistViewRequested = [this](const DAW::TrackID& trackId)
    {
        if (!playlistPanel_ || !arrangement_) return;
        // A Pro Tools-style unfolded take view lives UNDER its parent track
        // in the SAME scrolling arranger, not a detached floating panel.
        playlistPanel_->showForTrack(trackId, appCore_.getCurrentSampleRate());
        arrangement_->setInlinePlaylistPanel(playlistPanel_.get(), trackId);
        resized();
        syncPlaylistTimeline();
    };
    trackList_->onShowWaveformViewRequested = [this](const DAW::TrackID&)
    {
        // Waveform is a view switch, not a playlist mutation. Switching back
        // closes the take-lane workspace without altering takes or audio.
        if (arrangement_)
            arrangement_->setInlinePlaylistPanel(nullptr, {});
        if (playlistPanel_) playlistPanel_->setVisible(false);
        if (arrangement_) arrangement_->requestClipRemirror();
        resized();
    };
    trackList_->onCreatePlaylistRequested = [this](const DAW::TrackID& trackId, bool duplicate)
    {
        if (!playlistPanel_ || !arrangement_) return;
        if (activeExportLifecycleGeneration_ != 0
            || appCore_.getRecordingEngine().isRecording()
            || appCore_.getTransport().isRecording())
            return;
        playlistPanel_->createForTrack(trackId, duplicate, appCore_.getCurrentSampleRate());
        arrangement_->setInlinePlaylistPanel(playlistPanel_.get(), trackId);
        resized();
        syncPlaylistTimeline();
    };
    trackList_->onRenamePlaylistCheckedRequested = [this](const DAW::TrackID& track,
        const juce::String& lane, const juce::String& name)
    {
        return activeExportLifecycleGeneration_ == 0
            && !appCore_.getRecordingEngine().isRecording()
            && !appCore_.getTransport().isRecording()
            && arrangement_ && arrangement_->editPlaylistChecked(track,{lane},name);
    };
    trackList_->onGetAutoLoopPlaylistsRequested = [this]
    {
        return appCore_.getRecordingEngine().getAutoLoopPlaylists();
    };
    trackList_->onSetAutoLoopPlaylistsRequested = [this](bool enabled)
    {
        if (!appCore_.getRecordingEngine().isRecording())
            appCore_.getRecordingEngine().setAutoLoopPlaylists(enabled);
    };
    trackList_->onGetAutoPlaylistsRequested = [this]
    {
        return appCore_.getRecordingEngine().getAutoPlaylistsEnabled();
    };
    trackList_->onSetAutoPlaylistsRequested = [this](bool enabled)
    {
        auto& recorder = appCore_.getRecordingEngine();
        if (recorder.isRecording() || appCore_.getTransport().isRecording())
            return;
        recorder.setAutoPlaylistsEnabled(enabled);
        if (arrangement_) arrangement_->refreshAutoPlaylistButton();
    };
    trackList_->onGetAutoTakePlaylistsRequested = [this]
    {
        return appCore_.getRecordingEngine().getAutoTakePlaylists();
    };
    trackList_->onSetAutoTakePlaylistsRequested = [this](bool enabled)
    {
        if (!appCore_.getRecordingEngine().isRecording())
            appCore_.getRecordingEngine().setAutoTakePlaylists(enabled);
    };
    trackList_->onCanModifyPlaylistsRequested = [this]
    {
        return activeExportLifecycleGeneration_ == 0
            && !appCore_.getRecordingEngine().isRecording()
            && !appCore_.getTransport().isRecording();
    };
    trackList_->onCanEditPlaylistStructureRequested = [this]
    {
        return activeExportLifecycleGeneration_ == 0
            && !appCore_.getRecordingEngine().isRecording()
            && !appCore_.getTransport().isRecording()
            && !appCore_.getTransport().isPlaying();
    };
    trackList_->onPlaylistActionRejectedRequested = [](const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,"Playlists",message);
    };
    trackList_->onPlaylistStateChangedRequested = [this](const DAW::TrackID&)
    {
        DAW::TrackPlaylistCompCore::publishPlaybackVisibility(
            appCore_.getTrackManager(), appCore_.getClipManager());
        if (arrangement_) arrangement_->requestClipRemirror();
        appCore_.getProjectManager().markDirty();
        if (trackList_) trackList_->repaint();
    };
    trackList_->onIsBatchPlaylistSelectedRequested = [this](const DAW::TrackID& track,const juce::String& lane)
    {
        return playlistPanel_ && playlistPanel_->isBatchSelected(track,lane);
    };
    trackList_->onOpenPlaylistTakeMenuRequested = [this](const DAW::TrackID& track,const juce::String& lane,juce::Point<int> point)
    {
        if(playlistPanel_) playlistPanel_->openMenuFromTrackHeader(track,lane,point);
    };
    trackList_->onSelectPlaylistTakeRequested = [this](const DAW::TrackID& track,const juce::String& lane,juce::ModifierKeys mods)
    {
        if(playlistPanel_) playlistPanel_->selectFromTrackHeader(track,lane,mods);
    };
    trackList_->onCanPromotePlaylistTakeRequested =
        [this](const DAW::TrackID& trackId, const juce::String& laneId)
    {
        return arrangement_ && arrangement_->isInlinePlaylistPanelActive()
            && playlistPanel_
            && playlistPanel_->canPromoteForLane(trackId, laneId);
    };
    trackList_->onPromotePlaylistTakeRequested =
        [this](const DAW::TrackID& trackId, const juce::String& laneId)
    {
        if (arrangement_ && arrangement_->isInlinePlaylistPanelActive()
            && playlistPanel_)
            playlistPanel_->promoteFromTrackHeader(trackId, laneId);
    };
    trackList_->onOpenInputTrimRequested = [this](const DAW::TrackID& id)
    {
        if (inputTrimPanelManager_)
            if (auto* track = appCore_.getTrackManager().getTrack(id))
            {
                auto* panel = inputTrimPanelManager_->showForTrack(*track);
                if (panel && bubbleTaskbar_)
                {
                    auto windowId = "inputtrim_" + id;
                    auto trackLabel = track->getName();
                    
                    panel->onMinimizedExternal = [this, windowId, trackLabel, id]()
                    {
                        if (bubbleTaskbar_)
                        {
                            bubbleTaskbar_->registerWindow(windowId, "Input Trim", "Panels",
                                [this, id]()
                                {
                                    if (inputTrimPanelManager_)
                                        if (auto* t = appCore_.getTrackManager().getTrack(id))
                                            if (auto* p = inputTrimPanelManager_->showForTrack(*t))
                                                p->restoreFromTaskbar();
                                    if (bubbleTaskbar_)
                                        bubbleTaskbar_->setWindowMinimized("inputtrim_" + id, false);
                                },
                                [this, id]()
                                {
                                    if (inputTrimPanelManager_)
                                        inputTrimPanelManager_->closeForTrack(id);
                                    if (bubbleTaskbar_)
                                        bubbleTaskbar_->unregisterWindow("inputtrim_" + id);
                                },
                                id, "Input Trim", "Track: " + trackLabel);
                            bubbleTaskbar_->setWindowMinimized(windowId, true);
                        }
                    };
                    
                    panel->onClosedExternal = [this, windowId]()
                    {
                        if (bubbleTaskbar_)
                            bubbleTaskbar_->unregisterWindow(windowId);
                    };
                }
            }
    };
    trackList_->onGetHardwareInputNamesRequested = [this]() -> juce::StringArray
    {
        juce::StringArray names;
        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            const auto allNames  = device->getInputChannelNames();
            const auto activeIns = device->getActiveInputChannels();
            for (int ch = 0; ch < allNames.size(); ++ch)
                if (activeIns[ch])
                    names.add(allNames[ch]);
        }
        return names;
    };
    trackList_->onSetColorRequested = [this](const DAW::TrackID& id, juce::Colour colour)
    {
        auto& tm = appCore_.getTrackManager();
        if (multiSelection_.hasMultiple(DAW::SelectionKind::Track)
            && multiSelection_.contains(DAW::SelectionTarget::track(id)))
        {
            DAW::SelectionBulkActionCore::applyColorToSelectedTracks(multiSelection_, tm, colour);
        }
        else
        {
            if (auto* track = tm.getTrack(id))
                track->setColor(colour);
        }
        if (mixerPanel_) mixerPanel_->repaint();
        if (trackList_) trackList_->repaint();
    };

    // Multi-selection query / bulk action callbacks for track row context menu
    trackList_->onGetIsMultiSelectedCallback = [this](const DAW::TrackID& id) -> bool
    {
        return multiSelection_.hasMultiple(DAW::SelectionKind::Track)
            && multiSelection_.contains(DAW::SelectionTarget::track(id));
    };

    trackList_->onMultiRenameCallback = [this](const DAW::TrackID& /*id*/)
    {
        // Show a floating text input asking for the base name, then apply numbered rename
        auto* alertWin = new juce::AlertWindow("Rename Selected Tracks",
            "Enter base name. Tracks will be numbered: Name 1, Name 2, ...",
            juce::MessageBoxIconType::QuestionIcon);
        alertWin->addTextEditor("name", "", "Base name:");
        alertWin->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
        alertWin->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));

        juce::Component::SafePointer<MainComponent> safeThis(this);
        alertWin->enterModalState(true, juce::ModalCallbackFunction::create(
            [safeThis, alertWin](int result)
            {
                if (result == 1 && safeThis)
                {
                    auto baseName = alertWin->getTextEditorContents("name").trim();
                    if (baseName.isNotEmpty())
                    {
                        auto& tm = safeThis->appCore_.getTrackManager();
                        DAW::SelectionBulkActionCore::applyNumberedRenameToSelectedTracks(
                            safeThis->multiSelection_, tm, baseName);
                    }
                }
                delete alertWin;
            }), true);
    };

    trackList_->onMultiDeleteCallback = [this](const DAW::TrackID& /*id*/)
    {
        auto& tm = appCore_.getTrackManager();
        std::vector<DAW::TrackID> toDelete;
        for (const auto& id : getSelectedTrackIdsInProjectOrder())
            if (tm.canDeleteTrack(id))
                toDelete.push_back(id);
        if (toDelete.empty()) return;

        juce::Component::SafePointer<MainComponent> safeThis(this);
        auto options = juce::MessageBoxOptions()
            .withIconType(juce::MessageBoxIconType::WarningIcon)
            .withTitle("Delete Selected Tracks")
            .withMessage("Delete " + juce::String(toDelete.size()) + " selected tracks?")
            .withButton("Delete").withButton("Cancel").withAssociatedComponent(this);
        juce::AlertWindow::showAsync(options, [safeThis, toDelete, session = projectSession_](int result)
        {
            if (result != 1 || !safeThis || safeThis->projectSession_ != session) return;
            safeThis->deleteTracksAsOneTopologyTransaction(toDelete);
        });
    };
    trackList_->onMultiMuteCallback = [this](const DAW::TrackID& id)
    {
        auto& tm = appCore_.getTrackManager();
        bool newMuted = true;
        if (auto* tr = tm.getTrack(id)) newMuted = !tr->isMuted();
        DAW::SelectionBulkActionCore::applyMuteToSelectedTracks(multiSelection_, tm, newMuted);
    };

    trackList_->onMultiSoloCallback = [this](const DAW::TrackID& id)
    {
        auto& tm = appCore_.getTrackManager();
        bool newSoloed = true;
        if (auto* tr = tm.getTrack(id)) newSoloed = !tr->isSoloed();
        DAW::SelectionBulkActionCore::applySoloToSelectedTracks(multiSelection_, tm, newSoloed);
    };

    trackList_->onMultiArmCallback = [this](const DAW::TrackID& id)
    {
        auto& tm = appCore_.getTrackManager();
        bool newArmed = true;
        if (auto* tr = tm.getTrack(id)) newArmed = !tr->isArmed();
        DAW::SelectionBulkActionCore::applyArmToSelectedTracks(multiSelection_, tm, newArmed);
    };

    trackList_->onMultiColorCallback = [this](const DAW::TrackID& id)
    {
        auto& tm = appCore_.getTrackManager();
        auto* primaryTrack = tm.getTrack(id);
        if (!primaryTrack) return;
        juce::Component::SafePointer<MainComponent> safeThis(this);
        DAW::TrackColorPalette::showWithCallback(*primaryTrack, *trackList_,
            trackList_->getScreenBounds().withWidth(8),
            [safeThis](juce::Colour colour)
            {
                if (!safeThis) return;
                DAW::SelectionBulkActionCore::applyColorToSelectedTracks(
                    safeThis->multiSelection_, safeThis->appCore_.getTrackManager(), colour);
                if (safeThis->mixerPanel_) safeThis->mixerPanel_->repaint();
                if (safeThis->trackList_)  safeThis->trackList_->repaint();
            });
    };
    trackList_->onDeleteTrackRequested = [this](const DAW::TrackID& id)
    {
        deleteTracksAsOneTopologyTransaction({ id });
    };
    trackList_->onDuplicateTrackRequested = [this](const DAW::TrackID& id)
    {
        requestDuplicateTrack(id);
    };
    trackList_->onToggleMuteRequested = [this](const DAW::TrackID& id)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Muted,
                track->isMuted(), !track->isMuted(), "Toggle Track Mute"));
    };
    trackList_->onToggleSoloRequested = [this](const DAW::TrackID& id)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Soloed,
                track->isSoloed(), !track->isSoloed(), "Toggle Track Solo"));
    };
    trackList_->onToggleArmRequested = [this](const DAW::TrackID& id)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Armed,
                track->isArmed(), !track->isArmed(), "Toggle Track Arm"));
    };
    trackList_->onSetMonitoringRequested = [this](const DAW::TrackID& id, bool enabled)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Monitoring,
                track->isMonitoring(), enabled, enabled ? "Enable Monitoring" : "Disable Monitoring"));
    };
    trackList_->onRenameTrackRequested = [this](const DAW::TrackID& id, const juce::String& name)
    {
        auto& tm = appCore_.getTrackManager();
        if (auto* track = tm.getTrack(id))
        {
            auto trimmed = name.trim();
            if (trimmed.isNotEmpty() && trimmed != track->getName())
                DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                    tm, id, DAW::TrackPropertyChangeCommand::Property::Name,
                    track->getName(), trimmed, "Rename Track"));
        }
    };
    trackList_->onAutomationMuteChanged = [this](const DAW::TrackID& id, bool muted)
    {
        auto& mgr = appCore_.getAutomationManager();
        bool changed = false;
        for (const auto& lane : mgr.getLanes())
        {
            if (lane.trackId == id)
            {
                mgr.setLaneEnabled(id, lane.parameterId, !muted);
                changed = true;
            }
        }

        if (!changed)
            mgr.setLaneEnabled(id, DAW::AutomationLaneCore::trackVolumeParameterId, !muted);

        if (arrangement_)
            arrangement_->repaint();
    };
    trackList_->onAutomationTargetMuteChanged = [this](const DAW::TrackID& id, const juce::String& paramId, bool muted)
    {
        appCore_.getAutomationManager().setLaneEnabled(id, paramId, !muted);
        if (arrangement_)
            arrangement_->repaint();
    };
    trackList_->onAutomationTargetSoloRequested = [this](const DAW::TrackID& id, const juce::String& paramId)
    {
        auto& mgr = appCore_.getAutomationManager();
        juce::StringArray parameterIds;
        for (const auto& lane : mgr.getLanes())
            if (lane.trackId == id && !parameterIds.contains(lane.parameterId))
                parameterIds.add(lane.parameterId);

        if (!parameterIds.contains(paramId))
            parameterIds.add(paramId);

        for (const auto& parameterId : parameterIds)
            mgr.setLaneEnabled(id, parameterId, parameterId == paramId);

        if (auto* track = appCore_.getTrackManager().getTrack(id))
            track->setAutomationMuted(false);

        if (arrangement_)
            arrangement_->repaint();
    };
    trackList_->onAutomationClearRequested = [this](const DAW::TrackID& id)
    {
        auto& mgr = appCore_.getAutomationManager();
        juce::StringArray parameterIds;
        for (const auto& lane : mgr.getLanes())
            if (lane.trackId == id && !parameterIds.contains(lane.parameterId))
                parameterIds.add(lane.parameterId);

        if (parameterIds.isEmpty())
            parameterIds.add(DAW::AutomationLaneCore::trackVolumeParameterId);

        for (const auto& parameterId : parameterIds)
            mgr.clearLane(id, parameterId);

        auto& apexRegistry = apex::automation::AutomationParameterKeyRegistry::getInstance();
        auto& apexLanes = apex::automation::AutomationLaneStore::getInstance();
        apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackVolumeKey(id)));
        apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackPanKey(id)));
        apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackMuteKey(id)));
        apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackSoloKey(id)));
        apexLanes.removeLanesWithKeyPrefix("track." + id + ".send.");
        apexLanes.removeLanesWithKeyPrefix("plugin." + id + ".");

        if (auto* track = appCore_.getTrackManager().getTrack(id))
            track->setAutomationMuted(false);

        if (arrangement_)
            arrangement_->repaint();
    };
    trackList_->onAutomationTargetClearRequested = [this](const DAW::TrackID& id, const juce::String& paramId)
    {
        appCore_.getAutomationManager().clearLane(id, paramId);

        auto& apexRegistry = apex::automation::AutomationParameterKeyRegistry::getInstance();
        auto& apexLanes = apex::automation::AutomationLaneStore::getInstance();
        if (paramId.startsWith("track." + id + ".") || paramId.startsWith("plugin." + id + "."))
            apexLanes.removeLane(apexRegistry.findID(paramId));
        else if (paramId == DAW::AutomationLaneCore::trackVolumeParameterId)
            apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackVolumeKey(id)));
        else if (paramId == DAW::AutomationLaneCore::trackPanParameterId)
            apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackPanKey(id)));
        else if (paramId == "track.mute")
            apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackMuteKey(id)));
        else if (paramId == "track.solo")
            apexLanes.removeLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackSoloKey(id)));

        if (arrangement_)
            arrangement_->repaint();
    };
    trackList_->onCreateSequenceRequested = [this](const DAW::TrackID& trackId,
                                                    const juce::String& paramId)
    {
        using namespace APEX::AutomationSeq;

        juce::Component::SafePointer<MainComponent> safeThis(this);
        const double sr  = appCore_.getCurrentSampleRate();
        auto applySequence = [safeThis, sr](const DAW::TrackID& targetTrackId,
                                            const juce::String& targetParamId,
                                            const GeneratedCurve& curve,
                                            const SequenceParams& params,
                                            bool closeWindow)
        {
            if (!safeThis)
                return;

            const double bpm = static_cast<double>(safeThis->appCore_.getState().tempo.getValue());
            const double safeBpm = (bpm > 0.0) ? bpm : 120.0;
            const double samplesPerBeat = sr * (60.0 / safeBpm);
            const double totalSamples = samplesPerBeat * 4.0 * juce::jmax(1.0f, params.patternBars);

            auto& mgr = safeThis->appCore_.getAutomationManager();
            mgr.clearLane(targetTrackId, targetParamId);
            auto& lane = mgr.getOrCreateLane(targetTrackId, targetParamId);
            lane.setVisible(true);
            lane.setDefaultValue(sequenceValueToAutomationValue(targetParamId, 0.5f));

            constexpr float kThreshold = 0.005f;
            float lastEmitted = -999.0f;
            const int N = static_cast<int>(curve.samples.size());

            for (int i = 0; i < N; ++i)
            {
                const float normalised = curve.samples[i];
                if (std::abs(normalised - lastEmitted) >= kThreshold
                    || i == 0 || i == N - 1)
                {
                    const int64_t tSamp = static_cast<int64_t>(
                        std::round((i / static_cast<double>(N - 1))
                                   * totalSamples));
                    mgr.addOrReplacePoint(targetTrackId, targetParamId,
                                          tSamp, sequenceValueToAutomationValue(targetParamId, normalised),
                                          /*deferPublish=*/true);
                    lastEmitted = normalised;
                }
            }

            mgr.publishSnapshot();
            if (safeThis->arrangement_)
                safeThis->arrangement_->repaint();
            if (closeWindow)
                safeThis->createSequenceWindow_ = nullptr;
        };

        auto* dlgComp = new AutomationSequenceDialogComponent(
            [applySequence, trackId, paramId]
            (const GeneratedCurve& curve, const SequenceParams& params)
            {
                applySequence(trackId, paramId, curve, params, true);
            },
            [applySequence, trackId, paramId]
            (const GeneratedCurve& curve, const SequenceParams& params)
            {
                applySequence(trackId, paramId, curve, params, false);
            },
            [safeThis, applySequence, paramId]
            (const GeneratedCurve& curve, const SequenceParams& params)
            {
                if (!safeThis)
                    return;

                const auto& tracks = safeThis->appCore_.getTrackManager().getAllTracks();
                for (auto* track : tracks)
                    if (track != nullptr && !track->isMaster())
                        applySequence(track->getID(), paramId, curve, params, false);
            },
            [safeThis]
            {
                if (safeThis)
                    safeThis->createSequenceWindow_ = nullptr;
            }
        );

       #if JUCE_ANDROID || JUCE_IOS
        dlgComp->setSize(juce::jmax(240, getWidth() - 16), juce::jmax(240, getHeight() - 64));
       #endif
        juce::DialogWindow::LaunchOptions opts;
        opts.content.setOwned(dlgComp);
        opts.dialogTitle            = "";
        opts.dialogBackgroundColour = juce::Colour(0xFF18121A);
        opts.useNativeTitleBar      = false;
        opts.resizable              = false;
        opts.componentToCentreAround = this;
        createSequenceWindow_ = opts.launchAsync();
    };
    trackList_->hasAutomationData = [this](const DAW::TrackID& id)
    {
        const auto* track = appCore_.getTrackManager().getTrack(id);
        const auto activeParam = track != nullptr && track->getActiveAutomationParameterId().isNotEmpty()
            ? track->getActiveAutomationParameterId()
            : juce::String(DAW::AutomationLaneCore::trackVolumeParameterId);

        if (auto* lane = appCore_.getAutomationManager().findLane(id, activeParam))
            if (!lane->points.empty())
                return true;

        auto& apexRegistry = apex::automation::AutomationParameterKeyRegistry::getInstance();
        auto hasApexLane = [](apex::automation::ParameterID pid)
        {
            if (pid == apex::automation::kInvalidParameterID)
                return false;
            auto lane = apex::automation::AutomationLaneStore::getInstance().findLane(pid);
            if (lane == nullptr)
                return false;
            auto snap = lane->getSnapshot();
            return snap != nullptr && !snap->empty();
        };

        if (activeParam.startsWith("track." + id + ".") || activeParam.startsWith("plugin." + id + "."))
        {
            if (hasApexLane(apexRegistry.findID(activeParam)))
                return true;
        }
        else if (activeParam == DAW::AutomationLaneCore::trackVolumeParameterId)
        {
            if (hasApexLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackVolumeKey(id))))
                return true;
        }
        else if (activeParam == DAW::AutomationLaneCore::trackPanParameterId)
        {
            if (hasApexLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackPanKey(id))))
                return true;
        }

        if (activeParam != DAW::AutomationLaneCore::trackVolumeParameterId)
            if (auto* lane = appCore_.getAutomationManager().findLane(id, DAW::AutomationLaneCore::trackVolumeParameterId))
                return !lane->points.empty();

        if (activeParam != DAW::AutomationLaneCore::trackVolumeParameterId)
            if (hasApexLane(apexRegistry.findID(apex::automation::AutomationParameterKeyRegistry::trackVolumeKey(id))))
                return true;

        return false;
    };
    trackList_->onGetAudioClipsOnTrack = [this](const DAW::TrackID& id) -> juce::Array<DAW::Clip*>
    {
        juce::Array<DAW::Clip*> result;
        for (auto* clip : appCore_.getClipManager().getClipsOnTrack(id))
            if (clip != nullptr && clip->getType() == DAW::ClipType::Audio)
                result.add(clip);
        return result;
    };
    trackList_->onGetRoutingGraph = [this]() -> DAW::RoutingGraph*
    {
        return &appCore_.getRoutingGraph();
    };
    trackList_->onAutomationLaneStateChanged = [this](const DAW::TrackID&)
    {
        if (arrangement_)
            arrangement_->requestAutomationSync();
    };
    trackList_->onPluginDropReceived = [this](const DAW::TrackID& srcTrack, int srcSlot,
                                               const DAW::TrackID& destTrack)
    {
        if (copyPluginBetweenTracks(srcTrack, srcSlot, destTrack))
            DBG("[MainComponent] Cross-track plugin copy via timeline row: src=" + srcTrack
                + " slot=" + juce::String(srcSlot) + " -> dest=" + destTrack);
    };

    // Timeline folder-drop: dragging a track row onto another row either
    // creates a new FolderBus (drop on regular track) or adopts into the
    // existing FolderBus (drop on folder-bus row). Mirrors mixer behaviour.
    trackList_->onFolderDropRequested = [this](const DAW::TrackID& draggedId,
                                                const DAW::TrackID& targetId)
    {
        handleFolderDropRequest(draggedId, targetId);
    };
    // Authoritative folder-topology lookups for the drop-target resolver so
    // dropping on a visible child of an open folder adopts into that folder
    // even when Track::parentTrackID_ is empty/stale.
    trackList_->onGetParentFolderBus = [this](const DAW::TrackID& id) -> DAW::TrackID
    {
        return appCore_.getFolderBus().getParentFolderBus(id);
    };
    trackList_->onIsFolderBus = [this](const DAW::TrackID& id) -> bool
    {
        return appCore_.getFolderBus().isFolderBus(id);
    };
    trackList_->onFolderCollapseChanged = [this](const DAW::TrackID& folderTrackId, bool expanded)
    {
        setFolderCollapsed(folderTrackId, !expanded);
    };
    trackList_->onTrackReorderRequested = [this](const DAW::TrackID& trackId, int targetIndex)
    {
        moveTracksWithFolderAwareness({ trackId }, targetIndex);
    };

    // Multi-track reorder: the whole selection moves as one block in a single
    // undo step. Routing is keyed by stable TrackID, so cables follow the
    // reorder automatically.
    trackList_->onGetMultiSelectedTrackIds = [this]() -> std::vector<DAW::TrackID>
    {
        return getSelectedTrackIdsInProjectOrder();
    };
    trackList_->onMultiTrackReorderRequested = [this](const std::vector<DAW::TrackID>& selectedIds, int targetIndex)
    {
        moveTracksWithFolderAwareness(selectedIds, targetIndex);
    };
    trackList_->onReorderAutoScroll = [this](int deltaY) -> bool
    {
        if (timelineViewport_ == nullptr)
            return false;

        auto* viewed = timelineViewport_->getViewedComponent();
        if (viewed == nullptr)
            return false;

        const auto current = timelineViewport_->getViewPosition();
        const int maxY = juce::jmax(0, viewed->getHeight() - timelineViewport_->getViewHeight());
        const int nextY = juce::jlimit(0, maxY, current.y + deltaY);
        if (nextY == current.y)
            return false;

        timelineViewport_->setViewPosition(current.x, nextY);
        if (trackList_ != nullptr)
            trackList_->setScrollOffset(nextY);
        return true;
    };

    // ── Quick Send mode ──────────────────────────────────────────────────
    trackList_->onQuickSendToggleRequested = [this](DAW::TrackRow* row)
    {
        if (row == nullptr) return;
        toggleQuickSendMode(row->getTrackID());
    };
    // Left-click toggles send (create if missing, remove if exists)
    trackList_->onQuickSendToggleSend = [this](DAW::TrackRow* row)
    {
        if (row == nullptr) return;
        const auto source = quickSendMode_.getSourceTrackId();
        if (source.isNotEmpty() && row->getTrackID() != source)
        {
            // Use the Quick Send source explicitly — never sourceSync, which
            // the row click already re-synced to the clicked track (via
            // onTrackSelected → bgV2.onTrackSelected). Otherwise hasSendTo()
            // queries the wrong source and the second click never removes.
            if (appCore_.getBubblegumV2().hasSendFromTo(source, row->getTrackID()))
                quickSendDeleteSendTo(row->getTrackID());
            else
                quickSendCreateSend(row->getTrackID());
        }
    };
    // Right-click toggles sidechain (create if missing, remove if exists)
    trackList_->onQuickSendToggleSidechain = [this](DAW::TrackRow* row)
    {
        if (row == nullptr) return;
        const auto source = quickSendMode_.getSourceTrackId();
        if (source.isNotEmpty() && row->getTrackID() != source)
        {
            auto& bgV2 = appCore_.getBubblegumV2();
            if (bgV2.hasSidechainFromTo(source, row->getTrackID()))
                bgV2.removeSidechainFrom(source, row->getTrackID());
            else
                bgV2.handleSidechainTapFrom(source, row->getTrackID());
            refreshBubblegumFeedback();
            updateQuickSendUI();
            cableOverlay_.notifyMotionFinished();
        }
    };
    trackList_->onQuickSendExitRequested = [this]
    {
        exitQuickSendMode();
    };
    trackList_->onPreFaderToggleRequested = [this](const DAW::TrackID& id)
    {
        handlePreFaderTogglePressed(id);
    };

    // NOTE: the floating Quick Send popup was removed by design — the gold
    // aura on the source row is the only Quick Send hint. Send level editing
    // lives in the destination-track cable anchor (wet/dry knob) and in the
    // Bubblegum send panel (BubblegumV2PanelUI), both kept in sync through
    // BubblegumV2System::setSendLevelFrom.

    trackList_->onQuickAddTrackRequested = [this]
    {
        // The visible TRACKS "+" opens the Quick Track Builder — it must NOT
        // create a generic "Audio N" track anymore.
        openQuickWorkflow(DAW::QuickWorkflowTab::QuickTrack,
                          trackList_->getQuickAddButtonScreenBounds());
    };

    // Floating window chrome wrapping the track list
    trackListWindow_ = std::make_unique<DAW::TrackListWindow>(*trackList_);
    trackListWindow_->setEmbedded(true); // No chrome when docked in the main layout
    trackListWindow_->onCloseClicked = [this]
    {
        trackListW_ = 0;
        trackListWindow_->setVisible(false);
        resized();
    };
    addAndMakeVisible(trackListWindow_.get());

    // NOTE: the floating Quick Send popup was removed by design — only the
    // gold source aura remains.

    auto timelineViewport = std::make_unique<TimelineViewport>("timelineViewport");

    // Arrangement view (main timeline)
    arrangement_ = std::make_unique<DAW::ArrangementView>(
        appCore_.getTrackManager(),
        appCore_.getClipManager(),
        appCore_.getState(),
        appCore_.getMarkerManager(),
         appCore_.getTransport(),
         &appCore_.getAudioFileManager(),
         &appCore_.getAutomationManager(),
         &appCore_.getClipRegionPluginCore(),
         &appCore_.getPluginScanner().getFormatManager());

    arrangement_->getCore()->hasMultipleSelectedTracks = [this]
    {
        return multiSelection_.hasMultiple(DAW::SelectionKind::Track);
    };

    playlistPanel_ = std::make_unique<DAW::TrackPlaylistPanel>(
        appCore_.getTrackManager(), appCore_.getClipManager(),
        appCore_.getAudioFileManager());
    playlistPanel_->canModify = [this]
    {
        return activeExportLifecycleGeneration_ == 0
            && !appCore_.getRecordingEngine().isRecording()
            && !appCore_.getTransport().isRecording();
    };
    playlistPanel_->canEditStructure = [this]
    {
        return activeExportLifecycleGeneration_ == 0
            && !appCore_.getRecordingEngine().isRecording()
            && !appCore_.getTransport().isPlaying()
            && !appCore_.getTransport().isRecording();
    };
    playlistPanel_->onRevealTake = [this](int top,int height)
    {
        if (!timelineViewport_ || !arrangement_ || !playlistPanel_) return;
        const auto bounds=arrangement_->getLocalArea(playlistPanel_.get(),juce::Rectangle<int>{0,top,1,height});
        const auto position=timelineViewport_->getViewPosition();
        const int available=timelineViewport_->getViewHeight();
        // Leave the pinned ruler/transport strip clear when revealing a take.
        const int pinned=80;
        int y=position.y;
        if (bounds.getY()<y+pinned) y=bounds.getY()-pinned;
        else if (bounds.getBottom()>y+available) y=bounds.getBottom()-available;
        y=juce::jlimit(0,juce::jmax(0,arrangement_->getHeight()-available),y);
        timelineViewport_->setViewPosition(position.x,y);
        if (trackList_) trackList_->setScrollOffset(y);
    };
    playlistPanel_->onEditChecked = [this](const DAW::TrackID& track,const juce::StringArray& lanes,const juce::String& renameTo)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_ && arrangement_->editPlaylistChecked(track,lanes,renameTo);
    };
    playlistPanel_->onCreateChecked = [this](const DAW::TrackID& track,const juce::String& source)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_ && arrangement_->createPlaylistChecked(track,source);
    };
    playlistPanel_->onPromoteChecked = [this](const DAW::TrackID& track,
        const juce::String& source,const juce::String& target,int64_t begin,int64_t end)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_ && arrangement_->promotePlaylistRangeChecked(track,source,target,begin,end);
    };
    playlistPanel_->onSplitChecked = [this](const DAW::TrackID& track,
        const juce::String& lane,int64_t cursor)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_
            && arrangement_->splitAlternatePlaylistClipChecked(track,lane,cursor);
    };
    playlistPanel_->onSnapTimelineMove = [this](int64_t original,int64_t requested)->int64_t
    {
        return arrangement_ ? arrangement_->snapPlaylistMoveDestination(original,requested) : -1;
    };
    playlistPanel_->onTimelineMoveChecked = [this](const DAW::TrackID& track,
        const juce::String& lane,const DAW::ClipID& id,int64_t from,int64_t to)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_
            && arrangement_->moveAlternatePlaylistClipChecked(track,lane,id,from,to);
    };
    playlistPanel_->onCrossLaneMoveChecked = [this](const DAW::TrackID& track,
        const juce::String& lane,const juce::String& destination,const DAW::ClipID& id,int64_t from,int64_t to)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_
            && arrangement_->moveAlternatePlaylistClipToLaneChecked(track,lane,destination,id,from,to);
    };
    playlistPanel_->onTrimChecked = [this](const DAW::TrackID& track,
        const juce::String& lane,int64_t first,int64_t last)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_
            && arrangement_->trimAlternatePlaylistClipChecked(track,lane,first,last);
    };
    playlistPanel_->onMoveChecked = [this](const DAW::TrackID& track,
        const juce::String& source,const juce::String& target,int64_t begin,int64_t end)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_
            && arrangement_->movePlaylistRangeChecked(track,source,target,begin,end);
    };
    playlistPanel_->onTransferToNewChecked = [this](const DAW::TrackID& track,
        const juce::String& source,const juce::String& target,int64_t begin,int64_t end,bool duplicate,bool move)
    {
        return activeExportLifecycleGeneration_ == 0 && arrangement_
            && arrangement_->transferPlaylistToNewChecked(track,source,target,begin,end,duplicate,move);
    };
    playlistPanel_->onSelectionChanged = [this]
    {
        if (trackList_ && playlistPanel_)
            trackList_->repaintTrackRow(playlistPanel_->getCurrentTrackID());
    };
    playlistPanel_->onChanged = [this]
    {
        if (arrangement_)
        {
            arrangement_->requestClipRemirror();
            if (arrangement_->isInlinePlaylistPanelActive())
                arrangement_->refreshInlinePlaylistLayout();
        }
        appCore_.getProjectManager().markDirty();
        if (trackList_) trackList_->repaint();
        syncPlaylistTimeline();
    };
    playlistPanel_->onClose = [this]
    {
        if (arrangement_) arrangement_->setInlinePlaylistPanel(nullptr, {});
        if (playlistPanel_) playlistPanel_->setVisible(false);
        resized();
    };
    playlistPanel_->onTimelineZoom = [this](bool zoomIn)
    {
        applyTimelineZoom(false, zoomIn);
        syncPlaylistTimeline();
    };
    playlistPanel_->getTimelineScrollLimits = [this]() -> juce::Point<int>
    {
        if (!timelineViewport_ || !arrangement_) return {};
        return { timelineViewport_->getViewPositionY(),
                 juce::jmax(0, arrangement_->getHeight() - timelineViewport_->getViewHeight()) };
    };
    playlistPanel_->onTimelineVerticalScroll = [this](float delta)
    {
        if (!timelineViewport_ || !arrangement_) return;
        const auto pos = timelineViewport_->getViewPosition();
        const int maxY = juce::jmax(0,
            arrangement_->getHeight() - timelineViewport_->getViewHeight());
        const int y = juce::jlimit(0, maxY,
            pos.y - juce::roundToInt(delta * 120.f));
        timelineViewport_->setViewPosition(pos.x, y);
        if (trackList_) trackList_->setScrollOffset(y);
    };
    playlistPanel_->onTimelinePan = [this](float delta)
    {
        if (timelineViewport_ == nullptr || arrangement_ == nullptr) return;
        const int x = timelineViewport_->getViewPositionX();
        const int y = timelineViewport_->getViewPositionY();
        const int maxX = juce::jmax(0,
            arrangement_->getWidth() - timelineViewport_->getViewWidth());
        const int step = juce::roundToInt(
            -(double)delta * (double)timelineViewport_->getViewWidth() * 0.3);
        timelineViewport_->setViewPosition(juce::jlimit(0, maxX, x + step), y);
        syncPlaylistTimeline();
    };
    addChildComponent(playlistPanel_.get());

    // ========================================================================
    // PHASE 3: INTEGRATE AUTOMATION SYSTEM
    // ========================================================================
    // Wire automation manager and initialize test lanes
    {
        auto& automationManager = appCore_.getAutomationManager();
        auto& trackManager = appCore_.getTrackManager();

        // Create test automation data so we can see something immediately
        #if JUCE_DEBUG
            // Try to enable automation on "Drums" track (created above)
            if (auto* drums = trackManager.getTrack(DAW::TrackID("Drums")))
            {
                // Create a simple test volume automation curve
                auto& volumeLane = automationManager.getOrCreateLane(
                    DAW::TrackID("Drums"), "track.volume");

                // Add test points for volume curve
                volumeLane.addPoint(0,      0.5f);
                volumeLane.addPoint(44100, 0.7f);
                volumeLane.addPoint(88200, 0.3f);

                // Set curve types
                if (volumeLane.points.size() >= 2)
                {
                    volumeLane.points[0].curveToNext = DAW::AutomationCurveType::Smooth;
                    volumeLane.points[0].tensionToNext = 0.0f;
                    volumeLane.points[1].curveToNext = DAW::AutomationCurveType::DoubleCurve;
                    volumeLane.points[1].tensionToNext = 0.5f;
                }

                // Enable automation visibility on this track
                // (This makes paintAutomationOverlay() render the curves)
                drums->setAutomationVisible(true);
            }

            // Publish snapshot
            automationManager.publishSnapshot();
        #endif
    }
    // ========================================================================

    arrangement_->setPluginChainProvider([this](const DAW::TrackID& trackId) -> DAW::PluginChainCore*
    {
        return appCore_.getPluginChain(trackId);
    });
    arrangement_->onPluginDropCopy = [this](const DAW::TrackID& srcTrack, int srcSlot,
                                             const DAW::TrackID& destTrack)
    {
        // The Mixer owns the existing cross-track dispatch callback.  Routing
        // the Arranger target through the same callback keeps all surfaces on
        // one canonical plugin-copy operation; its Undo/dirty handling is
        // normalized in the shared callback below during plugin-copy cleanup.
        if (mixerPanel_ != nullptr && mixerPanel_->onPluginDropCopy)
            mixerPanel_->onPluginDropCopy(srcTrack, srcSlot, destTrack);
    };

    // Wire top-toolbar metronome button to the shared click state.
    arrangement_->setMetronomeBindings(
        [this]() -> bool
        {
            return clickState_ != nullptr && clickState_->getActiveMode() != DAW::ClickActiveMode::Off;
        },
        [this]()
        {
            if (clickState_ == nullptr)
                return;
            const int next = ((int)clickState_->getActiveMode() + 1) % 3;
            clickState_->activeMode.store(next, std::memory_order_relaxed);
        });

    // Wire top-toolbar automation record arm button
    arrangement_->setAutoArmBindings(
        []() -> bool
        {
            return apex::automation::AutomationTransportState::getInstance().isRecordArmed();
        },
        []()
        {
            auto& state = apex::automation::AutomationTransportState::getInstance();
            state.setRecordArmed(!state.isRecordArmed());
        });

    // Top toolbar Auto PL is the master mode switch: OFF means no automatic
    // playlist creation from either repeat takes or loop recording.
    arrangement_->setAutoPlaylistBindings(
        [this]() -> bool
        {
            return appCore_.getRecordingEngine().getAutoPlaylistsEnabled();
        },
        [this]()
        {
            auto& recorder = appCore_.getRecordingEngine();
            if (recorder.isRecording() || appCore_.getTransport().isRecording())
                return;
            recorder.setAutoPlaylistsEnabled(!recorder.getAutoPlaylistsEnabled());
        });

    // Wire the compact "+" add-track toolbar button to the Quick Track
    // Builder: clicking it now OPENS the builder popup (anchored to the real
    // AddTrackButton). It no longer creates a generic track immediately.
    quickWorkflow_ = std::make_unique<DAW::QuickWorkflowCore>(
        appCore_.getTrackManager(),
        appCore_.getRoutingGraph(),
        *appCore_.getBubblegumV2().getMasterRoute(),
        appCore_.getBubblegumV2().sendState,
        appCore_.getQuickTrackColors());
    arrangement_->setAddTrackRequested([this]
    {
        openQuickWorkflow();
    });

    arrangement_->setRoutingGraphProvider([this]() -> DAW::RoutingGraph*
    {
        return &appCore_.getRoutingGraph();
    });

    auto syncTrackHeaders = [this]()
    {
        if (!arrangement_ || !trackList_)
            return;

        // The zoom transaction sizes the viewport from its cached song
        // extent after the lane heights have been updated.
        if (arrangement_->isApplyingZoom())
            trackList_->beginTimelineHeightZoom();
        else
            updateTimelineViewportContentBounds();

        trackList_->setScrollOffset(arrangement_->getVerticalScrollOffset());

        // Master lane is at index 0 in ArrangementView; offset regular tracks by 1
        const int masterOffset = appCore_.getTrackManager().hasMasterTrack() ? 1 : 0;
        if (masterOffset > 0)
            trackList_->setMasterRowHeight(arrangement_->getLaneHeight(0));

        // Headers omit collapsed descendants. Match their stable IDs in a
        // single ordered pass, including while a reorder is rebuilding rows.
        const auto& tracks = appCore_.getTrackManager();
        int visible = 0;
        for (int i = 0; i < tracks.getNumTracks(); ++i)
        {
            auto* row = trackList_->getRow(visible);
            if (!row) break;
            const auto* track = tracks.getTrack(i);
            if (!track || track->getID() != row->getTrackID()) continue;
            const int lane = i + masterOffset;
            trackList_->setRowHeight(visible++, arrangement_->getLaneHeight(lane));
            row->setPlaylistExtraHeight(arrangement_->getInlinePlaylistExtraForLane(lane));
        }
        trackList_->resized();
        trackList_->repaint();
       #if JUCE_ANDROID || JUCE_IOS
        refreshWindowEdges(true);
       #endif
    };

    // Keep TrackList in sync when Arrangement lanes are resized vertically
    arrangement_->onLaneHeightChanged = [this](int index, int newHeight)
    {
        if (auto* row = trackList_->getRow(index))
        {
            row->setDesiredHeight(newHeight);
            trackList_->resized();
        }
    };
    arrangement_->onVerticalScrollChanged = [this](int y)
    {
        if (trackList_)
            trackList_->setScrollOffset(y);
    };
    arrangement_->onLaneLayoutChanged = syncTrackHeaders;
    addChildComponent(instrumentalAnalysis_);
    appCore_.onAutoKeyTracks = [this](juce::Component& anchor,int key) { openLiveTuneTracks(anchor,key); };
    instrumentalAnalysis_.setupTracks = appCore_.onAutoKeyTracks;
    instrumentalAnalysis_.sendKey = [this](int key) { return appCore_.sendAutoKey(key); };
    instrumentalAnalysis_.applyKey = [this](int key) { appCore_.applyDetectedKey(key); };
    instrumentalAnalysis_.applyTempo = [this](double bpm) { appCore_.applyDetectedTempo(bpm); };
    arrangement_->onPreparedAudioImport = [this](juce::Array<juce::File> files,
                                                  std::vector<DAW::AudioFileManager::PreparedAudio> preparedAudio,
                                                  DAW::TrackID selectedTrackId,
                                                  DAW::SamplePosition insertPosition)
    {
        const juce::Component::SafePointer<MainComponent> safe(this);
        const auto sampleRate = appCore_.getCurrentSampleRate() > 0.0
            ? appCore_.getCurrentSampleRate() : 44100.0;
        DAW::CommandManager::getInstance().execute(
            std::make_unique<DAW::ImportAudioFilesCommand>(
                appCore_.getTrackManager(),
                appCore_.getClipManager(),
                appCore_.getAudioFileManager(),
                std::move(files),
                std::move(selectedTrackId),
                insertPosition,
                sampleRate,
                std::move(preparedAudio),
                [safe](const DAW::Clip& clip, const DAW::Track& track,
                        const DAW::AudioFileManager::PreparedAudio& prepared) {
                    if (!safe || track.getQuickRoleId() != "instrumental_beat") return;
                    const auto id = clip.getID();
                    safe->linkAudio_.setVisible(false);
                    safe->instrumentalAnalysis_.analyze(prepared, clip.getName(), safe->analysisWorkers_,
                        [safe,id] { return safe && safe->appCore_.getClipManager().getClip(id) != nullptr; });
                }));
        resized();
        if (bubblegumPanel_ && bubblegumPanel_->isVisible())
            bubblegumPanel_->refresh();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
    };
    trackList_->onExclusiveMuteRequested = [this](const DAW::TrackID& id)
    {
        exclusiveMuteTrack(id);
    };
    trackList_->onConvertFolderToTrackRequested = [this](const DAW::TrackID& id)
    {
        convertFolderBusToRegularTrack(id);
    };
    arrangement_->onSendToBubble = [this]
    {
        if (timelineWindow_)  timelineWindow_->setVisible(false);
        if (trackListWindow_) trackListWindow_->setVisible(false);
        if (timelineBubble_)
        {
            timelineBubble_->setVisible(true);
            timelineBubble_->toFront(false);
        }
        resized();
    };
    // Quick-access from timeline toolbar - wired to shared panel instances after chrome creation
    // (callbacks assigned later in constructor once slimeSidePanel_/browserChrome_ exist)
    arrangement_->onOpenMidiClip = [this](DAW::MidiClip& clip)
    {
        openPianoRollForClip(clip);
    };
    arrangement_->onOpenClipVocalTune = [this](DAW::Clip& clip)
    {
        appCore_.getState().selectedClipID.setValue(clip.getID());
        appCore_.getState().selectedTrackID.setValue(clip.getTrackID());
        syncBubblegumSourceSelection(clip.getTrackID());
        openVocalTuneForSelectedClip();
    };
    arrangement_->onToggleClipVocalTuneBypass = [this](DAW::Clip& clip)
    {
        if (auto* integration = appCore_.getVocalTuneIntegrationPtr())
        {
            const bool current = integration->isBypassedForClip(clip.getID());
            integration->setBypassedForClip(clip.getID(), !current);
            appCore_.markProjectDirty("VocalTune bypass toggled");
        }
    };
    arrangement_->onIsClipVocalTuneBypassed = [this](const DAW::Clip& clip) -> bool
    {
        if (auto* integration = appCore_.getVocalTuneIntegrationPtr())
            return integration->isBypassedForClip(clip.getID());
        return false;
    };

    arrangement_->onBoxSelectionCommitted = [this](const std::vector<juce::String>& clipIds, bool additive)
    {
        if (!additive)
            multiSelection_.clearKind(DAW::SelectionKind::Clip);

        for (const auto& id : clipIds)
        {
            auto* clip = appCore_.getClipManager().getClip(id);
            if (!clip) continue;
            multiSelection_.add(DAW::SelectionTarget::clip(clip->getTrackID(), id));
        }

        std::unordered_set<juce::String> ids;
        for (const auto& t : multiSelection_.getSelected(DAW::SelectionKind::Clip))
            ids.insert(t.clipId);
        if (arrangement_)
            arrangement_->setMultiSelectedClips(ids);

        if (!clipIds.empty())
        {
            if (auto* clip = appCore_.getClipManager().getClip(clipIds.front()))
            {
                appCore_.getState().selectedClipID.setValue(clipIds.front());
                appCore_.getState().selectedTrackID.setValue(clip->getTrackID());
                syncBubblegumSourceSelection(clip->getTrackID());
            }
        }
    };

    arrangement_->onClipSelectionCleared = [this]()
    {
        multiSelection_.clearKind(DAW::SelectionKind::Clip);
    };
    arrangement_->onClipDeleted = [this](const DAW::ClipID& clipId)
    {
        if (clipPropertiesWindow_ != nullptr && clipPropertiesWindow_->isShowingClip(clipId))
        {
            clipFxPanelOpenByClipId_.erase(clipId);
            clipPropertiesWindow_->clearClip();
            clipPropertiesWindow_->setVisible(false);
            if (bubbleTaskbar_)
                bubbleTaskbar_->unregisterWindow("clipproperties");
        }
    };
    // The arrangement view must use the SAME automation manager the audio
    // engine reads. Nothing was wiring it, so ArrangementViewCore silently
    // created its own fallback manager: timeline lanes were empty (no dots to
    // edit) and preset curves written by the view never reached the engine.
    if (arrangement_ && arrangement_->getCore() != nullptr)
    {
        auto* core = arrangement_->getCore();
        core->setAutomationManager(&appCore_.getAutomationManager());
        core->clipEditAllowed = [this]
        {
            return activeExportLifecycleGeneration_ == 0
                && !appCore_.isProjectStateRestoreSuspended()
                && !appCore_.getTransport().isRecording()
                && !appCore_.getRecordingEngine().isRecording();
        };
        core->glueTransportStopped = [this]
        {
            return !appCore_.getTransport().isPlaying()
                && !appCore_.getTransport().isRecording()
                && !appCore_.getRecordingEngine().isRecording();
        };
        core->glueProjectFile = [this] { return appCore_.getProjectManager().getProjectFile(); };
        core->editVocalTuneIntegration = [this] { return appCore_.getVocalTuneIntegrationPtr(); };
        core->glueHasVocalTuneState = [this](const DAW::ClipID& id)
        {
            auto* integration = appCore_.getVocalTuneIntegrationPtr();
            return integration != nullptr && integration->hasEditingState(id);
        };
    }

    // Unified pinned value box: clip edit has first priority; otherwise show
    // the last touched host/VST3 parameter for 3.5 seconds (normalized value).
    if (arrangement_ && arrangement_->getCore() != nullptr)
        arrangement_->getCore()->onClipEditInfoChanged = [this](const juce::String& info)
        {
            liveClipEditInfo_ = info;
            refreshPinnedValueHint();
        };
    pinnedValueTimer_.startTimer(100);

    appCore_.setBeforeClipFxProjectReset([this]()
    {
        if (clipPropertiesWindow_)
            clipPropertiesWindow_->clearClip();
        if (bubbleTaskbar_)
            for (const auto& window : clipRegionPluginWindows_)
                if (window != nullptr)
                    bubbleTaskbar_->unregisterWindow(window->getComponentID());
        clipRegionPluginWindows_.clear();
    });

    // Native VST3 windows own editors referencing the processor. Never free
    // a clip plugin while its editor window is still on screen or on taskbar.
    auto closeClipFxEditorWindow = [this](const juce::String& instanceId)
    {
        if (bubbleTaskbar_)
            bubbleTaskbar_->unregisterWindow(instanceId);
        auto it = std::find_if(clipRegionPluginWindows_.begin(),
                               clipRegionPluginWindows_.end(),
            [&instanceId](const std::unique_ptr<juce::DocumentWindow>& window)
            {
                return window != nullptr && window->getComponentID() == instanceId;
            });
        if (it != clipRegionPluginWindows_.end())
            clipRegionPluginWindows_.erase(it);
    };

    appCore_.setBeforeClipFxClipRemoved([this, closeClipFxEditorWindow](const DAW::ClipID& clipId)
    {
        // Clear any clip properties raw pointer before deletion.
        if (clipPropertiesWindow_ && clipPropertiesWindow_->isShowingClip(clipId))
            clipPropertiesWindow_->clearClip();
        const auto entries = appCore_.getClipRegionPluginCore().getEntriesForClip(clipId);
        for (const auto& entry : entries)
            closeClipFxEditorWindow(entry.instanceId);
        clipFxPanelOpenByClipId_.erase(clipId);
    });

    arrangement_->onOpenClipProperties = [this, closeClipFxEditorWindow](DAW::Clip& clip)
    {
        if (!clipPropertiesWindow_)
            return;

        const auto clipId = clip.getID();
        const auto previouslyOpenClipId = clipPropertiesWindow_->getPanel().getClip() != nullptr
            ? clipPropertiesWindow_->getPanel().getClip()->getID()
            : juce::String();

        if (previouslyOpenClipId.isNotEmpty())
            clipFxPanelOpenByClipId_[previouslyOpenClipId] = clipPropertiesWindow_->isFxPanelOpen();

        appCore_.getState().selectedClipID.setValue(clip.getID());
        clipPropertiesWindow_->setClip(&clip, &appCore_.getAudioFileManager(), appCore_.getCurrentSampleRate());
        clipPropertiesWindow_->setKnownPlugins(&appCore_.getPluginScanner().getKnownPlugins());
        clipPropertiesWindow_->setClipRegionPluginCore(&appCore_.getClipRegionPluginCore());
        clipPropertiesWindow_->getPanel().onClipFxChanged = [this]()
        {
            // Every successful bypass, remove, or reorder must enter the
            // project's manual-save and autosave dirty pipeline.
            appCore_.markProjectDirty("plugin_clip_fx_changed");
        };
        clipPropertiesWindow_->getPanel().onBeforeClipFxRemoved = closeClipFxEditorWindow;
        using ClipEdit = DAW::ClipPluginEdit;
        juce::Component::SafePointer<MainComponent> clipFxOwner(this);
        ClipEdit::Lookup lookup = [safe = clipFxOwner]
            (const DAW::ClipID& id) -> ClipEdit::Host
        {
            if (!safe || !safe->appCore_.getClipManager().getClip(id)) return {};
            return { &safe->appCore_.getClipRegionPluginCore(),
                     &safe->appCore_.getPluginScanner().getFormatManager() };
        };
        auto editClipInsert = [lookup, closeClipFxEditorWindow](ClipEdit::Operation op, const DAW::ClipID& id,
                                                               const juce::String& plugin, int from, int to)
        {
            return CommandManager::getInstance().executeChecked(std::make_unique<ClipEdit>(
                lookup, closeClipFxEditorWindow, op, id, plugin, from, to));
        };
        clipPropertiesWindow_->getPanel().onRemoveClipInsert = [this, editClipInsert]
            (const DAW::ClipID& id, const juce::String& plugin)
        {
            const auto slots = appCore_.getClipRegionPluginCore().getEntriesForClip(id);
            for (int i = 0; i < (int)slots.size(); ++i)
                if (slots[(size_t)i].instanceId == plugin)
                    return editClipInsert(ClipEdit::Operation::Remove, id, plugin, i, -1);
            return false;
        };
        clipPropertiesWindow_->getPanel().onMoveClipInsert = [this, editClipInsert]
            (const DAW::ClipID& id, int from, int to)
        {
            const auto slots = appCore_.getClipRegionPluginCore().getEntriesForClip(id);
            return from >= 0 && from < (int)slots.size() &&
                   editClipInsert(ClipEdit::Operation::Move, id, slots[(size_t)from].instanceId, from, to);
        };

        // Do NOT activate automation mode here. Opening clip properties must
        // not switch the clip into the automation editor — that made every
        // double-click leave the clip with an active automation area that
        // could not be dismissed. Automation mode is activated explicitly by
        // "Automate This Clip" (onOpenClipAutomation), which wires the same
        // callbacks and calls activateAutomationMode() itself.

        clipPropertiesWindow_->getPanel().tuneIntegration = appCore_.getVocalTuneIntegrationPtr();
        clipPropertiesWindow_->getPanel().onOpenVocalTune = [this](const DAW::ClipID& id)
        {
            if (auto* integration = appCore_.getVocalTuneIntegrationPtr())
                integration->openClipPropertiesTune(id);
        };
        clipPropertiesWindow_->getPanel().onOpenPianoRoll = [this](DAW::MidiClip& midiClip)
        {
            openPianoRollForClip(midiClip);
        };
        auto openClipRegionPluginEditor = [this](DAW::Clip& c, juce::AudioPluginInstance& instance,
                                                 const juce::String& windowKey, const juce::String& title)
        {
            const auto trackId = c.getTrackID();
            auto existingWindow = std::find_if(clipRegionPluginWindows_.begin(), clipRegionPluginWindows_.end(),
                [&windowKey](const std::unique_ptr<juce::DocumentWindow>& window)
                {
                    return window != nullptr && window->getComponentID() == windowKey;
                });

            if (existingWindow != clipRegionPluginWindows_.end() && *existingWindow != nullptr)
            {
                (*existingWindow)->setVisible(true);
                (*existingWindow)->toFront(true);
                if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized(windowKey, false);
                return;
            }

            // hasEditor() can create/destroy a native VST3 view, then
            // createEditor() immediately creates another one. Several hosted
            // plugins cannot survive this double view lifecycle, and unguarded
            // editor creation can terminate the DAW during Clip Properties.
            // The shared host wrapper makes exactly one guarded call.
            juce::AudioProcessorEditor* rawEditor = nullptr;
            const auto editorResult = DAW::safelyCreateEditor(&instance, rawEditor);
            auto editor = std::unique_ptr<juce::AudioProcessorEditor>(rawEditor);
            if (!editorResult.succeeded || editor == nullptr)
            {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,
                    "Clip Plugin Editor Unavailable",
                    title + " loaded, but its editor could not be opened safely.", "OK");
                return;
            }

            appCore_.getClipRegionPluginCore().observeEditor(c.getID(), windowKey, rawEditor);
            auto window = std::make_unique<ClipRegionPluginWindow>(
                title, appCore_.getTransport(), getTopLevelComponent(),
                DAW::PluginInstanceCore::PluginEditorWindow::mobileWorkspace());
            auto* windowRaw = window.get();
            const auto clipId = c.getID();
            juce::Component::SafePointer<MainComponent> app(this);
            windowRaw->userPresets.invoke = [app,clipId,windowKey](juce::Component& anchor, bool save)
            {
                if (!app || app->appCore_.getTransport().isRecording()) return;
                auto* current = app->appCore_.getClipRegionPluginCore().findEntryById(clipId,windowKey);
                if (!current || !current->instance) return;
                const auto scope = DAW::presets::key(current->description);
                if (save)
                {
                    juce::MemoryBlock bytes;
                    try { current->instance->getStateInformation(bytes); }
                    catch (...) { DAW::presets::error(anchor,"Plugin capture failed."); return; }
                    DAW::presets::savePlugin(anchor,scope,bytes);
                    return;
                }
                DAW::presets::Safe owner(&anchor);
                DAW::presets::load(anchor,scope,[app,owner,clipId,windowKey](juce::ValueTree state)
                {
                    if (!app || !owner || app->appCore_.getTransport().isRecording()) return;
                    const auto data = state["data"];
                    const auto* bytes = data.getBinaryData();
                    if (!bytes || !app->appCore_.getClipRegionPluginCore().loadPreset(clipId,windowKey,*bytes))
                        DAW::presets::error(*owner,"Could not restore this clip preset.");
                });
            };
            windowRaw->setComponentID(windowKey);
            windowRaw->setContentOwned(editor.release(), true);
            // The owned editor has already sized the window including its
            // border and title. Do not deduct the header from the editor.
            windowRaw->centreWithSize(juce::jmax(360, windowRaw->getWidth()),
                                      juce::jmax(240, windowRaw->getHeight()));
            if (windowRaw->getParentComponent())
                windowRaw->fitWorkspace();
            else if (auto* screen = juce::Desktop::getInstance().getDisplays().getDisplayForRect(windowRaw->getBounds()))
            {
                const auto bar = windowRaw->getTitleBarArea();
                windowRaw->setTopLeftPosition(DAW::PluginInstanceCore::PluginEditorWindow::keepHandleVisible(
                    windowRaw->getPosition(), screen->userArea, bar.getX(), bar.getY()));
            }
            windowRaw->onCloseRequested = [this, windowRaw, windowKey]
            {
                if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowKey);
                auto it = std::find_if(clipRegionPluginWindows_.begin(), clipRegionPluginWindows_.end(),
                    [windowRaw](const std::unique_ptr<juce::DocumentWindow>& window) { return window.get() == windowRaw; });
                if (it != clipRegionPluginWindows_.end())
                    clipRegionPluginWindows_.erase(it);
            };
            windowRaw->onMinimizeRequested = [this, windowRaw, windowKey, trackId]
            {
                if (bubbleTaskbar_)
                {
                    juce::String trackLabel;
                    if (auto* track = appCore_.getTrackManager().getTrack(trackId))
                        trackLabel = track->getName();
                    else
                        trackLabel = trackId;

                    juce::String clipName;
                    if (auto* clip = appCore_.getClipManager().getClip(windowKey))
                        clipName = clip->getName();
                    else
                    {
                        auto titleText = windowRaw->getName();
                        auto clipTag = titleText.fromLastOccurrenceOf("Clip: ", false, false).trim();
                        clipName = clipTag.isNotEmpty() ? clipTag : titleText;
                    }

                    bubbleTaskbar_->registerWindow(windowKey, windowRaw->getName(), "Panels",
                        [windowRaw, this, windowKey]
                        {
                            windowRaw->setVisible(true);
                            windowRaw->toFront(true);
                            if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized(windowKey, false);
                        },
                        [windowRaw]
                        {
                            if (windowRaw != nullptr)
                                windowRaw->closeButtonPressed();
                        },
                        trackId, windowRaw->getName(), "Clip FX - Track: " + trackLabel + "\nClip: " + clipName);
                    bubbleTaskbar_->setWindowMinimized(windowKey, true);
                    bubbleTaskbar_->rememberPhoneEditor(windowKey, windowRaw);
                }
            };
            windowRaw->setVisible(true);
            windowRaw->toFront(true);

            clipRegionPluginWindows_.push_back(std::move(window));
        };
        clipPropertiesWindow_->getPanel().onOpenClipRegionPlugin = [this, openClipRegionPluginEditor, editClipInsert](DAW::Clip& c, const juce::PluginDescription& desc)
        {
            if (dynamic_cast<DAW::AudioClip*>(&c) == nullptr)
                return;

            auto loaded = appCore_.getClipRegionPluginCore().loadForClip(
                c.getID(), desc, appCore_.getPluginScanner().getFormatManager());

            if (!loaded.success || loaded.instance == nullptr)
            {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                    "Clip Plugin Load Failed",
                    loaded.message.isNotEmpty() ? loaded.message : "Could not load clip-region plugin.",
                    "OK");
                return;
            }

            appCore_.markProjectDirty("plugin_clip_fx_added");
            auto entries = appCore_.getClipRegionPluginCore().getEntriesForClip(c.getID());
            if (entries.empty()) return;
            auto instanceId = entries.back().instanceId;
            editClipInsert(ClipEdit::Operation::Added, c.getID(), instanceId, (int)entries.size()-1, -1);
            auto* entry = appCore_.getClipRegionPluginCore().findEntryById(c.getID(), instanceId);
            if (entry != nullptr && entry->instance != nullptr)
                openClipRegionPluginEditor(c, *entry->instance, instanceId, desc.name + " - Clip: " + c.getName());

            DBG("[ClipRegionPlugin] opened dedicated plugin=" << desc.name << " clipId=" << c.getID());
        };
        clipPropertiesWindow_->getPanel().onOpenActiveClipRegionPlugin = [this, openClipRegionPluginEditor](DAW::Clip& c, const juce::String& instanceId)
        {
            auto* entry = appCore_.getClipRegionPluginCore().findEntryById(c.getID(), instanceId);
            if (entry != nullptr && entry->instance != nullptr)
                openClipRegionPluginEditor(c, *entry->instance, instanceId, entry->description.name + " - Clip: " + c.getName());
        };
        clipPropertiesWindow_->setEmbedded(false);
        clipPropertiesWindow_->onKeyPress = [this](const juce::KeyPress& key)
        {
            if (key == juce::KeyPress::spaceKey)
            {
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportPlayStop);
                return true;
            }

            return false;
        };
        clipPropertiesWindow_->getPanel().setWantsKeyboardFocus(true);
        clipPropertiesWindow_->getPanel().setMouseClickGrabsKeyboardFocus(true);
        if (auto* fxPanel = clipPropertiesWindow_->getPanel().getFxFloatingPanel())
        {
            fxPanel->onKeyPress = [this](const juce::KeyPress& key)
            {
                if (key == juce::KeyPress::spaceKey)
                {
                    DAW::ActionManager::getInstance().dispatch(DAW::ActionID::TransportPlayStop);
                    return true;
                }

                return false;
            };
        }
        // Clip Properties also hosts clip-region FX. Keep its close/title
        // chrome inside the phone safe area, clear of the bottom Transport.
        // iPad/desktop retain the original floating dialog geometry.
        if (usesPhoneMixerPresentation())
        {
            const auto fit = phoneClipFit();
            if (fit.window.width > 0 && fit.window.height > 0)
                clipPropertiesWindow_->setBounds(
                    fit.window.x, fit.window.y, fit.window.width, fit.window.height);
            else
                clipPropertiesWindow_->setBounds({});
        }
        else
        {
            auto area = getLocalBounds().reduced(80, 60).withSizeKeepingCentre(420, 360);
            clipPropertiesWindow_->setBounds(area);
        }
        clipPropertiesWindow_->setVisible(true);
        clipPropertiesWindow_->restoreIfMinimized();
        if (auto it = clipFxPanelOpenByClipId_.find(clipId); it != clipFxPanelOpenByClipId_.end())
            clipPropertiesWindow_->setFxPanelOpen(it->second);
        else
            clipPropertiesWindow_->setFxPanelOpen(false);
        clipPropertiesWindow_->toFront(true);
        clipPropertiesWindow_->repaint();
    };
    arrangement_->onOpenSelectedClipProperties = [this]()
    {
        auto selectedId = appCore_.getState().selectedClipID.getValue().toString();
        if (selectedId.isEmpty())
            return;

        if (auto* clip = appCore_.getClipManager().getClip(selectedId))
            if (arrangement_->onOpenClipProperties)
                arrangement_->onOpenClipProperties(*clip);
    };
    arrangement_->onOpenSelectedMidiClip = [this]()
    {
        // The Piano Roll button and all alternate entry points are disabled
        // until the future beat-making update. In particular, do not open
        // the previously reachable "empty" Piano Roll window.
        if (!DAW::BeatMakingFeaturePolicy::kPianoRollEnabled)
            return;
        auto selectedId = appCore_.getState().selectedClipID.getValue().toString();
        if (selectedId.isNotEmpty())
        {
            if (auto* clip = appCore_.getClipManager().getClip(selectedId))
                if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(clip))
                {
                    openPianoRollForClip(*midiClip);
                    return;
                }
        }
        // No MIDI clip selected — open Piano Roll in empty state
        if (pianoRollWindow_)
        {
            pianoRollWindow_->setVisible(true);
            if (pianoRollWindow_->getBounds().isEmpty())
                pianoRollWindow_->setBounds(getLocalBounds().reduced(90, 70));
            pianoRollWindow_->toFront(true);
        }
    };
    // Every quick-V gain edit and menu/popup Normalize goes through the
    // engine clip; refresh the *same* visible Clip Properties knobs/pill.
    arrangement_->onLoopRangeEdited = [this] { appCore_.markProjectDirty("loop_range"); };
    arrangement_->onClipPropertiesChanged = [this](DAW::Clip& clip)
    {
        if (clipPropertiesWindow_ && clipPropertiesWindow_->isShowingClip(clip.getID()))
        {
            clipPropertiesWindow_->getPanel().refreshFromEngineState();
            clipPropertiesWindow_->repaint();
        }
    };
    arrangement_->onOpenClipAutomation = [this](DAW::Clip& clip)
    {
        if (!clipPropertiesWindow_)
            return;

        if (arrangement_ && arrangement_->onOpenClipProperties)
            arrangement_->onOpenClipProperties(clip);

        DAW::TrackID trackId = clip.getTrackID();
        ArrangementEditor::ClipAutomationPanelCallbacks panelCb;

        panelCb.createLane = [this](const DAW::AutomationQuickCreateCore::ControlTarget& t)
        {
            DAW::AutomationQuickCreateCore::createLaneAndOptionalRegion(
                appCore_.getAutomationManager(), t, t.regionLengthSamples > 0);
            if (arrangement_)
            {
                // Clip parameter automation belongs INSIDE the clip only.
                // Never activate a track-wide automation row just because
                // the user chose Automate This Clip in the radial menu.
                if (DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(t.parameterId).isEmpty())
                    arrangement_->showAutomationLane(t.trackId, t.parameterId);
                arrangement_->repaint();
            }
        };

        panelCb.showLane = [this](const DAW::AutomationQuickCreateCore::ControlTarget& t)
        {
            if (arrangement_ && DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(t.parameterId).isEmpty())
                arrangement_->showAutomationLane(t.trackId, t.parameterId);
        };

        panelCb.hideLane = [this](const DAW::AutomationQuickCreateCore::ControlTarget& t)
        {
            if (arrangement_ && DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(t.parameterId).isEmpty())
                arrangement_->hideAutomationLane(t.trackId, t.parameterId);
        };

        panelCb.clearLane = [this](const DAW::AutomationQuickCreateCore::ControlTarget& t)
        {
            appCore_.getAutomationManager().clearLane(t.trackId, t.parameterId);
            if (arrangement_)
            {
                // Clearing the automation must also remove its lane row from
                // the timeline — otherwise the line stays visible with nothing
                // in it and there is no way to dismiss it.
                arrangement_->hideAutomationLane(t.trackId, t.parameterId);
                arrangement_->repaint();
            }
        };

        panelCb.laneExists = [this](const DAW::TrackID& laneTrackId, const juce::String& parameterId) -> bool
        {
            return appCore_.getAutomationManager().findLane(laneTrackId, parameterId) != nullptr;
        };

        clipPropertiesWindow_->activateAutomationMode(trackId, clip.getID(), panelCb, &appCore_.getAutomationManager());
        clipPropertiesWindow_->toFront(true);
    };

    timelineViewport->setViewedComponent(arrangement_.get(), false);
    timelineViewport->setPhonePresentation(usesPhoneMixerPresentation());
    timelineViewport->setScrollBarThickness(14);
    timelineViewport->setSingleStepSizes(32, 32);
    timelineViewport->getPixelsPerSecond = [this]() -> double
    {
        return arrangement_ ? arrangement_->getPixelsPerSecond() : 100.0;
    };
    timelineViewport->getLaneHeight = [this]() -> double
    {
        return arrangement_ ? (double)arrangement_->getPhysicalTrackHeight() : 60.0;
    };
    // Single callback handles both horizontal and vertical edge-drag zoom
    timelineViewport->onThumbEdgeDragged = [this](const TimelineZoomScrollBar::EdgeDragInfo& info)
    {
        if (!arrangement_ || !timelineViewport_)
            return;
        if (info.trackSizePixels <= 0 || info.initialThumbSizePixels <= 0.0f)
            return;

        const double delta     = (double)info.currentPosPixels - (double)info.dragStartPosPixels;
        const double trackSz   = (double)info.trackSizePixels;
        const double minSz     = juce::jmax(20.0, (double)info.minThumbSizePixels);
        const double initStart = (double)info.initialThumbStartPixels;
        const double initEnd   = initStart + (double)info.initialThumbSizePixels;

        double newStart = initStart, newEnd = initEnd;
        if (info.isStartEdge)
            newStart = juce::jlimit((double)info.trackStartPixels, initEnd - minSz, initStart + delta);
        else
            newEnd = juce::jlimit(initStart + minSz, (double)(info.trackStartPixels + info.trackSizePixels), initEnd + delta);

        const double newThumbSize = juce::jmax(minSz, newEnd - newStart);
        const double zoomRatio    = (double)info.initialThumbSizePixels / newThumbSize;

        arrangement_->zoomScrollbar(info.isVertical, info.isStartEdge, zoomRatio,
            { info.referencePixelsPerSecond, info.referenceLaneHeight },
            { (double)info.referenceViewX, (double)info.referenceViewY });
    };
    // Corner zoom buttons and Ctrl+arrow keyboard zoom share one operation.
    // Zoom keeps the viewport centre anchored — pro-DAW behaviour.
    timelineViewport->onZoomButton = [this](bool isVertical, bool zoomIn)
    {
        applyTimelineZoom(isVertical, zoomIn);
    };
    timelineViewport->onVisibleAreaChanged = [this] { syncTimelineViewportPosition(); };
    timelineViewport->onZoomWheel = [this](const auto& event, const auto& wheel)
    {
        return arrangement_ && arrangement_->zoomWheel(event, wheel);
    };
    arrangement_->onZoomLayout = [this](bool heightChanged) { sizeTimelineContent(heightChanged); };
    arrangement_->onZoomPresented = [this]
    {
        syncTimelineViewportPosition();
        syncPlaylistTimeline();
    };
   #if JUCE_ANDROID || JUCE_IOS
    arrangement_->onTransportTick = [this]
    {
        // The RT transport does NOT fire positionChanged() as recording
        // progresses. Keep scroll room ahead of the playhead from the
        // existing message-thread UI timer, not the audio callback.
        positionChanged(appCore_.getTransport().getPosition());
    };
   #endif
    timelineViewport_ = std::move(timelineViewport);
    timelineViewport_->getVerticalScrollBar().addListener(this);
    timelineViewport_->getHorizontalScrollBar().addListener(this);
    addAndMakeVisible(*timelineViewport_);

    arrangement_->setCollapsedFolders(collapsedFolderTrackIds_);
    syncTrackHeaders();

    // Timeline floating window (visible by default)
    timelineWindow_ = std::make_unique<DAW::TimelineWindow>();
    timelineWindow_->setContent(timelineViewport_.get());
    timelineWindow_->onCloseClicked = [this]
    {
        timelineWindow_->setVisible(false);
        if (trackListWindow_) trackListWindow_->setVisible(false);
        timelineBubble_->setVisible(true);
        timelineBubble_->toFront(false);
        resized();
    };
    timelineWindow_->onMinimized = [this]
    {
        timelineWindow_->setVisible(false);
        if (trackListWindow_) trackListWindow_->setVisible(false);
        timelineBubble_->setVisible(true);
        timelineBubble_->toFront(false);
        resized();
    };
    timelineWindow_->onRestored = [this]
    {
        if (trackListWindow_ && trackListW_ > 0) trackListWindow_->setVisible(true);
        timelineBubble_->setVisible(false);
    };
    addAndMakeVisible(timelineWindow_.get());
    timelineWindow_->setEmbedded(true);
    timelineWindow_->setVisible(true);

    // Keep the editor allocation code for the future update, but do not
    // instantiate a heavy hidden window in the audio-first release.
    if (DAW::BeatMakingFeaturePolicy::kPianoRollEnabled)
    {
    pianoRollWindow_ = std::make_unique<DAW::PianoRollWindow>();
    pianoRollWindow_->setTransport(&appCore_.getTransport());
    pianoRollWindow_->setVirtualKeyboardCore(&appCore_.getVirtualKeyboard());
    pianoRollWindow_->setVisible(false);
    pianoRollWindow_->onCloseClicked = [this]
    {
        if (pianoRollWindow_)
            pianoRollWindow_->setVisible(false);
    };
    addAndMakeVisible(pianoRollWindow_.get());
    }

    // The sequencer launcher is disabled for this audio-first release.
    // On memory-limited Android hosts avoid constructing its hidden desktop
    // window, pattern snapshots, 60 Hz transport poll and unused drum voices.
    // Never change these owners from a quality switch during playback.
   #if JUCE_ANDROID
    if (!DAW::graphics::reduced(DAW::graphics::deviceDefault()))
   #endif
    {
        stepSequencerWindow_ = std::make_unique<DAW::StepSequencerWindow>();
        drumSamplerEngine_ = std::make_unique<DAW::DrumSamplerEngine>(16);
        patternManager_ = std::make_unique<DAW::PatternManagerCore>(stepSequencerWindow_->getStepSequencer().getModel());
        stepSeqPlayback_.prepareToPlay(44100.0, 512);
        stepSequencerWindow_->getStepSequencer().setDrumSampler(drumSamplerEngine_.get());
    }

    clipPropertiesWindow_ = std::make_unique<DAW::ClipPropertiesWindow>();
    clipPropertiesWindow_->getPanel().onResizeRequest = [this](int width, int height)
    {
        if (!usesPhoneMixerPresentation())
        {
            clipPropertiesWindow_->setSize(width, height);
            return;
        }
        const auto fit = phoneClipFit();
        if (fit.window.width > 0 && fit.window.height > 0)
            clipPropertiesWindow_->setBounds(fit.window.x, fit.window.y, fit.window.width, fit.window.height);
    };
    // Clip Properties SOLO is a view of the same transient clip audition
    // authority as the S button on the arrangement header. It never toggles
    // track Solo or overwrites the stored clip Mute state.
    clipPropertiesWindow_->getPanel().isClipSoloed = [this](const DAW::Clip& clip)
    {
        return arrangement_ && arrangement_->getCore()
            && arrangement_->getCore()->isClipSoloedByEngineId(clip.getID());
    };
    clipPropertiesWindow_->getPanel().onToggleClipSolo = [this](DAW::Clip& clip)
    {
        if (arrangement_ && arrangement_->getCore())
            arrangement_->getCore()->toggleClipSoloByEngineId(clip.getID());
    };
    clipPropertiesWindow_->setVisible(false);
    clipPropertiesWindow_->onMinimized = [this]
    {
        if (!clipPropertiesWindow_)
            return;

        const auto clipId = clipPropertiesWindow_->getClipId();
        auto* clip = clipPropertiesWindow_->getPanel().getClip();
        if (clipId.isEmpty() || clip == nullptr)
            return;

        const bool shouldRestoreFxPanel = clipPropertiesWindow_->isFxPanelOpen();
        clipFxPanelOpenByClipId_[clipId] = shouldRestoreFxPanel;
        clipPropertiesWindow_->setFxPanelOpen(false);
        clipPropertiesWindow_->setVisible(false);

        auto clipTitle = clip->getName();
        juce::String trackTitle = "Track";
        if (auto* track = appCore_.getTrackManager().getTrack(clip->getTrackID()))
            trackTitle = track->getName();

        if (bubbleTaskbar_)
        {
            bubbleTaskbar_->registerWindow("clipproperties", "Clip Properties", "Panels", [this, clipId]
            {
                if (!clipPropertiesWindow_)
                    return;

                clipPropertiesWindow_->setVisible(true);
                clipPropertiesWindow_->restoreIfMinimized();
                if (auto* restoredClip = clipPropertiesWindow_->getPanel().getClip())
                {
                    auto it = clipFxPanelOpenByClipId_.find(restoredClip->getID());
                    clipPropertiesWindow_->setFxPanelOpen(it != clipFxPanelOpenByClipId_.end() ? it->second : false);
                }
                clipPropertiesWindow_->toFront(true);
                if (bubbleTaskbar_)
                    bubbleTaskbar_->setWindowMinimized("clipproperties", false);
            },
            [this]
            {
                if (!clipPropertiesWindow_)
                    return;

                const auto activeClipId = clipPropertiesWindow_->getClipId();
                if (activeClipId.isNotEmpty())
                    clipFxPanelOpenByClipId_[activeClipId] = clipPropertiesWindow_->isFxPanelOpen();

                clipPropertiesWindow_->setFxPanelOpen(false);
                clipPropertiesWindow_->setVisible(false);
                if (bubbleTaskbar_)
                    bubbleTaskbar_->unregisterWindow("clipproperties");
            },
            {}, {}, "Track: " + trackTitle + "\nClip: " + clipTitle);
            bubbleTaskbar_->setWindowMinimized("clipproperties", true);
        }
    };
    clipPropertiesWindow_->onRestored = [this]
    {
        if (clipPropertiesWindow_)
        {
            const auto clipId = clipPropertiesWindow_->getClipId();
            if (clipId.isNotEmpty())
            {
                auto it = clipFxPanelOpenByClipId_.find(clipId);
                clipPropertiesWindow_->setFxPanelOpen(it != clipFxPanelOpenByClipId_.end() ? it->second : false);
            }
        }
        if (bubbleTaskbar_)
            bubbleTaskbar_->setWindowMinimized("clipproperties", false);
    };
    clipPropertiesWindow_->onCloseClicked = [this]
    {
        if (clipPropertiesWindow_)
        {
            const auto clipId = clipPropertiesWindow_->getClipId();
            if (clipId.isNotEmpty())
                clipFxPanelOpenByClipId_[clipId] = clipPropertiesWindow_->isFxPanelOpen();

            clipPropertiesWindow_->setFxPanelOpen(false);
            clipPropertiesWindow_->setVisible(false);
        }
        if (bubbleTaskbar_)
            bubbleTaskbar_->unregisterWindow("clipproperties");
    };
    addAndMakeVisible(clipPropertiesWindow_.get());

    // Mixer (the only panel that should be open/visible by default)
    mixerPanel_ = std::make_unique<DAW::MixerPanel>(appCore_.getTrackManager(), appCore_.getFaderRangeCore());
    appendMainStartupTrace("ctor.mixer-panel.created");
    mixerPanel_->setTransportActive(appCore_.getTransport().isPlaying()
                                     || appCore_.getTransport().isRecording());
    mixerPanel_->bindBubblegumV2(&appCore_.getBubblegumV2());
    mixerPanel_->bindFolderBus(&appCore_.getFolderBus());
    mixerPanel_->bindRouting(&appCore_.getRoutingGraph(),
                              nullptr); // MasterRouteStateCore owned inside BubblegumV2System; pass null for now

    // Master strip wire-up: ceiling, dither, post-meter, phase/width
    mixerPanel_->bindMasterEngines(&appCore_.getMasterBus().getCeiling(),
                                   &appCore_.getMasterBus().getDither(),
                                   &appCore_.getMasterBus().getPostMeter(),
                                   &appCore_.getControlRoom().getPhaseWidth());

    monitorSection_ = std::make_unique<DAW::MonitorSectionUI>(appCore_.getControlRoom());
    addChildComponent(monitorSection_.get());

    mixerViewport_.setViewedComponent(mixerPanel_.get(), false);
    mixerPanel_->setViewport(&mixerViewport_);
    mixerViewport_.setScrollBarsShown(false, true);
    mixerViewport_.setScrollBarThickness(14);
    mixerViewport_.setVisible(true);
    addChildComponent(mixerViewport_);

    mixerWindow_ = std::make_unique<DAW::MixerWindow>();
    mixerPanel_->minimumBankWidth = [this]
    {
        return mixerWindow_ && !mixerDocked_ && !mixerWindow_->isEmbedded()
            ? DAW::FloatingWindowBase::kMinW - mixerWindow_->floatingChromeWidth() : 0;
    };
    mixerWindow_->setPhonePresentation(usesPhoneMixerPresentation());
    mixerWidthGesture_.isChannel = [](juce::Component* c)
    {
        return c && (dynamic_cast<DAW::MixerStrip*>(c) || c->findParentComponentOfClass<DAW::MixerStrip>());
    };
    mixerWidthGesture_.resizeChannels = [this](float scale)
    {
        mixerPanel_->sizeChannels(scale);
        if (mixerPanel_->areCablesVisible() || mixerPanel_->isOffscreenForceVisible())
        {
            offscreenRefreshCache_.active = false;
            refreshBubblegumOffscreenState();
            cableOverlay_.notifyMotion();
        }
    };
    mixerWidthGesture_.usesPortraitRows = [this] { return inlineMixOpen_ && portraitMixerLayout(); };
    mixerWidthGesture_.resizePortraitWidth = [this] { resized(); };
    mixerWidthGesture_.resizePortraitHeight = [this](float ratio, juce::Point<float> screenFocus)
    {
        if (!inlineMixOpen_ || !arrangement_ || !timelineViewport_) return;
        auto* core = arrangement_->getCore();
        if (!core) return;

        // Reuse the arrangement zoom so the mixer, clips, tracks and scroll stay aligned.
        auto target = core->getZoom().scale();
        const auto currentHeight = target.laneHeight;
        const auto minimum = juce::jmin(currentHeight, (double)DAW::mobile::QuickMixRow::minimumHeight);
        target.laneHeight = juce::jlimit(minimum,
            (double)ArrangementEditor::TimelineZoomController::maxTrackHeight, currentHeight * ratio);
        if (target.laneHeight == currentHeight) return;
        const auto focus = timelineViewport_->getLocalPoint(nullptr, screenFocus);
        core->zoomTo(target, {0.0, focus.y});
    };
    mixerPanel_->suppressForPinch = [this](const juce::MouseEvent& e)
        { return mixerWidthGesture_.suppressControl(e); };
    mixerPanel_->sizeChannels(1.f);
    addMouseListener(&mixerWidthGesture_, true);
    mixerScrollGesture_.attach(mixerViewport_, *timelineViewport_, *trackList_);
    addMouseListener(&mixerScrollGesture_, true);
    if (auto* core = arrangement_->getCore())
    {
        core->automationHost = this;
        core->automationSendTitle = [this](const DAW::TrackID& id, const juce::String& key) -> juce::String
        {
            auto& graph=appCore_.getRoutingGraph();
            if (auto* source=graph.getNodeByTrackId(id))
                for (auto* link : graph.getOutputConnections(source->id))
                    if (link && key.startsWith("track."+id+".send."+link->id+"."))
                        if (auto* target=graph.getNode(link->destNodeId))
                            return target->name+(key.endsWith(".bypass") ? " Bypass" : " Send");
            return {};
        };
        core->onLaneTarget = [this](const DAW::TrackID& id)
        {
            if (trackList_)
                for (auto* row : trackList_->getTrackRows())
                    if (row && row->getTrackID()==id) { row->openLaneTargetMenu(); break; }
        };
    }
    auto bindTrackMenus = [this]
    {
        for (auto* strip : mixerPanel_->getStrips())
        {
            strip->onRackToggle = [this](DAW::Track& track)
            { if (pluginSidePanel_) pluginSidePanel_->toggleRackFor(track); };
            strip->isRackBypassed = [this](DAW::Track& track)
            { return pluginSidePanel_ && pluginSidePanel_->rackIsBypassed(track); };
            strip->onMasterLanes = [this]
            {
                if (arrangement_) arrangement_->requestAutomationSync();
            };
            strip->onOpenTrackMenu = [this](const DAW::TrackID& id, juce::Component& anchor)
            { return trackList_->openMixerTrackMenu(id, anchor); };
        }
        for (auto* row : trackList_->getTrackRows())
        {
            const auto id = row->getTrackID();
            row->onResetTrackSize = [this](const DAW::TrackID& pressed, bool mixerWidth)
            {
                if (mixerWidth && mixerPanel_) mixerPanel_->resetTrackWidths(pressed);
                else if (arrangement_ && arrangement_->getCore())
                    arrangement_->getCore()->resetTrackLanes(pressed, getSelectedTrackIdsInProjectOrder());
            };
            row->getMixerToolsMenu = [this, id]
            {
                for (auto* strip : mixerPanel_->getStrips())
                    if (strip->getTrack().getID() == id) return strip->mixerToolsMenu();
                return juce::PopupMenu{};
            };
        }
        if (inlineMixOpen_) bindArrangerMixStrips();
    };
    mixerPanel_->onStripsRebuilt = [this, bindTrackMenus]()
    {
        offscreenRefreshCache_.active = false;
        bindTrackMenus();
        refreshBubblegumOffscreenState();
    };
    trackList_->onRowsRebuilt = [bindTrackMenus, syncTrackHeaders]
    {
        bindTrackMenus();
        syncTrackHeaders();
    };
    bindTrackMenus();
    mixerWindow_->setContent(&mixerViewport_);
    mixerWindow_->setVisible(!usesPhoneMixerPresentation());
    addChildComponent(mixerWindow_.get());
    mixerWindow_->addComponentListener(this);
    if (usesPhoneMixerPresentation())
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "APEX Mixer";
        options.folderName = "APEX";
        options.filenameSuffix = "settings";
        options.osxLibrarySubFolder = "Application Support";
        phoneMixerSettings_ = std::make_unique<juce::PropertiesFile>(options);
        const bool routing = phoneMixerSettings_->getBoolValue("mobileRoutingVisuals", false);
        mixerPanel_->setMobileRoutingVisualsEnabled(routing);
        mixerWindow_->setMobileRoutingVisualsEnabled(routing);
        mixerWindow_->cableVisible = routing;
        mixerWindow_->offscreenVisible = routing;
    }
    mixerWindow_->onMaximizeChanged = [this](bool full)
    {
        if (phoneMixerSettings_) phoneMixerSettings_->setValue("landscapeFullscreen", full);
        resized();
    };
    transportBar_->onRestoreMixer = [this]
    {
        if (!mixerWindow_ || !mixerWindow_->isMaximized()) return;
        mixerWindow_->applySnapMode(DAW::FloatingWindowBase::SnapMode::None);
        mixerWindow_->onMaximizeChanged(false);
    };

    // The mixer scrollbars must never take keyboard focus: a focused ScrollBar
    // consumes arrow keys for scrolling before MainComponent ever sees them.
    // Mouse interaction is unaffected — only keyboard focus is disabled.
    mixerViewport_.getHorizontalScrollBar().setWantsKeyboardFocus(false);
    mixerViewport_.getVerticalScrollBar().setWantsKeyboardFocus(false);
    mixerWindow_->onCloseClicked = [this]
    {
        mixerWindow_->setVisible(false);
        // A phone's persistent Mixer deck replaces the floating desktop
        // restore bubble. Closing must not reintroduce a draggable desktop orb.
        if (mixerBubble_) mixerBubble_->setVisible(!usesPhoneMixerPresentation());
    };
    mixerWindow_->onDragEnded = [this]
    {
        mixerWindowPlaced_ = true;
        // A drag can end outside the activity without any orientation change.
        // Re-run phone layout once on release so the Mixer header/close button
        // cannot remain stranded beyond the visible safe area.
        if (usesPhoneMixerPresentation() || mixerWindow_->isMaximized())
            resized();
        else if (!mixerDocked_ && mixerPanel_ && mixerPanel_->areCablesVisible())
        {
            const int margin = juce::jlimit(0,40,(getWidth()-mixerWindow_->getWidth())/2);
            if (margin > 0)
                mixerWindow_->setTopLeftPosition(juce::jlimit(margin,
                    getWidth()-mixerWindow_->getWidth()-margin,mixerWindow_->getX()),mixerWindow_->getY());
            const int maxY = getHeight() - mixerWindow_->getHeight() - 54;
            if (maxY >= kMenuH + kTransportH && mixerWindow_->getY() > maxY)
                mixerWindow_->setTopLeftPosition(mixerWindow_->getX(), maxY);
        }
        cableOverlay_.notifyMotionFinished();
        refreshBubblegumOffscreenState();
    };

    // Reset Size: restore the default six-normal-strip + Master size and the safe default
    // position (below the app header). Works from any current size/position.
    mixerWindow_->onResetSizeClicked = [this]
    {
        if (!mixerWindow_ || !mixerPanel_) return;
        setDefaultMixerWindowBounds();
        cableOverlay_.notifyMotion();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
        if (slimeSidePanel_ && mixerPanel_)
            updateSlimeAttachedPosition();
    };

    cableOverlay_.bind(&appCore_.getBubblegumV2(), mixerPanel_.get(), &mixerViewport_);
    mixerViewport_.getHorizontalScrollBar().addListener(this);
    mixerPanel_->onCableRepaintNeeded = [this]
    {
        if (mixerDocked_ && mixerViewport_.isVisible()
            && (dockedCableFooter_ > 0) != mixerPanel_->areCablesVisible()) resized();
        cableOverlay_.notifyMotion();
        cableOverlay_.repaint();
    };

    mixerPanel_->onContentWidthChanged = [this](int contentWidth)
    {
        if (!mixerWindow_ || mixerDocked_ || portraitMixerLayout()) return;
        if (usesPhoneMixerPresentation())
        {
            const auto fit = phoneMixerFit();
            mixerWindow_->fitToChannels(contentWidth, fit.safe.x, fit.safe.width);
        }
        else
        {
            const int margin = juce::jlimit(0, 40, (getWidth() - DAW::FloatingWindowBase::kMinW) / 2);
            mixerWindow_->fitToChannels(contentWidth, margin, getWidth() - margin * 2);
        }
        // The scrollbar can appear/disappear without a window size change.
        mixerWindow_->resized();
        offscreenRefreshCache_.active = false;
        refreshBubblegumOffscreenState();
    };
    if (!mixerDocked_ && mixerWindow_ && mixerPanel_)
        setDefaultMixerWindowBounds();

    // Re-enable mixer titlebar toolbar buttons for FX Chain + Plugin Browser
    mixerWindow_->onSidePanelClicked = [this]
    {
        if (!slimeSidePanel_ || !mixerWindow_ || !mixerPanel_)
            return;

        slimeSidePanel_->toggle();
        mixerWindow_->sidePanelOpen = slimeSidePanel_->isOpen();
        mixerWindow_->refreshToolbar();
        resized();
    };

    mixerWindow_->onBrowserClicked = [this]
    {
        if (!browserChrome_ || !mixerWindow_ || !mixerPanel_)
            return;

        const bool wasVisible = browserChrome_->isVisible();
        mixerPanel_->toggleBrowser();
        if (!wasVisible && pluginBrowser_) pluginBrowser_->refresh();
        mixerWindow_->browserOpen = browserChrome_->isVisible();
        mixerWindow_->refreshToolbar();
    };
   #if JUCE_ANDROID || JUCE_IOS
    // Mobile routing graphics are opt-in and only mounted visually when the
    // floating mixer has a dedicated routing lane.
    addChildComponent(cableOverlay_);
   #else
    addAndMakeVisible(cableOverlay_);
    // Preserve the existing Windows presentation/update behavior.
    cableOverlay_.onTick = [this]() {
        if (loadingOverlay_)
            loadingOverlay_->setBounds(getLocalBounds());
        if (startupPanel_)
            startupPanel_->setBounds(mobileSafeBounds());
        refreshBubblegumOffscreenState();
    };
   #endif
   #if JUCE_ANDROID || JUCE_IOS
    addChildComponent(offscreenEndpoint_);
    offscreenEndpoint_.setMixerVisible(false);
   #else
    addAndMakeVisible(offscreenEndpoint_);
   #endif
    offscreenEndpoint_.toFront(false);

    // Bind offscreen endpoint
    offscreenEndpoint_.bind(&appCore_.getBubblegumV2(), mixerPanel_.get());
    offscreenEndpoint_.onScrollToTrack = [this](const DAW::TrackID& trackId)
    {
        scrollMixerViewportToTrack(trackId);
    };
    offscreenEndpoint_.onToggleSend = [this](const DAW::TrackID& targetId)
    {
        auto& bgV2 = appCore_.getBubblegumV2();
        bgV2.handleTargetTap(targetId);
        refreshBubblegumOffscreenState();
        if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
        // A repaint without cache invalidation can redraw old cables.
        cableOverlay_.requestTopologyRefresh();
    };
    offscreenEndpoint_.onDeleteSend = [this](const DAW::TrackID& targetId)
    {
        appCore_.getBubblegumV2().removeSend(targetId);
        refreshBubblegumOffscreenState();
        if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
        cableOverlay_.requestTopologyRefresh();
    };

    // These controls must work even before the first visible routing overlay.
    mixerPanel_->onExclusiveTrackMute = [this](const DAW::TrackID& id)
    {
        exclusiveMuteTrack(id);
    };
    mixerPanel_->onStripQuickSendToggleRequested = [this](const DAW::TrackID& id)
    {
        toggleQuickSendMode(id);
    };
    mixerPanel_->onQuickSendToggleSendRequested = [this](const DAW::TrackID& id)
    {
        if (quickSendMode_.isActive())
        {
            const auto source = quickSendMode_.getSourceTrackId();
            if (source.isNotEmpty() && id != source)
            {
                // Toggle send: if exists, remove; else create. Query with the
                // explicit Quick Send source (see timeline onQuickSendToggleSend).
                if (appCore_.getBubblegumV2().hasSendFromTo(source, id))
                {
                    quickSendDeleteSendTo(id);
                }
                else
                {
                    quickSendCreateSend(id);
                }
            }
        }
    };
    mixerPanel_->onQuickSendToggleSidechainRequested = [this](const DAW::TrackID& id)
    {
        if (quickSendMode_.isActive())
        {
            const auto source = quickSendMode_.getSourceTrackId();
            if (source.isNotEmpty() && id != source)
            {
                // Toggle sidechain: if exists, remove; else create
                auto& bgV2 = appCore_.getBubblegumV2();
                if (bgV2.hasSidechainFromTo(source, id))
                    bgV2.removeSidechainFrom(source, id);
                else
                    bgV2.handleSidechainTapFrom(source, id);
                refreshBubblegumFeedback();
                updateQuickSendUI();
                cableOverlay_.notifyMotionFinished();
            }
        }
    };
    mixerPanel_->onStripPreFaderToggled = [this](const DAW::TrackID& id)
    {
        handlePreFaderTogglePressed(id);
    };

    mixerWindow_->onOffscreenToggleClicked = [this]
    {
        if (!mixerPanel_ || !mixerWindow_ || usesPhoneMixerPresentation()) return;
        mixerPanel_->toggleOffscreenForceVisible();
        mixerWindow_->offscreenVisible = mixerPanel_->isOffscreenForceVisible();
        mixerWindow_->refreshToolbar();
        if (mixerWindow_->isEmbedded()) resized();
        refreshBubblegumOffscreenState();
    };
    mixerWindow_->onCableToggleClicked = [this]
    {
        if (usesPhoneMixerPresentation() && mixerPanel_ && mixerWindow_)
        {
            const bool enabled = !mixerPanel_->mobileRoutingVisualsEnabled();
            mixerPanel_->setMobileRoutingVisualsEnabled(enabled);
            mixerWindow_->setMobileRoutingVisualsEnabled(enabled);
            mixerWindow_->offscreenVisible = enabled;
            if (phoneMixerSettings_) phoneMixerSettings_->setValue("mobileRoutingVisuals", enabled);
            if (bubblegumPanel_) bubblegumPanel_->setMobileMatrixEnabled(enabled);
            resized();
        }
        else if (mixerPanel_)
            mixerPanel_->toggleCableForceVisible();
        if (mixerWindow_ && mixerPanel_)
        {
            mixerWindow_->cableVisible = mixerPanel_->areCablesVisible();
            mixerWindow_->refreshToolbar();
        }
        refreshBubblegumOffscreenState();
        if (!usesPhoneMixerPresentation() && mixerWindow_ && mixerWindow_->isEmbedded()) resized();
        // Toggling hidden/visible must also invalidate the offscreen frame.
        cableOverlay_.requestTopologyRefresh();
    };

    pluginSidePanel_ = std::make_unique<DAW::MixerPluginSidePanel>(appCore_.getPluginScanner());
    appendMainStartupTrace("ctor.plugin-side-panel.created");
    pluginSidePanel_->tuneIntegration = appCore_.getVocalTuneIntegrationPtr();
    pluginSidePanel_->tuneClipLabel = [this](const DAW::TrackID& track, const DAW::ClipID& id) -> juce::String
    {
        const auto* clip = appCore_.getClipManager().getClip(id);
        if (!clip || clip->getTrackID() != track) return {};
        return clip->getName().isNotEmpty() ? clip->getName() : "Audio clip";
    };
    pluginSidePanel_->onOpenVocalTune = [this](const DAW::TrackID& track) { chooseVocalTuneClip(track); };
    pluginSidePanel_->setTrackManager(&appCore_.getTrackManager());

    // Arranger, docked Mixer, and Floating Mixer all feed the same canonical
    // MultiSelectionCore state.  MixerPanel is the shared content component for
    // both mixer presentations, so there is deliberately no floating-only
    // selection model.
    mixerPanel_->onTrackSelected = [this](const DAW::TrackID& id)
    {
        handleTrackSelection(id, {});
    };
    mixerPanel_->multipleSelectActive = trackList_->multipleSelectActive;
    mixerPanel_->toggleMultipleSelect = [this]
    {
        if (arrangement_ && arrangement_->getCore())
            arrangement_->getCore()->getToolState().toggleMultipleSelect();
    };
    if (arrangement_ && arrangement_->getCore())
        mixerWindow_->bindMultipleSelect(arrangement_->getCore()->getToolState().multipleSelectEnabled,
                                         mixerPanel_->toggleMultipleSelect);
    mixerPanel_->onTrackSelectedWithModifiers = [this](const DAW::TrackID& id,
                                                        const juce::ModifierKeys& mods)
    {
        handleTrackSelection(id, mods);
    };
    mixerPanel_->onGetIsMultiSelected = [this](const DAW::TrackID& id) -> bool
    {
        return multiSelection_.hasMultiple(DAW::SelectionKind::Track)
            && multiSelection_.contains(DAW::SelectionTarget::track(id));
    };
    mixerPanel_->onGetMultiSelectedTrackIds = [this]() -> std::vector<DAW::TrackID>
    {
        return getSelectedTrackIdsInProjectOrder();
    };

    mixerPanel_->onTrackLensRequested = [this](const DAW::TrackID& id)
    {
        if (!appCore_.getTrackManager().getTrack(id)) return;
        if (peakBubble_.isShowingTrack(id))
        {
            peakBubble_.closeLens();
            return;
        }
        appCore_.getState().selectedTrackID.setValue(id);
        peakBubble_.requestShowForCurrentSelection();
    };

    mixerPanel_->onResizeDrag = [this](int deltaY)
    {
        const int maxDockedMixerH = juce::jmax(kMixerHMin,
            getHeight() - (kMenuH + kTransportH + 120));
        int newH = juce::jlimit(kMixerHMin, juce::jmin(kMixerHMax, maxDockedMixerH), mixerH_ + deltaY);
        if (newH == mixerH_) return;
        mixerH_ = newH;
        // Only relayout mixer + arrangement, skip full resized()
        auto b = getLocalBounds();
        b.removeFromTop(kMenuH + kTransportH);
        auto mixerArea = b.removeFromBottom(mixerH_);

        // Monitor section to the right of mixer
        auto monitorArea = mixerArea.removeFromRight(DAW::MonitorSectionUI::kPreferredWidth);
        monitorSection_->setBounds(monitorArea);

        dockedCableFooter_ = mixerPanel_->areCablesVisible() ? 48 : 0;
        mixerArea.removeFromBottom(dockedCableFooter_);
        mixerViewport_.setBounds(mixerArea);
        if (mixerDocked_ && slimeSidePanel_ && slimeSidePanel_->isAttached())
            updateSlimeAttachedPosition();
        // MixerPanel::rebuildStrips() is the content-width authority.  Only
        // update the height here; never replace the Master-aware width with a
        // normal-strip-only estimate.
        // Keep the PC chassis tip in the visible region above the scrollbar,
        // matching the floating Mixer's layout, even after a channel is added.
       #if JUCE_ANDROID || JUCE_IOS
        mixerPanel_->setSize(mixerPanel_->getWidth(), mixerArea.getHeight());
       #else
        mixerPanel_->setSize(mixerPanel_->getWidth(),
                             juce::jmax(1, mixerArea.getHeight() - mixerViewport_.getScrollBarThickness()));
       #endif
        if (trackListW_ > 0 && trackListWindow_ && trackListWindow_->isVisible()
            && !trackListWindow_->isMaximized())
            trackListWindow_->setBounds(b.removeFromLeft(trackListW_));
        arrangement_->setBounds(b);
        mixerViewport_.toFront(false);
        cableOverlay_.toFront(false);
    };
    mixerPanel_->onUndockRequested = [this] { undockMixer(); };
    mixerPanel_->onDockRequested   = [this] { dockMixer(); };
    mixerPanel_->onToggleSidePanel = [this](bool show)
    {
        if (!slimeSidePanel_)
            return;

        auto beforeOpen = slimeSidePanel_->isOpen();
        if (show)
        {
            slimeSidePanel_->setAnimationState(1.0f);
            DBG("[MainComponent] Slime side panel opened via mixer toggle");
        }
        else
        {
            slimeSidePanel_->setAnimationState(0.0f);
            DBG("[MainComponent] Slime side panel closed via mixer toggle");
        }
        resized();
        DAW::PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "MainComponent::onToggleSidePanel"
                " beforeOpen=" + juce::String(beforeOpen ? 1 : 0)
                + " afterOpen=" + juce::String(slimeSidePanel_->isOpen() ? 1 : 0));
    };
    mixerPanel_->onTogglePluginBrowser = [this](bool show)
    {
        if (!browserChrome_)
            return;

        auto beforeVisible = browserChrome_->isVisible();
        if (show)
        {
            browserChrome_->restorePanel();
            if (pluginBrowser_) pluginBrowser_->refresh();
            DBG("[MainComponent] FX browser opened via mixer toggle");
        }
        else
        {
            browserChrome_->closePanel();
            DBG("[MainComponent] FX browser closed via mixer toggle");
        }
        resized();
        DAW::PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "MainComponent::onTogglePluginBrowser"
                " beforeVisible=" + juce::String(beforeVisible ? 1 : 0)
                + " afterVisible=" + juce::String(browserChrome_->isVisible() ? 1 : 0)
                + " panelState=" + juce::String((int)browserChrome_->getState())
                + " bounds=" + browserChrome_->getBounds().toString()
                + " browserItemCount=" + juce::String(pluginBrowser_ ? pluginBrowser_->getVisiblePluginItemCount() : 0));
    };
    mixerPanel_->onCreateBus = [this]
    {
        auto& tm = appCore_.getTrackManager();
        DAW::CommandManager::getInstance().execute(std::make_unique<DAW::AddTrackCommand>(
            tm, "Bus " + juce::String(tm.getNumTracks() + 1), DAW::TrackRole::Bus));
    };

    mixerPanel_->onCreateFolderBus = [this]
    {
        auto& tm = appCore_.getTrackManager();
        auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
        if (!masterRoute) return;
        executeTopologyCommand([&]
        {
            const auto fbId = appCore_.getFolderBus().createFolderBus(
                "Folder " + juce::String(tm.getNumTracks() + 1), {}, {},
                appCore_.getRoutingGraph(), *masterRoute, tm);

            // createFolderBus() appends empty folder buses at the end of the
            // track list. When a track is selected, insert the new bus right
            // after it so the folder appears where the user is working
            // instead of at the bottom of the list.
            if (fbId.isNotEmpty())
            {
                const auto selectedId = appCore_.getState().selectedTrackID.getValue().toString();
                if (selectedId.isNotEmpty())
                {
                    const int selectedIndex = tm.getTrackIndex(selectedId);
                    if (selectedIndex >= 0 && selectedIndex < tm.getNumTracks())
                    {
                        const int targetIndex = juce::jlimit(0, tm.getNumTracks() - 1, selectedIndex + 1);
                        if (tm.getTrackIndex(fbId) != targetIndex)
                            tm.moveTrack(fbId, targetIndex);
                    }
                }
            }
        }, "Create Folder Bus");
    };
    mixerPanel_->onDeleteTrack = [this](const DAW::TrackID& id)
    {
        deleteTracksAsOneTopologyTransaction({ id });
    };
    mixerPanel_->onMultiDeleteTrack = [this](const DAW::TrackID& /*id*/)
    {
        auto& tm = appCore_.getTrackManager();
        std::vector<DAW::TrackID> toDelete;
        for (const auto& selectedId : getSelectedTrackIdsInProjectOrder())
            if (tm.canDeleteTrack(selectedId))
                toDelete.push_back(selectedId);
        if (toDelete.empty())
            return;

        juce::Component::SafePointer<MainComponent> safeThis(this);
        auto options = juce::MessageBoxOptions()
            .withIconType(juce::MessageBoxIconType::WarningIcon)
            .withTitle("Delete Selected Tracks")
            .withMessage("Delete " + juce::String(toDelete.size()) + " selected tracks?")
            .withButton("Delete")
            .withButton("Cancel")
            .withAssociatedComponent(this);
        juce::AlertWindow::showAsync(options, [safeThis, toDelete, session = projectSession_](int result)
        {
            if (result == 1 && safeThis && safeThis->projectSession_ == session)
                safeThis->deleteTracksAsOneTopologyTransaction(toDelete);
        });
    };
    mixerPanel_->onConvertFolderToTrack = [this](const DAW::TrackID& id)
    {
        convertFolderBusToRegularTrack(id);
    };
    mixerPanel_->onToggleTrackMute = [this](const DAW::TrackID& id, bool muted)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Muted,
                track->isMuted(), muted, muted ? "Mute Track" : "Unmute Track"));
    };
    mixerPanel_->onToggleTrackSolo = [this](const DAW::TrackID& id, bool soloed)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Soloed,
                track->isSoloed(), soloed, soloed ? "Solo Track" : "Unsolo Track"));
    };
    mixerPanel_->onToggleTrackArm = [this](const DAW::TrackID& id)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Armed,
                track->isArmed(), !track->isArmed(), "Toggle Track Arm"));
    };
    mixerPanel_->onSetTrackMonitoring = [this](const DAW::TrackID& id, bool enabled)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Monitoring,
                track->isMonitoring(), enabled, enabled ? "Enable Monitoring" : "Disable Monitoring"));
    };
    mixerPanel_->onSetTrackRole = [this](const DAW::TrackID& id, DAW::TrackRole role)
    {
        if (auto* track = appCore_.getTrackManager().getTrack(id))
        {
            if (track->getRole() != role)
                DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                    appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Role,
                    (int) track->getRole(), (int) role, "Change Track Type"));
        }
    };
    mixerPanel_->onOpenTrackPianoRoll = [this](const DAW::TrackID& id)
    {
        for (auto* clip : appCore_.getClipManager().getClipsOnTrack(id))
        {
            if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(clip))
            {
                openPianoRollForClip(*midiClip);
                return;
            }
        }
    };
    mixerPanel_->onOpenInputTrimPanel = [this](const DAW::TrackID& id)
    {
        if (inputTrimPanelManager_)
            if (auto* track = appCore_.getTrackManager().getTrack(id))
                inputTrimPanelManager_->showForTrack(*track);
    };
    mixerPanel_->onCommitTrackVolume = [this](const DAW::TrackID& id, float oldGain, float newGain)
    {
        // MixerStrip supplies canonical Track::getVolume() linear gain.  The
        // command's Volume property deliberately remains in that same domain;
        // display dB values must never cross this boundary.
        if (std::abs(oldGain - newGain) > 0.0001f)
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Volume,
                (double) oldGain, (double) newGain, "Adjust Track Volume", true));
    };
    mixerPanel_->onCommitTrackPan = [this](const DAW::TrackID& id, float oldValue, float newValue)
    {
        if (std::abs(oldValue - newValue) > 0.0001f)
            DAW::CommandManager::getInstance().execute(std::make_unique<DAW::TrackPropertyChangeCommand>(
                appCore_.getTrackManager(), id, DAW::TrackPropertyChangeCommand::Property::Pan,
                (double) oldValue, (double) newValue, "Adjust Track Pan", true));
    };
    mixerPanel_->onCreateFolderFromDrop = [this](const DAW::TrackID& draggedId, const DAW::TrackID& targetId)
    {
        handleFolderDropRequest(draggedId, targetId);
    };
    mixerPanel_->onFolderDropRequested = [this](const DAW::TrackID& draggedId,
                                                const DAW::TrackID& targetId,
                                                DAW::DragMode mode)
    {
        handleMixerFolderDropRequest(draggedId, targetId, mode);
    };
    mixerPanel_->onTrackReorderRequested = [this](const DAW::TrackID& trackId, int targetIndex)
    {
        moveTracksWithFolderAwareness({ trackId }, targetIndex);
        refreshBubblegumFeedback();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
    };
    mixerPanel_->onMultiTrackReorderRequested = [this](const std::vector<DAW::TrackID>& selectedIds,
                                                       int targetIndex)
    {
        moveTracksWithFolderAwareness(selectedIds, targetIndex);
        refreshBubblegumFeedback();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
    };
    mixerPanel_->onFolderCollapseChanged = [this](const DAW::TrackID& folderTrackId, bool expanded)
    {
        setFolderCollapsed(folderTrackId, !expanded);
    };

    mixerPanel_->onRescanPlugins = [this]
    {
       #if JUCE_IOS && JUCE_PLUGINHOST_AU
        auto& mobileScanner = appCore_.getPluginScanner();
        const int count = mobileScanner.refreshIOSAudioUnits();
        if (pluginBrowser_) pluginBrowser_->refresh();
        if (startupPanel_)
            startupPanel_->setPluginInfo(mobileScanner.getKnownPlugins().getNumTypes(),
                                         mobileScanner.getFailureStore().getCount());
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,
            "AUv3 Effects", juce::String(count) + " installed effects available in Track FX.");
        return;
       #elif JUCE_ANDROID || JUCE_IOS
        juce::AlertWindow::showMessageBoxAsync(
            juce::MessageBoxIconType::InfoIcon, "APEX",
            "Built-in APEX effects are available without scanning. "
            "Desktop VST3 scanning is unavailable on mobile.");
        return;
       #endif
        // Route the rescan through the dialog so progress + completion callbacks
        // are wired to the visible loading bar. startScan(true) performs the same
        // "wipe all scan state" clean rescan that cleanFullRescan() did, but with
        // the dialog as the single scan-start owner.
        if (scanDialog_)
        {
            scanDialog_->setBounds(mobileSafeBounds());
            scanDialog_->setVisible(true);
            scanDialog_->toFront(true);
            scanDialog_->startScan(true);
        }
    };
    mixerPanel_->onPluginDropCopy = [this](const DAW::TrackID& srcTrack, int srcSlot,
                                            const DAW::TrackID& destTrack)
    {
        if (copyPluginBetweenTracks(srcTrack, srcSlot, destTrack))
            DBG("[MainComponent] Cross-track plugin copy via mixer strip: src=" + srcTrack
                + " slot=" + juce::String(srcSlot) + " -> dest=" + destTrack);
    };
    pluginSidePanel_->onPluginEditorOpened = [this](DAW::PluginInstanceCore* slot,
                                                      const DAW::TrackID& trackId, int slotIdx)
    {
        if (!slot || !bubbleTaskbar_) return;
        auto windowId = "plugin_" + slot->getPluginInstanceId();
        auto pluginName = slot->getName();

        // Build a descriptive label: "TrackName - PluginName"
        juce::String trackLabel;
        if (auto* track = appCore_.getTrackManager().getTrack(trackId))
            trackLabel = track->getName();
        else if (trackId == "master" || appCore_.getTrackManager().hasMasterTrack())
            trackLabel = "Master";
        else
            trackLabel = trackId;
        auto bubbleTitle = pluginName;
        auto bubbleSubtitle = "Track FX - Track: " + trackLabel + "\nSlot: " + juce::String(slotIdx + 1);

        slot->onEditorMinimized = [this, windowId, trackId, slotIdx, slot]
        {
            if (!bubbleTaskbar_ || slot == nullptr)
                return;

            juce::String trackLabel;
            if (auto* track = appCore_.getTrackManager().getTrack(trackId))
                trackLabel = track->getName();
            else if (trackId == "master" || appCore_.getTrackManager().hasMasterTrack())
                trackLabel = "Master";
            else
                trackLabel = trackId;

            bubbleTaskbar_->registerWindow(windowId, slot->getName(), "Plugins", [slot, windowId, this]
            {
                slot->showEditor();
                if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized(windowId, false);
                DBG("[MainComponent] Plugin editor restored from bubble: " + windowId);
            },
            [slot, windowId, this]
            {
                slot->closeEditor();
                if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowId);
                DBG("[MainComponent] Plugin editor closed from bubble X: " + windowId);
            },
            trackId, slot->getName(), "Track FX - Track: " + trackLabel + "\nSlot: " + juce::String(slotIdx + 1));
            bubbleTaskbar_->setWindowMinimized(windowId, true);
            bubbleTaskbar_->rememberPhoneEditor(windowId, slot->getEditorWindowComponent());
            bubbleTaskbar_->notifyWindowMinimized(windowId);
        };
        slot->onEditorClosed = [this, windowId]
        {
            if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowId);
        };

        bubbleTaskbar_->registerWindow(windowId, bubbleTitle, "Plugins", [slot, windowId, this]
        {
            slot->showEditor();
            if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized(windowId, false);
            DBG("[MainComponent] Plugin editor restored from bubble: " + windowId);
        },
        [slot, windowId, this]
        {
            slot->closeEditor();
            if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowId);
            DBG("[MainComponent] Plugin editor closed from bubble X: " + windowId);
        },
        trackId, pluginName, bubbleSubtitle);
    };

   #if JUCE_IOS && JUCE_PLUGINHOST_AU
    pluginSidePanel_->onLoadAudioUnitRequested = [this](const DAW::TrackID& trackId, int slotIndex,
                                                       const juce::PluginDescription& desc)
    {
        loadAudioUnitForTrack(trackId, slotIndex, desc);
    };
   #endif
    pluginSidePanel_->onPluginDragCopy = [this](const DAW::TrackID& srcTrack, int srcSlot,
                                                  const DAW::TrackID& destTrack)
    {
        copyPluginBetweenTracks(srcTrack, srcSlot, destTrack);
    };
    pluginSidePanel_->isRecording = [this]
    {
        return appCore_.getTransport().isRecording() || appCore_.getRecordingEngine().isRecording();
    };
    pluginSidePanel_->freezeTrackState = [this](const DAW::TrackID& id) -> int
    {
        if (activeExportLifecycleGeneration_ != 0)
            return exportRenderCore_ && exportRenderCore_->freezeTarget() == id ? 1 : 3;
        auto* track = appCore_.getTrackManager().getTrack(id);
        if (!track || track->isMaster() || track->getRole() == DAW::TrackRole::MIDI
            || track->getRole() == DAW::TrackRole::Instrument) return -1;
        auto& store = appCore_.getAudioEngine().freezes();
        store.collect();
        if (store.isFrozen(id)) return 2;
        // A recorded track or bus can freeze its audio even without inserts.
        // The render preflight validates the current sources and routing.
        return 0;
    };
    pluginSidePanel_->frozenThrough = [this](const DAW::TrackID& id)
    {
        return appCore_.getAudioEngine().freezes().frozenThrough(id);
    };
    auto freeze = [this](const DAW::TrackID& id, int through)
    {
        if (activeExportLifecycleGeneration_ != 0)
        {
            if (through == 0 && exportRenderCore_ && exportRenderCore_->freezeTarget() == id)
                exportRenderCore_->requestCancel();
            return;
        }
        auto* track = appCore_.getTrackManager().getTrack(id);
        auto chain = appCore_.findPresetChain(id).lock();
        if (!track || track->isMaster() || track->getRole() == DAW::TrackRole::MIDI
            || track->getRole() == DAW::TrackRole::Instrument) return;
        if (through != 0 && (!chain || !chain->canFreezeThrough(through)
            || appCore_.getAudioEngine().freezes().isFrozen(id))) return;
        auto& transport = appCore_.getTransport();
        if (transport.isRecording() || appCore_.getRecordingEngine().isRecording()
            || appCore_.isProjectStateRestoreSuspended())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                "Freeze Track", "Finish recording or loading the project before changing Freeze.");
            return;
        }
        // Change paths only while stopped. Pause preserves the edit cursor.
        if (transport.isPlaying()) transport.pause();
        auto& store = appCore_.getAudioEngine().freezes();
        store.collect();
        if (store.isFrozen(id))
        {
           #if JUCE_ANDROID
            __android_log_print(ANDROID_LOG_INFO, "APEX_FREEZE", "action=thaw replayed=%llu",
                static_cast<unsigned long long>(store.replayedFrames(id)));
           #endif
            store.remove(id);
            return;
        }
        DAW::ExportSettings settings;
        settings.freezeTrack = id;
        settings.freezeThrough = through;
        settings.freezeName = track->getName();
        settings.freezeBudget = store.remaining();
       #if JUCE_ANDROID
        __android_log_print(ANDROID_LOG_INFO, "APEX_FREEZE", "action=render slots=%d role=%d through=%d",
            chain ? chain->getNumActiveSlots() : 0, static_cast<int>(track->getRole()), through);
       #endif
        if (chain) chain->closeAllEditors();
        startAudioExport(std::move(settings), {});
    };
    pluginSidePanel_->onFreezeTrackRequested = [freeze](const DAW::TrackID& id) { freeze(id, 0); };
    pluginSidePanel_->onFreezeThroughRequested = freeze;
    pluginSidePanel_->presetChain = [this](const DAW::TrackID& id) { return appCore_.findPresetChain(id); };
    pluginSidePanel_->onChainPresetLoaded = [this](DAW::PluginChainCore& chain, const juce::ValueTree& before,
                                                   const juce::ValueTree& after)
    {
        CommandManager::getInstance().execute(std::make_unique<PluginChainStateCommand>(
            chain, appCore_.getPluginScanner().getFormatManager(), before, after, "Load FX Chain Preset", true));
    };
    pluginSidePanel_->onChainPasted = [this](DAW::PluginChainCore& chain, const juce::ValueTree& before,
                                              const juce::ValueTree& after)
    {
        CommandManager::getInstance().execute(std::make_unique<PluginChainStateCommand>(
            chain, appCore_.getPluginScanner().getFormatManager(), before, after, "Paste FX Chain", true));
        appCore_.markProjectDirty("plugin_chain_paste");
    };
    pluginSidePanel_->onPluginChainEditRequested = [this](DAW::PluginChainCore& chain, std::function<void()> edit, const juce::String& description)
    {
        auto before = chain.getState();
        edit();
        auto after = chain.getState();
        if (!before.isEquivalentTo(after))
            CommandManager::getInstance().execute(std::make_unique<PluginChainStateCommand>(
                chain, appCore_.getPluginScanner().getFormatManager(), before, after, description, true));
    };
    pluginSidePanel_->onPluginSlotMoveRequested = [](DAW::PluginChainCore& chain, int fromIndex, int toIndex)
    {
        CommandManager::getInstance().execute(
            std::make_unique<DAW::PluginChainMoveCommand>(chain, fromIndex, toIndex));
    };

    pluginSidePanel_->onSlotClickedWithModifiers = [this](int slotIndex, const juce::ModifierKeys& mods)
    {
        auto trackId = appCore_.getState().selectedTrackID.getValue().toString();
        if (trackId.isEmpty()) return;

        auto target = DAW::SelectionTarget::pluginSlot(trackId, slotIndex);
        const bool ctrl = mods.isCtrlDown() || mods.isCommandDown();
        const bool shift = mods.isShiftDown();

        if (ctrl)
        {
            multiSelection_.toggle(target);
        }
        else if (shift)
        {
            auto* chain = appCore_.getPluginChain(trackId);
            if (!chain) { multiSelection_.selectSingle(target); }
            else
            {
                std::vector<DAW::SelectionTarget> ordered;
                for (int i = 0; i < chain->getNumSlots(); ++i)
                    ordered.push_back(DAW::SelectionTarget::pluginSlot(trackId, i));
                multiSelection_.selectRange(target, ordered, false);
            }
        }
        else
        {
            multiSelection_.selectSingle(target);
        }

        // Sync visual selection on slot widgets
        if (pluginSidePanel_)
        {
            pluginSidePanel_->clearSlotSelection();
            for (const auto& t : multiSelection_.getSelected(DAW::SelectionKind::PluginSlot))
                if (t.trackId == trackId)
                    pluginSidePanel_->setSlotSelected(t.pluginSlotIndex, true);
        }
    };
    // NOTE: pluginSidePanel_ is parented inside slimeSidePanel_

    // Wire side panel header button callbacks (X close, detach toggle)
    pluginSidePanel_->onCloseRequested = [this]
    {
        if (slimeSidePanel_)
            slimeSidePanel_->closePanel();
    };
    pluginSidePanel_->onDetachToggleRequested = [this]
    {
        if (slimeSidePanel_)
        {
            if (usesMobileFxPresentation())
            {
                // Pin only controls whether the floating bubble survives close.
                slimeSidePanel_->togglePin();
            }
            else
            {
                slimeSidePanel_->toggleAttachment();
                if (slimeSidePanel_->isAttached())
                {
                    if (!isMixerOpen())
                        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleMixer);
                    updateSlimeAttachedPosition();
                    slimeSidePanel_->toFront(false);
                }
                else slimeSidePanel_->nudgeDetached();
            }
            pluginSidePanel_->repaint();
        }
    };
    pluginSidePanel_->isSlimeAttached = [this]() -> bool
    {
        return slimeSidePanel_ ? slimeSidePanel_->isAttached() : true;
    };

    pluginSidePanel_->setPhonePresentation(usesMobileFxPresentation());
    pluginSidePanel_->isSlimePinned = [this] { return slimeSidePanel_ && slimeSidePanel_->isPinned(); };
    // The mobile FX panel belongs to the main surface, independently of Mixer.
    slimeSidePanel_ = std::make_unique<DAW::SlimeSidePanel>(pluginSidePanel_.get());
    slimeSidePanel_->setPhonePresentation(usesMobileFxPresentation());
    slimeSidePanel_->onStateChanged = [this](bool open)
    {
        DBG("[MainComponent] Slime side panel state changed: open=" + juce::String((int)open));
        if (mixerPanel_) mixerPanel_->setSidePanelOpen(open);
        if (mixerWindow_)
        {
            mixerWindow_->sidePanelOpen = open;
            mixerWindow_->refreshToolbar();
        }
        if (!open && slimeSidePanel_->isAttached())
        {
            // A plug-in add can open FX while the mixer is hidden. Only
            // leave an attached bubble behind when its host is visible.
            slimeSidePanel_->setVisible(isMixerOpen());
            if (slimeSidePanel_->isVisible()) slimeSidePanel_->toFront(false);
        }
        if (bubbleTaskbar_ && !open)
            bubbleTaskbar_->unregisterWindow("sidepanel");
        resized();
    };
    if (usesMobileFxPresentation()) addChildComponent(slimeSidePanel_.get());
    else addAndMakeVisible(slimeSidePanel_.get());

    // Plugin browser panel - categorized FX explorer
    pluginBrowser_ = std::make_unique<DAW::PluginBrowserPanel>(appCore_.getPluginScanner());
    pluginBrowser_->onOpenVocalTune = [this]
    {
        chooseVocalTuneClip(appCore_.getState().selectedTrackID.getValue().toString());
    };
    appendMainStartupTrace("ctor.plugin-browser.created");
    auto handleBrowserPlugin = [this](const juce::PluginDescription& desc,
                                      DAW::PluginExecutionMode executionMode)
    {
        if (executionMode == DAW::PluginExecutionMode::Sandboxed
            && ! DAW::PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon,
                "Plugin Hosting Unavailable",
                DAW::PluginHostingProductPolicyCore::kSandboxDisabledMessage);
            return;
        }

        auto selectedId = appCore_.getState().selectedTrackID.getValue().toString();
        if (selectedId.isEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon, "No Track Selected",
                "Select a track first to add plugins.");
            return;
        }

        DAW::PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "MainComponent::pluginBrowserItemClicked"
                " plugin=\"" + desc.name + "\""
                + " manufacturer=\"" + desc.manufacturerName + "\""
                + " selectedTrack=\"" + selectedId + "\""
                + " executionMode=\""
                + (executionMode == DAW::PluginExecutionMode::Sandboxed
                    ? "sandboxed" : "in_process") + "\"");

        if (selectedId.isEmpty())
        {
            DAW::PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "MainComponent::pluginBrowserItemClicked aborted noSelectedTrack");
            return;
        }

        auto* chain = appCore_.getPluginChain(selectedId);
        if (!chain)
        {
            DAW::PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "MainComponent::pluginBrowserItemClicked aborted nullChain"
                    " selectedTrack=\"" + selectedId + "\"");
            return;
        }

       #if JUCE_IOS && JUCE_PLUGINHOST_AU
        if (DAW::PluginChainCore::isAudioUnit(desc))
        {
            loadAudioUnitForTrack(selectedId, -1, desc);
            return;
        }
       #endif

        auto before = chain->getState();
        juce::String err;
        DAW::PluginInsertOptions insertOptions;
        insertOptions.executionMode = executionMode;
        auto slotIndex = chain->appendPlugin(
            desc, insertOptions, appCore_.getPluginScanner().getFormatManager(), err);
        if (slotIndex < 0)
        {
            DAW::PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "MainComponent::pluginLoadFailure"
                    " plugin=\"" + desc.name + "\""
                    + " selectedTrack=\"" + selectedId + "\""
                    + " error=\"" + err + "\"");
            if (err.isNotEmpty())
                DBG("Plugin load error: " + err);
            return;
        }

        auto after = chain->getState();
        if (!before.isEquivalentTo(after))
            CommandManager::getInstance().execute(std::make_unique<PluginChainStateCommand>(
                *chain, appCore_.getPluginScanner().getFormatManager(), before, after,
                executionMode == DAW::PluginExecutionMode::Sandboxed
                    ? "Add Sandboxed Plugin" : "Add Plugin", true));

        DAW::PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "MainComponent::pluginLoadSuccess"
                " plugin=\"" + desc.name + "\""
                + " selectedTrack=\"" + selectedId + "\""
                + " slotIndex=" + juce::String(slotIndex)
                + " chainSlotCount=" + juce::String(chain->getNumSlots())
                + " executionMode=\""
                + (executionMode == DAW::PluginExecutionMode::Sandboxed
                    ? "sandboxed" : "in_process") + "\"");

        if (pluginSidePanel_)
        {
            auto* track = appCore_.getTrackManager().getTrack(selectedId);
            if (track) pluginSidePanel_->setTrack(track, chain);
        }
        if (slimeSidePanel_ && !slimeSidePanel_->isOpen())
        {
            slimeSidePanel_->setAnimationState(1.0f);
            DBG("[MainComponent] Slime side panel auto-shown after plugin add from browser");
        }

        if (auto* slot = chain->getSlot(slotIndex))
        {
            DAW::PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "MainComponent::pluginEditorOpenAttempt"
                    " plugin=\"" + slot->getName() + "\""
                    + " hasEditor=" + juce::String(slot->hasEditor() ? 1 : 0));

            auto windowId = "plugin_" + slot->getPluginInstanceId();
            auto pluginName = slot->getName();

            // Build descriptive label for bubble
            juce::String trackLabel;
            if (auto* trk = appCore_.getTrackManager().getTrack(selectedId))
                trackLabel = trk->getName();
            else
                trackLabel = selectedId;
            auto bubbleTitle = pluginName;
            auto bubbleSubtitle = "Track FX - Track: " + trackLabel + "\nBrowser Insert"
                + (executionMode == DAW::PluginExecutionMode::Sandboxed
                    ? " (Sandboxed)" : "");

            slot->onEditorMinimized = [this, windowId, selectedId, slotIndex, slot, executionMode]
            {
                if (!bubbleTaskbar_ || slot == nullptr)
                    return;

                juce::String trackLabel;
                if (auto* trk = appCore_.getTrackManager().getTrack(selectedId))
                    trackLabel = trk->getName();
                else
                    trackLabel = selectedId;

                bubbleTaskbar_->registerWindow(windowId, slot->getName(), "Plugins", [slot, windowId, this]
                {
                    slot->showEditor();
                    if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized(windowId, false);
                    DBG("[MainComponent] Plugin editor restored from bubble (browser flow): " + windowId);
                },
                [slot, windowId, this]
                {
                    slot->closeEditor();
                    if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowId);
                    DBG("[MainComponent] Plugin editor closed from bubble X (browser flow): " + windowId);
                },
                 selectedId, slot->getName(),
                 "Track FX - Track: " + trackLabel + "\nBrowser Insert"
                     + (executionMode == DAW::PluginExecutionMode::Sandboxed
                         ? " (Sandboxed)" : ""));
                bubbleTaskbar_->setWindowMinimized(windowId, true);
                bubbleTaskbar_->rememberPhoneEditor(windowId, slot->getEditorWindowComponent());
                bubbleTaskbar_->notifyWindowMinimized(windowId);
            };
            slot->onEditorClosed = [this, windowId]
            {
                if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowId);
            };

            if (bubbleTaskbar_)
            {
                bubbleTaskbar_->registerWindow(windowId, bubbleTitle, "Plugins", [slot, windowId, this]
                {
                    slot->showEditor();
                    if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized(windowId, false);
                    DBG("[MainComponent] Plugin editor restored from bubble (browser flow): " + windowId);
                },
                [slot, windowId, this]
                {
                    slot->closeEditor();
                    if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow(windowId);
                    DBG("[MainComponent] Plugin editor closed from bubble X (browser flow): " + windowId);
                },
                selectedId, pluginName, bubbleSubtitle);
            }

            juce::Logger::writeToLog("[PluginOpenSource] source=FXBrowser plugin=\"" + slot->getName()
                + "\" track=\"" + selectedId + "\" slotIndex=" + juce::String(slotIndex)
                + " descValid=" + juce::String(desc.name.isNotEmpty() ? 1 : 0)
                + " slotValid=1 parentValid=" + juce::String(this != nullptr ? 1 : 0));
            slot->openEditor(this);
            DAW::PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "MainComponent::pluginEditorOpenResult"
                    " plugin=\"" + slot->getName() + "\""
                    + " editorOpen=" + juce::String(slot->isEditorOpen() ? 1 : 0));
        }
    
        resized();
    };
    pluginBrowser_->onPluginSelected = [handleBrowserPlugin](const juce::PluginDescription& desc)
    {
        handleBrowserPlugin(desc, DAW::PluginExecutionMode::InProcess);
    };
    pluginBrowser_->onPluginSelectedSandboxed = [handleBrowserPlugin](const juce::PluginDescription& desc)
    {
        handleBrowserPlugin(desc, DAW::PluginExecutionMode::Sandboxed);
    };
    // NOTE: pluginBrowser_ is parented inside browserChrome_ (not directly on MainComponent)

    // Wrap browser panel in floating chrome (X / _ / ? + drag)
    browserChrome_ = std::make_unique<DAW::FloatingPanelChrome>("Plugin Browser", pluginBrowser_.get());
    browserChrome_->onClosed = [this]
    {
        DBG("[MainComponent] FX browser close pressed");
        if (bubbleTaskbar_) bubbleTaskbar_->unregisterWindow("fxbrowser");
        resized();
    };
    browserChrome_->onMinimized = [this]
    {
        DBG("[MainComponent] FX browser minimize pressed -> bubble");
        if (bubbleTaskbar_)
        {
            bubbleTaskbar_->registerWindow("fxbrowser", "Plugin Browser", "Panels", [this]
            {
                if (browserChrome_)
                {
                    browserChrome_->restorePanel();
                    if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized("fxbrowser", false);
                    DBG("[MainComponent] FX browser restored from bubble");
                    resized();
                }
            },
            [this]
            {
                // Direct close from bubble X
                if (browserChrome_) browserChrome_->closePanel();
                DBG("[MainComponent] FX browser closed from bubble X");
            });
            bubbleTaskbar_->setWindowMinimized("fxbrowser", true);
            DBG("[MainComponent] Minimized bubble entry created for FX browser");
        }
        resized(); // Collapse layout space immediately
    };
    browserChrome_->onMaximized = [this]
    {
        DBG("[MainComponent] FX browser maximized");
        resized();
    };
    browserChrome_->onRestored = [this]
    {
        DBG("[MainComponent] FX browser restored state=Open");
        resized();
    };
    browserChrome_->onMoved = [this]
    {
        DBG("[MainComponent] FX browser moved to " + browserChrome_->getBounds().toString());
        // Apply the phone safe-area clamp immediately on drag release, not
        // only after the next orientation change or parent resize.
        if (usesPhoneMixerPresentation())
            resized();
    };
    addChildComponent(browserChrome_.get());

    // Wire TransportBar quick-access buttons (shared from mixer + timeline)
    auto quickAccessSidePanel = [this]
    {
        if (!slimeSidePanel_) return;
        const bool wasOpen = slimeSidePanel_->isOpen() && slimeSidePanel_->isVisible();
        DBG("[MainComponent] Quick access Slime Side Panel toggle, wasOpen=" + juce::String((int)wasOpen));
        if (wasOpen)
            slimeSidePanel_->closePanel();
        else
        {
            if (slimeSidePanel_->isAttached() && !isMixerOpen())
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleMixer);
            slimeSidePanel_->openPanel();
        }
        if (bubbleTaskbar_ && wasOpen)
            bubbleTaskbar_->setWindowMinimized("sidepanel", false);
        DBG("[MainComponent] Slime side panel toggled via quick access, nowOpen=" + juce::String((int)slimeSidePanel_->isOpen()));
        resized();
    };
    auto quickAccessFxBrowser = [this]
    {
        if (!browserChrome_) return;
        auto stateBefore = browserChrome_->getState();
        DBG("[MainComponent] Quick access FX Browser toggle, stateBefore=" + juce::String((int)stateBefore));
        if (browserChrome_->isVisible())
        {
            // Panel is open ? close it (toggle off)
            browserChrome_->closePanel();
            DBG("[MainComponent] FX browser closed via quick access toggle");
        }
        else
        {
            // Panel is closed/minimized ? open it
            browserChrome_->restorePanel();
            if (pluginBrowser_) pluginBrowser_->refresh();
            if (bubbleTaskbar_) bubbleTaskbar_->setWindowMinimized("fxbrowser", false);
            DBG("[MainComponent] FX browser opened via quick access toggle, stateAfter=" + juce::String((int)browserChrome_->getState()));
        }
        resized();
    };
    transportBar_->onQuickAccessSidePanel = quickAccessSidePanel;
    transportBar_->onQuickAccessFxBrowser = quickAccessFxBrowser;
    transportBar_->onOpenFloatingMixer = [this]
    {
        if (!portraitMixerLayout() && mixerWindow_ && mixerWindow_->isVisible()
            && mixerWindow_->isEmbedded() && mixerWindow_->isMaximized())
        {
            // The fullscreen deck explicitly labels this action Restore.
            transportBar_->onRestoreMixer();
            return;
        }
        // The phone deck and View > Mixer must use the same open/close path.
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleMixer);
    };
    transportBar_->onOpenBubblegumSends = [this]
    {
        if (!bubblegumPanel_ || !mixerPanel_) return;
        // Open/close through the canonical Bubblegum controller so the
        // current source, PRE/POST, and routing state stay synchronized.
        if (mixerPanel_->isBubblegumModeActive())
            mixerPanel_->deactivateBubblegumMode();
        else
        {
            auto source = mixerPanel_->getSelectedTrackId();
            auto& tracks = appCore_.getTrackManager();
            if (source.isEmpty() && tracks.hasMasterTrack())
                source = tracks.getMasterTrack()->getID();
            if (source.isNotEmpty())
                mixerPanel_->activateBubblegumMode(source);
        }
    };

    // Mobile Tools selects the real editor modes; Blade is not a one-shot split.
    transportBar_->onToggleMultipleSelect = [this]
    {
        if (arrangement_ && arrangement_->getCore())
            arrangement_->getCore()->getToolState().toggleMultipleSelect();
    };
    transportBar_->phoneActiveTool = [this]() -> juce::String
    {
        if (!arrangement_ || !arrangement_->getCore()) return "Select";
        return ArrangementEditor::toolName(arrangement_->getCore()->getToolState().getActiveTool());
    };
    transportBar_->phoneEditingTools = [this]
    {
        std::vector<DAW::TransportBar::PhoneToolEntry> entries;
        if (!arrangement_ || !arrangement_->getCore()) return entries;
        using Core = ArrangementEditor::ArrangementViewCore;
        using Tool = ArrangementEditor::EditorTool;
        juce::Component::SafePointer<Core> core(arrangement_->getCore());
        const auto active = core->getToolState().getActiveTool();
        for (const auto tool : {Tool::Select, Tool::MultiSelect, Tool::Split, Tool::Eraser,
                                Tool::Draw, Tool::Glue, Tool::Mute, Tool::Stretch, Tool::Zoom, Tool::TimeScrub})
        {
            if (tool == Tool::Glue)
            {
                entries.push_back({"Glue selected clips", [core] { if (core) core->requestGlueSelected(); }});
                continue;
            }
            auto label = juce::String(ArrangementEditor::toolName(tool));
            if (tool == Tool::Draw) label = "Draw automation";
            if (tool == Tool::TimeScrub) label = "Time Scrub (seek)";
            if (active == tool) label += " (Active)";
            entries.push_back({label, [core, tool] {
                if (!core) return;
                core->getToolState().toggleTool(tool);
            }});
            if (tool == Tool::Draw)
            {
                auto& bar = core->getToolbar();
                entries.push_back({bar.brushLabel(), [core] { if (core) core->getToolbar().toggleBrush(); },
                                   false, bar.canToggleBrush()});
            }
        }
        entries.push_back({core->getToolState().useTouchBladeSwipe() ? "Split: Swipe" : "Split: Tap",
            [core] { if (core) { auto& state=core->getToolState(); state.setTouchBladeSwipe(!state.useTouchBladeSwipe()); } }, true});
        auto& toolbar = core->getToolbar();
        entries.push_back({"Snap: " + toolbar.snapLabel(toolbar.getSelectedSnapModeIndex()), [core]
        {
            if (!core) return;
            juce::PopupMenu menu;
            auto& bar = core->getToolbar();
            for (int i = 0; i <= 8; ++i)
                menu.addItem(i + 1, bar.snapLabel(i), true, i == bar.getSelectedSnapModeIndex());
            ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options(), [core](int id)
            {
                if (core && id > 0) core->getToolbar().chooseSnapMode(id - 1);
            });
        }, true});
        entries.push_back({core->isHorizontalLocked() ? "Lock X: On" : "Lock X: Off",
                           [core] { if (core) core->toggleHorizontalLock(); }, true});
        entries.push_back({core->isViewOnly() ? "Free view: On" : "Free view: Off",
                           [core] { if (core) core->toggleViewOnly(); }});
        return entries;
    };
    transportBar_->phoneTransportTools = [this]
    {
        std::vector<DAW::TransportBar::PhoneToolEntry> entries;
        if (!arrangement_ || !arrangement_->getCore()) return entries;
        juce::Component::SafePointer<ArrangementEditor::ArrangementViewCore> core(arrangement_->getCore());
        auto& toolbar = core->getToolbar();
        entries.push_back({toolbar.isAutoArmEnabled() ? "Auto arm: On" : "Auto arm: Off",
                           [core] { if (core) core->getToolbar().toggleAutoArm(); }});
        entries.push_back({toolbar.isAutoPlaylistEnabled() ? "Auto playlist: On" : "Auto playlist: Off",
                           [core] { if (core) core->getToolbar().toggleAutoPlaylist(); }});
        return entries;
    };

    // Wire same quick-access to ArrangementView timeline toolbar
    if (arrangement_)
    {
        arrangement_->onQuickAccessSidePanel = quickAccessSidePanel;
        arrangement_->onQuickAccessFxBrowser = quickAccessFxBrowser;
    }

    // Startup scan dialog
    scanDialog_ = std::make_unique<DAW::PluginScanStartupDialog>(appCore_.getPluginScanner());
    appendMainStartupTrace("ctor.plugin-scan-dialog.created");
    scanDialog_->onScanComplete = [this]
    {
        if (pluginBrowser_) pluginBrowser_->refresh();
        // Startup should not auto-open panels. Keep everything closed unless the user opens it.
        if (slimeSidePanel_) slimeSidePanel_->setAnimationState(0.0f);
        if (browserChrome_)   browserChrome_->closePanel();
        resized();
        DAW::PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "MainComponent::scanComplete"
                + juce::String(appCore_.getPluginScanner().getCache().getCount())
                + " knownPluginCount=" + juce::String(appCore_.getPluginScanner().getKnownPlugins().getNumTypes())
                + " browserItemCount=" + juce::String(pluginBrowser_ ? pluginBrowser_->getVisiblePluginItemCount() : 0)
                + " sidePanelVisible=" + juce::String(pluginSidePanel_ && pluginSidePanel_->isVisible() ? 1 : 0)
                + " browserVisible=" + juce::String(pluginBrowser_ && pluginBrowser_->isVisible() ? 1 : 0));

        // Show startup panel on first launch after scan
        if (startupPanel_ && startupPanelMayBeShown_
            && (!loadingOverlay_ || !loadingOverlay_->hasActiveLoad()))
        {
            startupPanel_->setProjectName("APEX");
            startupPanel_->setPluginInfo(
                appCore_.getPluginScanner().getKnownPlugins().getNumTypes(),
                appCore_.getPluginScanner().getFailureStore().getCount());
            startupPanel_->addRecentFile(appCore_.getProjectManager().getProjectFile());
            startupPanel_->setVisible(true);
            startupPanel_->toFront(false);
        }
    };
    addChildComponent(scanDialog_.get());

    // Loading overlay — shown during project load
    loadingOverlay_ = std::make_unique<DAW::ProjectLoadingOverlay>();
    addChildComponent(loadingOverlay_.get());
    appCore_.getProjectManager().setLoadProgressCallback([this](const DAW::ProjectManager::LoadProgress& progress)
    {
        if (loadingOverlay_ == nullptr)
            return;
        // Restore callbacks use their own 0..1 scale. Leave the final
        // segment for the arrangement once all project listeners return.
        if (applyingPreparedProject_ && progress.fraction >= 1.0) return;
        const double overall = applyingPreparedProject_ ? 0.60 + progress.fraction * 0.31 : progress.fraction;
        loadingOverlay_->setProgress(progress.stage, progress.currentItem, overall, progress.determinate);
       #if JUCE_ANDROID
        if (applyingPreparedProject_ && progress.completed == 0)
            __android_log_print(ANDROID_LOG_INFO, "APEX_PROJECT_OPEN", "phase=%s at=%.1f",
                progress.stage.toRawUTF8(), juce::Time::getMillisecondCounterHiRes());
       #endif
        // Do not flush the whole peer while the model is between restore
        // stages; unrelated invalid components must never paint partial state.
        loadingOverlay_->repaint();
    });

    // Startup panel — shown after first scan
    startupPanel_ = std::make_unique<DAW::StartupPanel>();
    appendMainStartupTrace("ctor.startup-panel.created");
    // Closing the start page is an explicit choice. An in-flight plugin scan
    // must never resurrect it over an active user session.
    startupPanel_->onDismissed = [this]
    {
        appCore_.getProjectManager().setStartupPreview(false);
        DAW::BootAudioHandoff::finish();
        startupPanelMayBeShown_ = false;
       #if JUCE_ANDROID || JUCE_IOS
        // Show the genuine movable MixerWindow above the track arranger,
        // never behind the later-added timeline and taskbar components.
        if (mixerWindow_ && mixerWindow_->isVisible())
        {
            mixerWindow_->toFront(false);
            if (mixerBubble_) mixerBubble_->setVisible(false);
        }
       #endif
    };
    startupPanel_->onNewProject = []
    {
        // Use the same recording and unsaved-work checks as the menu and keyboard.
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectNew);
    };
    startupPanel_->onOpenProject = [this]
    {
       #if JUCE_ANDROID || JUCE_IOS
        showProjectBrowser();
       #else
        DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectOpen);
       #endif
    };
    startupPanel_->onAudioSettings = [this]
    {
        // Hiding the page exposes the editable workspace.
        appCore_.getProjectManager().setStartupPreview(false);
        DAW::BootAudioHandoff::finish();
        if (startupPanel_)
            startupPanel_->setVisible(false);
        showAudioDevicePanel();
    };
    startupPanel_->onOpenRecent = [this](const juce::File& file)
    {
        openLocalProject(file);
    };
    if (menuBar_)
        menuBar_->recentProjects = [this] { return startupPanel_->recentProjects(); };
    startupPanel_->onUpgradeProject = [this]
    {
        juce::Component::SafePointer<MainComponent> safeThis(this);
        auto chooser = std::make_shared<juce::FileChooser>(
            "Select the project file to upgrade",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.dawproj");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis, chooser](const juce::FileChooser& fc)
            {
                if (auto* self = safeThis.getComponent())
                {
                    auto file = fc.getResult();
                    if (file.existsAsFile())
                        self->upgradeProjectFile(file);
                }
            });
    };
    addChildComponent(startupPanel_.get());
    DAW::StartupProgressCore::reach(65);
    startupPanel_->onRescanPlugins = mixerPanel_->onRescanPlugins;

    updateWindowTitle();

    if (appCore_.getTrackManager().getNumTracks() > 0)
    {
        auto firstTrackId = appCore_.getTrackManager().getTrack(0)->getID();
        mixerPanel_->selectTrack(firstTrackId);
            DAW::PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "MainComponent::defaultTrackSelection"
                " selectedTrack=\"" + firstTrackId + "\"");
    }

    syncFolderCollapseState();

    juce::Component::SafePointer<MainComponent> safeThis(this);
    juce::MessageManager::callAsync([safeThis]()
    {
        if (auto* self = safeThis.getComponent())
            self->startPluginScanIfNeeded();
    });

    // Force startup layout: Timeline + Mixer only. Everything else must stay closed
    // until the user opens it (no state restore surprises).
    if (slimeSidePanel_) slimeSidePanel_->setAnimationState(0.0f);
    if (browserChrome_)   browserChrome_->closePanel();
    if (pianoRollWindow_) pianoRollWindow_->setVisible(false);
    if (clipPropertiesWindow_) clipPropertiesWindow_->setVisible(false);

   #if JUCE_DEBUG
    // FPS overlay (Debug only)
    addAndMakeVisible(fpsOverlay_);
   #endif
    appendMainStartupTrace("ctor.audio-init-deferred");
    DAW::StartupProgressCore::reach(72);

    // Bubble taskbar - shows minimized floating windows (not mixer)
    bubbleTaskbar_ = std::make_unique<DAW::BubbleTaskbar>();
    addAndMakeVisible(bubbleTaskbar_.get());

    bubblegumTaskbar_ = std::make_unique<DAW::BubblegumTaskbarComponent>();
    {
        auto cfg = bubblegumTaskbar_->getConfig();
        cfg.paintTitle = false;
        bubblegumTaskbar_->setConfig(cfg);
    }
    addAndMakeVisible(bubblegumTaskbar_.get());

    // Register floating windows with bubble taskbar by category
    bubbleTaskbar_->registerWindow("tracklist", "Track List", "Workspace", [this]
    {
        trackListWindow_->setVisible(true);
        trackListWindow_->restoreIfMinimized();
        trackListW_ = 220;
        bubbleTaskbar_->setWindowMinimized("tracklist", false);
        resized();
    });

    trackListWindow_->onMinimized = [this]
    {
        trackListWindow_->setVisible(false);
        bubbleTaskbar_->setWindowMinimized("tracklist", true);
    };
    trackListWindow_->onRestored = [this]
    {
        bubbleTaskbar_->setWindowMinimized("tracklist", false);
    };

    // Mixer bubble - dedicated Messenger-style bubble for the mixer
    mixerBubble_ = std::make_unique<DAW::MixerBubble>();
    mixerBubble_->setInterceptsMouseClicks(true, true);
    mixerBubble_->onClicked = [this]
    {
        if (portraitMixerLayout()) { setInlineMixOpen(true); resized(); return; }
            if (!mixerDocked_)
        {
            mixerWindow_->setVisible(true);
            mixerWindow_->restoreIfMinimized();
            mixerWindow_->toFront(false);
            mixerBubble_->setVisible(false);
        }
    };
    addAndMakeVisible(mixerBubble_.get()); // visible from start - mixer starts in bubble
    mixerBubble_->setBounds(getLocalBounds());
    mixerBubble_->toFront(false);

    mixerWindow_->onMinimized = [this]
    {
        mixerWindow_->setVisible(false);
        mixerBubble_->setVisible(!usesPhoneMixerPresentation());
        if (!usesPhoneMixerPresentation())
            mixerBubble_->toFront(false);
        resized();
    };
    mixerWindow_->onRestored = [this]
    {
        mixerBubble_->setVisible(false);
    };

   #if JUCE_ANDROID || JUCE_IOS
    // Phones start on Arrangement. The Mixer launcher expands portrait track headers.
    // Tablets use the same mobile presentation and optional routing workspace.
    if (usesPhoneMixerPresentation())
    {
        mixerDocked_ = false;
        mixerPanel_->setDockedState(false);
        mixerWindow_->setVisible(false);
        mixerBubble_->setVisible(false);
    }
   #endif

    // Timeline bubble - shows when timeline window is minimized/closed
    timelineBubble_ = std::make_unique<DAW::TimelineBubble>();
    timelineBubble_->onClicked = [this]
    {
        timelineWindow_->setVisible(true);
        timelineWindow_->restoreIfMinimized();
        timelineWindow_->toFront(false);
        if (trackListWindow_ && trackListW_ > 0)
            trackListWindow_->setVisible(true);
        timelineBubble_->setVisible(false);
        resized();
    };
    addChildComponent(timelineBubble_.get()); // hidden - timeline starts open

    // Master bubble - hub that can store feature bubbles
    masterBubble_ = std::make_unique<DAW::MasterBubble>();
    addChildComponent(masterBubble_.get()); // hidden until a slot is stored

    // Marker bubble - section navigation
    markerBubble_ = std::make_unique<DAW::MarkerBubble>(appCore_.getMarkerManager());
    markerBubble_->onJumpToPosition = [this](DAW::SamplePosition pos)
    {
        appCore_.getTransport().setPosition(pos);
        arrangement_->repaint();
    };
    addChildComponent(markerBubble_.get());
    markerBubble_->setVisible(false);

    // Bubblegum Orb - floating global launcher (primary Bubblegum control)
    bubblegumOrb_ = std::make_unique<DAW::BubblegumOrbComponent>();
    bubblegumOrb_->setBubblegumSystem(&appCore_.getBubblegumV2());

    // Bubblegum V2 floating send panel - lives on MainComponent, not inside mixer
    bubblegumPanel_ = std::make_unique<DAW::BubblegumV2PanelUI>();
    bubblegumPanel_->bind(&appCore_.getBubblegumV2(), &appCore_.getTrackManager());
   #if JUCE_ANDROID || JUCE_IOS
   #if JUCE_IOS
    bubblegumPanel_->setPhonePresentation(true, DAW::mobile::isIPad());
   #else
    bubblegumPanel_->setPhonePresentation(true);
   #endif
    bubblegumPanel_->setMobileMatrixEnabled(mixerPanel_->mobileRoutingVisualsEnabled());
   #endif
    bubblegumPanel_->onIsMasterSelected = [this]
    {
        auto& mgr = appCore_.getTrackManager();
        if (!mgr.hasMasterTrack() || !mixerPanel_)
            return false;
        return mixerPanel_->getSelectedTrackId() == mgr.getMasterTrack()->getID();
    };
    appCore_.getBubblegumV2().onTopologyMutationRequested = [this](std::function<void()> mutation, const juce::String& description)
    {
        executeTopologyCommand(std::move(mutation), description);
    };
    appCore_.getBubblegumV2().onContinuousTopologyGestureBegin = [this](const juce::String& description)
    {
        beginContinuousTopologyGesture(description);
    };
    appCore_.getBubblegumV2().onContinuousTopologyGestureCommit = [this](const juce::String& description)
    {
        commitContinuousTopologyGesture(description);
    };
    // Hide routing graphics and endpoints while the Matrix owns the workspace.
    bubblegumPanel_->onMatrixVisibilityChanged = [this]
    {
        if (!usesPhoneMixerPresentation())
            offscreenEndpoint_.setVisible(!bubblegumPanel_->isDesktopMatrixOpen());
        refreshBubblegumOffscreenState();
    };
    bubblegumPanel_->onCloseRequested = [this]
    {
        // X button on panel ? deactivate Bubblegum system + collapse to orb
        DBG("[MainComponent] Bubblegum panel X close requested");
        mixerPanel_->deactivateBubblegumMode();
    };
    appCore_.getBubblegumV2().onLevelCommitted = [this](const auto& edit, const juce::String& label)
    {
        CommandManager::getInstance().execute(std::make_unique<DAW::BubblegumSendLevelCommand>(
            appCore_.getBubblegumV2(), edit, label));
    };
    cableOverlay_.onLevelChanged = [this](const auto& source, const auto& target)
    {
        if (bubblegumPanel_) bubblegumPanel_->sendLevelChanged(source, target);
    };
    cableOverlay_.onDialChanged = [this]
    {
        if (bubblegumPanel_ && bubblegumPanel_->isVisible())
            bubblegumPanel_->refresh();
    };
    cableOverlay_.onSendCreated = [this]
    {
        refreshBubblegumFeedback();
        if (quickSendMode_.isActive()) updateQuickSendUI();
        if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    };
    bubblegumPanel_->onSendChanged = [this]
    {
        // Send toggled in Bubblegum panel ? immediately refresh feedback in mixer + timeline
        auto& bgV2 = appCore_.getBubblegumV2();
        auto srcId = bgV2.sourceSync.getSourceTrackId();
        DBG("[MainComponent] onSendChanged fired -> refreshing feedback, source=" + srcId);
        if (mixerPanel_)
            mixerPanel_->debugLastSendToggle_ = "Src=" + srcId;
        refreshBubblegumFeedback();
        cableOverlay_.requestTopologyRefresh();
    };
    addChildComponent(bubblegumPanel_.get());
    offscreenEndpoint_.setSendsPanel(bubblegumPanel_.get());

    // Wire mixer ? floating panel toggle
    mixerPanel_->onBubblegumToggled = [this](bool active)
    {
        if (active) showBubblegumPanel();
        else        hideBubblegumPanel();

        if (mixerWindow_ && mixerPanel_)
        {
            mixerWindow_->bgActive = active;
            mixerWindow_->cableVisible = mixerPanel_->areCablesVisible();
            mixerWindow_->refreshToolbar();
        }
        cableOverlay_.notifyMotion();
    };

    DBG("[MainComponent] Bubblegum instance audit:"
        " orbCreated=1"
        " bgV2System=0x" + juce::String::toHexString((juce::pointer_sized_int)&appCore_.getBubblegumV2())
        + " mixerPanel_bgV2_bound=" + juce::String(mixerPanel_ != nullptr ? 1 : 0)
        + " routingGraph=" + juce::String(appCore_.getBubblegumV2().routingGraph != nullptr ? 1 : 0)
        + " trackManager=" + juce::String(appCore_.getBubblegumV2().trackManager != nullptr ? 1 : 0));
    bubblegumOrb_->onClicked = [this]
    {
        auto& bgV2 = appCore_.getBubblegumV2();
        auto selectedId = appCore_.getState().selectedTrackID.getValue().toString();
        DBG("[MainComponent::orbClicked] STEP 2: toggleBubblegumUI() entered"
            " wasActive=" + juce::String(bgV2.isActive() ? 1 : 0)
            + " selectedTrack=" + selectedId
            + " mixerWindowVisible=" + juce::String(mixerWindow_->isVisible() ? 1 : 0)
            + " mixerDocked=" + juce::String(mixerDocked_ ? 1 : 0));

        // Ensure mixer is visible
        if (!portraitMixerLayout() && !mixerWindow_->isVisible() && !mixerDocked_)
        {
            DBG("[MainComponent::orbClicked] opening mixer window");
            mixerWindow_->setVisible(true);
            mixerWindow_->restoreIfMinimized();
            mixerWindow_->toFront(false);
            mixerBubble_->setVisible(false);
        }

        // Toggle via single source of truth
        if (bgV2.isActive())
        {
            DBG("[MainComponent::orbClicked] STEP 3: deactivateBubblegumMode()");
            mixerPanel_->deactivateBubblegumMode();
            if (mixerPanel_) mixerPanel_->debugLastLauncher_ = "Orb(deactivate)";
        }
        else
        {
            // Use the currently selected track as source (not first track)
            DAW::TrackID sourceId = appCore_.getState().selectedTrackID.getValue();
            if (sourceId.isEmpty() && appCore_.getTrackManager().getNumTracks() > 0)
                sourceId = appCore_.getTrackManager().getTrack(0)->getID();
            DBG("[MainComponent::orbClicked] STEP 3: activateBubblegumMode(source=" + sourceId + ")");
            if (mixerPanel_) mixerPanel_->debugLastLauncher_ = "Orb";
            mixerPanel_->activateBubblegumMode(sourceId);
            // Floating panel shown via onBubblegumToggled callback
        }

        DBG("[MainComponent::orbClicked] STEP 8-9: done, isActive now=" + juce::String(bgV2.isActive() ? 1 : 0)
            + " panel.isOpen=" + juce::String(bgV2.panel.isOpen() ? 1 : 0)
            + " source=" + bgV2.sourceSync.getSourceTrackId()
            + " targets=" + juce::String(bgV2.targetList.getCount()));
    };
    bubblegumOrb_->getSourceTrackLevel = [this]() -> float
    {
        auto& bgV2 = appCore_.getBubblegumV2();
        auto srcId = bgV2.sourceSync.getSourceTrackId();
        if (srcId.isEmpty()) return 0.f;
        auto& tm = appCore_.getTrackManager();
        for (int i = 0; i < tm.getNumTracks(); ++i)
        {
            auto* t = tm.getTrack(i);
            if (t && t->getID() == srcId)
                return t->getPeakLevel();
        }
        return 0.f;
    };
    addAndMakeVisible(bubblegumOrb_.get());

    // -- Selected-track peak bubble ----------------------------------------
    peakBubble_.setMeterManager(&appCore_.getTrackPeakMeterManager());
    peakBubble_.setApplicationState(&appCore_.getState());
    peakBubble_.setCloseToBubble(false);
    peakBubble_.setTrackNameResolver([this](const juce::String& id) -> juce::String
    {
        if (auto* t = appCore_.getTrackManager().getTrack(id))
            return t->getName();
        return {};
    });
    peakBubble_.setSize(DAW::SelectedTrackPeakBubbleComponent::preferredWidth(),
                        DAW::SelectedTrackPeakBubbleComponent::preferredHeight());
    addChildComponent(peakBubble_);  // visible only when a track is selected
    peakBubble_.toFront(false);
    virtualCursor_ = std::make_unique<DAW::VirtualCursor>();
    virtualCursor_->setMode(appCore_.getInteractionManager().getMode());
    addAndMakeVisible(virtualCursor_.get());
    virtualCursor_->toFront(false);

    // Settings panel (floating, hidden by default)
    settingsPanel_ = std::make_unique<DAW::SettingsPanel>();
    appendMainStartupTrace("ctor.settings-panel.created");
    settingsPanel_->onOpenLinkAudio = [this] {
        settingsPanel_->setVisible(false);
        linkAudio_.setVisible(true);
        linkAudio_.toFront(true);
    };
    settingsPanel_->setGamepadManager(&appCore_.getGamepadManager());
    settingsPanel_->setInteractionManager(&appCore_.getInteractionManager());
    settingsPanel_->getGamepadToggle()->onClick = [this](bool enabled)
    {
        appCore_.setGamepadEnabled(enabled);
    };
    settingsPanel_->getWaveformScrollToggle()->onClick = [this](bool enabled)
    {
        if (arrangement_)
            arrangement_->setKeepWaveformsVisibleWhileScrolling(enabled);
    };
    settingsPanel_->onBubblegumRoutingSettingsChanged = [this](bool autoScroll, bool autoClose, bool keepCables, bool keepOffscreen)
    {
        auto& state = appCore_.getState();
        state.bubblegumOffscreenAutoScroll.setValue(autoScroll);
        state.bubblegumOffscreenAutoClose.setValue(autoClose);
        state.bubblegumKeepCablesVisibleWhenClosed.setValue(keepCables);
        state.bubblegumKeepOffscreenVisibleWhenClosed.setValue(keepOffscreen);

        offscreenEndpoint_.setPopupRowClickBehavior(autoScroll, autoClose);
        if (mixerPanel_)
        {
            mixerPanel_->setCableForceVisible(keepCables);
            mixerPanel_->setOffscreenForceVisible(keepOffscreen);
        }

        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
    };
    settingsPanel_->onFolderDropModeChanged = [this](int mode)
    {
        appCore_.getState().folderDropMode.setValue(mode);
    };

    settingsPanel_->onAutoFadeOnSplitChanged = [this](bool enabled)
    {
        appCore_.getState().autoFadeOnClipSplit.setValue(enabled);
    };

    settingsPanel_->onAllTracksFullDepthChanged = [this](bool v)
    {
        if (mixerPanel_) mixerPanel_->setAllTracksFullDepth(v);
    };

    settingsPanel_->onBubblegumSelectedTrackColourChanged = [this](DAW::BubblegumAppearanceSettings::PaletteFamily family,
                                                                   int presetIndex,
                                                                   juce::Colour colour)
    {
        auto& state = appCore_.getState();
        state.bubblegumSelectedTrackPaletteFamily.setValue((int) family);
        state.bubblegumSelectedTrackPaletteIndex.setValue(presetIndex);
        state.bubblegumSelectedTrackColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
        if (mixerPanel_)
            mixerPanel_->setBubblegumSelectedAccentColour(colour);
    };

    settingsPanel_->onBubblegumCableColourChanged = [this](DAW::BubblegumAppearanceSettings::PaletteFamily family,
                                                           int presetIndex,
                                                           juce::Colour colour)
    {
        auto& state = appCore_.getState();
        state.bubblegumCablePaletteFamily.setValue((int) family);
        state.bubblegumCablePaletteIndex.setValue(presetIndex);
        state.bubblegumCableColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
        cableOverlay_.setCableAccentColour(colour);
    };

    settingsPanel_->onBubblegumRoutingTargetColourChanged = [this](juce::Colour colour)
    {
        appCore_.getState().bubblegumRoutingTargetColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
        if (mixerPanel_)
            mixerPanel_->setBubblegumTargetAccentColour(colour);
    };

    settingsPanel_->onBubblegumCableThicknessChanged = [this](float thickness)
    {
        appCore_.getState().bubblegumCableThickness.setValue(thickness);
        auto style = cableOverlay_.getRenderStyle();
        style.baseThickness = thickness;
        cableOverlay_.setRenderStyle(style);
        cableOverlay_.repaint();
    };

    settingsPanel_->onMasterTrackAccentColourChanged = [this](juce::Colour colour)
    {
        appCore_.getState().bubblegumMasterAccentColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
        if (mixerPanel_)
            mixerPanel_->setMasterAccentColour(colour);
    };

    settingsPanel_->onBubblegumSendPillModeChanged = [this](int mode)
    {
        appCore_.getState().bubblegumSendPillMode.setValue(mode);
        if (mixerPanel_)
            mixerPanel_->setBubblegumSendPillDisplayMode(mode);
    };

    settingsPanel_->onShowSendBadgesChanged = [this](bool show)
    {
        appCore_.getState().showSendBadges.setValue(show);
        cableOverlay_.setShowSendBadges(show);
    };

    settingsPanel_->onShowSidechainBadgesChanged = [this](bool show)
    {
        appCore_.getState().showSidechainBadges.setValue(show);
        cableOverlay_.setShowSidechainBadges(show);
    };

    settingsPanel_->onSidechainCableThicknessChanged = [this](float thickness)
    {
        appCore_.getState().sidechainCableThickness.setValue(thickness);
        cableOverlay_.setSidechainCableThickness(thickness);
    };

    if (auto* appearancePanel = settingsPanel_->getBubblegumAppearancePanel())
    {
        appearancePanel->onSelectedSphereColourChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumSelectedSphereColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            if (mixerPanel_)
                mixerPanel_->setBubblegumSelectedSphereColour(colour);
        };

        appearancePanel->onSelectedParticleColourChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumSelectedParticleColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            if (mixerPanel_)
                mixerPanel_->setBubblegumSelectedParticleColour(colour);
        };

        appearancePanel->onCableBodyTopChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableBodyTopColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.bodyTop = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onCableCoreTopChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableCoreTopColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.coreTop = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onCableCoreBottomChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableCoreBottomColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.coreBottom = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onCableMistTopChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableMistTopColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.mistTop = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onCableMistBottomChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableMistBottomColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.mistBottom = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onCableDropletChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableDropletColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.droplet = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onCableShadowChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumCableShadowColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            auto style = cableOverlay_.getRenderStyle();
            style.shadow = colour;
            cableOverlay_.setRenderStyle(style);
        };

        appearancePanel->onSidechainCableColourChanged = [this](juce::Colour colour)
        {
            appCore_.getState().bubblegumSidechainCableColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            appCore_.getBubblegumV2().setSidechainCableColour(colour, colour.brighter(0.55f));
            if (mixerPanel_)
                mixerPanel_->repaint();
            cableOverlay_.repaint();
        };

        appearancePanel->onApplyCableColourToRoutingTargets = [this]()
        {
            auto colour = cableOverlay_.getCableAccentColour();
            appCore_.getState().bubblegumRoutingTargetColour.setValue(juce::String::toHexString(static_cast<int64_t>(colour.getARGB())));
            if (mixerPanel_)
                mixerPanel_->setBubblegumTargetAccentColour(colour);
        };

        appearancePanel->onApplyRoutingTargetColourToCables = [this]()
        {
            auto colour = parseStoredColour(appCore_.getState().bubblegumRoutingTargetColour.getValue(), cableOverlay_.getCableAccentColour());
            auto style = cableOverlay_.getRenderStyle();
            style.bodyBottom = colour;
            cableOverlay_.setRenderStyle(style);
            cableOverlay_.setCableAccentColour(colour);
        };
    }

    settingsPanel_->onSelectedTabChanged = [this](int index)
    {
        appCore_.getState().settingsSelectedTab.setValue(index);
    };

    {
        auto& state = appCore_.getState();
        const bool autoScroll = static_cast<bool>(state.bubblegumOffscreenAutoScroll.getValue());
        const bool autoClose = static_cast<bool>(state.bubblegumOffscreenAutoClose.getValue());
        const bool keepCables = static_cast<bool>(state.bubblegumKeepCablesVisibleWhenClosed.getValue());
        const bool keepOffscreen = static_cast<bool>(state.bubblegumKeepOffscreenVisibleWhenClosed.getValue());
        const bool autoFadeOnSplit = static_cast<bool>(state.autoFadeOnClipSplit.getValue());
        const int folderDropMode = (int) state.folderDropMode.getValue();
        const auto selectedTrackFamily = (DAW::BubblegumAppearanceSettings::PaletteFamily) (int) state.bubblegumSelectedTrackPaletteFamily.getValue();
        const int selectedTrackIndex = (int) state.bubblegumSelectedTrackPaletteIndex.getValue();
        const auto cableFamily = (DAW::BubblegumAppearanceSettings::PaletteFamily) (int) state.bubblegumCablePaletteFamily.getValue();
        const int cableIndex = (int) state.bubblegumCablePaletteIndex.getValue();
        const int settingsTabIndex = (int) state.settingsSelectedTab.getValue();
        const auto selectedTrackColour = parseStoredColour(state.bubblegumSelectedTrackColour.getValue(),
                                                           DAW::BubblegumAppearanceSettings::resolveColour(false, selectedTrackFamily, selectedTrackIndex));
        const auto cableColour = parseStoredColour(state.bubblegumCableColour.getValue(),
                                                   DAW::BubblegumAppearanceSettings::resolveColour(true, cableFamily, cableIndex));
        const auto sidechainCableColour = parseStoredColour(state.bubblegumSidechainCableColour.getValue(), juce::Colour(0xFF3A7BD5));
        const auto routingTargetColour = parseStoredColour(state.bubblegumRoutingTargetColour.getValue(), selectedTrackColour);
        const auto selectedSphereColour = parseStoredColour(state.bubblegumSelectedSphereColour.getValue(), juce::Colour(0xFF1A1A1A));
        const auto selectedParticleColour = parseStoredColour(state.bubblegumSelectedParticleColour.getValue(), selectedTrackColour.brighter(0.2f));
        const auto cableBodyTopColour = parseStoredColour(state.bubblegumCableBodyTopColour.getValue(), cableColour.interpolatedWith(juce::Colours::white, 0.70f));
        const auto cableCoreTopColour = parseStoredColour(state.bubblegumCableCoreTopColour.getValue(), cableColour.interpolatedWith(juce::Colours::white, 0.88f));
        const auto cableCoreBottomColour = parseStoredColour(state.bubblegumCableCoreBottomColour.getValue(), cableColour.withAlpha(0.28f));
        const auto cableMistTopColour = parseStoredColour(state.bubblegumCableMistTopColour.getValue(), cableColour.interpolatedWith(juce::Colours::white, 0.80f).withAlpha(0.03f));
        const auto cableMistBottomColour = parseStoredColour(state.bubblegumCableMistBottomColour.getValue(), cableColour.withAlpha(0.10f));
        const auto cableDropletColour = parseStoredColour(state.bubblegumCableDropletColour.getValue(), cableColour.interpolatedWith(juce::Colours::white, 0.92f).withAlpha(0.42f));
        const auto cableShadowColour = parseStoredColour(state.bubblegumCableShadowColour.getValue(), cableColour.darker(1.8f).withAlpha(0.16f));
        const float cableThickness = (float) state.bubblegumCableThickness.getValue();
        const int sendPillMode = (int) state.bubblegumSendPillMode.getValue();
        const auto masterAccentColour = parseStoredColour(state.bubblegumMasterAccentColour.getValue(), juce::Colour(0xFFCC9900));

        settingsPanel_->setBubblegumRoutingSettings(autoScroll, autoClose, keepCables, keepOffscreen);
        settingsPanel_->setFolderDropMode(folderDropMode);
        settingsPanel_->setAutoFadeOnSplitEnabled(autoFadeOnSplit);
        settingsPanel_->setBubblegumSelectedTrackColourState(selectedTrackFamily, selectedTrackIndex, selectedTrackColour);
        settingsPanel_->setBubblegumCableColourState(cableFamily, cableIndex, cableColour);
        settingsPanel_->setBubblegumSidechainCableColour(sidechainCableColour);
        settingsPanel_->setSelectedTabIndex(settingsTabIndex);
        offscreenEndpoint_.setPopupRowClickBehavior(autoScroll, autoClose);
        if (mixerPanel_)
        {
            mixerPanel_->setCableForceVisible(keepCables);
            mixerPanel_->setOffscreenForceVisible(keepOffscreen);
            mixerPanel_->setBubblegumSelectedAccentColour(selectedTrackColour);
            mixerPanel_->setBubblegumSelectedSphereColour(selectedSphereColour);
            mixerPanel_->setBubblegumSelectedParticleColour(selectedParticleColour);
            mixerPanel_->setBubblegumTargetAccentColour(routingTargetColour);
            mixerPanel_->setBubblegumSendPillDisplayMode(sendPillMode);
            mixerPanel_->setMasterAccentColour(masterAccentColour);
        }
        cableOverlay_.setCableAccentColour(cableColour);
        appCore_.getBubblegumV2().setSidechainCableColour(sidechainCableColour, sidechainCableColour.brighter(0.55f));
        {
            auto style = cableOverlay_.getRenderStyle();
            style.baseThickness = cableThickness > 0.0f ? cableThickness : style.baseThickness;
            style.bodyTop = cableBodyTopColour;
            style.coreTop = cableCoreTopColour;
            style.coreBottom = cableCoreBottomColour;
            style.mistTop = cableMistTopColour;
            style.mistBottom = cableMistBottomColour;
            style.droplet = cableDropletColour;
            style.shadow = cableShadowColour;
            cableOverlay_.setRenderStyle(style);
        }

        DBG("Bubblegum settings: autoScroll=" << (int)autoScroll
            << " autoClose=" << (int)autoClose
            << " keepCablesVisible=" << (int)keepCables);
    }

    // Audio Device floating panel is created lazily when opened. Constructing JUCE's
    // device selector at startup can probe ASIO drivers before the DAW has selected
    // a safe default backend.

    // Control Room floating panel
    controlRoomPanel_ = std::make_unique<DAW::ControlRoomSettingsUI>(appCore_.getControlRoom());
    addChildComponent(controlRoomPanel_.get());

    // Wire settings panel buttons to show floating panels
    settingsPanel_->onOpenAudioDevice = [this]
    {
        showAudioDevicePanel();
    };
    settingsPanel_->onOpenControlRoom = [this]
    {
        bool vis = !controlRoomPanel_->isVisible();
        controlRoomPanel_->setVisible(vis);
        if (vis)
        {
            controlRoomPanel_->setBounds(getWidth() / 2 - 180, 100, 360, 480);
            controlRoomPanel_->toFront(true);
        }
    };

    // Wire settings panel [?] help button
    settingsPanel_->onOpenShortcutHelp = [this]
    {
        if (!shortcutHelpWindow_)
        {
            shortcutHelpWindow_ = std::make_unique<DAW::ShortcutHelpFloatingWindow>();
            shortcutHelpWindow_->onCloseClicked = [this]
            {
                shortcutHelpWindow_->setVisible(false);
            };
            addChildComponent(shortcutHelpWindow_.get());
        }
        bool vis = !shortcutHelpWindow_->isVisible();
        shortcutHelpWindow_->setVisible(vis);
        if (vis)
        {
            // Default position: center of window
            if (shortcutHelpWindow_->getPosition().isOrigin())
                shortcutHelpWindow_->setBounds(
                    getWidth() / 2 - 260, 80, 520, 560);
            shortcutHelpWindow_->toFront(true);
        }
    };

    settingsPanel_->onKeyboardDone = [this] { grabKeyboardFocus(); };

    // -- Action handler registrations -----------------------------------------
    auto& am = DAW::ActionManager::getInstance();
    auto& tm = appCore_.getTrackManager();

    regProjectNew_ = am.scoped(DAW::ActionID::ProjectNew, [this]
    {
        confirmProjectSwitch([this]
        {
            // New Project clears the session only. The plug-in registry is
            // application-global and must survive this transition.
            DAW::BootAudioHandoff::finish();
            if (!appCore_.getProjectManager().newProject())
            {
                juce::Logger::writeToLog("[PROJECT] New Project failed: "
                    + appCore_.getProjectManager().getLastLoadError());
                return;
            }
            // projectLoaded() dismisses the startup page after success.
            updateWindowTitle();
            resized();
            if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
            refreshBubblegumOffscreenState();
            cableOverlay_.repaint();
        });
    });

    regProjectOpen_ = am.scoped(DAW::ActionID::ProjectOpen, [this]
    {
        juce::Component::SafePointer<MainComponent> safeThis(this);
        auto chooser = std::make_shared<juce::FileChooser>(
            "Open Project",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
           #if JUCE_ANDROID || JUCE_IOS
            "*"
           #else
            "*.apex;*.dawproj;*.apexzip;*.zip"
           #endif
            );
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis, chooser, session = projectSession_](const juce::FileChooser& fc)
            {
                if (!safeThis || safeThis->projectSession_ != session) return;
                const auto url = fc.getURLResult();
                if (!url.isEmpty()) safeThis->openProjectURL(url);
            });
    });

    regProjectSave_ = am.scoped(DAW::ActionID::ProjectSave, [this] { saveCurrentProject(); });
    regProjectSaveAs_ = am.scoped(DAW::ActionID::ProjectSaveAs, [this] { beginProjectWrite(ProjectAction::saveAs); });

    regImportFiles_ = am.scoped(DAW::ActionID::ImportFiles, [this]
    {
        juce::Component::SafePointer<MainComponent> safeThis(this);
        auto chooser = std::make_shared<juce::FileChooser>(
            "Import Audio",
            juce::File::getSpecialLocation(juce::File::userMusicDirectory),
           #if JUCE_ANDROID
            "*"); // Providers sometimes label WhatsApp voice notes as application/octet-stream.
           #else
            DAW::AudioImport::wildcard());
           #endif
        chooser->launchAsync(juce::FileBrowserComponent::openMode
                             | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::canSelectMultipleItems,
            [safeThis, chooser](const juce::FileChooser& fc)
            {
                if (auto* self = safeThis.getComponent())
                {
                    auto selectedTrackId = self->appCore_.getState().selectedTrackID.getValue().toString();
                    const auto insertPos = self->appCore_.getTransport().getPosition();
                   #if JUCE_ANDROID || JUCE_IOS
                    auto urls = fc.getURLResults();
                    if (urls.isEmpty())
                        return;
                    if (self->arrangement_ == nullptr
                        || !self->arrangement_->queueAndroidAudioURLs(urls, selectedTrackId, insertPos))
                        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                            "Audio import", "Audio import is unavailable or already running.");
                   #else
                    auto files = fc.getResults();
                    if (!files.isEmpty() && self->arrangement_ != nullptr)
                        self->arrangement_->queueAudioFilesForImport(files, selectedTrackId, insertPos);
                   #endif
                }
            });
    });

    regLoop_ = am.scoped(DAW::ActionID::TransportToggleLoop, [this]
    {
        auto& transport = appCore_.getTransport();
        const auto range = transport.getLoopRange();
        if (!transport.isLooping() && range.second <= range.first)
        {
            const auto start = transport.getPosition();
            const double sr = juce::jmax(1.0, appCore_.getCurrentSampleRate());
            transport.setLoopRange(start, start + (DAW::SamplePosition)std::llround(sr * 240.0 / juce::jmax(1.0, transport.getTempo())));
        }
        transport.setLooping(!transport.isLooping());
        appCore_.markProjectDirty("loop_toggle");
    });
    regPlayStop_ = am.scoped(DAW::ActionID::TransportPlayStop, [this]
    {
        juce::Logger::writeToLog ("[AUTO-TRANSPORT] MainComponent TransportPlayStop handler called");

        // Single canonical spacebar handler:
        // stop (and return to play-start) when playing or recording,
        // play from current position when stopped.
        auto& transport = appCore_.getTransport();
        if (transport.isPlaying() || transport.isRecording())
            transport.stop();
        else
            transport.play();
    });

    regSettings_ = am.scoped(DAW::ActionID::TransportStop, [this]
    {
        appCore_.getTransport().stop();
    });

    regJumpStart_ = am.scoped(DAW::ActionID::TransportJumpStart, [this]
    {
        appCore_.getTransport().returnToZero();
    });

    using KeyAction = DAW::ActionID;
    for (const auto action : {KeyAction::ClipCut, KeyAction::ClipCopy, KeyAction::ClipPaste,
                              KeyAction::ClipDeselect, KeyAction::ClipDuplicate, KeyAction::ClipSplit,
                              KeyAction::ClipGlue, KeyAction::ToolSelect, KeyAction::ToolSplit,
                              KeyAction::ToolEraser, KeyAction::ToolDraw, KeyAction::ToolStretch,
                              KeyAction::ToolMute, KeyAction::ToolZoom, KeyAction::ToolScrub})
        shortcutActions_.push_back(am.scoped(action, [this, action]
        {
            if (arrangement_ && arrangement_->getCore())
                arrangement_->getCore()->performKeyboardEdit(action);
        }));

    shortcutActions_.push_back(am.scoped(KeyAction::ZoomOut, [this] { applyTimelineZoom(false, false); }));
    shortcutActions_.push_back(am.scoped(KeyAction::ZoomIn, [this] { applyTimelineZoom(false, true); }));
    shortcutActions_.push_back(am.scoped(KeyAction::ZoomVerticalIn, [this] { applyTimelineZoom(true, true); }));
    shortcutActions_.push_back(am.scoped(KeyAction::ZoomVerticalOut, [this] { applyTimelineZoom(true, false); }));
    shortcutActions_.push_back(am.scoped(KeyAction::TrackPrevious, [this] { cycleMixerSelection(-1); }));
    shortcutActions_.push_back(am.scoped(KeyAction::TrackNext, [this] { cycleMixerSelection(1); }));
    shortcutActions_.push_back(am.scoped(KeyAction::RenderExportMix, [this] { showExportAudioDialog(); }));
    shortcutActions_.push_back(am.scoped(KeyAction::TransportJumpEnd, [this]
    {
        if (transportBar_) appCore_.getTransport().setPosition(transportBar_->arrangementEnd);
    }));
    shortcutActions_.push_back(am.scoped(KeyAction::CycleMetronome, [this]
    {
        if (clickState_)
            clickState_->activeMode.store(((int) clickState_->getActiveMode() + 1) % 3, std::memory_order_relaxed);
    }));
    regMarkerAdd_ = am.scoped(KeyAction::MarkerAdd, [this]
    {
        auto& markers = appCore_.getMarkerManager();
        markers.addMarker("Marker " + juce::String(markers.getNumMarkers() + 1), "custom",
                          appCore_.getTransport().getPosition());
        appCore_.markProjectDirty("marker_added");
    });
    regMarkerPrev_ = am.scoped(KeyAction::MarkerPrevious, [this]
    {
        auto& transport = appCore_.getTransport();
        if (auto* marker = appCore_.getMarkerManager().findPreviousBefore(transport.getPosition()))
            transport.setPosition(marker->position);
    });
    regMarkerNext_ = am.scoped(KeyAction::MarkerNext, [this]
    {
        auto& transport = appCore_.getTransport();
        if (auto* marker = appCore_.getMarkerManager().findNextAfter(transport.getPosition()))
            transport.setPosition(marker->position);
    });

    regRecord_ = am.scoped(DAW::ActionID::TransportRecord, [this]
    {
        auto& transport = appCore_.getTransport();
        if (transport.isRecording())
        {
            transport.stopRecording();
            return;
        }

        // ?? Record preflight (pro DAW behavior) ?????????????????????????????
        // If no input channels are active, repair them BEFORE the take starts
        // (a device restart mid-take would corrupt the recording). If repair
        // fails on iOS, avoid creating a silent microphone take. Other
        // targets retain their existing preflight behavior.
        if (getEnabledAudioInputChannelCount() <= 0)
        {
            juce::Logger::writeToLog("[REC] preflight: no active input channels - attempting repair before recording");
            ensureInputChannelsActive("record-preflight");

            const int repairedInputs = getEnabledAudioInputChannelCount();
            cachedEnabledAudioInputChannels_.store(repairedInputs, std::memory_order_release);
            appCore_.setHardwareInputChannelCount(repairedInputs);

            if (repairedInputs <= 0)
            {
               #if JUCE_IOS
                // Preserve deliberately armed post-fader prints. Dry takes
                // (including monitoring Off) need a usable hardware input.
                auto& tracks = appCore_.getTrackManager();
                bool printsOnly = false;
                for (int index = 0; index < tracks.getNumTracks(); ++index)
                    if (auto* track = tracks.getTrack(index); track && track->isArmed())
                    {
                        printsOnly = track->getRecordMode() == DAW::TrackRecordMode::PostFader
                            && track->getMonitoringState().getMode() != DAW::InputMonitorMode::Off;
                        if (!printsOnly) break;
                    }
                if (!printsOnly)
                {
                    DAW::UI::ApexMessageDialog::show(*this, "No Audio Input",
                        DAW::ios::microphoneGranted()
                            ? "Check the connected audio interface and try recording again."
                            : "Allow microphone access for APEX in Settings, then reopen APEX to record.");
                    return;
                }
               #else
                juce::Logger::writeToLog("[REC] preflight: repair FAILED - recording will capture silence. "
                                         "Check Windows microphone privacy settings and the audio device panel.");
                juce::AlertWindow::showAsync(
                    juce::MessageBoxOptions()
                        .withIconType(juce::MessageBoxIconType::WarningIcon)
                        .withTitle("No Audio Input")
                        .withMessage("Recording will start, but no audio input is available - the take will be silent.\n\n"
                                     "Check:\n"
                                     "  - Windows Settings > Privacy > Microphone access\n"
                                     "  - Audio device panel (input device selected?)\n"
                                     "  - The input isn't claimed exclusively by another app")
                        .withButton("Record Anyway")
                        .withAssociatedComponent(this),
                    nullptr);
               #endif
            }
            else
            {
                juce::Logger::writeToLog("[REC] preflight: repair OK - " + juce::String(repairedInputs) + " input channel(s) active");
            }
        }

        auto warnings = appCore_.checkRecordArmSafety();
        if (warnings.empty())
        {
            transport.record();
            return;
        }

        juce::Component::SafePointer<MainComponent> safeThis(this);
        DAW::RecordOverwriteConfirmDialog::show(warnings, [safeThis](bool shouldRecord)
        {
            if (shouldRecord)
                if (auto* self = safeThis.getComponent())
                    self->appCore_.getTransport().recordWithoutSafetyCheck();
        });
    });

    regTrackAddAudio_ = am.scoped(DAW::ActionID::TrackAddAudio, [this, &tm]
    {
        DAW::CommandManager::getInstance().execute(
            std::make_unique<DAW::AddTrackCommand>(tm, "Audio " + juce::String(tm.getNumTracks() + 1), DAW::TrackRole::Audio));
        resized();
        if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
    });

    regTrackAddMidi_ = am.scoped(DAW::ActionID::TrackAddMIDI, [this, &tm]
    {
        juce::ignoreUnused(tm);
        // DISABLED (product decision): beat-making surfaces (MIDI tracks,
        // piano roll, step sequencer) are hidden. The ActionID registration
        // stays so shortcuts/menu bindings remain valid and the feature can
        // be re-enabled without code archaeology.
    });

    regTrackDuplicate_ = am.scoped(DAW::ActionID::TrackDuplicate, [this]
    {
        requestDuplicateTrack(appCore_.getState().selectedTrackID.getValue().toString());
    });

    regClipDelete_ = am.scoped(DAW::ActionID::ClipDelete, [this]
    {
        if (arrangement_ && arrangement_->getCore())
            arrangement_->getCore()->deleteSelectedRegions();
    });
    regTrackDeleteSelected_ = am.scoped(DAW::ActionID::TrackDeleteSelected, [this]
    {
        // If multiple tracks selected, delete all
        if (multiSelection_.hasMultiple(DAW::SelectionKind::Track))
        {
            auto& tm = appCore_.getTrackManager();
            std::vector<DAW::TrackID> toDelete;
            for (const auto& id : getSelectedTrackIdsInProjectOrder())
                if (tm.canDeleteTrack(id))
                    toDelete.push_back(id);
            if (!toDelete.empty())
            {
                juce::Component::SafePointer<MainComponent> safeThis(this);
                auto options = juce::MessageBoxOptions()
                    .withIconType(juce::MessageBoxIconType::WarningIcon)
                    .withTitle("Delete Selected Tracks")
                    .withMessage("Delete " + juce::String(toDelete.size()) + " selected tracks?")
                    .withButton("Delete").withButton("Cancel").withAssociatedComponent(this);
                juce::AlertWindow::showAsync(options, [safeThis, toDelete, session = projectSession_](int result)
                {
                    if (result != 1 || !safeThis || safeThis->projectSession_ != session) return;
                    safeThis->deleteTracksAsOneTopologyTransaction(toDelete);
                });
            }
            return;
        }
        auto selId = appCore_.getState().selectedTrackID.getValue().toString();
        if (selId.isNotEmpty())
            deleteTracksAsOneTopologyTransaction({ selId });
    });

    regTrackArmSelected_ = am.scoped(DAW::ActionID::TrackArmSelected, [this, &tm]
    {
        if (multiSelection_.hasMultiple(DAW::SelectionKind::Track))
        {
            // Determine new state from primary
            auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
            bool newArmed = true;
            if (primary.isValid())
                if (auto* tr = tm.getTrack(primary.trackId))
                    newArmed = !tr->isArmed();
            DAW::SelectionBulkActionCore::applyArmToSelectedTracks(multiSelection_, tm, newArmed);
            return;
        }
        auto selId = appCore_.getState().selectedTrackID.getValue().toString();
        if (auto* track = tm.getTrack(selId))
            DAW::CommandManager::getInstance().execute(
                std::make_unique<DAW::TrackPropertyChangeCommand>(
                    tm, selId, DAW::TrackPropertyChangeCommand::Property::Armed,
                    track->isArmed(), !track->isArmed(), "Toggle Track Arm"));
    });

    regTrackMuteSelected_ = am.scoped(DAW::ActionID::TrackMuteSelected, [this, &tm]
    {
        if (multiSelection_.hasMultiple(DAW::SelectionKind::Track))
        {
            auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
            bool newMuted = true;
            if (primary.isValid())
                if (auto* tr = tm.getTrack(primary.trackId))
                    newMuted = !tr->isMuted();
            DAW::SelectionBulkActionCore::applyMuteToSelectedTracks(multiSelection_, tm, newMuted);
            return;
        }
        auto selId = appCore_.getState().selectedTrackID.getValue().toString();
        if (auto* track = tm.getTrack(selId))
            DAW::CommandManager::getInstance().execute(
                std::make_unique<DAW::TrackPropertyChangeCommand>(
                    tm, selId, DAW::TrackPropertyChangeCommand::Property::Muted,
                    track->isMuted(), !track->isMuted(), "Toggle Track Mute"));
    });

    regTrackSoloSelected_ = am.scoped(DAW::ActionID::TrackSoloSelected, [this, &tm]
    {
        if (multiSelection_.hasMultiple(DAW::SelectionKind::Track))
        {
            auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
            bool newSoloed = true;
            if (primary.isValid())
                if (auto* tr = tm.getTrack(primary.trackId))
                    newSoloed = !tr->isSoloed();
            DAW::SelectionBulkActionCore::applySoloToSelectedTracks(multiSelection_, tm, newSoloed);
            return;
        }
        auto selId = appCore_.getState().selectedTrackID.getValue().toString();
        if (auto* track = tm.getTrack(selId))
            DAW::CommandManager::getInstance().execute(
                std::make_unique<DAW::TrackPropertyChangeCommand>(
                    tm, selId, DAW::TrackPropertyChangeCommand::Property::Soloed,
                    track->isSoloed(), !track->isSoloed(), "Toggle Track Solo"));
    });

    regSelectAll_ = am.scoped(DAW::ActionID::EditSelectAll, [this]
    {
        // Ctrl+A / Edit ▸ Select All: select every clip on the arrangement
        // timeline (standard DAW behavior). Clips on tracks hidden by a
        // collapsed folder are skipped.
        if (arrangement_ == nullptr)
            return;
        auto* core = arrangement_->getCore();
        if (core == nullptr)
            return;

        std::set<juce::Uuid> allIds;
        for (const auto& clip : core->getClipState().allClips())
        {
            if (auto* renderer = core->findClipRendererFor(clip.id))
                if (renderer->getBounds().getY() < 0) // parked offscreen (collapsed folder)
                    continue;
            allIds.insert(clip.id);
        }
        core->getSelection().setSelection(allIds);
    });

    regTrackRenameSelected_ = am.scoped(DAW::ActionID::TrackRenameSelected, [this]
    {
        juce::ignoreUnused(this); // rename triggered via track list row double-click
    });

    regViewMixer_ = am.scoped(DAW::ActionID::ViewToggleMixer, [this]
    {
        if (portraitMixerLayout())
        {
            setInlineMixOpen(!inlineMixOpen_);
            resized();
            return;
        }
        if (mixerDocked_)
        {
            const bool showMixer = !mixerViewport_.isVisible();
            mixerViewport_.setVisible(showMixer);
           #if JUCE_ANDROID
            // Keep a floating one-tap reopen control only while mixer dock
            // is closed, without permanently obscuring the arrangement.
            if (mixerBubble_) mixerBubble_->setVisible(!showMixer && DAW::mobile::desktopRestoreBubbleVisible(usesPhoneMixerPresentation()));
            if (showMixer) mixerViewport_.toFront(false);
           #endif
            if (slimeSidePanel_ && slimeSidePanel_->isAttached())
                slimeSidePanel_->setVisible(showMixer);
        }
        else
        {
            if (mixerWindow_->isVisible())
            {
                mixerWindow_->setVisible(false);
                mixerBubble_->setVisible(DAW::mobile::desktopRestoreBubbleVisible(usesPhoneMixerPresentation()));
            }
            else
            {
                mixerWindow_->setVisible(true);
                mixerWindow_->restoreIfMinimized();
                mixerWindow_->toFront(false);
                mixerBubble_->setVisible(false);
            }
        }
        resized();
    });

    regViewTrackList_ = am.scoped(DAW::ActionID::ViewToggleTrackList, [this]
    {
        bool vis = trackListWindow_ && trackListWindow_->isVisible();
        if (trackListWindow_) trackListWindow_->setVisible(!vis);
        if (vis && inlineMixOpen_) setInlineMixOpen(false);
        if (!vis) trackListW_ = 220; else trackListW_ = 0;
        resized();
    });

    regViewSettings_ = am.scoped(DAW::ActionID::ViewToggleSettings, [this]
    {
        if (settingsPanel_)
        {
            bool vis = !settingsPanel_->isVisible();
            settingsPanel_->setVisible(vis);
            if (vis) { fitSettingsWindow(); settingsPanel_->toFront(true); }
        }
    });

    regViewHistory_ = am.scoped(DAW::ActionID::ViewToggleHistory, [this]
    {
        historyVisible_ = !historyVisible_;
        if (historyPanel_) { historyPanel_->setVisible(historyVisible_); if (historyVisible_) historyPanel_->toFront(false); }
    });

    regViewStepSequencer_ = am.scoped(DAW::ActionID::ViewToggleStepSequencer, [this]
    {
        // DISABLED (product decision): the step sequencer is a beat-making
        // surface and is hidden. The ActionID registration stays so the menu
        // binding remains valid and the feature can be re-enabled later.
        juce::ignoreUnused(stepSequencerWindow_);
    });

    juce::Component::SafePointer<MainComponent> safeForAudioInit(this);
   #if JUCE_IOS
    DAW::ios::watchHeadphoneRemoval([safeForAudioInit]
    {
        if (auto* main=safeForAudioInit.getComponent())
        {
            auto& tracks=main->appCore_.getTrackManager();
            for (int i=0;i<tracks.getNumTracks();++i)
                if (auto* track=tracks.getTrack(i); track && track->isMonitoring())
                    track->setMonitoring(false);
        }
    });
   #endif
    // The first paint of StartupPanel must not wait behind device
    // enumeration/initialization. Keep all AudioDeviceManager mutations on
    // JUCE's message thread. Android must grant RECORD_AUDIO before opening
    // any input (including USB class-compliant devices).
    auto openStartupAudio = [safeForAudioInit]
    {
        if (auto* self = safeForAudioInit.getComponent())
        {
           #if JUCE_IOS
            DAW::ios::resolveMicrophoneAccess([safeForAudioInit](bool granted)
            {
                if (auto* main = safeForAudioInit.getComponent())
                {
                    if (granted)
                        main->initializeSafeStartupAudio();
                    else
                    {
                        main->setAudioChannels(0, 2);
                        main->cachedEnabledAudioInputChannels_.store(0, std::memory_order_release);
                        main->appCore_.setHardwareInputChannelCount(0);
                    }
                   #if TARGET_OS_SIMULATOR
                    if (juce::SystemStats::getEnvironmentVariable("APEX_AUTOSAVE_TEST_EDIT", {}) == "1")
                    {
                        const auto* device = main->getOwnedDeviceManager().getCurrentAudioDevice();
                        const int inputs = device ? device->getActiveInputChannels().countNumberOfSetBits() : 0;
                        const int outputs = device ? device->getActiveOutputChannels().countNumberOfSetBits() : 0;
                        juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("apex-microphone-check")
                            .replaceWithText(juce::String(granted ? "granted" : "denied") + " "
                                + juce::String(inputs) + " " + juce::String(outputs));
                    }
                   #endif
                }
            });
            return;
           #elif JUCE_ANDROID
            if (!juce::RuntimePermissions::isGranted(juce::RuntimePermissions::recordAudio))
            {
                juce::Logger::writeToLog("[APEX-ANDROID-AUDIO] requesting RECORD_AUDIO before input init");
                juce::RuntimePermissions::request(juce::RuntimePermissions::recordAudio,
                    [safeForAudioInit](bool granted)
                    {
                        if (auto* main = safeForAudioInit.getComponent())
                        {
                            if (granted)
                            {
                                appendMainStartupTrace("android-mic-granted.audio-init.begin");
                                main->initializeSafeStartupAudio();
                                appendMainStartupTrace("android-mic-granted.audio-init.complete");
                            }
                            else
                            {
                                // Permission denial must never trigger repeated
                                // input-device reopen attempts. Output-only
                                // playback remains available; the user can
                                // grant microphone permission in Android Settings
                                // and restart APEX.
                                juce::Logger::writeToLog("[APEX-ANDROID-AUDIO] RECORD_AUDIO denied; output-only until restart");
                                main->setAudioChannels(0, 2);
                                main->cachedEnabledAudioInputChannels_.store(0, std::memory_order_release);
                                main->appCore_.setHardwareInputChannelCount(0);
                            }
                        }
                    });
                return;
            }
           #endif
            appendMainStartupTrace("audio-init.begin");
            self->initializeSafeStartupAudio();
            appendMainStartupTrace("audio-init.after-setAudioChannels");
        }
    };
    juce::Timer::callAfterDelay(150, [openStartupAudio]
    {
        DAW::BootAudioHandoff::whenFree(openStartupAudio);
    });

    // The factory tracks behind the startup page are a preview, not a
    // user-edited document. Deferred UI/audio initialization cannot create
    // a recoverable song while that page is still awaiting a choice.
    appCore_.getProjectManager().markInitialDocumentClean();
    appCore_.getProjectManager().setStartupPreview(true);
    appCore_.getAutosaveManager().onProjectLoaded();
   #if JUCE_IOS && TARGET_OS_SIMULATOR
    if (juce::SystemStats::getEnvironmentVariable("APEX_AUTOSAVE_TEST_EDIT", {}) == "1")
    {
        // Use the normal edit path without explicitly ending preview mode.
        appCore_.getTrackManager().createTrack("Autosave simulator take");
        juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("apex-autosave-edit-ready").create();
    }
   #endif
    appendMainStartupTrace("ctor.complete");
    DAW::StartupProgressCore::reach(82);
}

//==============================================================================
// ProjectManager::Listener
//==============================================================================

void MainComponent::projectSaved()
{
    // Notify autosave manager that a manual save just completed ? clear userDirty
    if (!appCore_.getProjectManager().isDirty()) appCore_.notifyManualSave();
    if (startupPanel_) startupPanel_->addRecentFile(appCore_.getProjectManager().getProjectFile());
    // ProjectManager fires this only after both provider and local publication.
    savedNotice_.showOn(*this);

    // Clear recovery banner on first successful manual save
    if (appCore_.isRecoveredProject() || recoveryBannerVisible_)
    {
        recoveryBannerVisible_ = false;
        appCore_.clearRecoveredFlag();
        repaint();
    }
}

bool MainComponent::augmentProjectStateForSave(juce::ValueTree& state,
                                                juce::String& error)
{
    error.clear();
    if (!state.isValid())
    {
        error = "Project state augmentation received an invalid state.";
        return false;
    }

    // Add collapsed folder IDs before ProjectManager serializes and publishes
    // the single authoritative candidate.
    juce::ValueTree collapsedFolders("CollapsedFolders");
    for (const auto& folderId : collapsedFolderTrackIds_)
    {
        juce::ValueTree folderNode("Folder");
        folderNode.setProperty("trackId", folderId, nullptr);
        collapsedFolders.addChild(folderNode, -1, nullptr);
    }
    state.addChild(collapsedFolders, -1, nullptr);
    return true;
}

struct MainComponent::ProjectWrite
{
    ~ProjectWrite()
    {
        if (sharing != juce::File()) DAW::ProjectShare::discard(sharing);
    }
    ProjectAction action;
    uint64_t session = 0, revision = 0;
    juce::String name;
    juce::File local, exported, sharing;
    juce::URL provider;
    juce::ValueTree snapshot;
    std::shared_ptr<juce::TemporaryFile> staging;
    std::function<void()> afterSave;
};

void MainComponent::saveCurrentProject(std::function<void()> afterSave)
{
    beginProjectWrite(ProjectAction::save, std::move(afterSave));
}

void MainComponent::beginProjectWrite(ProjectAction action, std::function<void()> afterSave)
{
    if (projectDocumentBusy_ || !canCloseCurrentProject()) return;
    savedNotice_.dismiss();
    auto& pm = appCore_.getProjectManager();
    const auto current = pm.getProjectFile();
    auto task = std::make_shared<ProjectWrite>();
    task->session = projectSession_;
    task->afterSave = std::move(afterSave);
    task->name = DAW::ProjectPackageWriter::projectName(current == juce::File()
        ? juce::String("Untitled") : current.getFileNameWithoutExtension());
    if (appCore_.isRecoveredProject())
    {
        const auto base = current.getFileName().upToLastOccurrenceOf(".autosave.latest.apex", false, true);
        task->name = DAW::ProjectPackageWriter::projectName((base.isEmpty() ? juce::String("Project") : base) + " (Recovered)");
    }

    if (action == ProjectAction::save)
    {
        using IO = DAW::ProjectDocumentIO;
        const bool provider = projectDocumentURL_ && projectDocumentLocalFile_ == current;
        const auto target = IO::targetForSave(current != juce::File(), provider,
            !current.hasFileExtension("apex") || projectNeedsLocation_, appCore_.isRecoveredProject());
        if (target == IO::SaveTarget::chooseLocation)
            action = ProjectAction::saveAs; // Includes migration. Never replace a legacy file with a different format.
        else
        {
            task->local = current;
            if (target == IO::SaveTarget::existingProvider) task->provider = *projectDocumentURL_;
        }
    }
    task->action = action;
    projectDocumentBusy_ = true;
   #if !JUCE_IOS
    if (action == ProjectAction::saveAs || action == ProjectAction::copy)
    {
        choosePackageDestination(task);
        return;
    }
   #endif
    writePackage(task);
}

void MainComponent::choosePackageDestination(const std::shared_ptr<ProjectWrite>& task)
{
    const bool copy = task->action == ProjectAction::copy;
    auto initial = task->exported;
    if (initial == juce::File())
    {
        auto folder = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
       #if !JUCE_ANDROID && !JUCE_IOS
        const auto current = appCore_.getProjectManager().getProjectFile();
        if (current != juce::File() && !appCore_.isRecoveredProject()) folder = current.getParentDirectory();
       #endif
        initial = folder.getChildFile(task->name);
        if (initial.existsAsFile()) initial = initial.getNonexistentSibling();
    }
    auto chooser = std::make_shared<juce::FileChooser>(copy ? "Save a Copy" : "Save Project As", initial, "*.apex");
    juce::Component::SafePointer<MainComponent> safe(this);
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                         | juce::FileBrowserComponent::warnAboutOverwriting,
        [safe, chooser, task](const juce::FileChooser& fc)
        {
            if (!safe) return;
            const auto url = fc.getURLResult();
            if (safe->projectSession_ != task->session || url.isEmpty())
            { safe->projectDocumentBusy_ = false; return; }
           #if JUCE_ANDROID || JUCE_IOS
            task->provider = url;
           #else
            auto file = url.getLocalFile();
            if (file == juce::File()) { safe->projectDocumentBusy_ = false; return; }
            if (!file.hasFileExtension("apex"))
            {
                const auto corrected = file.getSiblingFile(file.getFileName() + ".apex");
                // The native overwrite confirmation only covered the typed name.
                if (corrected.exists())
                {
                    safe->projectDocumentBusy_ = false;
                    DAW::UI::ApexMessageDialog::show(*safe, "Project Not Saved",
                        "That .apex file already exists. Select it explicitly to replace it.");
                    return;
                }
                file = corrected;
            }
            task->local = file;
           #endif
            safe->writePackage(task);
        });
}

void MainComponent::writePackage(const std::shared_ptr<ProjectWrite>& task)
{
    using Action = ProjectAction;
    if (!task->snapshot.isValid())
    {
        auto& pm = appCore_.getProjectManager();
        juce::ValueTree state;
        juce::String error;
        if (appCore_.getTransport().isRecording() || appCore_.getRecordingEngine().isRecording()
            || (arrangement_ && arrangement_->hasPendingAudioImport()))
            error = "Finish recording or importing before saving.";
        if (error.isNotEmpty() || !pm.isProjectStateUsable() || !pm.buildAutosaveValueTree(state, error)
            || !augmentProjectStateForSave(state, error))
        {
            projectDocumentBusy_ = false;
            DAW::UI::ApexMessageDialog::show(*this, "Project Not Saved",
                error.isEmpty() ? juce::String("Project state is unavailable.") : error);
            return;
        }
        task->revision = pm.editRevision();
        task->snapshot = state.createCopy();
    }
    const bool stageForFiles = (task->action == Action::saveAs || task->action == Action::copy)
        && task->provider.isEmpty() && task->local == juce::File();
    const auto generation = loadingOverlay_ ? loadingOverlay_->showWithProjectName(task->name)
        : DAW::ProjectLoadingOverlay::Generation{};
    if (loadingOverlay_) loadingOverlay_->setProgress(
        task->exported == juce::File() ? "Packing project and audio" : "Verifying project", task->name, 0.12, true);
    juce::Component::SafePointer<MainComponent> safe(this);
    projectDocumentWorkers_.addJob([safe, task, generation, stageForFiles]
    {
        juce::String error;
        bool ok = false;
        try
        {
            if (task->action == Action::share)
            {
                task->sharing = DAW::ProjectShare::temporaryFile(task->name);
                ok = task->sharing != juce::File()
                    && DAW::PortableProjectCore::pack(task->snapshot, task->sharing, error);
            }
            else if (stageForFiles)
            {
                task->staging = std::make_shared<juce::TemporaryFile>();
                task->exported = task->staging->getFile().getChildFile(task->name);
                ok = DAW::PortableProjectCore::pack(task->snapshot, task->exported, error);
            }
            else
            {
                if (task->local == juce::File())
                {
                    auto name = DAW::ProjectDocumentIO::name(task->provider);
                   #if JUCE_ANDROID
                    DAW::ProjectPackageWriter::ensureNewProjectName(task->provider, name, error);
                   #endif
                    if (name.isEmpty()) name = task->name;
                    const auto root = DAW::ProjectDocumentIO::storageRoot().getChildFile("Projects");
                    auto folder = root.getChildFile(juce::Uuid().toString());
                    if (task->action == Action::copy)
                    {
                        if (!task->staging) task->staging = std::make_shared<juce::TemporaryFile>();
                        folder = task->staging->getFile().getChildFile("Copy");
                    }
                    task->local = folder.getChildFile(DAW::ProjectPackageWriter::projectName(name));
                }
                ok = error.isEmpty() && DAW::ProjectPackageWriter::write(
                    task->snapshot, task->local, task->provider, task->exported, error);
                if (ok && !task->provider.isEmpty() && task->action != Action::copy)
                    DAW::ProjectDocumentIO::rememberOrigin(task->local, task->provider);
            }
        }
        catch (const std::exception& e) { ok = false; error = juce::String(e.what()); }
        catch (...) { ok = false; error = "The project could not be packaged."; }

        juce::MessageManager::callAsync([safe, task, generation, stageForFiles, ok, error]
        {
            if (!safe) return;
            const auto finish = [safe, task, stageForFiles, ok, error]
            {
                if (!safe) return;
                safe->projectDocumentBusy_ = false;
                if (safe->projectSession_ != task->session) return;
                if (!ok)
                {
                    DAW::UI::ApexMessageDialog::show(*safe,
                        task->action == Action::share ? "Could Not Share Project" : "Project Not Saved",
                        error.isEmpty() ? juce::String("Check available storage and try Save As.") : error);
                    return;
                }
                if (stageForFiles)
                {
                    safe->projectDocumentBusy_ = true;
                    safe->choosePackageDestination(task);
                    return;
                }
                if (task->action == Action::share)
                {
                    const auto package = std::exchange(task->sharing, juce::File());
                    DAW::ProjectShare::show(*safe, package, [safe, session = task->session]
                    {
                        if (safe && session == safe->projectSession_) safe->beginProjectWrite(Action::copy);
                    });
                    return;
                }
                if (task->action == Action::copy)
                {
                    safe->savedNotice_.showOn(*safe, "Copy saved");
                    return;
                }
                safe->projectDocumentURL_.reset();
                safe->projectDocumentLocalFile_ = juce::File();
                safe->projectNeedsLocation_ = false;
                if (!task->provider.isEmpty())
                {
                    safe->projectDocumentURL_ = std::make_unique<juce::URL>(task->provider);
                    safe->projectDocumentLocalFile_ = task->local;
                }
                auto& manager = safe->appCore_.getProjectManager();
                if (manager.finishPackageSave(task->local, task->revision))
                {
                    if (task->afterSave) task->afterSave();
                }
                else if (safe)
                    DAW::UI::ApexMessageDialog::show(*safe, "Project saved",
                        "New edits were made during the save. Save again to include them.");
            };
            if (safe->loadingOverlay_) safe->loadingOverlay_->dismissAfterMinimumVisible(generation, finish);
            else finish();
        });
    });
}

void MainComponent::showProjectBrowser()
{
    if (!startupPanel_ || (projectBrowser_ && projectBrowser_->isVisible())) return;
    juce::Component::SafePointer<MainComponent> safe(this);
    projectBrowser_ = std::make_unique<DAW::UI::ProjectBrowser>(
        projectDocumentWorkers_, startupPanel_->recentFilesSnapshot(),
        [safe, session = projectSession_](const juce::File& file)
        {
            if (!safe || safe->projectSession_ != session) return;
            if (file == juce::File())
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ProjectOpen);
            else
                safe->openLocalProject(file);
        });
    addAndMakeVisible(*projectBrowser_);
    projectBrowser_->setBounds(mobileSafeBounds());
    projectBrowser_->toFront(true);
    projectBrowser_->enterModalState(true);
}

void MainComponent::confirmProjectSwitch(std::function<void()> open)
{
    if (!canCloseCurrentProject() || quitSafetyDialogOpen_) return;
    if (!appCore_.getProjectManager().isDirty() && !appCore_.getAutosaveManager().isUserDirty()
        && !appCore_.isRecoveredProject())
        return open();

    juce::Component::SafePointer<MainComponent> safe(this);
    auto proceed = [safe, session = projectSession_, open = std::move(open)]
    {
        if (safe && safe->projectSession_ == session && safe->canCloseCurrentProject()) open();
    };
    DAW::UI::ApexSelectionSheet::show(*this, "Save before opening?",
        {{1, "Save Project and Open", {}}, {2, "Open Without Saving", {}}, {3, "Cancel", {}}},
        [safe, session = projectSession_, proceed](int result)
        {
            if (!safe || safe->projectSession_ != session) return;
            if (result == 1 && safe->canCloseCurrentProject()) safe->saveCurrentProject(proceed);
            else if (result == 2) proceed();
        }, 0, false, true, startupPanel_ && startupPanel_->isVisible() ? startupPanel_.get() : nullptr);
}

void MainComponent::openLocalProject(const juce::File& file)
{
    juce::Component::SafePointer<MainComponent> safe(this);
    confirmProjectSwitch([safe, file]
    {
        if (!safe) return;
        safe->projectDocumentBusy_ = true;
        safe->openProjectFileWithOverlay(file, "Open Local Project", [safe, file](bool loaded)
        {
            if (!safe) return;
            safe->projectDocumentBusy_ = false;
            if (loaded && file != safe->projectDocumentLocalFile_)
            {
                safe->projectDocumentURL_.reset();
                safe->projectDocumentLocalFile_ = juce::File();
               #if JUCE_ANDROID || JUCE_IOS
                if (auto origin = DAW::ProjectDocumentIO::recallOrigin(file))
                {
                    safe->projectDocumentURL_ = std::make_unique<juce::URL>(std::move(*origin));
                    safe->projectDocumentLocalFile_ = file;
                    safe->projectNeedsLocation_ = false;
                }
               #endif
            }
        });
    });
}

// Native Files, shell activation and the in-app picker share the same
// unsaved-session check, including when a deep link replaces the browser.
void MainComponent::openProjectURL(const juce::URL& url)
{
    if (url.isEmpty()) return;
    if (projectBrowser_) projectBrowser_->dismiss();
    juce::Component::SafePointer<MainComponent> safe(this);
    confirmProjectSwitch([safe, url] { if (safe) safe->openProjectDocument(url); });
}

void MainComponent::openProjectDocument(const juce::URL& url)
{
    if (projectDocumentBusy_) return;
    projectDocumentBusy_ = true;
    const auto documentGeneration = loadingOverlay_ ? loadingOverlay_->showWithProjectName({})
        : DAW::ProjectLoadingOverlay::Generation{};
    juce::Component::SafePointer<MainComponent> safe(this);
    projectDocumentWorkers_.addJob([safe, url, documentGeneration]
    {
        const auto name = DAW::ProjectDocumentIO::name(url);
        juce::File file;
        juce::String error;
        auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("APEX/Projects").getChildFile(juce::Uuid().toString());
       #if JUCE_ANDROID || JUCE_IOS
        file = folder.getChildFile(name.isEmpty() ? "Imported.dawproj" : name);
        if (!DAW::ProjectDocumentIO::importDocument(url, file, error)) file = juce::File();
       #else
        file = url.getLocalFile();
       #endif
        bool needsLocation = false;
        if (!file.existsAsFile() || file.getSize() <= 0)
        {
            if (error.isEmpty()) error = "The selected project is empty or could not be read.";
            file = juce::File();
        }
       #if JUCE_ANDROID || JUCE_IOS
        else
        {
            // Some providers expose a title without its suffix. Keep the
            // actual provider URL, and give the local copy a discoverable name.
            if (!file.hasFileExtension("apex;apexzip;zip;dawproj"))
            {
                auto in = file.createInputStream();
                const bool package = in && in->readByte() == 'P' && in->readByte() == 'K';
                in.reset();
                const auto named = folder.getChildFile(package
                    ? DAW::ProjectPackageWriter::projectName(name) : name + ".dawproj");
                if (!named.exists() && file.moveFileTo(named)) file = named;
            }
            const auto existing = DAW::ProjectDocumentIO::matchingWorkingCopy(file, url);
            if (existing != juce::File())
            {
                file.deleteFile();
                folder.deleteFile();
                file = existing;
            }
           #if JUCE_ANDROID
            if (url.getScheme() == "content")
            {
                const auto doc = juce::AndroidDocument::fromDocument(url);
                needsLocation = !doc || !doc.getInfo().canWrite();
            }
           #else
            needsLocation = url.getLocalFile().getParentDirectory().getFileName() == "Inbox";
           #endif
        }
       #endif
        juce::MessageManager::callAsync([safe, url, file, error, needsLocation, name, documentGeneration]
        {
            if (!safe) return;
            if (!file.existsAsFile())
            {
                safe->projectDocumentBusy_ = false;
                auto report=[safe,error]
                { if (safe) DAW::UI::ApexMessageDialog::show(*safe, "APEX - Project Not Loaded", error); };
                if (safe->loadingOverlay_) safe->loadingOverlay_->dismissAfterMinimumVisible(documentGeneration,report);
                else report();
                return;
            }
            if (safe->loadingOverlay_) safe->loadingOverlay_->setProjectName(name);
            safe->openProjectFileWithOverlay(file, "Open", [safe, url, file, needsLocation](bool loaded)
            {
                if (!safe) return;
                safe->projectDocumentBusy_ = false;
                if (!loaded) return;
                safe->projectDocumentURL_.reset();
                safe->projectDocumentLocalFile_ = juce::File();
                safe->projectNeedsLocation_ = needsLocation;
               #if JUCE_ANDROID || JUCE_IOS
                if (!needsLocation)
                {
                    safe->projectDocumentURL_ = std::make_unique<juce::URL>(url);
                    safe->projectDocumentLocalFile_ = file;
                    DAW::ProjectDocumentIO::rememberOrigin(file, url);
                }
               #endif
            }, documentGeneration);
        });
    });
}


void MainComponent::openProjectFileWithOverlay(const juce::File& file,
                                               const juce::String& failureContext,
                                               std::function<void(bool)> onComplete,
                                               DAW::ProjectLoadingOverlay::Generation existingGeneration)
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

    startupPanelMayBeShown_ = false;
    if (startupPanel_)
        startupPanel_->setVisible(false);

    const auto generation = existingGeneration != 0 ? existingGeneration : loadingOverlay_
        ? loadingOverlay_->showWithProjectName(file.getFileNameWithoutExtension())
        : DAW::ProjectLoadingOverlay::Generation{};
    if (loadingOverlay_)
        loadingOverlay_->setProgress("Reading project", file.getFileName(), 0.02, true);

    juce::Component::SafePointer<MainComponent> safeThis(this);
    projectDocumentWorkers_.addJob([safeThis, file, generation, failureContext, onComplete]
    {
        auto prepared = std::make_shared<DAW::ProjectManager::PreparedFile>();
        try
        {
            *prepared = DAW::ProjectManager::readProjectFile(file);
            if (prepared->error.isEmpty())
                DAW::ProjectManager::prepareProjectMedia(*prepared, [safeThis, generation](int done, int total)
                {
                   #if JUCE_ANDROID
                    if (done == 0)
                        __android_log_print(ANDROID_LOG_INFO, "APEX_PROJECT_OPEN", "preparing sources=%d", total);
                   #endif
                    juce::MessageManager::callAsync([safeThis, generation, done, total]
                    {
                        if (auto* owner = safeThis.getComponent())
                            if (auto* overlay = owner->loadingOverlay_.get(); overlay && overlay->isCurrent(generation))
                                overlay->setProgress(done == total ? "Restoring tracks and effects" : "Preparing project audio",
                                                     juce::String(done) + " / " + juce::String(total) + " audio files ready",
                                                     0.06 + 0.54 * done / total, true);
                    });
                });
        }
        catch (const std::exception& e) { prepared->error = "Could not prepare project: " + juce::String(e.what()); }
        catch (...) { prepared->error = "Could not prepare project."; }
        // Give the last decode update a frame before the atomic model swap.
        juce::Timer::callAfterDelay(25, [safeThis, file, generation, failureContext, onComplete, prepared]
        {
            auto* self = safeThis.getComponent();
            if (self == nullptr)
                return;
            if (self->loadingOverlay_ && !self->loadingOverlay_->isCurrent(generation))
            {
                if (onComplete) onComplete(false);
                return;
            }

            const auto apply = [&] { return self->appCore_.getProjectManager().applyProjectFile(file, *prepared, true); };
            bool loaded = false;
            {
                juce::ScopedValueSetter<bool> applying(self->applyingPreparedProject_, true);
                if (self->arrangement_)
                {
                    juce::ScopedValueSetter<bool> defer(self->arrangement_->deferProjectVisuals, true);
                    loaded = apply();
                }
                else loaded = apply();
            }
            const auto loadError = self->appCore_.getProjectManager().getLastLoadError();
           #if JUCE_ANDROID
            const auto decoded = std::count_if(prepared->audio.begin(), prepared->audio.end(),
                [](const auto& entry) { return entry.second.result.success; });
            __android_log_print(ANDROID_LOG_INFO, "APEX_PROJECT_OPEN", "restore=%s tracks=%d clips=%d decoded=%d",
                loaded ? "ready" : "failed", self->appCore_.getTrackManager().getNumTracks(),
                (int) self->appCore_.getClipManager().getAllClips().size(), (int) decoded);
           #endif
            if (!loaded)
                juce::Logger::writeToLog("[PROJECT] " + failureContext + " failed: " + loadError);
            if (loaded && self->loadingOverlay_)
                self->loadingOverlay_->setProgress("Building waveforms", file.getFileName(), 0.92, true);

            auto completeVisibility = [safeThis, loaded, loadError, onComplete]
            {
                if (auto* owner = safeThis.getComponent())
                {
                    if (loaded)
                    {
                        owner->startupPanelMayBeShown_ = false;
                        if (owner->startupPanel_)
                            owner->startupPanel_->dismiss();
                    }
                    else
                    {
                        owner->startupPanelMayBeShown_ = true;
                        if (owner->startupPanel_)
                        {
                            owner->startupPanel_->setVisible(true);
                            owner->startupPanel_->toFront(false);
                        }
                        DAW::UI::ApexMessageDialog::show(*owner, "APEX - Project Not Loaded",
                            loadError.isNotEmpty() ? loadError : juce::String("Could not restore the project."));
                    }
                }

                if (onComplete)
                    onComplete(loaded);
            };

            // No event pumping inside the callback gate. Yield only after the
            // full engine transaction, then bind the decoded sources once.
            juce::Timer::callAfterDelay(24, [safeThis, generation, loaded, loadError,
                                            finish = std::move(completeVisibility)]() mutable
            {
                auto* owner = safeThis.getComponent();
                if (!owner || (owner->loadingOverlay_ && !owner->loadingOverlay_->isCurrent(generation))) return;
                if (loaded && owner->arrangement_)
                    owner->arrangement_->projectAudioCachePublished();
                if (owner->loadingOverlay_ && generation != 0)
                {
                    owner->loadingOverlay_->markLoadResult(loaded, loadError);
                    owner->loadingOverlay_->dismissAfterMinimumVisible(generation, std::move(finish));
                }
                else finish();
            });
        });
    });
}

void MainComponent::upgradeProjectFile(const juce::File& file)
{
    if (! file.existsAsFile())
        return;

    // Backup FIRST — the upgrade must never be able to lose the original.
    const auto extension = file.getFileExtension().isEmpty()
        ? juce::String(".dawproj") : file.getFileExtension();
    const auto backup = file.getSiblingFile(
        file.getFileNameWithoutExtension()
        + ".backup_" + juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S")
        + extension);

    if (! file.copyFileTo(backup))
    {
        juce::AlertWindow::showMessageBoxAsync(
            juce::MessageBoxIconType::WarningIcon,
            "Upgrade Project",
            "Could not create the backup copy:\n" + backup.getFullPathName()
            + "\n\nThe project was left untouched.");
        return;
    }

    juce::Component::SafePointer<MainComponent> safeThis(this);
    openProjectFileWithOverlay(file, "Upgrade",
        [safeThis, file, backup](bool loaded)
        {
            auto* self = safeThis.getComponent();
            if (self == nullptr)
                return;

            auto& pm = self->appCore_.getProjectManager();

            if (! loaded)
            {
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::WarningIcon,
                    "Upgrade Project",
                    "The project could not be loaded:\n" + pm.getLastLoadError()
                    + "\n\nThe original was not modified. Backup:\n"
                    + backup.getFullPathName());
                return;
            }

            const auto report = pm.getLastUpgradeReport();

            // Persist the upgraded project. The save is crash-safe (temp file
            // + transactional replace), so the previous valid file survives a
            // failed publication.
            const bool saved = pm.saveToFile(file);

            juce::String message;
            message << (saved ? "Project upgraded and saved."
                              : "Project upgraded, but saving FAILED.")
                    << "\n\nBackup of the original:\n" << backup.getFullPathName()
                    << "\n\n" << report.toText();

            juce::AlertWindow::showMessageBoxAsync(
                saved ? juce::MessageBoxIconType::InfoIcon
                      : juce::MessageBoxIconType::WarningIcon,
                "Upgrade Project", message);
        });
}

void MainComponent::resetCurrentProjectToRawMix()
{
    juce::Component::SafePointer<MainComponent> safeThis(this);
    auto options = juce::MessageBoxOptions()
        .withIconType(juce::MessageBoxIconType::WarningIcon)
        .withTitle("Reset Project")
        .withMessage("Keep tracks, audio recordings, clip positions and trims, tempo and routing. Reset all plugins, mixer levels, pan, clip processing, Vocal Tune, fades, automation and tape stop. A full backup is required and created before changes. The current project is not saved automatically. Open the backup to restore the previous mix.")
        .withButton("Reset Project")
        .withButton("Cancel")
        .withAssociatedComponent(this);
    juce::AlertWindow::showAsync(options, [safeThis](int result)
    {
        if (result != 1 || safeThis == nullptr) return;
        auto& main = *safeThis.getComponent();
        juce::File backup;
        juce::String error;
        if (!main.appCore_.getProjectManager().resetToRawMix(backup, error))
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon, "Reset Project Failed",
                error + (backup.existsAsFile()
                    ? "\n\nBackup: " + backup.getFullPathName() : juce::String()));
            return;
        }

        main.projectLoaded();
        main.appCore_.getProjectManager().markDirty();
        juce::AlertWindow::showMessageBoxAsync(
            juce::MessageBoxIconType::InfoIcon, "APEX Project Reset",
            "Project restored to clean audio clips. Previous mix backup:\n"
                + backup.getFullPathName());
    });
}

void MainComponent::projectLoaded()
{
    // An external Files open can replace the project while a picker is up.
    ++projectSession_;
    projectNeedsLocation_ = false;
    projectDocumentURL_.reset();
    projectDocumentLocalFile_ = juce::File();
   #if JUCE_ANDROID || JUCE_IOS
    // A private copy without a restorable writable origin needs a new
    // destination. Otherwise Save could silently update only our sandbox.
    projectNeedsLocation_ = appCore_.getProjectManager().getProjectFile().hasFileExtension("apex");
   #endif
    appCore_.getProjectManager().setStartupPreview(false);
    if (projectBrowser_) projectBrowser_->dismiss();
   #if JUCE_IOS
    if (quitSafetyDialogOpen_) dismissQuitDialog();
   #endif
    savedNotice_.dismiss();
   #if JUCE_ANDROID
    takeStart_ = {};
    lastTake_ = {};
    if (stagedAudioDevicePanel_) stagedAudioDevicePanel_->setLastTake(lastTake_);
   #endif
    appCore_.clearRecoveredFlag();
    recoveryBannerVisible_ = false;
    if (songwriter_) songwriter_->load(appCore_.getProjectManager());
    // A playlist panel may refer to clips/tracks from the previous session.
    if (arrangement_) arrangement_->setInlinePlaylistPanel(nullptr, {});
    if (playlistPanel_) playlistPanel_->setVisible(false);
    // Restore/New Project starts a new autosave recovery session. Completions
    // from the previous project must not clear this session's pending edits.
    appCore_.getAutosaveManager().onProjectLoaded();

    // A loaded/new project invalidates every recorded command - the old
    // entries reference track/clip IDs that no longer exist. Every major
    // DAW starts a fresh history per project; replaying a stale command
    // against dead IDs would silently corrupt the new session.
    DAW::CommandManager::getInstance().clearHistory();

    // Quick Send mode references a track ID that may not exist in the new
    // project — always exit on project load.
    exitQuickSendMode();

    // Update window title with project name
    updateWindowTitle();

    // Update startup panel with current project info
    startupPanelMayBeShown_ = false;
    if (startupPanel_)
    {
        startupPanel_->setProjectName("APEX");
        startupPanel_->setPluginInfo(
            appCore_.getPluginScanner().getKnownPlugins().getNumTypes(),
            appCore_.getPluginScanner().getFailureStore().getCount());
        startupPanel_->addRecentFile(appCore_.getProjectManager().getProjectFile());
        startupPanel_->dismiss();
    }

    // Track dimensions are UI state scoped to this session, including Save As
    // copies that may reuse all stable IDs from the previous document.
    if (arrangement_ && arrangement_->getCore()) arrangement_->getCore()->refreshTrackHeights(true);
    if (mixerPanel_) mixerPanel_->clearTrackWidths();

    // Restore collapsed folder state from the already parsed project tree.
    // Re-parsing the complete project here doubled XML I/O on the message thread.
    auto& pm = appCore_.getProjectManager();
    collapsedFolderTrackIds_.clear();
    for (const auto& folderId : pm.getLastLoadedCollapsedFolderIds())
    {
        if (folderId.isNotEmpty())
            collapsedFolderTrackIds_.insert(folderId);
    }
    syncFolderCollapseState();

    // Audio buffers were reloaded by ProjectManager while the destructive
    // project-restore callback gate was still active.
    if (arrangement_)
        arrangement_->projectAudioCachePublished();

    // Restore the master project key readout in the transport bar.
    if (transportBar_)
        transportBar_->setProjectKeyText(appCore_.getState().projectKey.getValue().toString());
    if (auto* tune = appCore_.getVocalTuneIntegrationPtr())
        tune->setProjectKey(appCore_.getState().projectKey.getValue().toString());

    // Selections belong to one project, even if a Save As copy reuses IDs.
    multiSelection_.clearKind(DAW::SelectionKind::Track);
    const auto restoredTrack = appCore_.getState().selectedTrackID.getValue().toString();
    if (restoredTrack.isNotEmpty() && appCore_.getTrackManager().getTrack(restoredTrack))
        multiSelection_.selectSingle(DAW::SelectionTarget::track(restoredTrack));
    syncTrackSelectionVisuals();

    // Full UI layout + repaint so tracks, clips, and automation lanes show correctly.
    resized();
    if (arrangement_)  arrangement_->repaint();
    if (trackList_)    trackList_->repaint();
    if (mixerPanel_)   mixerPanel_->repaint();
    if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    refreshBubblegumOffscreenState();
    cableOverlay_.repaint();

    // Refresh the plugin side panel for the currently selected track. After a
    // project load, selectedTrackID may already point at a track that has
    // plugins restored, but the side panel was last bound to the previous
    // (empty) chain. Re-bind it now so the user sees the plugins immediately
    // without having to click another track and back.
    if (pluginSidePanel_)
    {
        auto selId = appCore_.getState().selectedTrackID.getValue().toString();
        if (selId.isNotEmpty())
        {
            auto* track = appCore_.getTrackManager().getTrack(selId);
            auto* chain = track ? appCore_.getPluginChain(selId) : nullptr;
            if (track)
                pluginSidePanel_->setTrack(track, chain);
            else
                pluginSidePanel_->clearTrack();
        }
    }
}

void MainComponent::updateWindowTitle()
{
    auto& pm = appCore_.getProjectManager();
    juce::String title;
    if (pm.getProjectFile() != juce::File())
        title = pm.getProjectFile().getFileNameWithoutExtension();
    else
        title = "Untitled";
    title += " - ";
    title += ProjectInfo::projectName;
    if (auto* dw = findParentComponentOfClass<juce::DocumentWindow>())
        dw->setName(title);
}

void MainComponent::syncFolderCollapseState()
{
    if (arrangement_)
        arrangement_->setCollapsedFolders(collapsedFolderTrackIds_);
    if (trackList_)
        trackList_->setCollapsedFolders(collapsedFolderTrackIds_);
    if (mixerPanel_)
        mixerPanel_->setCollapsedFolderBuses(collapsedFolderTrackIds_);
}

void MainComponent::chooseVocalTuneClip(const DAW::TrackID& track)
{
    const auto selected = appCore_.getState().selectedClipID.getValue().toString();
    std::vector<apex::vocaltune::TuneTrackClip> takes;
    const double rate = appCore_.getCurrentSampleRate();
    if (rate <= 0) return;
    for (auto* clip : appCore_.getClipManager().getClipsOnTrack(track))
        if (auto* audio = dynamic_cast<DAW::AudioClip*>(clip))
            takes.push_back({audio->getID(), audio->getName(), audio->getStartPosition()/rate,
                             audio->getProcessedTimelineLength()/rate});
    if (takes.empty())
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,
            "APEX Vocal Tune", "Record or import a vocal clip on this track.");
        return;
    }
    if (auto* integration = appCore_.getVocalTuneIntegrationPtr())
        integration->openEditorForTrack(track, std::move(takes), selected);
}

void MainComponent::openVocalTuneForSelectedClip()
{
    const auto selectedClipId = appCore_.getState().selectedClipID.getValue().toString();
    if (selectedClipId.isEmpty())
        return;

    auto* clip = appCore_.getClipManager().getClip(selectedClipId);
    if (clip == nullptr)
        return;

    if (dynamic_cast<DAW::AudioClip*>(clip) == nullptr)
        return;

    if (auto* integration = appCore_.getVocalTuneIntegrationPtr())
        integration->openEditorForClip(selectedClipId);
}

bool MainComponent::shouldDetachTrackFromOpenFolder(const DAW::TrackID& trackId, int targetIndex) const
{
    auto& fb = appCore_.getFolderBus();
    auto& tm = appCore_.getTrackManager();

    if (!fb.isChildOfAnyFolderBus(trackId))
        return false;

    const auto& parentId = fb.getParentFolderBus(trackId);
    if (parentId.isEmpty() || collapsedFolderTrackIds_.count(parentId) > 0)
        return false;

    int parentIndex = tm.getTrackIndex(parentId);
    if (parentIndex < 0)
        return false;

    int lastDescendantIndex = parentIndex;
    for (const auto& descendantId : fb.getAllDescendants(parentId))
        lastDescendantIndex = juce::jmax(lastDescendantIndex, tm.getTrackIndex(descendantId));

    return targetIndex <= parentIndex || targetIndex > lastDescendantIndex + 1;
}

void MainComponent::moveTrackWithFolderAwareness(const DAW::TrackID& trackId, int targetIndex)
{
    moveTracksWithFolderAwareness({ trackId }, targetIndex);
}

void MainComponent::moveTracksWithFolderAwareness(const std::vector<DAW::TrackID>& selectedIds,
                                                  int destinationGap)
{
    auto& tm = appCore_.getTrackManager();
    if (tm.getNumTracks() <= 0 || selectedIds.empty())
        return;

    std::vector<DAW::TrackID> oldOrder;
    oldOrder.reserve((size_t) tm.getNumTracks());
    for (auto* t : tm.getAllTracks())
        if (t != nullptr)
            oldOrder.push_back(t->getID());

    // TrackManager's normal order intentionally excludes the protected Master.
    // The shared transform consequently filters a stray Master ID naturally
    // while retaining every eligible normal TrackID in project order.
    const auto plan = DAW::TrackReorderCore::makePlan(
        oldOrder, selectedIds, destinationGap);
    if (!plan.changed)
        return;

    auto& folderBus = appCore_.getFolderBus();
    bool hasFolderTopology = false;
    for (const auto& id : oldOrder)
    {
        if (folderBus.isFolderBus(id))
        {
            hasFolderTopology = true;
            break;
        }
    }

    const auto applyPlannedOrder = [&]()
    {
        auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
        for (const auto& id : plan.selectedInProjectOrder)
        {
            const int newIndex = DAW::TrackReorderCore::indexOf(plan.finalOrder, id);
            if (newIndex >= 0 && shouldDetachTrackFromOpenFolder(id, newIndex)
                && masterRoute != nullptr)
            {
                folderBus.removeChildFromFolderBus(id,
                                                   appCore_.getRoutingGraph(),
                                                   *masterRoute,
                                                   &tm);
            }
        }

        tm.applyTrackOrder(plan.finalOrder);
        if (hasFolderTopology)
            for (const auto& id : plan.selectedInProjectOrder)
                adoptTrackIntoFolderBlockWithoutUndo(id);
    };

    // A project containing folders uses the full topology-state command so
    // detach/adopt and order changes remain one user-level transaction.  The
    // lower-level folder calls above deliberately do not create commands.
    if (hasFolderTopology)
    {
        // FolderBusCore may publish connection/property callbacks while the
        // order is being applied.  Keep those callbacks inside the same
        // topology boundary so only the command below represents this user
        // gesture in dirty history.
        const auto applyInsideTopologyBoundary = [&]()
        {
            const bool wasInProgress = topologyMutationInProgress_;
            topologyMutationInProgress_ = true;
            tm.beginTopologyMutation();
            applyPlannedOrder();
            tm.endTopologyMutation();
            topologyMutationInProgress_ = wasInProgress;
        };
        executeTopologyCommand(applyInsideTopologyBoundary, "Move Tracks");
        return;
    }

    applyPlannedOrder();
    // One undo step for the whole N-track move.  `alreadyApplied` prevents the
    // command from applying the same order a second time on initial execute.
    DAW::CommandManager::getInstance().execute(
        std::make_unique<DAW::TrackReorderMultiCommand>(
            tm, oldOrder, plan.finalOrder, true));
}

bool MainComponent::adoptTrackIntoFolderBlockWithoutUndo(const DAW::TrackID& trackId)
{
    auto& tm = appCore_.getTrackManager();
    auto& folderBus = appCore_.getFolderBus();

    // Already a child of a folder → ordinary sibling reorder, nothing to do.
    if (folderBus.getParentFolderBus(trackId).isNotEmpty())
        return false;

    const int movedIdx = tm.getTrackIndex(trackId);
    if (movedIdx <= 0)
        return false;

    // Find the nearest folder bus above the moved track (by track order).
    // Walking up, a root-level track ends any folder block above it.
    DAW::TrackID folderId;
    for (int i = movedIdx - 1; i >= 0; --i)
    {
        auto* t = tm.getTrack(i);
        if (t == nullptr || t->isMaster())
            continue;
        if (folderBus.isFolderBus(t->getID()))
        {
            folderId = t->getID();
            break;
        }
        if (folderBus.getParentFolderBus(t->getID()).isEmpty())
            break;
    }
    if (folderId.isEmpty())
        return false;

    // Does the moved track sit INSIDE that folder's child block (above the
    // folder's last descendant)?
    const int folderIdx = tm.getTrackIndex(folderId);
    int blockEnd = folderIdx;
    for (const auto& desc : folderBus.getAllDescendants(folderId))
    {
        const int di = tm.getTrackIndex(desc);
        if (di > blockEnd)
            blockEnd = di;
    }
    if (movedIdx <= folderIdx || movedIdx > blockEnd)
        return false; // outside the block — ordinary root-level reorder

    auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
    if (masterRoute == nullptr)
        return false;

    folderBus.addChildToFolderBus(folderId, trackId,
                                  appCore_.getRoutingGraph(),
                                  *masterRoute,
                                  tm);
    return true;
}

void MainComponent::autoAdoptTrackIntoFolderBlock(const DAW::TrackID& trackId)
{
    executeTopologyCommand([&]()
    {
        adoptTrackIntoFolderBlockWithoutUndo(trackId);
    }, "Add Track To Folder Bus");
}

void MainComponent::executeTopologyCommand(std::function<void()> mutation, const juce::String& description)
{
    if (!mutation)
        return;

    auto& pm = appCore_.getProjectManager();
    auto before = pm.buildState();
    mutation();
    auto after = pm.buildState();
    if (!before.isEquivalentTo(after))
        CommandManager::getInstance().execute(std::make_unique<ProjectTopologyStateCommand>(
            pm, before, after, description, true));

    // Topology mutations include sidechain connections. Without this the
    // destination plugin's auxiliary bus is never enabled, so the chain skips
    // the sidechain silently (cable visible, compressor set up, no signal).
    appCore_.refreshSidechainBusConfig();
}

void MainComponent::beginContinuousTopologyGesture(const juce::String&)
{
    if (continuousTopologyGestureActive_)
        return;

    continuousTopologyBeforeState_ = appCore_.getProjectManager().buildState();
    continuousTopologyGestureActive_ = true;
}

void MainComponent::commitContinuousTopologyGesture(const juce::String& description)
{
    if (!continuousTopologyGestureActive_)
        return;

    auto& pm = appCore_.getProjectManager();
    auto after = pm.buildState();
    if (!continuousTopologyBeforeState_.isEquivalentTo(after))
        CommandManager::getInstance().execute(std::make_unique<ProjectTopologyStateCommand>(
            pm, continuousTopologyBeforeState_, after, description, true));

    continuousTopologyGestureActive_ = false;

    // Same as executeTopologyCommand: a dragged connection (sidechain cable)
    // must enable the destination plugin's auxiliary bus or it is never fed.
    appCore_.refreshSidechainBusConfig();
}

void MainComponent::handleFolderDropRequest(const DAW::TrackID& draggedId, const DAW::TrackID& targetId)
{
    // ── Folder-bus drag & drop DISABLED (product decision) ────────────────
    // Drops never create folder buses and never show the "Create New Folder
    // Bus / Convert Destination Track to Folder Bus" popup. Retained as a
    // no-op safety net so no code path can re-enable folder creation from a
    // drop without an explicit change here.
    (void) draggedId;
    (void) targetId;
    return;

    // Master bus never participates in folder stacks (Logic/Reaper convention)
    auto& tm = appCore_.getTrackManager();
    if (auto* dragged = tm.getTrack(draggedId); dragged && dragged->isMaster()) return;
    if (auto* target = tm.getTrack(targetId); target && target->isMaster()) return;

    // An existing FolderBus is always an adoption target. Creation preference
    // applies only to regular destination tracks; otherwise "Always Create"
    // could wrap a FolderBus in a second unintended FolderBus.
    //
    // REAPER/Logic-style guarantee: ANY drop target that lives inside an open
    // folder's child block (an explicit folder, OR any track that is a child /
    // descendant of a folder) adopts into that folder. Tracks outside folder
    // blocks fall through to the creation-preference switch below.
    auto& folderBus = appCore_.getFolderBus();
    DAW::TrackID effectiveFolder = targetId;
    if (!folderBus.isFolderBus(effectiveFolder))
    {
        const DAW::TrackID parentId = folderBus.getParentFolderBus(effectiveFolder);
        if (parentId.isNotEmpty() && folderBus.isFolderBus(parentId))
            effectiveFolder = parentId;
    }
    if (folderBus.isFolderBus(effectiveFolder))
    {
        addTrackToExistingFolderFromDrop(draggedId, effectiveFolder);
        return;
    }

    int mode = (int)appCore_.getState().folderDropMode.getValue();
    switch (mode)
    {
        case kFolderDropModeAlwaysCreateFolderBus:
            createFolderBusFromDrop(draggedId, targetId);
            break;
        case kFolderDropModeAlwaysConvertDestinationTrack:
            convertDestinationTrackToFolderBus(draggedId, targetId);
            break;
        case kFolderDropModeAsk:
        default:
            showFolderDropModePopup(draggedId, targetId);
            break;
    }
}

void MainComponent::convertFolderBusToRegularTrack(const DAW::TrackID& folderBusId)
{
    auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
    if (masterRoute == nullptr || !appCore_.getFolderBus().isFolderBus(folderBusId))
        return;

    executeTopologyCommand([&]
    {
        appCore_.getFolderBus().convertFolderBusToTrack(
            folderBusId, appCore_.getRoutingGraph(), *masterRoute,
            appCore_.getTrackManager());
    }, "Convert Folder Bus to Track");

    collapsedFolderTrackIds_.erase(folderBusId);
    syncFolderCollapseState();
    refreshBubblegumFeedback();
}

void MainComponent::exclusiveMuteTrack(const DAW::TrackID& trackId)
{
    auto& tracks = appCore_.getTrackManager();
    auto* target = tracks.getTrack(trackId);
    if (target == nullptr || target->isMaster())
        return;

    std::unordered_set<DAW::TrackID> audibleBranch { trackId };
    auto& folders = appCore_.getFolderBus();

    // A leaf cannot be audible if one of its parent folders is muted.
    auto parentId = folders.getParentFolderBus(trackId);
    while (parentId.isNotEmpty() && audibleBranch.insert(parentId).second)
        parentId = folders.getParentFolderBus(parentId);

    // A FolderBus needs its descendants to contribute audio.
    if (folders.isFolderBus(trackId))
        for (const auto& descendantId : folders.getAllDescendants(trackId))
            audibleBranch.insert(descendantId);

    std::vector<DAW::ExclusiveTrackMuteCommand::Entry> entries;
    entries.reserve((size_t) tracks.getNumTracks());
    bool changesState = false;
    for (int i = 0; i < tracks.getNumTracks(); ++i)
    {
        auto* track = tracks.getTrack(i);
        if (track == nullptr || track->isMaster())
            continue;

        const bool shouldMute = audibleBranch.count(track->getID()) == 0;
        DAW::ExclusiveTrackMuteCommand::Entry entry;
        entry.trackId = track->getID();
        entry.beforeMuted = track->isMuted();
        entry.afterMuted = shouldMute;
        entry.beforeSoloed = track->isSoloed();
        entry.afterSoloed = false;
        changesState = changesState
            || entry.beforeMuted != entry.afterMuted
            || entry.beforeSoloed != entry.afterSoloed;
        entries.push_back(std::move(entry));
    }

    if (changesState)
        DAW::CommandManager::getInstance().execute(
            std::make_unique<DAW::ExclusiveTrackMuteCommand>(tracks, std::move(entries)));
}

void MainComponent::handleMixerFolderDropRequest(const DAW::TrackID& draggedId,
                                                 const DAW::TrackID& targetId,
                                                 DAW::DragMode mode)
{
    if (draggedId.isEmpty() || targetId.isEmpty() || draggedId == targetId)
        return;

    // Master bus never participates in folder stacks (Logic/Reaper convention)
    {
        auto& tm = appCore_.getTrackManager();
        if (auto* dragged = tm.getTrack(draggedId); dragged && dragged->isMaster()) return;
        if (auto* target = tm.getTrack(targetId); target && target->isMaster()) return;
    }

    switch (mode)
    {
        case DAW::DragMode::CreateFolder:
            handleFolderDropRequest(draggedId, targetId);
            break;

        case DAW::DragMode::AdoptIntoFolder:
            addTrackToExistingFolderFromDrop(draggedId, targetId);
            break;

        default:
            return;
    }

    syncFolderCollapseState();
    if (mixerPanel_)
        mixerPanel_->repaint();
    refreshBubblegumFeedback();
    refreshBubblegumOffscreenState();
    cableOverlay_.repaint();
}

void MainComponent::showFolderDropModePopup(const DAW::TrackID& draggedId, const DAW::TrackID& targetId)
{
    juce::PopupMenu menu;
    menu.addItem(1, "Create New Folder Bus");
    menu.addItem(2, "Convert Destination Track to Folder Bus");

    ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options(),
        [this, draggedId, targetId](int result)
        {
            if (result == 1)
                createFolderBusFromDrop(draggedId, targetId);
            else if (result == 2)
                convertDestinationTrackToFolderBus(draggedId, targetId);
        });
}

bool MainComponent::createFolderBusFromDrop(const DAW::TrackID& draggedId, const DAW::TrackID& targetId)
{
    auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
    if (!masterRoute) return false;

    executeTopologyCommand([&]()
    {
        appCore_.getFolderBus().createFolderBus(
            "Folder",
            {draggedId, targetId},
            {},
            appCore_.getRoutingGraph(),
            *masterRoute,
            appCore_.getTrackManager());
    }, "Create Folder Bus");

    return true;
}

bool MainComponent::addTrackToExistingFolderFromDrop(const DAW::TrackID& draggedId, const DAW::TrackID& folderBusId)
{
    auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
    if (!masterRoute)
        return false;

    auto& folderBus = appCore_.getFolderBus();

    // Resolve the effective folder: accept an explicit folder, OR any track
    // that is a child/descendant of a folder (the drop resolver may pass a
    // child row/strip as the target — the child area is one adoption zone).
    DAW::TrackID effectiveFolder = folderBusId;
    if (!folderBus.isFolderBus(effectiveFolder))
    {
        const DAW::TrackID parentId = folderBus.getParentFolderBus(effectiveFolder);
        if (parentId.isNotEmpty() && folderBus.isFolderBus(parentId))
            effectiveFolder = parentId;
    }

    if (!folderBus.isFolderBus(effectiveFolder))
        return false;

    if (folderBus.getParentFolderBus(draggedId) == effectiveFolder)
        return true;

    executeTopologyCommand([&]()
    {
        folderBus.addChildToFolderBus(
            effectiveFolder,
            draggedId,
            appCore_.getRoutingGraph(),
            *masterRoute,
            appCore_.getTrackManager());
    }, "Add Track To Folder Bus");

    return true;
}

bool MainComponent::convertDestinationTrackToFolderBus(const DAW::TrackID& draggedId, const DAW::TrackID& targetId)
{
    auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
    if (!masterRoute) return false;

    executeTopologyCommand([&]()
    {
        appCore_.getFolderBus().convertTrackToFolderBus(
            targetId,
            appCore_.getRoutingGraph(),
            *masterRoute,
            appCore_.getTrackManager());

        appCore_.getFolderBus().addChildToFolderBus(
            targetId,
            draggedId,
            appCore_.getRoutingGraph(),
            *masterRoute,
            appCore_.getTrackManager());
    }, "Convert To Folder Bus");

    return true;
}

void MainComponent::setFolderCollapsed(const DAW::TrackID& folderId, bool collapsed)
{
    if (collapsed)
        collapsedFolderTrackIds_.insert(folderId);
    else
        collapsedFolderTrackIds_.erase(folderId);

    syncFolderCollapseState();
}

void MainComponent::requestDuplicateTrack(DAW::TrackID id)
{
    auto* track = appCore_.getTrackManager().getTrack(id);
    if (!track || track->isMaster()) return;
    juce::Component::SafePointer<MainComponent> safe(this);
    DAW::UI::chooseDuplicateTrackPlugins(*this, *track,
        [safe, id, session = projectSession_](bool withPlugins)
        {
            if (!safe || safe->projectSession_ != session) return;
            auto* source = safe->appCore_.getTrackManager().getTrack(id);
            if (!source || source->isMaster()) return;
            std::shared_ptr<DAW::PluginChainCore> staged;
            if (withPlugins)
            {
                auto* chain = source->getPluginChain();
                juce::String error;
                if (safe->appCore_.getTransport().isRecording())
                    error = "Stop recording before copying plugins.";
                else if (chain)
                    staged = DAW::prepareDuplicatePlugins(*chain,
                        safe->appCore_.getPluginScanner().getFormatManager(), error);
                if (!staged)
                {
                    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                        "Duplicate Track", error.isEmpty() ? "Could not copy the FX chain." : error);
                    return;
                }
            }
            safe->finishDuplicateTrack(id, std::move(staged), juce::Time::getMillisecondCounterHiRes() + 60000.0);
        });
}

void MainComponent::finishDuplicateTrack(const DAW::TrackID& id,
    std::shared_ptr<DAW::PluginChainCore> staged, double deadline)
{
    auto& tracks = appCore_.getTrackManager();
    auto* source = tracks.getTrack(id);
    if (!source || source->isMaster()) return;
    juce::String error;
    if (staged)
    {
        if (appCore_.getTransport().isRecording())
            error = "Stop recording before copying plugins.";
        else if (staged->pendingPresetUnits())
        {
            if (juce::Time::getMillisecondCounterHiRes() < deadline)
            {
                juce::Component::SafePointer<MainComponent> safe(this);
                juce::Timer::callAfterDelay(50, [safe, id, staged, deadline, session = projectSession_]
                {
                    if (safe && safe->projectSession_ == session)
                        safe->finishDuplicateTrack(id, staged, deadline);
                });
                return;
            }
            error = "Audio Unit timed out. No track was added.";
        }
        else if (!staged->canCapturePreset(error))
            error = "A plugin could not load. No track was added.";
    }
    if (error.isEmpty())
    {
        auto command = std::make_unique<DAW::DuplicateTrackCommand>(
            tracks, appCore_.getPluginScanner().getFormatManager(),
            [this](const DAW::TrackID& key) { return appCore_.findPresetChain(key); },
            *source, std::move(staged));
        if (DAW::CommandManager::getInstance().executeChecked(std::move(command)))
        {
            resized();
            if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
            refreshBubblegumOffscreenState();
            cableOverlay_.repaint();
            return;
        }
        error = "Could not duplicate the track. Check the audio device and try again.";
    }
    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Duplicate Track", error);
}

bool MainComponent::deleteTracksAsOneTopologyTransaction(
    const std::vector<DAW::TrackID>& requestedIds)
{
    if (requestedIds.empty())
        return false;

    auto& tm = appCore_.getTrackManager();
    std::unordered_set<DAW::TrackID> requested;
    requested.reserve(requestedIds.size());
    for (const auto& id : requestedIds)
        if (id.isNotEmpty())
            requested.insert(id);

    // Resolve the caller's stable IDs against the current project order.  The
    // vector may change as tracks are removed below; the IDs never do.
    std::vector<DAW::TrackID> eligible;
    eligible.reserve(requested.size());
    for (auto* track : tm.getAllTracks())
    {
        if (track == nullptr)
            continue;

        const auto id = track->getID();
        if (requested.count(id) > 0 && tm.canDeleteTrack(id))
            eligible.push_back(id);
    }

    // Master and any policy-protected tracks are deliberately filtered before
    // any project-state capture or mutation.  A fully protected selection is
    // a true no-op: no dirty state, no Undo entry, and no selection rewrite.
    if (eligible.empty())
        return false;

    if (quickSendMode_.isActive())
    {
        const auto sourceId = quickSendMode_.getSourceTrackId();
        if (std::find(eligible.begin(), eligible.end(), sourceId) != eligible.end())
            exitQuickSendMode();
    }

    auto& projectManager = appCore_.getProjectManager();
    const auto before = projectManager.buildState();
    auto& folderBus = appCore_.getFolderBus();
    auto* masterRoute = appCore_.getBubblegumV2().getMasterRoute();
    std::vector<DAW::TrackID> folderBusIds;
    std::vector<DAW::TrackID> regularTrackIds;
    folderBusIds.reserve(eligible.size());
    regularTrackIds.reserve(eligible.size());
    for (const auto& id : eligible)
    {
        if (folderBus.isFolderBus(id))
            folderBusIds.push_back(id);
        else
            regularTrackIds.push_back(id);
    }

    std::vector<DAW::TrackID> deleted;
    deleted.reserve(eligible.size());

    // All lifecycle/property/routing callbacks remain active for subsystem
    // correctness, but they are inside one explicit topology boundary so
    // dirty owners do not publish one user mutation per shifted/deleted track.
    topologyMutationInProgress_ = true;
    tm.beginTopologyMutation();
    // FolderBusCore owns the folder-specific dissolve/reparent operation.  It
    // removes the folder track as part of that canonical operation.
    for (const auto& id : folderBusIds)
    {
        if (tm.getTrack(id) == nullptr)
            continue;

        if (masterRoute == nullptr)
            continue;

        folderBus.dissolveFolderBus(id, appCore_.getRoutingGraph(),
                                     *masterRoute, tm);
        if (tm.getTrack(id) == nullptr)
            deleted.push_back(id);
    }

    // Detach ordinary folder children through FolderBusCore before handing the
    // actual ID batch to TrackManager.  This prevents a deleted child ID from
    // remaining in folder maps or FolderSum topology.
    std::vector<DAW::TrackID> batchTrackIds;
    batchTrackIds.reserve(regularTrackIds.size());
    for (const auto& id : regularTrackIds)
    {
        if (tm.getTrack(id) == nullptr)
            continue;

        if (folderBus.isChildOfAnyFolderBus(id))
        {
            if (masterRoute == nullptr)
                continue;

            folderBus.removeChildFromFolderBus(id,
                                               appCore_.getRoutingGraph(),
                                               *masterRoute,
                                               &tm);
        }
        batchTrackIds.push_back(id);
    }

    const auto regularDeleted = tm.deleteTracks(batchTrackIds);
    deleted.insert(deleted.end(), regularDeleted.begin(), regularDeleted.end());
    tm.endTopologyMutation();
    topologyMutationInProgress_ = false;

    // A policy gate may reject an ID between the preflight and mutation, or a
    // folder bus may be unavailable without its master route.  Do not publish
    // a command for a mutation that did not actually remove a track.
    if (deleted.empty())
        return false;

    // Existing APEX post-delete behavior clears the track selection.  Remove
    // IDs individually first so no dead stable ID survives, then clear any
    // protected/non-deleted members in the same way the prior UI paths did.
    for (const auto& id : deleted)
        multiSelection_.remove(DAW::SelectionTarget::track(id));
    multiSelection_.clearKind(DAW::SelectionKind::Track);
    appCore_.getState().selectedTrackID.setValue(DAW::TrackID{});

    for (const auto& id : deleted)
        collapsedFolderTrackIds_.erase(id);
    syncFolderCollapseState();
    syncTrackSelectionVisuals();

    const auto after = projectManager.buildState();
    CommandManager::getInstance().execute(
        std::make_unique<ProjectTopologyStateCommand>(
            projectManager, before, after, "Delete Tracks", true));

    // CommandManager's undo-history listener is the single user-level dirty
    // owner for this command.  Do not call markProjectDirty here as that would
    // add a second logical dirty event.
    return true;
}

bool MainComponent::deleteTrackOrFolder(const DAW::TrackID& trackId)
{
    return deleteTracksAsOneTopologyTransaction({ trackId });
}

// ── Quick Send mode ─────────────────────────────────────────────────────────

void MainComponent::toggleQuickSendMode(const DAW::TrackID& sourceId)
{
   #if JUCE_ANDROID || JUCE_IOS
    juce::ignoreUnused(sourceId);
    return;
   #endif
    if (sourceId.isEmpty())
        return;

    if (quickSendMode_.isActive())
    {
        // Double-click the current source again → exit; double-click another
        // row → retarget the source.
        if (quickSendMode_.getSourceTrackId() == sourceId)
            exitQuickSendMode();
        else
            quickSendMode_.enter(sourceId);
    }
    else
    {
        quickSendMode_.enter(sourceId);
    }

    // Auto-open the floating mixer and reveal the source strip so Quick Send
    // can also be driven from the mixer side (parity with the timeline).
    if (quickSendMode_.isActive())
    {
        if (portraitMixerLayout())
        {
            setInlineMixOpen(true);
            resized();
        }
        else if (!mixerDocked_ && mixerWindow_ != nullptr)
        {
            if (!mixerWindow_->isVisible())
                mixerWindow_->setVisible(true);
            // Restore from a minimized header-only state so the strips are
            // actually usable, and enforce a usable height if it collapsed.
            if (auto* mw = dynamic_cast<DAW::MixerWindow*>(mixerWindow_.get()))
            {
                mw->restoreIfMinimized();
                // Restore the collapsed height without inflating the fitted width.
                if (DAW::mobile::quickSendNeedsDesktopMixerMinimum(
                        usesPhoneMixerPresentation(), mw->getHeight(),
                        DAW::MixerWindow::kMixerMinH))
                    mw->setSize(mw->getWidth(), DAW::MixerWindow::kMixerMinH);
                // Force a re-layout of the content viewport. When the window
                // was minimized the content is hidden and its bounds are only
                // restored by layoutContent(), which runs on resized() — and
                // setSize() is a no-op if the size did not actually change.
                // The explicit call guarantees the strips (not just the header)
                // are visible and sized before the user starts clicking.
                mw->resized();
                // Restore a valid phone window after opening Quick Send.
                // The desktop branch retains its existing sizing behavior.
                if (usesPhoneMixerPresentation()) resized();
            }
        }
        if (mixerPanel_ != nullptr)
        {
            mixerPanel_->selectTrackVisual(sourceId);
            mixerPanel_->scrollToTrack(sourceId);
        }

        // Pin the bubblegum source to the Quick Send source WITHOUT opening
        // the bubblegum panel. The cable overlay resolves its source from
        // sourceSync, so cables draw in realtime from the Quick Send source;
        // handleTargetTapFrom's sendExists check prevents duplicates.
        auto& bgV2 = appCore_.getBubblegumV2();
        bgV2.sourceSync.sync(sourceId);
        cableOverlay_.notifyMotion();
    }

    updateQuickSendUI();
    if (quickSendMode_.isActive())
        openQuickWorkflow(DAW::QuickWorkflowTab::QuickSend, {},
                          quickSendMode_.getSourceTrackId());
}

void MainComponent::exitQuickSendMode()
{
    if (!quickSendMode_.isActive())
        return;
    quickSendMode_.exit();

    // Restore Rule 1 (Selected Track = Source): the bubblegum source was
    // pinned to the Quick Send source while the mode was active. Re-sync it
    // to the current selection so cables follow the selection again. The
    // panel stays closed — this is a source sync, not an open().
    auto& bgV2 = appCore_.getBubblegumV2();
    const auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
    if (primary.isValid())
        bgV2.sourceSync.sync(primary.trackId);
    cableOverlay_.notifyMotion();

    updateQuickSendUI();
}

void MainComponent::quickSendCreateSend(const DAW::TrackID& targetId)
{
    if (!quickSendMode_.isActive())
        return;

    const auto source = quickSendMode_.getSourceTrackId();
    if (source.isEmpty())
        return;

    // Clicking the source row again exits the mode instead of self-routing.
    if (source == targetId)
    {
        exitQuickSendMode();
        return;
    }

    auto& bgV2 = appCore_.getBubblegumV2();
    bgV2.handleTargetTapFrom(source, targetId);

    // The row click that created this send also changed the track selection
    // (onSelectedWithModifiers fires before handleQuickSendRowClick), which
    // re-synced sourceSync to the target. Re-pin the bubblegum source to the
    // Quick Send source so the cable overlay keeps drawing from the correct
    // source — the panel itself stays closed.
    bgV2.sourceSync.sync(source);

    refreshBubblegumFeedback();
    updateQuickSendUI();
    cableOverlay_.notifyMotion();
    cableOverlay_.notifyMotionFinished();
}

void MainComponent::quickSendDeleteSend()
{
    if (!quickSendMode_.isActive())
        return;

    const auto source = quickSendMode_.getSourceTrackId();
    const auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
    if (source.isEmpty() || !primary.isValid())
        return;

    quickSendDeleteSendTo(primary.trackId);
}

void MainComponent::quickSendDeleteSendTo(const DAW::TrackID& targetId)
{
    if (!quickSendMode_.isActive())
        return;

    const auto source = quickSendMode_.getSourceTrackId();
    if (source.isEmpty() || targetId.isEmpty())
        return;

    auto& bg = appCore_.getBubblegumV2();
    bg.removeSendFrom(source, targetId);

    // Re-pin the bubblegum source to the Quick Send source (see
    // quickSendCreateSend — the selection may have moved during the gesture).
    bg.sourceSync.sync(source);

    refreshBubblegumFeedback();
    cableOverlay_.notifyMotion();
    updateQuickSendUI();
}

void MainComponent::updateQuickSendUI()
{
    if (trackList_)
        trackList_->setQuickSendMode(quickSendMode_.isActive(), quickSendMode_.getSourceTrackId());
    if (mixerPanel_)
        mixerPanel_->setQuickSendMode(quickSendMode_.isActive(), quickSendMode_.getSourceTrackId());

    // The floating Quick Send popup was removed by design — only the gold
    // source aura remains. Receiving rows are highlighted with the send's
    // colour, sourced from the live routing graph.
    if (trackList_ && quickSendMode_.isActive())
    {
        auto& bgV2 = appCore_.getBubblegumV2();
        const auto source = quickSendMode_.getSourceTrackId();
        auto& tm = appCore_.getTrackManager();
        std::vector<std::pair<DAW::TrackID, float>> targets;
        targets.reserve(tm.getNumTracks());
        for (int i = 0; i < tm.getNumTracks(); ++i)
        {
            auto* track = tm.getTrack(i);
            if (track == nullptr)
                continue;
            const bool isSendTarget = bgV2.hasSendTo(track->getID());
            if (isSendTarget)
                targets.emplace_back(track->getID(), bgV2.getSendLevelTo(track->getID()));
            // Set receive-target highlight: true for all tracks except the source
            const bool isReceiveTarget = (track->getID() != source);
            if (trackList_)
                trackList_->setTrackQuickSendReceiveTarget(track->getID(), isReceiveTarget);
            if (mixerPanel_)
                mixerPanel_->setStripQuickSendReceiveTarget(track->getID(), isReceiveTarget);
        }
        trackList_->applyBubblegumFeedback(source, targets, cableOverlay_.getCableAccentColour());
    }
    else
    {
        // When not active, ensure all highlights are off
        if (trackList_)
        {
            auto& tm = appCore_.getTrackManager();
            for (int i = 0; i < tm.getNumTracks(); ++i)
            {
                auto* track = tm.getTrack(i);
                if (track == nullptr)
                    continue;
                if (trackList_)
                    trackList_->setTrackQuickSendReceiveTarget(track->getID(), false);
                if (mixerPanel_)
                    mixerPanel_->setStripQuickSendReceiveTarget(track->getID(), false);
            }
        }
        if (trackList_)
            trackList_->clearBubblegumFeedback();
    }
}

void MainComponent::refreshPreFaderStates()
{
    auto& bgV2 = appCore_.getBubblegumV2();
    auto query = [&bgV2](const DAW::TrackID& id) { return bgV2.getSendPreFaderSummaryFrom(id); };
    if (mixerPanel_)
        mixerPanel_->refreshPreFaderStates(query);
    if (trackList_)
        trackList_->refreshPreFaderStates(query);
}

void MainComponent::handlePreFaderTogglePressed(const DAW::TrackID& sourceId)
{
    auto& bgV2 = appCore_.getBubblegumV2();

    // Gather every send target with its current pre/post-fader state.
    auto targets = bgV2.getSendPreFaderTargetsFrom(sourceId);
    if (targets.empty())
        return;   // nothing to toggle — button shows "—"

    if (targets.size() == 1)
    {
        // Single send — toggle it directly.
        bgV2.togglePreFaderFromTo(sourceId, targets.front().first);
        refreshBubblegumFeedback();
        return;
    }

    // Multiple sends — per-target menu.
    juce::Component::SafePointer<MainComponent> safeThis(this);
    juce::PopupMenu menu;
    menu.addSectionHeader("Send Pre/Post-Fader");
    for (const auto& [targetId, isPre] : targets)
    {
        juce::String targetName = targetId;
        auto* track = appCore_.getTrackManager().getTrack(targetId);
        if (track != nullptr)
            targetName = track->getName();

        const juce::String label = targetName + (isPre ? "  [PRE]" : "  [POST]");
        menu.addItem(label, true, isPre, [safeThis, sourceId, targetId]()
        {
            auto* self = safeThis.getComponent();
            if (self == nullptr) return;
            auto& bg = self->appCore_.getBubblegumV2();
            bg.togglePreFaderFromTo(sourceId, targetId);
            self->refreshBubblegumFeedback();
        });
    }
    ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options().withMinimumWidth(220)
                           .withTargetScreenArea(juce::Rectangle<int>(juce::Desktop::getMousePosition(), juce::Desktop::getMousePosition())));
}

void MainComponent::refreshBubblegumFeedback()
{
    if (mixerPanel_)
        mixerPanel_->repaint();

    // POST/PRE buttons follow the live routing graph (sends created, deleted
    // or re-tapped pre/post-fader from any surface).
    refreshPreFaderStates();

    // If sourceSync has no source (e.g. send created from full matrix without
    // a selected track), fall back to the mixer's selected track so the overlay
    // paint() doesn't bail early at sourceId.isEmpty().
    auto& bgV2 = appCore_.getBubblegumV2();
    bool sourceWasSynchronized = false;
    if (bgV2.sourceSync.getSourceTrackId().isEmpty() && mixerPanel_)
    {
        const auto selId = mixerPanel_->getSelectedTrackId();
        if (selId.isNotEmpty())
        {
            bgV2.sourceSync.sync(selId);
            sourceWasSynchronized = true;
        }
    }

    // Invalidate the cable overlay snapshot cache so send cables
    // appear immediately without requiring a mixer click.
    if (sourceWasSynchronized)
        cableOverlay_.notifyMotion();
    else
        cableOverlay_.notifyMotion();
}

void MainComponent::refreshBubblegumOffscreenState()
{
    if (!mixerPanel_)
        return;

    const bool mixerVisible =
       #if !JUCE_ANDROID && !JUCE_IOS
        offscreenEndpoint_.isVisible() &&
       #endif
        (mixerDocked_ ? mixerViewport_.isVisible() : (mixerWindow_ && mixerWindow_->isVisible()));

    // Only resize when bounds have actually changed to avoid layout thrash at 60 Hz.
    if (offscreenEndpoint_.getBounds() != getLocalBounds())
        offscreenEndpoint_.setBounds(getLocalBounds());

    const auto mainBounds = getLocalBounds();

    // Resolve the mixer geometry first: the endpoint anchor rects depend on it,
    // and the occlusion test below needs those anchors.
    juce::Rectangle<int> mixerBounds;
    juce::Rectangle<int> viewportBounds;
    if (mixerVisible)
    {
        if (mixerDocked_)
        {
            mixerBounds = mixerViewport_.getBounds();
            viewportBounds = mixerViewport_.getBounds();
        }
        else if (mixerWindow_)
        {
            // MixerWindow is a MainComponent child. Convert from the component
            // itself instead of reinterpreting parent-local bounds as screen space.
            mixerBounds = getLocalArea(mixerWindow_.get(), mixerWindow_->getLocalBounds());
            viewportBounds = getLocalArea(&mixerViewport_, mixerViewport_.getLocalBounds());
        }
        if (!mixerDocked_ && mixerWindow_ && mixerWindow_->isEmbedded()
            && !mixerWindow_->getMobileRoutingLane().isEmpty())
            mixerBounds = viewportBounds;
        offscreenEndpoint_.setMixerBoundsInLocal(mixerBounds.toFloat());
    }

    // Offscreen bubbles are shown when the Mixer is visible and Bubblegum
    // routing is active (or the existing force-visible option is enabled).
    bool offscreenActive = mixerVisible
        && (appCore_.getBubblegumV2().isActive() || mixerPanel_->isOffscreenForceVisible());
    const bool mobile = usesPhoneMixerPresentation();
    if (!mobile && mixerWindow_ && mixerWindow_->offscreenVisible != mixerPanel_->isOffscreenForceVisible())
    {
        mixerWindow_->offscreenVisible = mixerPanel_->isOffscreenForceVisible();
        mixerWindow_->refreshToolbar();
    }
    juce::Rectangle<int> lane;
    if (mixerVisible && mixerDocked_ && dockedCableFooter_ > 0)
        lane = { mixerBounds.getX(), mixerBounds.getBottom(), mixerBounds.getWidth(), dockedCableFooter_ };
    if (mixerVisible && !mixerDocked_ && mixerWindow_ && !mixerWindow_->isMinimized())
    {
        if (mixerWindow_->isEmbedded())
        {
            // The borderless presentation has no exterior. Keep a narrow
            // footer above the transport instead of painting over its taps.
            const auto footer = mixerWindow_->getMobileRoutingLane();
            if (!footer.isEmpty()) lane = getLocalArea(mixerWindow_.get(), footer);
        }
        else
        {
            const int bottom = mobile && transportBar_ ? transportBar_->getY() : getHeight();
            const int gap = bottom - mixerBounds.getBottom();
            if (gap >= DAW::mobile::routingLaneMinimum)
                lane = juce::Rectangle<int>(mixerBounds.getX(), mixerBounds.getBottom(),
                    mixerBounds.getWidth(), juce::jmin(gap, mobile ? 76 : 104)).getIntersection(mainBounds);
        }
    }
    if (mobile)
    {
        const bool show = mixerVisible && !portraitMixerLayout() && !lane.isEmpty()
            && mixerPanel_->mobileRoutingVisualsEnabled()
            && !(bubblegumPanel_ && bubblegumPanel_->isDesktopMatrixOpen());
        if (show) cableOverlay_.setMobileRenderBounds(
            mixerBounds.getUnion(lane).expanded(48,0).getIntersection(mainBounds));
        cableOverlay_.setVisible(show);
        offscreenEndpoint_.setVisible(show);
        offscreenActive = show;
    }
    cableOverlay_.setRoutingLane(lane.toFloat());
    offscreenEndpoint_.setExternalRoutingLane(lane.toFloat());
    offscreenEndpoint_.setMixerVisible(offscreenActive);
    if (offscreenActive)
    {
        const bool floating = mixerWindow_ && !mixerDocked_;
        if (floating)
            DAW::MixerOverlayStackingCore::ensureAbove(*this, cableOverlay_, *mixerWindow_);
        DAW::MixerOverlayStackingCore::ensureAbove(*this, offscreenEndpoint_, cableOverlay_);
        if (floating && slimeSidePanel_ && slimeSidePanel_->isVisible() && slimeSidePanel_->isAttached()
            && !slimeSidePanel_->isOpen())
            DAW::MixerOverlayStackingCore::ensureAbove(*this, offscreenEndpoint_, *slimeSidePanel_);
        if (bubblegumPanel_ && bubblegumPanel_->isVisible())
            DAW::MixerOverlayStackingCore::ensureAbove(*this, *bubblegumPanel_, offscreenEndpoint_);
    }

    if (!offscreenActive)
    {
        offscreenEndpoint_.setOffscreenSource({}, 0);
        cableOverlay_.setSideGeometry({}, false, false);
        cableOverlay_.setDialLane(lane.toFloat());
        offscreenRefreshCache_.active = false;
        offscreenRefreshCache_.effectiveSource = {};
        offscreenRefreshCache_.graphVersion = 0;
        return;
    }

    if (offscreenEndpoint_.getBounds() != mainBounds)
        offscreenEndpoint_.setBounds(mainBounds);

    auto& bgV2 = appCore_.getBubblegumV2();
    const auto sourceId = bgV2.sourceSync.getSourceTrackId();

    // When Bubblegum is closed but force-visible is on, use the selected track
    // as the implicit source so we can still query the routing graph for sends.
    const bool bgActive = bgV2.isActive();
    DAW::TrackID effectiveSource = sourceId;
    if (effectiveSource.isEmpty()) effectiveSource = mixerPanel_->getSelectedTrackId();

    const uint64_t graphVersion = bgV2.routingGraph != nullptr
        ? bgV2.routingGraph->getGraphVersion()
        : 0;

    const bool refreshInputsChanged = !offscreenRefreshCache_.active
        || offscreenRefreshCache_.mixerDocked != mixerDocked_
        || offscreenRefreshCache_.viewportScrollX != mixerViewport_.getViewPositionX()
        || offscreenRefreshCache_.mainBounds != mainBounds
        || offscreenRefreshCache_.routingLane != lane
        || offscreenRefreshCache_.mixerBounds != mixerBounds
        || offscreenRefreshCache_.viewportBounds != viewportBounds
        || offscreenRefreshCache_.effectiveSource != effectiveSource
        || offscreenRefreshCache_.graphVersion != graphVersion;

    if (!refreshInputsChanged)
        return;

    offscreenRefreshCache_.active = true;
    offscreenRefreshCache_.mixerDocked = mixerDocked_;
    offscreenRefreshCache_.viewportScrollX = mixerViewport_.getViewPositionX();
    offscreenRefreshCache_.mainBounds = mainBounds;
    offscreenRefreshCache_.routingLane = lane;
    offscreenRefreshCache_.mixerBounds = mixerBounds;
    offscreenRefreshCache_.viewportBounds = viewportBounds;
    offscreenRefreshCache_.effectiveSource = effectiveSource;
    offscreenRefreshCache_.graphVersion = graphVersion;

    std::map<DAW::TrackID, float> targetPositions;
    std::map<DAW::TrackID, juce::String> targetNames;
    std::map<DAW::TrackID, int> targetNumbers;
    std::map<DAW::TrackID, float> sendLevels;
    std::map<DAW::TrackID, bool> sendActiveStates;
    std::map<DAW::TrackID, bool> sidechainActiveStates;
    std::set<DAW::TrackID> sendIds;
    std::set<DAW::TrackID> sidechainIds;

    int trackNumber = 1;

    std::unordered_map<DAW::TrackID, DAW::MixerStrip*> visibleStrips;
    visibleStrips.reserve(mixerPanel_->getStrips().size());
    for (auto* strip : mixerPanel_->getStrips())
        if (strip != nullptr && strip->isVisible())
            visibleStrips[strip->getTrack().getID()] = strip;

    const auto* folderCore = mixerPanel_->getFolderBusCore();
    const auto& collapsedFolders = mixerPanel_->getCollapsedFolderBuses();
    auto resolveVisibleStrip = [&](const DAW::TrackID& trackId) -> DAW::MixerStrip*
    {
        const auto representative = DAW::BubblegumFolderProjectionCore::resolveVisibleRepresentative(
            trackId, folderCore, collapsedFolders,
            [&visibleStrips](const DAW::TrackID& candidate)
            {
                return visibleStrips.find(candidate) != visibleStrips.end();
            });
        auto visible = visibleStrips.find(representative);
        return visible != visibleStrips.end() ? visible->second : nullptr;
    };
    // Helper: query send/sidechain existence using effectiveSource directly on the graph
    // when bgV2 panel is closed (sourceSync is empty).
    auto trackHasSend = [&](const DAW::TrackID& tid) -> bool
    {
        if (bgActive) return bgV2.hasSendTo(tid);
        if (!bgV2.routingGraph || effectiveSource.isEmpty()) return false;
        return bgV2.sendState.sendExists(*bgV2.routingGraph, effectiveSource, tid);
    };
    auto trackHasSidechain = [&](const DAW::TrackID& tid) -> bool
    {
        if (bgActive) return bgV2.hasSidechainTo(tid);
        if (!bgV2.routingGraph || effectiveSource.isEmpty()) return false;
        return bgV2.sidechainState.sidechainExists(*bgV2.routingGraph, effectiveSource, tid);
    };
    auto trackSendLevel = [&](const DAW::TrackID& tid) -> float
    {
        if (bgActive) return bgV2.getSendLevelTo(tid);
        if (!bgV2.routingGraph || effectiveSource.isEmpty()) return 0.f;
        return bgV2.sendLevel.getLevel(*bgV2.routingGraph, effectiveSource, tid);
    };
    auto trackSendActive = [&](const DAW::TrackID& tid) -> bool
    {
        if (bgActive) return bgV2.isSendActive(tid);
        if (!bgV2.routingGraph || effectiveSource.isEmpty()) return false;
        return bgV2.sendState.isSendActive(*bgV2.routingGraph, effectiveSource, tid);
    };
    auto trackSidechainActive = [&](const DAW::TrackID& tid) -> bool
    {
        if (bgActive) return bgV2.isSidechainActive(tid);
        if (!bgV2.routingGraph || effectiveSource.isEmpty()) return false;
        return bgV2.sidechainState.isSidechainActive(*bgV2.routingGraph, effectiveSource, tid);
    };

    auto addTrackIfTargeted = [&](DAW::Track* track)
    {
        if (track == nullptr)
            return;

        const auto trackId = track->getID();
        const bool hasSend      = trackHasSend(trackId);
        const bool hasSidechain = trackHasSidechain(trackId);
        if (trackId != effectiveSource && (hasSend || hasSidechain))
        {
            // Use the actual visible strip geometry. This automatically covers
            // folder indentation/collapse, horizontal scrolling, and the pinned
            // 170px Master strip instead of synthesising incompatible widths.
            auto* visibleStrip = resolveVisibleStrip(trackId);
            if (visibleStrip == nullptr)
            {
                ++trackNumber;
                return;
            }
            targetPositions[trackId] = getLocalPoint(visibleStrip, visibleStrip->getCableTip()).x;
            targetNames[trackId]     = track->getName();
            targetNumbers[trackId]   = trackNumber;
            sendLevels[trackId]      = hasSend ? trackSendLevel(trackId) : 0.0f;
            sendActiveStates[trackId]     = hasSend      ? trackSendActive(trackId)     : false;
            sidechainActiveStates[trackId]= hasSidechain ? trackSidechainActive(trackId): false;
            if (hasSend)      sendIds.insert(trackId);
            if (hasSidechain) sidechainIds.insert(trackId);
        }

        ++trackNumber;
    };

    auto& tm = appCore_.getTrackManager();
    for (int i = 0; i < tm.getNumTracks(); ++i)
        addTrackIfTargeted(tm.getTrack(i));

    // Same physical tip and exclusive Master edge as the cable renderer.
    auto visible = viewportBounds.toFloat();
    const float viewW = (float)mixerViewport_.getMaximumVisibleWidth();
    visible.setRight(getLocalPoint(&mixerViewport_, juce::Point<float>{viewW, 0.f}).x);
    visible.setRight(mixerPanel_->routingRightEdge(*this,visible.getX(),visible.getRight()));
    // The pinned Master is a valid cable but never a scroll destination.
    const bool direct = tm.hasMasterTrack() && tm.getMasterTrack()
        && bgV2.hasSendFromTo(effectiveSource, tm.getMasterTrack()->getID());
    int sourceSide = 0;
    if (!mixerBounds.isEmpty() && effectiveSource.isNotEmpty() && (!targetPositions.empty() || direct))
        if (auto* source = resolveVisibleStrip(effectiveSource))
            if (!source->getTrack().isMaster())
            {
                const float x = getLocalPoint(source, source->getCableTip()).x;
                sourceSide = x < visible.getX() ? -1 : x >= visible.getRight() ? 1 : 0;
            }
    offscreenEndpoint_.setOffscreenSource(effectiveSource, sourceSide);
    offscreenEndpoint_.updateOffscreenTargets(
        visible,
        targetPositions,
        targetNames,
        targetNumbers,
        sendLevels,
        sendActiveStates,
        sendIds,
        sidechainIds,
        sidechainActiveStates);
    cableOverlay_.setSideGeometry(mixerBounds.toFloat(),
        offscreenEndpoint_.hasGroupOnSide(-1), offscreenEndpoint_.hasGroupOnSide(1));
    cableOverlay_.setDialLane(offscreenEndpoint_.freeDialLane());
}

int MainComponent::phoneChromeBottom() const
{
    return juce::jmax(menuBar_ ? menuBar_->getBottom() : 0,
                      transportBar_ ? transportBar_->phoneHeaderBottom() : 0);
}

// MainWindow already protects the top and trailing edge. Tracks and
// Transport can bleed into the other two insets. Intersect with the mounted
// component so a fully inset host, a cutout swap or a windowed tablet never
// accounts for a system margin twice.
juce::Rectangle<int> MainComponent::mobileSafeBounds() const
{
   #if JUCE_ANDROID || JUCE_IOS
    if (auto* host = getParentComponent())
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        {
            const auto insets = display->safeAreaInsets;
            const int left = juce::jmax(0, insets.getLeft() - getX());
            const int bottom = juce::jmax(0, insets.getBottom() - (host->getHeight() - getBottom()));
            if (left < getWidth() && bottom < getHeight())
                return getLocalBounds().withTrimmedLeft(left).withTrimmedBottom(bottom);
        }
   #endif
    return getLocalBounds();
}

// These fits consume a complete viewport height. The reserved Transport
// already spans the gesture area, so charge it only once, including when a
// compact split view falls back to the legacy inset deck.
int MainComponent::phoneBottomReserve() const
{
    const auto safe = mobileSafeBounds();
    if (!transportBar_ || transportBar_->getHeight() <= 0)
        return getHeight() - safe.getBottom();
    return getHeight() - juce::jmin(safe.getBottom(), transportBar_->getY());
}

DAW::mobile::FloatingMixerFit MainComponent::phoneMixerFit() const
{
    const auto safe = mobileSafeBounds();
    auto fit = DAW::mobile::workspaceMixer(
        safe.getWidth(), getHeight(), phoneChromeBottom(),
        phoneBottomReserve(),
        mixerWindow_->floatingChromeHeight(), mixerPanel_ && mixerPanel_->mobileRoutingVisualsEnabled());
    if (mixerPanel_ && fit.safe.width > 0)
    {
        fit.window.width = mixerWindow_->fittedWidth(mixerPanel_->getDefaultVisibleContentWidth(), fit.safe.width);
        fit.window.x = fit.safe.x + (fit.safe.width - fit.window.width) / 2;
    }
    fit.safe.x += safe.getX();
    fit.window.x += safe.getX();
    return fit;
}

DAW::mobile::PhoneClipPropertiesFit MainComponent::phoneClipFit() const
{
    const auto safe = mobileSafeBounds();
    auto fit = DAW::mobile::fitPhoneClipProperties(
        safe.getWidth(), getHeight(), phoneChromeBottom(),
        phoneBottomReserve());
    fit.safe.x += safe.getX();
    fit.window.x += safe.getX();
    return fit;
}

bool MainComponent::portraitMixerLayout() const
{
    if (!usesPhoneMixerPresentation()) return false;
    const auto safe = mobileSafeBounds();
    return DAW::mobile::portraitWindow(safe.getWidth(), safe.getHeight());
}

void MainComponent::setInlineMixOpen(bool open)
{
    if (!trackList_ || !mixerPanel_ || !mixerWindow_) return;
    mixerWindow_->setVisible(false);
    if (mixerBubble_) mixerBubble_->setVisible(false);
    if (open && trackListWindow_)
    {
        trackListWindow_->restoreIfMinimized();
        trackListWindow_->setVisible(true);
        if (trackListW_ <= 0) trackListW_ = 220;
    }
    if (inlineMixOpen_ == open) return;
    mixerWidthGesture_.cancel();
    mixerScrollGesture_.cancel();
    inlineMixOpen_ = open;
    if (arrangement_ && arrangement_->getCore())
        arrangement_->getCore()->setInlineMasterVisible(open);
    bindArrangerMixStrips();
}

void MainComponent::bindArrangerMixStrips()
{
    // Each strip stays owned by MixerPanel. The arranger supplies its screen
    // position and presentation clock while its real TrackRow hosts it.
    mixerPanel_->stripsInArranger = inlineMixOpen_;
    std::unordered_map<DAW::TrackID, DAW::MixerStrip*> strips;
    for (auto* strip : mixerPanel_->getStrips())
        strips.emplace(strip->getTrack().getID(), strip);
    for (auto* row : trackList_->getTrackRows())
    {
        const auto found = strips.find(row->getTrackID());
        if (!inlineMixOpen_ || found == strips.end()) { row->setInlineMixer(nullptr); continue; }
        auto* strip = found->second;
        strips.erase(found);
        strip->onScrollArranger = [this](int dy)
        {
            if (trackList_->onReorderAutoScroll) trackList_->onReorderAutoScroll(dy);
        };
        strip->setQuickMix(true);
        row->setInlineMixer(strip, [weak = juce::Component::SafePointer<DAW::MixerStrip>(strip)]
        {
            if (weak == nullptr) return false;
            weak->tickMeter();
            return weak->needsMeterPresentationTick();
        }, [weak = juce::Component::SafePointer<DAW::MixerStrip>(strip)]
        {
            if (weak != nullptr) weak->releaseStripImage();
        });
    }
    for (const auto& entry : strips)
    {
        auto* strip = entry.second;
        strip->setTransform({});
        strip->setQuickMix(false);
        mixerPanel_->addAndMakeVisible(strip);
    }
    if (!inlineMixOpen_) mixerPanel_->resized();
    trackList_->resized();
}

bool MainComponent::isMixerOpen() const noexcept
{
    if (portraitMixerLayout()) return inlineMixOpen_;
    return mixerDocked_ ? mixerViewport_.isVisible()
                        : (mixerWindow_ != nullptr && mixerWindow_->isVisible());
}

void MainComponent::cycleMixerSelection(int direction)
{
    if (mixerPanel_ == nullptr)
        return;

    auto& tm = appCore_.getTrackManager();
    const int numTracks = tm.getNumTracks();
    const bool hasMaster = tm.hasMasterTrack();
    const int total = numTracks + (hasMaster ? 1 : 0);
    if (total <= 0)
        return;

    // Current selection: prefer the mixer's own selection, fall back to app state.
    DAW::TrackID currentId = mixerPanel_->getSelectedTrackId();
    if (currentId.isEmpty())
        currentId = appCore_.getState().selectedTrackID.getValue().toString();

    int index = -1;
    for (int i = 0; i < numTracks; ++i)
        if (auto* t = tm.getTrack(i))
            if (t->getID() == currentId) { index = i; break; }
    if (index < 0 && hasMaster)
        if (auto* m = tm.getMasterTrack())
            if (m->getID() == currentId) index = numTracks;

    // No valid current selection → pick a sensible starting strip.
    if (index < 0)
        index = (direction > 0) ? -1 : 0;

    const int next = (index + direction + total) % total;

    DAW::TrackID targetId;
    if (next < numTracks)
    {
        if (auto* t = tm.getTrack(next))
            targetId = t->getID();
    }
    else if (hasMaster)
    {
        if (auto* m = tm.getMasterTrack())
            targetId = m->getID();
    }

    if (targetId.isEmpty())
        return;

    // Change the selected track. The mixer selection is the keyboard
    // navigation authority here; selectTrack fires onTrackSelected which
    // syncs the DAW selection, timeline, Bubblegum and plugin panel.
    mixerPanel_->selectTrack(targetId);

    // One consistent rule: keyboard navigation that changes the selected
    // track must reveal that track in the mixer viewport. scrollMixerViewportToTrack
    // scrolls ONLY when the strip is not already fully visible (minimal delta,
    // no re-centering, no oscillation).
    scrollMixerViewportToTrack(targetId);

    // Realtime cable + offscreen-state refresh: every visible Bubblegum cable
    // (sends, sidechains, master) must reroute to the newly selected source
    // immediately, exactly like a strip click. (selectTrack already triggers
    // onTrackSelected; these calls are idempotent and guarantee the overlay
    // re-syncs even if the callback path changes later.)
    cableOverlay_.notifyMotion();
    refreshBubblegumOffscreenState();
    cableOverlay_.repaint();
    if (mixerPanel_)
        mixerPanel_->repaint();
}

void MainComponent::scrollMixerViewportToTrack(const DAW::TrackID& trackId)
{
    mixerScrollGesture_.cancel();
    if (mixerPanel_ == nullptr)
        return;

    // Reveal the target strip in the mixer viewport — but ONLY when it is not
    // already fully visible. Minimal scroll delta; never re-centers (that
    // would cause unnecessary motion and oscillation during repeated
    // keyboard navigation). The reveal decision is the pure, unit-tested
    // DAW::MixerPanel::computeRevealScrollX.
    const auto& strips = mixerPanel_->getStrips();
    const auto visibleId = DAW::BubblegumFolderProjectionCore::resolveVisibleRepresentative(
        trackId, mixerPanel_->getFolderBusCore(), mixerPanel_->getCollapsedFolderBuses(),
        [&strips](const DAW::TrackID& id)
        {
            for (auto* item : strips)
                if (item && item->isVisible() && item->getTrack().getID() == id) return true;
            return false;
        });
    for (auto* strip : strips)
    {
        if (strip && strip->getTrack().getID() == visibleId)
        {
            // The Master is pinned to the right edge and is already visible;
            // never scroll normal strips underneath it merely because Master
            // became the selected track.
            if (strip->getTrack().isMaster())
                return;

            // A strip can already be clipped by the pinned Master hard wall.
            // Its current component width is therefore only the rendered
            // portion, not the width required to decide whether the strip is
            // fully revealed.  Reveal against the strip's full preferred
            // width so a partial strip cannot falsely pass the visibility test.
            const int stripW = juce::jmax(1, strip->getPreferredWidth());
            const int viewW  = mixerViewport_.getViewWidth();
            const int safeW  = DAW::MixerPanel::computeSafeNormalViewportWidth(
                viewW, mixerPanel_->getMasterStripWidth());
            const int curX   = mixerViewport_.getViewPositionX();
            auto* viewed     = mixerViewport_.getViewedComponent();
            const int maxX   = viewed ? juce::jmax(0, viewed->getWidth() - viewW) : 0;
            const int newX   = DAW::MixerPanel::computeRevealScrollX(
                strip->getBounds().getX(), stripW, safeW, curX, maxX);
            if (newX != curX)
                mixerViewport_.setViewPosition(newX, 0);
            return;
        }
    }
}

void MainComponent::connectionAdded(DAW::RoutingConnection* conn)
{
    if (!topologyMutationInProgress_
        && !appCore_.getTrackManager().isRestoringState())
        appCore_.markProjectDirty("routing_changed");
    refreshBubblegumFeedback();
    refreshBubblegumOffscreenState();
    if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    // Routing mutation → invalidate the cable overlay's topology cache.
    // A bare repaint() would redraw the stale cached frame (the
    // selection-change-only refresh bug): the new cable must appear
    // immediately without requiring a track reselection.
    cableOverlay_.requestTopologyRefresh();
}

void MainComponent::connectionRemoved(const juce::String& connId)
{
    if (!topologyMutationInProgress_
        && !appCore_.getTrackManager().isRestoringState())
        appCore_.markProjectDirty("routing_changed");
    refreshBubblegumFeedback();
    refreshBubblegumOffscreenState();
    if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    // Same canonical invalidation: removed cables disappear immediately.
    cableOverlay_.requestTopologyRefresh();
}

void MainComponent::trackAdded(DAW::Track*)
{
    if (appCore_.getTrackManager().isRestoringState())
        return;
    if (!topologyMutationInProgress_)
        appCore_.markProjectDirty("track_added");

    auto& bgV2 = appCore_.getBubblegumV2();
    if (bgV2.isActive() && bgV2.trackManager)
        bgV2.targetList.rebuild(bgV2.sourceSync.getSourceTrackId(), *bgV2.trackManager);

    updateTimelineViewportContentBounds();
    resized();
    if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    refreshBubblegumOffscreenState();
    cableOverlay_.repaint();
}

void MainComponent::openLiveTuneTracks(juce::Component& anchor,int key)
{
    if (key<0 || key>=24) return;
    using Panel=APEX::AutoKey::LiveTuneTracksPanel;
    std::vector<Panel::Row> rows;
    auto& tracks=appCore_.getTrackManager();
    for (int i=0;i<tracks.getNumTracks();++i) {
        auto* t=tracks.getTrack(i);
        if (t && !t->isMaster() && t->getRole()==DAW::TrackRole::Audio)
            rows.push_back({t->getID(),t->getName()});
    }
    juce::Component::SafePointer<MainComponent> safe(this);
    if (!quickWorkflow_) return;
    auto panel=std::make_unique<Panel>(rows,*quickWorkflow_,
        [safe,key](juce::StringArray ids,const Panel::Requests& requests) {
        if (!safe || !safe->quickWorkflow_) return false;
        auto& app=safe->appCore_;
        auto& manager=app.getProjectManager();
        const auto before=manager.buildState();
        auto batch=safe->quickWorkflow_->apply(DAW::QuickWorkflowTab::QuickTrack,requests);
        for (const auto& created:batch.created) ids.addIfNotAlreadyThere(created.trackId);
        juce::StringArray errors;
        if (batch.error.isNotEmpty()) errors.add(batch.error);
        for (const auto& id:ids) {
            juce::String error;
            if (!app.tuneTrack(id,key,error))
                errors.addIfNotAlreadyThere(error.isEmpty()?"A selected track is no longer available.":error);
        }
        const auto after=manager.buildState();
        if (!before.isEquivalentTo(after)) {
            DAW::CommandManager::getInstance().execute(std::make_unique<ProjectTopologyStateCommand>(
                manager,before,after,"Set up Live Tune tracks",true));
            app.markProjectDirty("live_tune_tracks");
        }
        if (!errors.isEmpty())
            DAW::UI::ApexMessageDialog::show(*safe,"Live Tune",errors.joinIntoString("\n"));
        // Completed creations stay committed, including when an insert reported an error.
        return !batch.created.empty() || errors.isEmpty();
    });
    auto* root=anchor.getTopLevelComponent();
    if (!root) return;
    panel->setSize(juce::jlimit(160,480,root->getWidth()-24),juce::jlimit(145,560,root->getHeight()-50));
    auto& popup=juce::CallOutBox::launchAsynchronously(std::move(panel),root->getLocalArea(&anchor,anchor.getLocalBounds()),root);
    popup.setDismissalMouseClicksAreAlwaysConsumed(true);
}

void MainComponent::importLinkOnTrack(const juce::URL& url, const DAW::TrackID& id)
{
    if (!arrangement_ || !appCore_.getTrackManager().getTrack(id)) return;
    const auto position = appCore_.getTransport().getPosition();
   #if JUCE_ANDROID || JUCE_IOS
    const bool queued = arrangement_->queueAndroidAudioURLs({url}, id, position);
   #else
    const bool queued = arrangement_->queueAudioFilesForImport({url.getLocalFile()}, id, position);
   #endif
    if (queued) linkAudio_.setVisible(false);
    else DAW::UI::ApexMessageDialog::show(*this, "Import audio", "Another import is running. Try again when it finishes.");
}

void MainComponent::chooseLinkTrack(juce::URL url)
{
    using Sheet = DAW::UI::ApexSelectionSheet;
    juce::Component::SafePointer<MainComponent> safe(this);
    Sheet::show(linkAudio_, "Add to project", {{1,"Available tracks",{}},{2,"Create new track",{}}},
        [safe,url](int choice) {
            if (!safe) return;
            std::vector<Sheet::Choice> items;
            if (choice == 1) {
                juce::StringArray ids;
                auto& tracks = safe->appCore_.getTrackManager();
                for (int i=0; i<tracks.getNumTracks(); ++i) {
                    auto* track = tracks.getTrack(i);
                    if (!track || track->isMaster() || track->getRole()!=DAW::TrackRole::Audio) continue;
                    ids.add(track->getID());
                    items.push_back({ids.size(),track->getName(),{}});
                }
                if (items.empty()) {
                    DAW::UI::ApexMessageDialog::show(*safe,"Available tracks","Create an audio track to import this audio file.");
                    return;
                }
                Sheet::show(safe->linkAudio_,"Available tracks",std::move(items),[safe,url,ids](int i) {
                    if (safe && i>0 && i<=ids.size()) safe->importLinkOnTrack(url,ids[i-1]);
                });
            } else if (choice == 2) {
                items={{1,"Instrumental",{}},{2,"Beat",{}}};
                const auto& roles=DAW::QuickWorkflowRoleCatalog::trackRoles();
                for (size_t i=1;i<roles.size();++i) items.push_back({int(i)+2,roles[i].displayName,{}});
                Sheet::show(safe->linkAudio_,"Create new track",std::move(items),[safe,url](int i) {
                    const auto& catalog=DAW::QuickWorkflowRoleCatalog::trackRoles();
                    if (!safe || i<1 || i>int(catalog.size())+1) return;
                    const auto* role=&catalog[i<=2?0:size_t(i-2)];
                    const juce::String name=i==1?"Instrumental":i==2?"Beat":role->displayName;
                    DAW::UI::ApexMessageDialog::show(*safe,"Create new track","Create "+name+" and import this audio file?",
                        "Create","Cancel",[safe,url,role,name](int answer) {
                            if (!safe || answer!=1 || !safe->quickWorkflow_) return;
                            auto& manager=safe->appCore_.getProjectManager();
                            const auto before=manager.buildState();
                            auto result=safe->quickWorkflow_->apply(DAW::QuickWorkflowTab::QuickTrack,{{role,1,name}});
                            if (!result.ok() || result.created.empty()) {
                                DAW::UI::ApexMessageDialog::show(*safe,"Create new track",result.error);
                                return;
                            }
                            DAW::CommandManager::getInstance().execute(std::make_unique<ProjectTopologyStateCommand>(
                                manager,before,manager.buildState(),"Create import track",true));
                            safe->appCore_.markProjectDirty("link_audio_track");
                            safe->importLinkOnTrack(url,result.created.front().trackId);
                        });
                });
            }
        });
}

void MainComponent::openQuickWorkflow(DAW::QuickWorkflowTab tab,
                                      const juce::Rectangle<int>& anchorOverride,
                                      const DAW::TrackID& sourceId)
{
    if (!DAW::quickWorkflowUiEnabled(tab) || quickWorkflow_ == nullptr)
        return;

    auto anchor = anchorOverride;
    if (anchor.isEmpty() && arrangement_ != nullptr)
    {
        auto* core = arrangement_->getCore();
        if (core != nullptr)
        {
            const auto toolbarAnchor = core->getToolbar().getAddTrackButtonScreenBounds();
            if (!toolbarAnchor.isEmpty())
                anchor = toolbarAnchor;
        }
    }
    if (anchor.isEmpty())
        return;

    auto effectiveSource = sourceId;
    if (effectiveSource.isEmpty())
    {
        const auto primary = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
        if (primary.isValid())
            effectiveSource = primary.trackId;
    }

    juce::Component::SafePointer<MainComponent> safeThis(this);
    auto popup = std::make_unique<DAW::QuickWorkflowPopup>(*quickWorkflow_, effectiveSource);
    popup->setSize(juce::jmin(popup->getWidth(), juce::jmax(1, getWidth() - 40)),
                   juce::jmin(popup->getHeight(), juce::jmax(1, getHeight() - 58)));
    popup->onApply = [safeThis](DAW::QuickWorkflowTab workflowTab,
                                std::vector<DAW::QuickWorkflowRequest> requests)
    {
        DAW::QuickTrackBatchResult result;
        if (workflowTab != DAW::QuickWorkflowTab::QuickTrack)
        {
            result.error = "Only Quick Track is available in Quick Workflow.";
            return result;
        }
        auto* self = safeThis.getComponent();
        if (self == nullptr || self->quickWorkflow_ == nullptr)
            return result;

        auto& projectManager = self->appCore_.getProjectManager();
        const auto before = projectManager.buildState();
        result = self->quickWorkflow_->apply(workflowTab, requests);
        if (!result.ok())
            return result;

        const auto after = projectManager.buildState();
        if (before.isEquivalentTo(after))
            return result;

        const auto description = "Quick Track Workflow";
        CommandManager::getInstance().execute(
            std::make_unique<ProjectTopologyStateCommand>(
                projectManager, before, after, description, true));
        self->appCore_.markProjectDirty("quick_workflow");
        return result;
    };
    popup->onSendMutation = [safeThis](std::function<bool()> mutation,
                                       juce::String description)
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr || !mutation)
            return false;

        auto& projectManager = self->appCore_.getProjectManager();
        const auto before = projectManager.buildState();
        if (!mutation())
            return false;

        const auto after = projectManager.buildState();
        if (before.isEquivalentTo(after))
            return false;

        CommandManager::getInstance().execute(
            std::make_unique<ProjectTopologyStateCommand>(
                projectManager, before, after, std::move(description), true));
        self->appCore_.markProjectDirty("quick_workflow_send");
        self->refreshBubblegumFeedback();
        self->updateQuickSendUI();
        self->resized();
        return true;
    };
    popup->showTab(tab);
    popup->onChanged = [safeThis]
    {
        if (auto* self = safeThis.getComponent())
        {
            self->refreshBubblegumFeedback();
            self->updateQuickSendUI();
            self->resized();
        }
    };
    juce::CallOutBox::launchAsynchronously(std::move(popup), getLocalArea(nullptr, anchor), this);
}

#if JUCE_IOS && JUCE_PLUGINHOST_AU
void MainComponent::loadAudioUnitForTrack(const DAW::TrackID& trackId, int slotIndex,
                                          const juce::PluginDescription& desc)
{
    if (appCore_.getTransport().isRecording() || appCore_.getRecordingEngine().isRecording())
    {
        DAW::UI::ApexMessageDialog::show(*this, "AUv3", "Stop recording before changing effects.");
        return;
    }

    auto* chain = appCore_.getPluginChain(trackId);
    if (chain == nullptr) return;

    // Instantiate outside the audio callback. Snapshot only when the host has
    // prepared the AU, so undo preserves edits made while the extension started.
    auto before = std::make_shared<juce::ValueTree>();
    juce::Component::SafePointer<MainComponent> safe(this);
    chain->loadAudioUnitAsync(slotIndex, desc, appCore_.getPluginScanner().getFormatManager(),
        [safe, trackId, chain, before, replacing = slotIndex >= 0, name = desc.name]
        (int loadedSlot, juce::String error)
        {
            auto* self = safe.getComponent();
            if (!self) return;
            auto& app = self->appCore_;
            auto* track = app.getTrackManager().getTrack(trackId);
            if (!track || app.getPluginChain(trackId) != chain) return;

            if (loadedSlot < 0)
            {
                if (error.isEmpty()) error = "The extension could not be loaded.";
                DAW::UI::ApexMessageDialog::show(*self, "AUv3 Load Failed", name + "\n" + error);
                return;
            }

            auto after = chain->getState();
            if (before->isValid() && !before->isEquivalentTo(after))
                CommandManager::getInstance().execute(std::make_unique<PluginChainStateCommand>(
                    *chain, app.getPluginScanner().getFormatManager(), *before, after,
                    replacing ? "Replace AUv3 Effect" : "Add AUv3 Effect", true));
            app.markProjectDirty("plugin_auv3_changed");

            // A slow extension must never move focus to a different track.
            if (app.getState().selectedTrackID.getValue().toString() != trackId
                || !self->pluginSidePanel_) return;
            self->pluginSidePanel_->setTrack(track, chain);
            if (self->slimeSidePanel_ && !self->slimeSidePanel_->isOpen())
                self->slimeSidePanel_->setAnimationState(1.0f);
            self->resized();
            self->pluginSidePanel_->showLoadedAudioUnit(*chain, loadedSlot);
        }, {}, [chain, before] { *before = chain->getState(); });
}
#endif

bool MainComponent::copyPluginBetweenTracks(const DAW::TrackID& srcTrack,
                                             int srcSlot,
                                             const DAW::TrackID& destTrack)
{
    if (srcTrack.isEmpty() || destTrack.isEmpty() || srcTrack == destTrack || srcSlot < 0)
        return false;

    if (appCore_.getAudioEngine().freezes().isFrozen(destTrack)) return false;
    auto* srcChain = appCore_.getPluginChain(srcTrack);
    auto* dstChain = appCore_.getPluginChain(destTrack);
    if (srcChain == nullptr || dstChain == nullptr)
        return false;

    auto before = dstChain->getState();
    juce::String error;
    const int destinationSlot = dstChain->copyPluginFrom(
        *srcChain, srcSlot, appCore_.getPluginScanner().getFormatManager(), error);
    if (destinationSlot < 0)
    {
        if (error.isNotEmpty())
            DBG("[MainComponent] Plugin copy failed: " + error);
        return false;
    }

    auto after = dstChain->getState();
    if (before.isEquivalentTo(after))
        return false;

    // copyPluginFrom has already applied the control-plane mutation.  The
    // state command records exactly one logical Undo transaction; its redo
    // restores the destination state and never touches the source chain.
    CommandManager::getInstance().execute(std::make_unique<PluginChainStateCommand>(
        *dstChain, appCore_.getPluginScanner().getFormatManager(),
        before, after, "Copy Plugin", true));
    appCore_.markProjectDirty("plugin_copy");

    if (pluginSidePanel_ && slimeSidePanel_ && slimeSidePanel_->isOpen())
    {
        const auto selectedId = appCore_.getState().selectedTrackID.getValue().toString();
        if (selectedId == destTrack)
        {
            auto* track = appCore_.getTrackManager().getTrack(destTrack);
            pluginSidePanel_->setTrack(track, dstChain);
        }
    }

    return true;
}

void MainComponent::trackRemoved(const DAW::TrackID& removedId)
{
    if (appCore_.getTrackManager().isRestoringState())
        return;

    // Track removal is undoable: DeleteTrackCommand::undo recreates the SAME
    // TrackID from Track::getState(). Neither this listener nor MixerStrip
    // destruction may erase its separate APEXAutomation lanes/mode overrides,
    // otherwise Undo resurrects a silent track with no recorded movements.
    // Retain the keyed envelopes as undo tombstones for this project. They
    // cannot drive a deleted track (no bound live parameters); New Project
    // explicitly clears the entire store. Persistent tombstone pruning must
    // be undo-history aware rather than performed here.
    juce::ignoreUnused (removedId);

    if (!topologyMutationInProgress_)
        appCore_.markProjectDirty("track_removed");

    auto& bgV2 = appCore_.getBubblegumV2();
    if (bgV2.isActive() && bgV2.trackManager)
        bgV2.targetList.rebuild(bgV2.sourceSync.getSourceTrackId(), *bgV2.trackManager);

    resized();
    if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    refreshBubblegumOffscreenState();
    cableOverlay_.repaint();
}

void MainComponent::trackOrderChanged()
{
    auto& bgV2 = appCore_.getBubblegumV2();
    if (bgV2.isActive() && bgV2.trackManager)
        bgV2.targetList.rebuild(bgV2.sourceSync.getSourceTrackId(), *bgV2.trackManager);

    updateTimelineViewportContentBounds();
    resized();
    if (bubblegumPanel_ && bubblegumPanel_->isVisible()) bubblegumPanel_->refresh();
    refreshBubblegumOffscreenState();
    cableOverlay_.repaint();
}

void MainComponent::scrollBarMoved(juce::ScrollBar* scrollBar, double /*newRangeStart*/)
{
    // Mixer horizontal scroll - sync cables and offscreen indicators immediately
    // without waiting for the 60 Hz timer poll.
    if (scrollBar == &mixerViewport_.getHorizontalScrollBar())
    {
        if (mixerPanel_) mixerPanel_->updateMasterStripPosition();
        cableOverlay_.notifyMotion();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
        return;
    }

    if (timelineViewport_ != nullptr
        && (scrollBar == &timelineViewport_->getHorizontalScrollBar()
            || scrollBar == &timelineViewport_->getVerticalScrollBar()))
        return;

    resized();
}

void MainComponent::componentVisibilityChanged(juce::Component& component)
{
    // Follow every floating mixer show/hide, including Quick Send and
    // restore paths that bypass the mixer toolbar. Docking reparents the
    // viewport and intentionally hides the old floating shell.
    if (&component == mixerWindow_.get() && !mixerDocked_ && slimeSidePanel_ && slimeSidePanel_->isAttached())
    {
        slimeSidePanel_->setVisible(component.isVisible());
        if (component.isVisible())
        {
            updateSlimeAttachedPosition();
            slimeSidePanel_->toFront(false);
        }
    }
    if (&component == mixerWindow_.get() && usesPhoneMixerPresentation())
        refreshBubblegumOffscreenState();
    if (&component == mixerWindow_.get() && (mixerWindow_->isEmbedded() || mixerWindow_->isMaximized()))
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe) safe->resized();
        });
}

void MainComponent::componentMovedOrResized(juce::Component& component, bool wasMoved, bool wasResized)
{
    if (&component != mixerWindow_.get())
        return;

    // Any user (or programmatic) move/resize counts as "placed": resized()
    // must never re-place the mixer over the app header afterwards.
    mixerWindowPlaced_ = true;

    if (wasResized || wasMoved)
    {
        cableOverlay_.notifyMotion();
        refreshBubblegumOffscreenState();
        cableOverlay_.repaint();
        if (slimeSidePanel_ && mixerPanel_)
            updateSlimeAttachedPosition();
    }
}

void MainComponent::childrenChanged()
{
    juce::Component::childrenChanged();

    // Keep the mixer's attached FX side panel stacked with the mixer:
    // whenever the mixer stack (floating window or docked viewport) is moved
    // UP in z-order, the slime panel must come with it instead of staying
    // behind other floating windows. The index-delta guard ensures bringing
    // OTHER windows forward (browser, piano roll, ...) never lifts the slime.
    const juce::Component* mixerContainer = mixerDocked_
        ? static_cast<const juce::Component*>(&mixerViewport_)
        : mixerWindow_.get();

    if (mixerContainer == nullptr || !mixerContainer->isVisible())
        return;

    const int idx = getIndexOfChildComponent(mixerContainer);
    if (idx < 0)
        return;

    const bool mixerMovedUp = (lastMixerZIndex_ >= 0 && idx > lastMixerZIndex_);
    lastMixerZIndex_ = idx;

    if (mixerMovedUp && slimeSidePanel_ && slimeSidePanel_->isAttached() && slimeSidePanel_->isVisible())
        slimeSidePanel_->toFront(false);

}

void MainComponent::updateSlimeAttachedPosition()
{
    if (!slimeSidePanel_) return;
    const bool phone = usesPhoneMixerPresentation();
    const int top = 8 + (phone ? phoneChromeBottom()
                               : usesMobileFxPresentation() && transportBar_ ? transportBar_->getBottom() : 0);
    const int bottom = phone ? phoneBottomReserve() + 8 : 8;
    const auto safe = mobileSafeBounds();
    const juce::Rectangle<int> area {safe.getX() + 8, top, juce::jmax(1, safe.getWidth() - 16),
                                     juce::jmax(1, getHeight() - top - bottom)};
    slimeSidePanel_->setPlacementArea(area);
    if (usesMobileFxPresentation() || !mixerWindow_ || !slimeSidePanel_->isAttached()) return;

    // Both hosts are direct siblings of FX in MainComponent coordinates.
    // The closed and expanded glass share a 4 px transparent left inset.
    const auto mixerBounds = mixerDocked_ ? mixerViewport_.getBounds() : mixerWindow_->getBounds();
    const int header = mixerDocked_ || mixerWindow_->isEmbedded() ? 0
        : DAW::FloatingWindowBase::kFrameInset + DAW::FloatingWindowBase::kTitleH;
    const auto anchored = slimeSidePanel_->getBounds().withPosition(mixerBounds.getRight() - 4,
                                                                   mixerBounds.getY() + header);
    slimeSidePanel_->setBounds(anchored.constrainedWithin(area));
}

void MainComponent::setupBubblePhysics()
{
    // Bubble physics setup - placeholder
}

void MainComponent::undockMixer()
{
    if (portraitMixerLayout()) { setInlineMixOpen(true); resized(); return; }
    mixerDocked_ = false;
    mixerPanel_->setDockedState(false);
    // Re-attach the viewport to the window (dockMixer reparents it back to MainComponent)
    mixerWindow_->setContent(&mixerViewport_);
    mixerViewport_.setVisible(true);
    mixerWindow_->setVisible(true);
    mixerBubble_->setVisible(false);
    mixerWindow_->onCloseClicked = [this]
    {
        mixerWindow_->setVisible(false);
        if (mixerBubble_) mixerBubble_->setVisible(DAW::mobile::desktopRestoreBubbleVisible(usesPhoneMixerPresentation()));
    };
    resized();
    mixerWindow_->resized();
}

void MainComponent::dockMixer()
{
   #if JUCE_ANDROID || JUCE_IOS
    if (portraitMixerLayout()) { setInlineMixOpen(true); resized(); return; }
    // Mobile does not reparent the floating mixer into a dock.
    if (usesPhoneMixerPresentation())
    {
        if (mixerWindow_)
        {
            mixerWindow_->restoreIfMinimized();
            mixerWindow_->setVisible(true);
            mixerWindow_->toFront(false);
        }
        if (mixerBubble_) mixerBubble_->setVisible(false);
        return;
    }
   #endif
    mixerDocked_ = true;
    mixerPanel_->setDockedState(true);
    addChildComponent(mixerViewport_);
    mixerViewport_.setViewedComponent(mixerPanel_.get(), false);
    mixerViewport_.setVisible(true);
    mixerWindow_->setVisible(false);
    if (mixerBubble_) mixerBubble_->setVisible(false);
    // Maintain explicit Android owner of mixer viewport: no phantom
    // floating mixer window and no hidden parent swallowing touch input.
    resized();
    if (slimeSidePanel_ && slimeSidePanel_->isAttached())
    {
        slimeSidePanel_->setVisible(true);
        slimeSidePanel_->toFront(false);
    }
}

void MainComponent::initializeSafeStartupAudio()
{
   #if JUCE_WINDOWS
    // JUCE registers native Core Audio and Android device types itself.
    DAW::installSafeAudioDeviceTypes(getOwnedDeviceManager());
   #endif
    selectSafeStartupAudioDeviceType();
    setAudioChannels(kMaxHardwareInputChannels, 2);

   #if JUCE_IOS
    // Use Core Audio's negotiated route. Keep the maintenance timer for
    // deferred graph work, without the desktop device-reopen sequence.
    const int activeInputs = getEnabledAudioInputChannelCount();
    cachedEnabledAudioInputChannels_.store(activeInputs, std::memory_order_release);
    appCore_.setHardwareInputChannelCount(activeInputs);
    inputWatchdog_.startTimer(2000);
    return;
   #elif JUCE_ANDROID
    // USB audio routing belongs to Android/Oboe. The Windows-era repair
    // workflow can close/reopen the Android stream on the message thread,
    // starving input dispatch and causing an Application Not Responding.
    // Capture the negotiated channels once; explicit Audio Settings remains
    // the path for changing devices. No periodic Windows ASIO/USB repair.
    const int activeInputs = getEnabledAudioInputChannelCount();
    cachedEnabledAudioInputChannels_.store(activeInputs, std::memory_order_release);
    appCore_.setHardwareInputChannelCount(activeInputs);
    __android_log_print(ANDROID_LOG_INFO, "APEX_ANDROID_BOOT",
                        "06 Android audio initialized inputs=%d", activeInputs);
    inputWatchdog_.startTimer(2000);  // heartbeat only, never reopens device
    return;
   #endif

    if (!repairInvalidCurrentAudioDevice())
    {
        shutdownAudio();
        selectSafeStartupAudioDeviceType();
        setAudioChannels(kMaxHardwareInputChannels, 2);
    }

    recoverFromFailedAsioPlaybackInit();

    ensureInputChannelsActive("startup");

    cachedEnabledAudioInputChannels_.store(getEnabledAudioInputChannelCount(), std::memory_order_release);
    appCore_.setHardwareInputChannelCount(cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));

    asioZombieRestartAttempts_ = 0;
    armAsioCallbackVerification("startup");

    // Watchdog: heals input channels that die mid-session (device change,
    // WASAPI session drop, privacy toggle) - bounded retries, never during a take.
    inputWatchdog_.startTimer(2000);
}

void MainComponent::selectSafeStartupAudioDeviceType()
{
    auto currentType = getOwnedDeviceManager().getCurrentAudioDeviceType();
    if (currentType.isNotEmpty() && !currentType.containsIgnoreCase("asio"))
        return;

    auto& types = getOwnedDeviceManager().getAvailableDeviceTypes();

    auto findTypeName = [&types](auto predicate) -> juce::String
    {
        for (auto* type : types)
            if (type != nullptr && predicate(type->getTypeName()))
                return type->getTypeName();
        return {};
    };

    auto safeType = findTypeName([](const juce::String& name)
    {
        return name.containsIgnoreCase("windows audio")
            && !name.containsIgnoreCase("exclusive")
            && !name.containsIgnoreCase("asio");
    });

    if (safeType.isEmpty())
        safeType = findTypeName([](const juce::String& name)
        {
            return name.containsIgnoreCase("directsound")
                && !name.containsIgnoreCase("asio");
        });

    if (safeType.isEmpty())
        safeType = findTypeName([](const juce::String& name)
        {
            return !name.containsIgnoreCase("asio");
        });

    if (safeType.isNotEmpty() && safeType != currentType)
    {
        prepareForAudioDeviceMutation();
        getOwnedDeviceManager().setCurrentAudioDeviceType(safeType, true);
    }
}

void MainComponent::suspendAudioForDevicePanel()
{
    if (audioSuspendedForDevicePanel_)
        return;

    DBG("[AudioDevice] suspendAudioForDevicePanel currentType=" + deviceManager.getCurrentAudioDeviceType()
        + " hasDevice=" + juce::String(deviceManager.getCurrentAudioDevice() != nullptr ? 1 : 0));

    audioWasRunningBeforeDevicePanel_ = getOwnedDeviceManager().getCurrentAudioDevice() != nullptr;
    shutdownAudio();
    audioSuspendedForDevicePanel_ = true;
}

bool MainComponent::recoverFromFailedAsioPlaybackInit()
{
    auto* currentType = getOwnedDeviceManager().getCurrentDeviceTypeObject();
    if (currentType == nullptr || !currentType->getTypeName().containsIgnoreCase("asio"))
        return false;

    auto* device = getOwnedDeviceManager().getCurrentAudioDevice();
    const auto lastError = device != nullptr ? device->getLastError().trim() : juce::String();

    // ASIO4ALL starts its callback thread asynchronously - isPlaying() may be false
    // immediately after open() even when the driver opened successfully.  Treat an
    // open, error-free ASIO4ALL device as healthy regardless of isPlaying().
    const bool isAsio4ALL = device != nullptr
        && device->getName().containsIgnoreCase("asio4all");

    const bool asioPlaybackHealthy = device != nullptr
        && device->isOpen()
        && lastError.isEmpty()
        && (device->isPlaying() || isAsio4ALL);

    DBG("[AudioDevice] recoverFromFailedAsioPlaybackInit device="
        + (device != nullptr ? device->getName() : juce::String("<null>"))
        + " open=" + juce::String(device != nullptr && device->isOpen() ? 1 : 0)
        + " playing=" + juce::String(device != nullptr && device->isPlaying() ? 1 : 0)
        + " isAsio4ALL=" + juce::String(isAsio4ALL ? 1 : 0)
        + " lastError=" + (lastError.isEmpty() ? juce::String("<none>") : lastError)
        + " healthy=" + juce::String(asioPlaybackHealthy ? 1 : 0));

    if (asioPlaybackHealthy)
        return false;

    DBG("[AudioDevice] ASIO playback init failed; falling back to a safe startup device. lastError="
        + (lastError.isEmpty() ? juce::String("<none>") : lastError));

    shutdownAudio();
    selectSafeStartupAudioDeviceType();

    auto* fallbackType = getOwnedDeviceManager().getCurrentDeviceTypeObject();
    if (fallbackType == nullptr || fallbackType->getTypeName().containsIgnoreCase("asio"))
        return false;

    setAudioChannels(kMaxHardwareInputChannels, 2);
    return true;
}

void MainComponent::resumeAudioAfterDevicePanel()
{
    if (!audioSuspendedForDevicePanel_)
        return;

    DBG("[AudioDevice] resumeAudioAfterDevicePanel beforeRestart currentType=" + deviceManager.getCurrentAudioDeviceType()
        + " hasDevice=" + juce::String(deviceManager.getCurrentAudioDevice() != nullptr ? 1 : 0)
        + " wasRunningBefore=" + juce::String(audioWasRunningBeforeDevicePanel_ ? 1 : 0));

    audioSuspendedForDevicePanel_ = false;

    if (!audioWasRunningBeforeDevicePanel_)
        return;

    if (!repairInvalidCurrentAudioDevice())
        selectSafeStartupAudioDeviceType();

    // Do NOT pass a saved-state XML here.
    // If a device is already open (e.g. ASIO4ALL was opened by session_.commit()
    // inside applyPendingRequest), passing xml == nullptr + device-exists takes
    // JUCE branch-1, which skips initialise() and just re-registers the
    // audioSourcePlayer callback against the already-running device - which is
    // exactly what we need.
    // If no device is open (panel closed without applying), branch-2 fires and
    // initialise() opens the safe default device from scratch.
    setAudioChannels(kMaxHardwareInputChannels, 2);
    recoverFromFailedAsioPlaybackInit();

    if (auto* resumedDevice = getOwnedDeviceManager().getCurrentAudioDevice())
    {
        DBG("[AudioDevice] resumeAudioAfterDevicePanel afterRestart type=" + deviceManager.getCurrentAudioDeviceType()
            + " device=" + resumedDevice->getName()
            + " open=" + juce::String(resumedDevice->isOpen() ? 1 : 0)
            + " playing=" + juce::String(resumedDevice->isPlaying() ? 1 : 0)
            + " lastError=" + resumedDevice->getLastError());
    }
    else
    {
        DBG("[AudioDevice] resumeAudioAfterDevicePanel afterRestart type=" + deviceManager.getCurrentAudioDeviceType()
            + " device=<null>");
    }

    ensureInputChannelsActive("resume");

    cachedEnabledAudioInputChannels_.store(getEnabledAudioInputChannelCount(), std::memory_order_release);
    appCore_.setHardwareInputChannelCount(cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));

    // Fresh device choice = fresh healing budget. Without this a watchdog
    // that exhausted its retries on the previous device would never attempt
    // to heal the newly selected one.
    inputWatchdogRepairAttempts_ = 0;
    inputWatchdogWasHealthy_ = false;

    asioZombieRestartAttempts_ = 0;
    armAsioCallbackVerification("resume");
}

bool MainComponent::repairInvalidCurrentAudioDevice()
{
    auto* currentType = getOwnedDeviceManager().getCurrentDeviceTypeObject();
    if (currentType == nullptr)
        return false;

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    getOwnedDeviceManager().getAudioDeviceSetup(setup);

    const bool isAsio = currentType->getTypeName().containsIgnoreCase("asio");
    if (!isAsio)
        return true;

    // A running ASIO device that opened cleanly is VALID - do not "repair" it.
    // The old flow flipped useDefaultInputChannels and re-applied the setup,
    // which closed+reopened ASIO4ALL right after commit already opened it.
    // ASIO4ALL often fails that rapid reopen and dies silently.
    if (auto* dev = getOwnedDeviceManager().getCurrentAudioDevice())
    {
        if (dev->isOpen()
            && dev->getActiveOutputChannels().countNumberOfSetBits() > 0
            && dev->getLastError().trim().isEmpty())
        {
            juce::Logger::writeToLog("[AudioDevice] ASIO device already open and healthy ("
                + dev->getName() + ") - skipping repair reopen");
            return true;
        }
    }

    currentType->scanForDevices();
    auto outputs = currentType->getDeviceNames(false);

    if (outputs.isEmpty())
    {
        DBG("[AudioDevice] ASIO selected but no output devices are available; falling back to a non-ASIO startup device.");
        return false;
    }

    const auto outputName = setup.outputDeviceName.trim();
    if (outputName.isEmpty()
        || outputName.containsIgnoreCase("none")
        || !outputs.contains(outputName))
    {
        DBG("[AudioDevice] ASIO selected without an explicit valid output device; refusing auto-pick and falling back to a non-ASIO startup device.");
        return false;
    }

    auto inputs = currentType->getDeviceNames(true);

    const auto requestedInputName = setup.inputDeviceName.trim();
    const auto inputName = requestedInputName.isNotEmpty()
        && !requestedInputName.containsIgnoreCase("none")
        && inputs.contains(requestedInputName)
            ? requestedInputName
            : juce::String();

    const bool hasExplicitValidOutputPair = !setup.useDefaultOutputChannels
        && setup.outputChannels.countNumberOfSetBits() > 0;

    setup.outputDeviceName = outputName;
    setup.inputDeviceName = inputName;

    if (hasExplicitValidOutputPair)
    {
        DBG("[AudioDevice] Preserving explicit ASIO output pair during device repair. bits="
            + setup.outputChannels.toString(2));
    }
    else
    {
        setup.useDefaultOutputChannels = true;
        setup.outputChannels.clear();
    }

    // Explicit input mask - the default-channel path replays the manager's
    // cached input count, which reopens with zero inputs once that cache is
    // poisoned. The ASIO wrapper clamps oversized masks to the driver's
    // real channel set.
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    if (inputName.isNotEmpty())
        setup.inputChannels.setRange(0, kMaxHardwareInputChannels, true);

    if (setup.sampleRate <= 0.0)
        setup.sampleRate = 48000.0;
    if (setup.bufferSize <= 0)
        setup.bufferSize = 512;
   #if JUCE_WINDOWS
    else if (setup.bufferSize < DAW::DeviceCapability::minimumBufferSize)
        setup.bufferSize = 0; // let the guarded driver select an available default
   #endif

    prepareForAudioDeviceMutation();
    const auto error = getOwnedDeviceManager().setAudioDeviceSetup(setup, true);
    if (error.isNotEmpty())
    {
        DBG("[AudioDevice] ASIO setup validation failed: " + error);
        return false;
    }

    return true;
}

void MainComponent::armAsioCallbackVerification(const char* stage)
{
    // isOpen()/getLastError()/isPlaying() can all look healthy on an ASIO
    // device that will never deliver a single callback (ASIO4ALL after a
    // rapid reopen, or GuardedAsioDevice::start() failing silently - JUCE's
    // AudioDeviceManager never checks whether start succeeded).  The only
    // reliable health signal is proof of life: real callback ticks.
    if (!getOwnedDeviceManager().getCurrentAudioDeviceType().containsIgnoreCase("asio"))
        return;
    if (getOwnedDeviceManager().getCurrentAudioDevice() == nullptr)
        return;

    const auto baseline = audioCallbackTickCounter_.load(std::memory_order_relaxed);
    const juce::String stageName(stage);
    juce::Component::SafePointer<MainComponent> safeThis(this);

    juce::Timer::callAfterDelay(1500, [safeThis, baseline, stageName]
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr)
            return;

        if (self->audioSuspendedForDevicePanel_)
            return; // the device panel owns the device right now

        auto& dm = self->getOwnedDeviceManager();
        if (!dm.getCurrentAudioDeviceType().containsIgnoreCase("asio"))
            return;

        auto* dev = dm.getCurrentAudioDevice();
        if (dev == nullptr)
            return;

        const auto now = self->audioCallbackTickCounter_.load(std::memory_order_relaxed);
        if (now != baseline)
        {
            juce::Logger::writeToLog("[ASIO-VERIFY] stage=" + stageName
                + " callbacks flowing - " + dev->getName() + " is healthy ("
                + juce::String((int) (now - baseline)) + " blocks in 1.5s)");
            self->asioZombieRestartAttempts_ = 0;
            return;
        }

        // Zero callbacks in 1.5s: the driver is a zombie.  A restart cannot
        // hurt recording - with no callbacks, no audio is being captured
        // anyway - and it is the only way to bring playback/monitoring back.
        juce::Logger::writeToLog("[ASIO-VERIFY] stage=" + stageName + " ZOMBIE ASIO device: "
            + dev->getName()
            + " open=" + juce::String(dev->isOpen() ? 1 : 0)
            + " playing=" + juce::String(dev->isPlaying() ? 1 : 0)
            + " lastError=[" + dev->getLastError() + "]"
            + " - 0 callbacks in 1.5s, forcing full close+reopen");

        self->restartZombieAsioDevice();
    });
}

void MainComponent::restartZombieAsioDevice()
{
    auto& dm = getOwnedDeviceManager();

    if (asioZombieRestartAttempts_ >= kMaxAsioZombieRestartAttempts)
    {
        juce::Logger::writeToLog("[ASIO-VERIFY] restart attempts exhausted - falling back to Windows Audio so playback keeps working");
        shutdownAudio();
        selectSafeStartupAudioDeviceType();
        setAudioChannels(kMaxHardwareInputChannels, 2);
        ensureInputChannelsActive("asio-fallback");
        cachedEnabledAudioInputChannels_.store(getEnabledAudioInputChannelCount(), std::memory_order_release);
        appCore_.setHardwareInputChannelCount(cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));
        return;
    }

    ++asioZombieRestartAttempts_;

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    dm.getAudioDeviceSetup(setup);

   #if JUCE_WINDOWS
    if (setup.bufferSize > 0 && setup.bufferSize < DAW::DeviceCapability::minimumBufferSize)
        setup.bufferSize = 0;
   #endif

    juce::Logger::writeToLog("[ASIO-VERIFY] full close+reopen attempt "
        + juce::String(asioZombieRestartAttempts_) + "/" + juce::String(kMaxAsioZombieRestartAttempts)
        + " out=[" + setup.outputDeviceName + "] sr=" + juce::String(setup.sampleRate)
        + " buf=" + juce::String(setup.bufferSize));

    // Full close releases the WDM endpoints ASIO4ALL wraps.  The reopen is
    // deferred so endpoint teardown can finish - an immediate reopen is
    // exactly the race that creates the zombie in the first place.
    shutdownAudio();

    juce::Component::SafePointer<MainComponent> safeThis(this);
    juce::Timer::callAfterDelay(400, [safeThis, setup]
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr)
            return;
        if (self->audioSuspendedForDevicePanel_)
            return;

        auto& dm2 = self->getOwnedDeviceManager();
        self->prepareForAudioDeviceMutation();
        const auto err = dm2.setAudioDeviceSetup(setup, true);

        juce::Logger::writeToLog("[ASIO-VERIFY] reopen err=[" + err + "] device="
            + (dm2.getCurrentAudioDevice() != nullptr ? dm2.getCurrentAudioDevice()->getName()
                                                      : juce::String("<null>")));

        if (err.isNotEmpty() || dm2.getCurrentAudioDevice() == nullptr)
        {
            self->shutdownAudio();
            self->selectSafeStartupAudioDeviceType();
        }

        self->setAudioChannels(kMaxHardwareInputChannels, 2);
        self->ensureInputChannelsActive("asio-restart");
        self->cachedEnabledAudioInputChannels_.store(self->getEnabledAudioInputChannelCount(), std::memory_order_release);
        self->appCore_.setHardwareInputChannelCount(self->cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));

        // Verify the restart actually produced callbacks; falls back to
        // Windows Audio when attempts are exhausted.
        self->armAsioCallbackVerification("zombie-restart");
    });
}

#if JUCE_ANDROID
void MainComponent::observeTakeBoundary(bool starting)
{
    // The recorder emits these events on the message thread only, after
    // at least one writer opened and before finalizing any recordings.
    DAW::TakeDiagnostics::Snapshot now;
   #if defined(APEX_OBOE_TAKE_COUNTERS)
    auto& manager = getOwnedDeviceManager();
    const auto generation = audioResourceReleaseState_.getGeneration();
    if (auto* device = manager.getCurrentAudioDevice();
        device != nullptr && audioResourceReleaseState_.canApplyPreparation(generation))
    {
        now.device = generation;
        now.stream = device->getTakeStreamGeneration();
        now.rate = juce::roundToInt(device->getCurrentSampleRate());
        now.block = device->getCurrentBufferSizeSamples();
        now.queue = device->getOutputQueueSizeSamples();
        now.hasInput = cachedEnabledAudioInputChannels_.load(std::memory_order_acquire) > 0;
        now.gaps = device->getLiveInputShortReads();
        now.cpu = manager.getCallbackOverruns();
        now.callbacks = audioCallbackTickCounter_.load(std::memory_order_relaxed);
       #if defined(APEX_OBOE_NATIVE_BUDGET) && JUCE_ANDROID
        now.nativeFrames = device->getObservedCallbackFrames();
        now.nativeCalls = device->getNativeCallbackCount();
        now.nativeLate = device->getNativeOverruns();
        now.clipFades = appCore_.getAudioEngine().getClipRecoveryCount();
       #endif
       #if defined(APEX_CAPTURE_RESERVE)
        now.reserve = device->getInputReserveTarget();
        now.bridged = device->getBridgedInputReads();
        now.lost = device->getMissingInputFrames();
        now.stretch = device->getInputStretchFrames();
       #endif
        now.poll = device->getTakePollSequence();
       #if defined(APEX_OBOE_MIC_SYNC)
        now.micQueue = device->getMicQueuedFrames();
        now.micPeak = device->getMicPeakFrames(starting);
        now.corrected = device->getMicAdjustedFrames();
       #endif
        now.input = device->getCaptureXRuns();
        now.output = device->getPlaybackXRuns();
        if (device->getTakePollSequence() != now.poll) now.poll = 0;
        if (device->getTakeStreamGeneration() != now.stream ||
            !audioResourceReleaseState_.canApplyPreparation(generation))
            now = {};
    }
   #endif
    if (starting)
    {
        takeStart_ = now;
        if (stagedAudioDevicePanel_) stagedAudioDevicePanel_->setLastTake(lastTake_, true);
        return;
    }
    lastTake_ = DAW::TakeDiagnostics::compare(takeStart_, now);
    takeStart_ = {};
    if (stagedAudioDevicePanel_) stagedAudioDevicePanel_->setLastTake(lastTake_);
}
#endif

void MainComponent::fitPhoneAudioDevicePanel()
{
    if (!stagedAudioDevicePanel_ || !stagedAudioDevicePanel_->isVisible()) return;
    const auto available = mobileSafeBounds().reduced(8);
    if (available.isEmpty()) return;
   #if JUCE_IOS
    const auto panel = DAW::mobile::iosDevicePanel(available.getWidth(), available.getHeight());
    const int width = panel.width, height = panel.height;
   #else
    const int width = juce::jlimit(340, 460, available.getWidth());
    #if JUCE_ANDROID
    constexpr int height = 426;
    #else
    constexpr int height = 352;
    #endif
   #endif
    const auto scale = juce::jmin(1.f, available.getWidth() / (float)width,
                                 available.getHeight() / (float)height);
    stagedAudioDevicePanel_->setBounds(0, 0, width, height);
    auto centre = available.toFloat().getCentre();
    stagedAudioDevicePanel_->setTransform(juce::AffineTransform::scale(scale).translated(
        centre.x - width * scale * .5f, centre.y - height * scale * .5f));
}

void MainComponent::showAudioDevicePanel()
{
    if constexpr (kUseLegacyDevicePanel)
    {
        const bool willShowPanel = audioDevicePanel_ == nullptr || !audioDevicePanel_->isVisible();

        if (willShowPanel)
        {
            suspendAudioForDevicePanel();

            if (!repairInvalidCurrentAudioDevice())
                selectSafeStartupAudioDeviceType();
        }

        if (!audioDevicePanel_)
        {
            juce::Component::SafePointer<MainComponent> safeThis(this);
            audioDevicePanel_ = std::make_unique<DAW::AudioDeviceSettingsUI>(
                getOwnedDeviceManager(),
                [safeThis]
                {
                    if (auto* self = safeThis.getComponent())
                        self->prepareForAudioDeviceMutation();
                });
            audioDevicePanel_->onPanelClosed = [safeThis]
            {
                if (auto* self = safeThis.getComponent())
                {
                    self->resumeAudioAfterDevicePanel();
                    // Restore startup panel if it was visible before
                    if (self->startupPanel_ && !self->startupPanel_->isVisible())
                    {
                        self->startupPanel_->setVisible(true);
                        self->startupPanel_->toFront(false);
                    }
                }
            };
            audioDevicePanel_->onSettingsConfirmed = [safeThis]
            {
                if (auto* self = safeThis.getComponent())
                {
                    self->cachedEnabledAudioInputChannels_.store(self->getEnabledAudioInputChannelCount(), std::memory_order_release);
                    self->appCore_.setHardwareInputChannelCount(self->cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));
                    self->resumeAudioAfterDevicePanel();
                }
            };
            addChildComponent(audioDevicePanel_.get());
        }

        const bool vis = !audioDevicePanel_->isVisible();

        audioDevicePanel_->setVisible(vis);
        if (!vis)
        {
            cachedEnabledAudioInputChannels_.store(getEnabledAudioInputChannelCount(), std::memory_order_release);
            appCore_.setHardwareInputChannelCount(cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));
            resumeAudioAfterDevicePanel();
        }

        if (vis)
        {
            audioDevicePanel_->setBounds(getWidth() / 2 - 200, 100, 400, 500);
            audioDevicePanel_->toFront(true);
        }
    }
    else
    {
        // Inspect the live setup on all platforms. Keep our one callback
        // registered through Apply and rollback. JUCE owns stop/start when
        // the driver actually requires it.
        if (!stagedDeviceSession_)
        {
            juce::Component::SafePointer<MainComponent> safeThis(this);
            stagedDeviceSession_ = std::make_unique<DAW::DeviceSessionCore>(
                getOwnedDeviceManager(),
                [safeThis]()
                {
                    if (auto* self = safeThis.getComponent())
                        return self->appCore_.getTransport().isRecording()
                            || self->appCore_.getRecordingEngine().isRecording();
                    return false;
                },
                [safeThis]
                {
                    if (auto* self = safeThis.getComponent())
                        self->prepareForAudioDeviceMutation();
                });
        }

        if (!stagedDevicePanelModel_)
            stagedDevicePanelModel_ = std::make_unique<DAW::DevicePanelModelCore>(getOwnedDeviceManager());

        if (!stagedAudioDevicePanel_)
        {
            juce::Component::SafePointer<MainComponent> safeThis(this);
            stagedAudioDevicePanel_ = std::make_unique<DAW::AudioDevicePanelUI>(
                *stagedDeviceSession_,
                *stagedDevicePanelModel_,
                getOwnedDeviceManager(),
                [safeThis]
                {
                    if (auto* self = safeThis.getComponent())
                        self->prepareForAudioDeviceMutation();
                });

           #if JUCE_IOS
            stagedAudioDevicePanel_->recordingInProgress=[safeThis]
            {
                auto* main=safeThis.getComponent();
                return !main || main->appCore_.getTransport().isRecording()
                    || main->appCore_.getRecordingEngine().isRecording();
            };
           #endif
           #if JUCE_ANDROID
            stagedAudioDevicePanel_->setLastTake(lastTake_, appCore_.getTransport().isRecording());
           #endif
            stagedAudioDevicePanel_->onPanelClosed = [safeThis]
            {
                if (auto* self = safeThis.getComponent())
                    self->resumeAudioAfterDevicePanel();
            };
            stagedAudioDevicePanel_->onSettingsConfirmed = [safeThis]
            {
                if (auto* self = safeThis.getComponent())
                {
                   #if JUCE_ANDROID
                    saveAndroidTiming(self->getOwnedDeviceManager());
                   #endif
                    self->cachedEnabledAudioInputChannels_.store(self->getEnabledAudioInputChannelCount(), std::memory_order_release);
                    self->appCore_.setHardwareInputChannelCount(self->cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));
                   #if JUCE_WINDOWS
                    self->inputWatchdogRepairAttempts_ = 0;
                    self->inputWatchdogWasHealthy_ = false;
                    self->asioZombieRestartAttempts_ = 0;
                    self->armAsioCallbackVerification("apply");
                   #endif
                }
            };
            addChildComponent(stagedAudioDevicePanel_.get());
        }

        const bool vis = !stagedAudioDevicePanel_->isVisible();
        stagedAudioDevicePanel_->setVisible(vis);

        if (!vis)
        {
            cachedEnabledAudioInputChannels_.store(getEnabledAudioInputChannelCount(), std::memory_order_release);
            appCore_.setHardwareInputChannelCount(cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));
            resumeAudioAfterDevicePanel();
        }

        if (vis)
        {
           #if JUCE_ANDROID
            fitPhoneAudioDevicePanel();
           #else
            if (usesPhoneMixerPresentation()) fitPhoneAudioDevicePanel();
            else stagedAudioDevicePanel_->setBounds(getWidth() / 2 - 230, 100, 460, 330);
           #endif
            stagedAudioDevicePanel_->toFront(true);
        }
    }
}

void MainComponent::showBubblegumPanel()
{
    if (!bubblegumPanel_ || !bubblegumOrb_) return;

    auto orbCentre = bubblegumOrb_->getBounds().getCentre();
    bubblegumPanel_->refresh();
    bubblegumPanel_->showNear(orbCentre);
    bubblegumOrb_->setVisible(false);
}

void MainComponent::hideBubblegumPanel()
{
    if (bubblegumPanel_)
        bubblegumPanel_->hideAnimated();

    if (bubblegumOrb_)
        bubblegumOrb_->setVisible(DAW::mobile::desktopRestoreBubbleVisible(usesPhoneMixerPresentation()));
}

void MainComponent::refreshPinnedValueHint()
{
    if (trackList_ == nullptr)
        return;
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto touched = DAW::LastTouchedPluginParameterCore::getInstance().get();
    if (touched.isValid()
        && touched.timestampMs != lastPluginHintTimestampMs_)
    {
        lastPluginHintTimestampMs_ = touched.timestampMs;
        lastPluginHintObservedMs_ = now;
        const auto normalized = juce::jlimit(0.0f, 1.0f, touched.normalizedValue);
        lastPluginValueHint_ = touched.pluginDisplayName + " / "
            + touched.parameterName + "  "
            + juce::String(normalized * 100.0f, 1) + "% (normalized)";
    }
    const bool showPlugin = lastPluginValueHint_.isNotEmpty()
        && now - lastPluginHintObservedMs_ <= 3500.0;
    trackList_->setClipEditInfo(
        liveClipEditInfo_.isNotEmpty() ? liveClipEditInfo_
                                      : (showPlugin ? lastPluginValueHint_ : juce::String()));
}

#if JUCE_ANDROID && defined(APEX_ANDROID_GPU_ARRANGER) && APEX_ANDROID_GPU_ARRANGER
void MainComponent::enableAndroidGpuPresentation()
{
    androidGpuContext_.setRenderer(&androidGpuFrames_);
    androidGpuContext_.setComponentPaintingEnabled(true);
    androidGpuContext_.setContinuousRepainting(false);
    androidGpuContext_.attachTo(*this);

    // Keep the software peer available on devices that cannot start EGL.
    juce::Component::SafePointer<MainComponent> safe(this);
    juce::Timer::callAfterDelay(4000, [safe]
    {
        if (safe != nullptr && safe->androidGpuFrames_.rendered.load(std::memory_order_relaxed) == 0)
        {
            safe->androidGpuContext_.detach();
            safe->repaint();
        }
    });
}
#endif

MainComponent::~MainComponent()
{
   #if JUCE_IOS
    DAW::ios::watchHeadphoneRemoval({});
   #endif
    appCore_.onAutoKeyTracks = {};
    projectDocumentWorkers_.removeAllJobs(true, -1);
    removeMouseListener(&mixerWidthGesture_);
    removeMouseListener(&mixerScrollGesture_);
    mixerScrollGesture_.cancel();
    if (trackList_) trackList_->onRowsRebuilt = {};
    if (mixerPanel_)
    {
        mixerPanel_->onStripsRebuilt = {};
        mixerPanel_->onContentWidthChanged = {};
        mixerPanel_->minimumBankWidth = {};
    }
   #if JUCE_ANDROID && defined(APEX_ANDROID_GPU_ARRANGER) && APEX_ANDROID_GPU_ARRANGER
    androidGpuContext_.detach();
   #endif
    pinnedValueTimer_.stopTimer();
    // 1. Detach listeners first - prevents callbacks into dying objects
    removeKeyListener(this);
    DAW::GlobalTransportSpaceHook::shutdown();
    if (mixerWindow_)
        mixerWindow_->removeComponentListener(this);
    mixerViewport_.getHorizontalScrollBar().removeListener(this);
    if (timelineViewport_)
    {
        timelineViewport_->getHorizontalScrollBar().removeListener(this);
        timelineViewport_->getVerticalScrollBar().removeListener(this);
    }
    inputWatchdog_.stopTimer();
    DAW::CommandManager::getInstance().setUndoRedoBlockedQuery({});
    DAW::CommandManager::getInstance().removeListener(this);
    appCore_.getProjectManager().setLoadProgressCallback({});
    appCore_.getProjectManager().removeListener(this);
    appCore_.getRoutingGraph().removeListener(this);
    appCore_.getTrackManager().removeListener(this);
    appCore_.getTransport().removeListener(this);
   #if JUCE_ANDROID
    appCore_.getRecordingEngine().setTakeBoundaryCallback({});
    appCore_.getRecordingEngine().setTakeWriteStatsCallback({});
   #endif
    appCore_.openRecoveryDocument = {};
    appCore_.getAutosaveManager().onAutosaveSucceeded = {};
    appCore_.getAutosaveManager().onAutosaveFailed = {};
    appCore_.setBeforeClipFxProjectReset({});
    appCore_.setBeforeClipFxClipRemoved({});

    // 2. The centralized shutdown path joins export before releasing audio.
    shutdownAudio();

    // 3. Destroy all floating/plugin/editor windows explicitly before appCore
    clipRegionPluginWindows_.clear();
    createSequenceWindow_ = nullptr;
    forensicWindow_.reset();
    shortcutHelpWindow_.reset();
    scanDialog_.reset();
    browserChrome_.reset();
    slimeSidePanel_.reset();
    pluginBrowser_.reset();
    pluginSidePanel_.reset();
    bubbleTaskbar_.reset();
    bubblegumTaskbar_.reset();
    inputTrimPanelManager_.reset();
    mixerWindow_.reset();
    trackListWindow_.reset();
    pianoRollWindow_.reset();
    clipPropertiesWindow_.reset();
    timelineWindow_.reset();
    settingsPanel_.reset();
    audioDevicePanel_.reset();
    controlRoomPanel_.reset();
    mixerViewport_.setViewedComponent(nullptr, false);
    if (timelineViewport_)
        timelineViewport_->setViewedComponent(nullptr, false);
    // The cable overlay is a non-owning ComponentListener of MixerPanel.
    // Detach it before releasing the panel it observes.
    if (bubblegumPanel_) bubblegumPanel_->bind(nullptr, nullptr);
    cableOverlay_.unbind();
    appCore_.getBubblegumV2().onLevelCommitted = {};
    mixerPanel_.reset();
    arrangement_.reset();
    trackList_.reset();
    // MarkerBubble is a non-owning MarkerManager listener. Destroy it before
    // ApplicationCore::shutdown() releases the manager it must detach from.
    markerBubble_.reset();
    timelineViewport_.reset();
    transportBar_.reset();
    menuBar_.reset();

    // 4. Shut down application subsystems (releases plugin chains, etc.)
    appCore_.shutdown();
    apex::automation::AutomationSystem::getInstance().shutdownForApplicationExit();

    // 5. Clear the JUCE typeface LRU cache - this releases the last Typeface::Ptr
    //    references held by the cache before JUCE's own statics fire their
    //    LeakCounter destructors. Without this, the 2 default DirectWrite
    //    typefaces (Verdana + Tahoma) survive and trigger the jassertfalse.
    juce::Typeface::clearTypefaceCache();
}

void MainComponent::prepareToPlay(int samplesPerBlockExpected, double sampleRate)
{
    appendMainStartupTrace("prepareToPlay.begin sr=" + juce::String(sampleRate) + " block=" + juce::String(samplesPerBlockExpected));
    appCore_.setHardwareInputChannelCount(cachedEnabledAudioInputChannels_.load(std::memory_order_acquire));
    appCore_.prepareToPlay(sampleRate, samplesPerBlockExpected);
    appendMainStartupTrace("prepareToPlay.after-appCore");

    // Device-rate re-sync for MIDI clips. Runs on the message thread inside
    // the safe device-reconfiguration lifecycle (audioDeviceAboutToStart ->
    // applyAudioDevicePreparation -> prepareToPlay): the new device's
    // callbacks have not started flowing, and the same path runs at startup
    // prepare. No audio-thread mutation is introduced. Seconds-preserving
    // setSampleRate keeps every clip's seconds/tick extent across rate
    // changes; mirrors the established tempo-change path below.
    {
        auto& cm = appCore_.getClipManager();
        for (auto* clip : cm.getAllClips())
            if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(clip))
                midiClip->setSampleRate (sampleRate);
    }

    if (stepSequencerWindow_)
        stepSequencerWindow_->setTransportReference(&appCore_.getTransport(), sampleRate);
    juce::Component::SafePointer<MainComponent> safeThis(this);
    juce::MessageManager::callAsync([safeThis, sampleRate]()
    {
        if (auto* self = safeThis.getComponent())
            if (self->arrangement_)
            {
                self->arrangement_->setEngineSampleRate(sampleRate);
                self->updateTimelineViewportContentBounds();
            }
    });
}

juce::AudioDeviceManager& MainComponent::getOwnedDeviceManager() noexcept
{
    return deviceManager;
}

const juce::AudioDeviceManager& MainComponent::getOwnedDeviceManager() const noexcept
{
    return deviceManager;
}

bool& MainComponent::getAudioCallbackRegisteredFlag() noexcept
{
    return audioCallbackRegistered_;
}

void MainComponent::getNextAudioBlock(const juce::AudioSourceChannelInfo& bufferToFill)
{
    const int configuredInputChannels =
        cachedEnabledAudioInputChannels_.load(std::memory_order_acquire);
    processNextAudioBlock(
        bufferToFill,
        configuredInputChannels > 0 ? &liveCallbackInputBuffer_ : nullptr,
        liveCallbackInputBuffer_.getNumSamples(),
        configuredInputChannels);
}

void MainComponent::processNextAudioBlock(
    const juce::AudioSourceChannelInfo& bufferToFill,
    const juce::AudioBuffer<float>* hardwareInputBuffer,
    int hardwareInputNumSamples,
    int validInputChannels)
{
    const bool processRealtimeTail = appCore_.getNextAudioBlock(
        bufferToFill, hardwareInputBuffer, hardwareInputNumSamples, validInputChannels);
    if (! processRealtimeTail)
        return;

    // Process beat-making system (step sequencer → drum sampler)
    if (drumSamplerEngine_ && stepSequencerWindow_ && bufferToFill.buffer != nullptr)
    {
        juce::MidiBuffer stepSeqMidi;
        const double tempo = appCore_.getTransport().getTempo();
        const int64_t position = (int64_t)appCore_.getTransport().getPosition();

        // Get prebuilt immutable snapshot from message thread — no lock, no allocation.
        auto snapshotPtr = stepSequencerWindow_->getStepSequencer().getModel().getSnapshotRT();
        if (!snapshotPtr) return; // No snapshot published yet — skip this block.
        const auto& snapshot = *snapshotPtr;
        stepSeqPlayback_.processBlock(stepSeqMidi, bufferToFill.numSamples,
                                       position, tempo, snapshot);

        // Feed MIDI to drum sampler
        drumSamplerEngine_->processBlock(stepSeqMidi, *bufferToFill.buffer,
                                          bufferToFill.startSample, bufferToFill.numSamples);
    }
}

void MainComponent::audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                                     int numInputChannels,
                                                     float* const* outputChannelData,
                                                     int numOutputChannels,
                                                     int numSamples,
                                                     const juce::AudioIODeviceCallbackContext& context)
{
    juce::ignoreUnused(context);

    RealtimeDeviceCallbackGuard callbackGuard(appCore_);
    const auto callbackAction = pendingAudioPreparationGate_.callbackAction(
        callbackGuard.wasAdmitted());
    if (callbackAction == DAW::PendingAudioPreparationGateCore::CallbackAction::clearOutputAndReturn)
    {
        clearBackendOutput(outputChannelData, numOutputChannels, numSamples);
        return;
    }

    const juce::int64 auditStartTicks = callbackAuditEnabled_
        ? juce::Time::getHighResolutionTicks() : 0;

    audioCallbackTickCounter_.fetch_add(1, std::memory_order_relaxed);

    int maximumPreparedSamples = appCore_.getCurrentBlockSize();
    if (maximumPreparedSamples <= 0 || outputChannelData == nullptr || numOutputChannels <= 0)
    {
        clearBackendOutput(outputChannelData, numOutputChannels, numSamples);
        return;
    }

    juce::AudioBuffer<float> outputBuffer(outputChannelData, numOutputChannels, numSamples);
    const int validInputChannels = DAW::RecordingInputValidityCore::clampCallbackChannels(
        numInputChannels, liveCallbackInputBuffer_.getNumChannels());

   #if JUCE_ANDROID && defined(APEX_OBOE_STANDARD_GROUP)
    // Group only plain playback. Reuse the existing prepared-chunk adapter
    // for the original 256-frame live cadence, including any partial tail.
    if (context.apexStandardGroup && maximumPreparedSamples > 256)
    {
        const bool plain = DAW::graphics::isLite() && apex_oboe::canGroupPlayback(appCore_,
            apex::automation::AutomationLaneStore::getInstance(),
            apex::automation::AutomationTransportState::getInstance().isRecordArmed());
        if (!plain)
            maximumPreparedSamples = 256;
       #if defined(APEX_OBOE_PLAYBACK_PRESSURE)
        else if (context.apexPlainFrames != nullptr && *context.apexPlainFrames >= 0)
            *context.apexPlainFrames += numSamples;
       #endif
    }
   #endif

   #if JUCE_ANDROID && defined(APEX_OBOE_IDLE_RECOVERY)
    // Grant permission for this slice only. Both sides must be idle;
    // failed admission and any other client leave recovery disallowed.
    const auto idleForInput = [this]() noexcept
    {
        return !appCore_.getTransport().isPlaying()
            && !appCore_.getTransport().isRecording()
            && !appCore_.getRecordingEngine().isRecording();
    };
    const bool idleBefore = context.apexIdleFrames != nullptr
        && *context.apexIdleFrames >= 0 && validInputChannels > 0 && idleForInput();
   #endif

    DAW::AudioDeviceBlockAdapterCore::forEachPreparedChunk(
        numSamples, maximumPreparedSamples,
        [this, inputChannelData, numInputChannels, validInputChannels, &outputBuffer]
        (int frameOffset, int chunkSamples)
        {
            const int safeSamples = juce::jmin(
                chunkSamples, liveCallbackInputBuffer_.getNumSamples());

            if (validInputChannels > 0 && safeSamples > 0)
            {
                if (validInputChannels < numInputChannels || safeSamples < chunkSamples)
                {
                    // Backend exceeded prepared input capacity — request an
                    // off-thread device reprepare, never resize in callback.
                    needsInputBufferReprepare_.store(true, std::memory_order_release);
                }

                for (int ch = 0; ch < validInputChannels; ++ch)
                {
                    auto* dst = liveCallbackInputBuffer_.getWritePointer(ch);
                    const auto* src = inputChannelData != nullptr ? inputChannelData[ch] : nullptr;

                    if (src != nullptr)
                        juce::FloatVectorOperations::copy(dst, src + frameOffset, safeSamples);
                    else
                        juce::FloatVectorOperations::clear(dst, safeSamples);
                }

                // Clear channels beyond the valid backend inputs so no prior
                // sub-block can leak into this one.
                for (int ch = validInputChannels;
                     ch < liveCallbackInputBuffer_.getNumChannels(); ++ch)
                    liveCallbackInputBuffer_.clear(ch, 0, safeSamples);
            }
            else
            {
                for (int ch = 0; ch < liveCallbackInputBuffer_.getNumChannels(); ++ch)
                    liveCallbackInputBuffer_.clear(ch, 0, safeSamples);
            }

            juce::AudioSourceChannelInfo outputInfo(
                &outputBuffer, frameOffset, chunkSamples);
            processNextAudioBlock(
                outputInfo,
                validInputChannels > 0 && safeSamples > 0
                    ? &liveCallbackInputBuffer_ : nullptr,
                safeSamples,
                validInputChannels);
        });

   #if JUCE_ANDROID && defined(APEX_OBOE_IDLE_RECOVERY)
    if (idleBefore && idleForInput())
        *context.apexIdleFrames += numSamples;
   #endif

    if (callbackAuditEnabled_)
    {
        const juce::int64 auditEndTicks = juce::Time::getHighResolutionTicks();
        CallbackAuditRecord rec;
        rec.sequence = callbackAuditSequence_++;
        rec.startTicks = auditStartTicks;
        rec.durationTicks = auditEndTicks - auditStartTicks;
        // Use the delivered quantum, not the prepared graph capacity or
        // requested Oboe queue depth, for the deadline of this callback.
        rec.periodTicks = computeCallbackPeriodTicks(numSamples, appCore_.getCurrentSampleRate(),
            static_cast<double>(juce::Time::getHighResolutionTicksPerSecond()));
        // Measured start-to-start interval: distinguishes "APEX exceeded the
        // deadline" from "the driver/OS delivered this callback late".
        rec.intervalTicks = callbackAuditPrevStartTicks_ != 0
            ? auditStartTicks - callbackAuditPrevStartTicks_
            : callbackAuditPeriodTicks_;
        callbackAuditPrevStartTicks_ = auditStartTicks;
        rec.numSamples = numSamples;
        rec.streamGeneration = callbackAuditStreamGeneration_;
        rec.deadlineMiss = (rec.periodTicks > 0 && rec.durationTicks > rec.periodTicks) ? 1 : 0;
        // Stage breakdown + spike context captured inside getNextAudioBlock.
        const auto& telemetry = appCore_.getCallbackStageTelemetry();
        rec.stageTicks = telemetry.stageTicks;
        rec.flags = telemetry.flags;
        rec.contextTrackCount = telemetry.trackCount;
        rec.contextGraphVersion = telemetry.graphVersion;
        callbackAuditRing_.tryPush (rec);
        callbackAuditAccumulator_.add (rec);
    }
}

void MainComponent::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    const juce::ScopedLock lock(audioDevicePreparationLock_);
    PendingAudioDevicePreparation preparation;
    preparation.generation = audioResourceReleaseState_.deviceStarted();
    preparation.activeInputs = device != nullptr
        ? juce::jmax(0, device->getActiveInputChannels().countNumberOfSetBits()) : 0;
    preparation.blockSize = device != nullptr
        ? juce::jmax(1, device->getCurrentBufferSizeSamples()) : 1;
    preparation.sampleRate = device != nullptr ? device->getCurrentSampleRate() : 44100.0;
   #if JUCE_ANDROID
    // Oboe's queue size is not its callback quantum. Preparing a tiny graph
    // maximum (e.g. 32/96) forces one native callback through many graph
    // dispatches. Reserve headroom without delaying or accumulating samples.
    if (device != nullptr && device->getTypeName().containsIgnoreCase("Oboe"))
        preparation.blockSize = juce::jmax(512, preparation.blockSize);
   #endif
    preparation.valid = true;

    if (audioResourceReleaseState_.isExportOwned())
    {
        pendingAudioDevicePreparation_ = preparation;
        pendingAudioDevicePreparation_.callbackDrainFailed = false;
        pendingAudioPreparationGate_.defer(preparation.generation);
        return;
    }

    applyAudioDevicePreparation(preparation);
    pendingAudioDevicePreparation_.valid = false;
    pendingAudioPreparationGate_.cancel();
}

void MainComponent::applyAudioDevicePreparation(
    const PendingAudioDevicePreparation& preparation)
{
    const int activeInputs = preparation.activeInputs;
    const int currentBlockSize = preparation.blockSize;
    const double currentSampleRate = preparation.sampleRate;

    // Pre-allocate to worst-case: max inputs x max(8192, actual block size).
    liveCallbackInputBuffer_.setSize(juce::jmax(1, activeInputs), juce::jmax(currentBlockSize, 8192), false, false, true);
    liveCallbackInputBuffer_.clear();
    cachedEnabledAudioInputChannels_.store(activeInputs, std::memory_order_release);
    needsInputBufferReprepare_.store(false, std::memory_order_release);
    prepareToPlay(currentBlockSize, currentSampleRate);

    // Prepare step sequencer playback with actual audio device settings
    if (stepSequencerWindow_)
        stepSeqPlayback_.prepareToPlay(currentSampleRate, currentBlockSize);

    // Drum sampler: pad resampling + envelopes track the actual device rate.
    if (drumSamplerEngine_ != nullptr)
        drumSamplerEngine_->prepare (currentSampleRate);

    // ── Callback audit: read environment and precompute period ticks ──────
    {
        const char* auditVal = std::getenv ("APEX_CALLBACK_AUDIT");
        callbackAuditEnabled_ = (auditVal != nullptr && auditVal[0] == '1' && auditVal[1] == '\0');
        const char* outVal = std::getenv ("APEX_CALLBACK_AUDIT_OUTPUT");
        callbackAuditOutputPath_ = (outVal != nullptr) ? juce::String (outVal) : juce::String();
    }
    if (callbackAuditEnabled_)
    {
        callbackAuditStreamGeneration_++;
        callbackAuditSequence_ = 0;
        const double ticksPerSecond = static_cast<double> (juce::Time::getHighResolutionTicksPerSecond());
        callbackAuditPeriodTicks_ = computeCallbackPeriodTicks (currentBlockSize, currentSampleRate, ticksPerSecond);
        callbackAuditDrainIntervalSeconds_ = computeAuditDrainIntervalSeconds (
            static_cast<double> (currentBlockSize) / currentSampleRate,
            decltype (callbackAuditRing_)::kCapacity);
        callbackAuditPrevStartTicks_ = 0;
        callbackAuditAccumulator_.reset();

        // Frequent cheap drain (records are discarded — the accumulator is
        // authoritative) so ringOverflows only fires on a genuinely stalled
        // drain. The 5 s report cadence in inputWatchdogTick is unchanged.
        callbackAuditDrainTimer_.startTimer (juce::jmax (1, (int) std::round (callbackAuditDrainIntervalSeconds_ * 1000.0)));
    }
    else
    {
        callbackAuditDrainTimer_.stopTimer();
    }
    appCore_.setCallbackStageTimingArmed (callbackAuditEnabled_);
}

void MainComponent::applyPendingAudioDevicePreparationIfReady()
{
    if (!pendingAudioDevicePreparation_.valid)
    {
        pendingAudioPreparationGate_.cancel();
        return;
    }

    const auto preparation = pendingAudioDevicePreparation_;
    const bool generationCurrent =
        audioResourceReleaseState_.canApplyPreparation(preparation.generation);
    auto action = pendingAudioPreparationGate_.prepareAction(
        preparation.generation, generationCurrent, 1);
    if (action == DAW::PendingAudioPreparationGateCore::PrepareAction::stale)
    {
        pendingAudioDevicePreparation_.valid = false;
        pendingAudioPreparationGate_.cancel();
        return;
    }

    constexpr uint32_t callbackDrainTimeoutMs = 2000;
    if (!appCore_.waitForRealtimeDeviceCallbacksToDrain(callbackDrainTimeoutMs))
    {
        pendingAudioDevicePreparation_.callbackDrainFailed = true;
        juce::Logger::writeToLog(
            "[AudioDevice] pending generation " + juce::String(preparation.generation)
            + " preparation blocked: admitted realtime callbacks did not drain within "
            + juce::String(callbackDrainTimeoutMs) + " ms; output remains gated");
        return;
    }

    action = pendingAudioPreparationGate_.prepareAction(
        preparation.generation,
        audioResourceReleaseState_.canApplyPreparation(preparation.generation),
        0);
    if (action != DAW::PendingAudioPreparationGateCore::PrepareAction::prepare)
    {
        pendingAudioDevicePreparation_.valid = false;
        pendingAudioPreparationGate_.cancel();
        return;
    }

    applyAudioDevicePreparation(preparation);
    pendingAudioDevicePreparation_.valid = false;
    pendingAudioDevicePreparation_.callbackDrainFailed = false;
    pendingAudioPreparationGate_.complete(preparation.generation);
}

void MainComponent::audioDeviceStopped()
{
    const juce::ScopedLock lock(audioDevicePreparationLock_);
    const auto action = audioResourceReleaseState_.deviceStopped();
    if (action == DAW::AudioResourceReleaseStateCore::StopAction::defer)
        return;
    if (action != DAW::AudioResourceReleaseStateCore::StopAction::release)
        return;

    releaseStoppedDeviceResources();
}

void MainComponent::releaseStoppedDeviceResources()
{
    pendingAudioDevicePreparation_.valid = false;
    pendingAudioPreparationGate_.cancel();
    releaseResources();
    liveCallbackInputBuffer_.setSize(0, 0);
    cachedEnabledAudioInputChannels_.store(0, std::memory_order_release);

    if (callbackAuditEnabled_)
    {
        callbackAuditEnabled_ = false;
        appCore_.setCallbackStageTimingArmed (false);
        callbackAuditDrainTimer_.stopTimer();
        callbackAuditAccumulator_.reset();
        callbackAuditLastDrainTicks_ = 0;
        callbackAuditPrevStartTicks_ = 0;
    }
}

void MainComponent::setAudioChannels(int numInputChannels, int numOutputChannels)
{
    DAW::BootAudioHandoff::finish(false);
    prepareForAudioDeviceMutation();

    if (getAudioCallbackRegisteredFlag())
    {
        getOwnedDeviceManager().removeAudioCallback(this);
        getAudioCallbackRegisteredFlag() = false;
    }

    juce::String audioError;
    if (getOwnedDeviceManager().getCurrentAudioDevice() != nullptr)
    {
        auto* dev = getOwnedDeviceManager().getCurrentAudioDevice();
        const bool isAsio = getOwnedDeviceManager().getCurrentAudioDeviceType().containsIgnoreCase("asio");

        if (isAsio && dev->isOpen())
        {
            // ASIO channel sets are fixed by the driver and were already sanitised
            // by GuardedAsioDevice::open. Forcing our 64-in/2-out mask here would
            // close+reopen the driver; ASIO4ALL frequently fails rapid reopen
            // cycles (WDM endpoint not yet released) and comes back as a zombie:
            // open, "healthy", but never delivering callbacks - no playback,
            // no recording, no monitoring. Keep the driver-native channel set.
            juce::Logger::writeToLog("[AudioDevice] setAudioChannels: ASIO device open ("
                + dev->getName() + ") - keeping driver-native channels, in="
                + juce::String(dev->getActiveInputChannels().countNumberOfSetBits())
                + " out=" + juce::String(dev->getActiveOutputChannels().countNumberOfSetBits()));
        }
        else
        {
            auto setup = getOwnedDeviceManager().getAudioDeviceSetup();

            // Resolve a concrete input device when inputs are requested but
            // none is named - JUCE clears the input mask for empty names.
            if (numInputChannels > 0 && setup.inputDeviceName.trim().isEmpty())
            {
                if (auto* type = getOwnedDeviceManager().getCurrentDeviceTypeObject())
                {
                    if (type->hasSeparateInputsAndOutputs())
                    {
                        const auto inputs = type->getDeviceNames(true);
                        if (! inputs.isEmpty())
                            setup.inputDeviceName = inputs[juce::jlimit(0, inputs.size() - 1,
                                                                        type->getDefaultDeviceIndex(true))];
                    }
                    else
                    {
                        // ASIO-style single unit: the inputs live on the same
                        // driver as the outputs.
                        setup.inputDeviceName = setup.outputDeviceName;
                    }
                }
            }

            const int wantedIns = setup.inputDeviceName.trim().isNotEmpty() ? numInputChannels : 0;
            const int activeIns = dev->getActiveInputChannels().countNumberOfSetBits();
            const bool repairInputChannels = DAW::DeviceCapability::shouldRepairMissingInputChannels(
                setup.inputDeviceName.trim().isNotEmpty(), wantedIns, activeIns);
            const bool repairOutputChannels =
                setup.outputChannels.countNumberOfSetBits() < juce::jmin(numOutputChannels, 1);

            if (repairInputChannels || repairOutputChannels)
            {
                // Explicit masks with useDefault*Channels = false. JUCE derives
                // numInputChansNeeded from an explicit mask; the default-channel
                // path replays the manager's cached count instead - and once that
                // cache hits 0 (the zero-input trap) every "successful" reopen
                // comes back with no inputs and monitoring/recording stay silent.
                // The request count is only an upper bound: JUCE reports the
                // channels the device actually granted. Reopening a working
                // 1- or 2-channel input to chase the 64-channel capacity causes
                // a needless second restart immediately after Apply.
                if (repairInputChannels)
                {
                    setup.useDefaultInputChannels = false;
                    setup.inputChannels.clear();
                    setup.inputChannels.setRange(0, wantedIns, true);
                }

                // Only rebuild the output mask when it is empty - an existing
                // mask is a deliberate choice (e.g. an explicit ASIO out pair).
                if (repairOutputChannels && setup.outputChannels.countNumberOfSetBits() == 0)
                {
                    setup.useDefaultOutputChannels = false;
                    setup.outputChannels.clear();
                    setup.outputChannels.setRange(0, numOutputChannels, true);
                }

                audioError = getOwnedDeviceManager().setAudioDeviceSetup(setup, false);

                // Pro-DAW guarantee: playback must never die because an input
                // endpoint is blocked (Windows mic privacy, exclusive-mode
                // claim). If the combined open failed, retry output-only and
                // let the input watchdog/preflight surface the input problem.
                if (audioError.isNotEmpty() && repairInputChannels)
                {
                    juce::Logger::writeToLog("[AudioDevice] setAudioChannels: input+output open failed ["
                        + audioError + "] - retrying output-only so playback keeps working");
                    setup.inputDeviceName.clear();
                    setup.inputChannels.clear();
                    audioError = getOwnedDeviceManager().setAudioDeviceSetup(setup, false);
                }
            }
        }
    }
    else
    {
       #if JUCE_ANDROID
        const auto timing = androidPreferredTiming();
        auto openAndroid = [&](int inputs)
        {
            auto& manager = getOwnedDeviceManager();
            auto error = manager.initialise(inputs, numOutputChannels, nullptr, false, {}, &timing);
            // A different USB endpoint may reject a previously verified pair.
            // Retry with the native rate and live default before losing input.
            if (error.isNotEmpty() && timing.bufferSize > 0)
                error = manager.initialise(inputs, numOutputChannels, nullptr, false);
            return error;
        };
        audioError = openAndroid(numInputChannels);
       #else
        audioError = getOwnedDeviceManager().initialise(numInputChannels, numOutputChannels, nullptr, true);
       #endif

        // Same guarantee on cold start: if the default input endpoint blocks
        // the combined open, bring the engine up output-only instead of dead.
        if (audioError.isNotEmpty() && numInputChannels > 0)
        {
            juce::Logger::writeToLog("[AudioDevice] setAudioChannels: initialise with inputs failed ["
                + audioError + "] - retrying output-only so playback keeps working");
           #if JUCE_ANDROID
            audioError = openAndroid(0);
           #else
            audioError = getOwnedDeviceManager().initialise(0, numOutputChannels, nullptr, true);
           #endif
        }

        if (audioError.isEmpty())
        {
            auto setup = getOwnedDeviceManager().getAudioDeviceSetup();

            if (setup.inputDeviceName.trim().isNotEmpty() && setup.inputChannels.countNumberOfSetBits() == 0 && numInputChannels > 0)
            {
                const auto preFix = setup;
                setup.useDefaultInputChannels = false;
                setup.inputChannels.clear();
                setup.inputChannels.setRange(0, numInputChannels, true);
                audioError = getOwnedDeviceManager().setAudioDeviceSetup(setup, false);

                // Input endpoint blocked the reopen - keep the working
                // output-only device instead of leaving audio dead.
                if (audioError.isNotEmpty())
                {
                    juce::Logger::writeToLog("[AudioDevice] setAudioChannels: explicit input mask failed ["
                        + audioError + "] - restoring output-only setup");
                    audioError = getOwnedDeviceManager().setAudioDeviceSetup(preFix, false);
                }
            }
        }
    }

    jassert(audioError.isEmpty());
    getOwnedDeviceManager().addAudioCallback(this);
    getAudioCallbackRegisteredFlag() = true;
}

void MainComponent::shutdownAudio()
{
    cancelAndJoinExportBeforeAudioRelease();

    if (getAudioCallbackRegisteredFlag())
    {
        getOwnedDeviceManager().removeAudioCallback(this);
        getAudioCallbackRegisteredFlag() = false;
    }

    getOwnedDeviceManager().closeAudioDevice();
}

void MainComponent::prepareForAudioDeviceMutation()
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    cancelAndJoinExportBeforeAudioRelease();
}

void MainComponent::cancelAndJoinExportBeforeAudioRelease()
{
    if (exportRenderCore_)
    {
        if (auto* progressWindow = dynamic_cast<DAW::ExportProgressWindow*>(
                exportProgressWindow_.getComponent()))
            progressWindow->prepareForOwnerShutdown();
        exportProgressWindow_ = nullptr;
        exportRenderCore_->prepareForShutdown();
        exportRenderCore_.reset();
    }

    activeExportLifecycleGeneration_ = 0;
    const juce::ScopedLock lock(audioDevicePreparationLock_);
    const auto action = audioResourceReleaseState_.finishExport();
    if (action == DAW::AudioResourceReleaseStateCore::FinishAction::release)
    {
        pendingAudioDevicePreparation_.valid = false;
        releaseStoppedDeviceResources();
    }
    else if (pendingAudioDevicePreparation_.valid)
        applyPendingAudioDevicePreparationIfReady();
    else
        pendingAudioPreparationGate_.cancel();
}

void MainComponent::finishExportOnMessageThread(uint64_t exportGeneration)
{
    if (exportGeneration != activeExportLifecycleGeneration_)
        return;

    activeExportLifecycleGeneration_ = 0;
    const juce::ScopedLock lock(audioDevicePreparationLock_);
    const auto action = audioResourceReleaseState_.finishExport();
    if (action == DAW::AudioResourceReleaseStateCore::FinishAction::release)
    {
        pendingAudioDevicePreparation_.valid = false;
        releaseStoppedDeviceResources();
    }
    else if (pendingAudioDevicePreparation_.valid)
        applyPendingAudioDevicePreparationIfReady();
    else
        pendingAudioPreparationGate_.cancel();
}

int MainComponent::getEnabledAudioInputChannelCount() const
{
   #if JUCE_IOS
    return DAW::ios::activeInputChannels(getOwnedDeviceManager());
   #else
    if (auto* dev = getOwnedDeviceManager().getCurrentAudioDevice())
    {
        const int active = dev->getActiveInputChannels().countNumberOfSetBits();
        if (active > 0)
            return active;
    }

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    getOwnedDeviceManager().getAudioDeviceSetup(setup);
    return setup.inputChannels.countNumberOfSetBits();
   #endif
}

bool MainComponent::ensureInputChannelsActive(const char* stage)
{
   #if JUCE_IOS
    if (!DAW::ios::microphoneGranted()) return false;
   #endif
    auto& dm = getOwnedDeviceManager();
    auto* dev = dm.getCurrentAudioDevice();
    const int activeIn = dev != nullptr
        ? dev->getActiveInputChannels().countNumberOfSetBits() : -1;

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    dm.getAudioDeviceSetup(setup);

    juce::Logger::writeToLog(juce::String("[APEX-INPUT-FIX] stage=") + stage
        + " type=" + dm.getCurrentAudioDeviceType()
        + " inDev=[" + setup.inputDeviceName + "]"
        + " outDev=[" + setup.outputDeviceName + "]"
        + " maskIn=" + juce::String(setup.inputChannels.countNumberOfSetBits())
        + " useDefIn=" + juce::String(setup.useDefaultInputChannels ? 1 : 0)
        + " activeIn=" + juce::String(activeIn));

    if (dev == nullptr)
        return false;
    if (activeIn > 0)
        return true;

    // ASIO: if the driver exposes no input channels at all, a reopen cannot
    // conjure them - and reopen cycles are exactly what kills ASIO4ALL.
    // Tell the user to enable the mic inside the driver instead.
    if (dm.getCurrentAudioDeviceType().containsIgnoreCase("asio")
        && dev->getInputChannelNames().isEmpty())
    {
        juce::Logger::writeToLog(juce::String("[APEX-INPUT-FIX] stage=") + stage
            + " ASIO driver exposes ZERO input channels - skipping reopen."
              " Enable the input device inside the ASIO driver's control panel"
              " (ASIO4ALL: wrench icon > activate the mic endpoint).");
        return false;
    }

    // Repair 1: empty input name -> resolve the current type's default input
    if (setup.inputDeviceName.trim().isEmpty())
    {
        if (auto* type = dm.getCurrentDeviceTypeObject())
        {
            const auto inputs = type->getDeviceNames(true);
            if (! inputs.isEmpty())
            {
                const int def = juce::jlimit(0, inputs.size() - 1,
                                             type->getDefaultDeviceIndex(true));
                setup.inputDeviceName = inputs[def];
                DBG("[APEX-INPUT-FIX] stage=" << stage
                    << " resolved default input=[" << setup.inputDeviceName << "]");
            }
        }
    }

    if (setup.inputDeviceName.trim().isEmpty())
    {
        juce::Logger::writeToLog(juce::String("[APEX-INPUT-FIX] stage=") + stage
            + " NO input device available on this type - cannot repair"
              " (endpoint missing or claimed exclusively by another app)");
        return false;
    }

    // Repair 2: force an EXPLICIT input mask and re-apply.
    // Never use useDefaultInputChannels here: JUCE replays the manager's
    // cached numInputChansNeeded for default channels, and when that cache
    // is 0 (the zero-input trap) the "repair" reopens the device with no
    // inputs while reporting success. An explicit mask re-derives the count
    // from the mask itself; drivers clamp oversized masks safely.
    juce::AudioDeviceManager::AudioDeviceSetup preRepair;
    dm.getAudioDeviceSetup(preRepair);

    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setRange(0, kMaxHardwareInputChannels, true);
    prepareForAudioDeviceMutation();
    const auto err = dm.setAudioDeviceSetup(setup, true);

    // Playback survival: if the input endpoint blocked the combined reopen
    // (mic privacy / exclusive claim) JUCE deletes the device entirely -
    // restore the previous working setup rather than leaving audio dead.
    if (err.isNotEmpty() && dm.getCurrentAudioDevice() == nullptr)
    {
        juce::Logger::writeToLog(juce::String("[APEX-INPUT-FIX] stage=") + stage
            + " repair killed the device [" + err + "] - restoring previous setup");
        dm.setAudioDeviceSetup(preRepair, true);
    }

    dev = dm.getCurrentAudioDevice();
    const int activeAfter = dev != nullptr
        ? dev->getActiveInputChannels().countNumberOfSetBits() : -1;

    juce::Logger::writeToLog(juce::String("[APEX-INPUT-FIX] stage=") + stage
        + " repair err=[" + err + "] activeInAfter=" + juce::String(activeAfter)
        + (activeAfter <= 0
            ? "  << STILL ZERO: endpoint busy/blocked (close other DAWs /"
              " ASIO4ALL holds it / check Windows mic privacy), not a code path"
            : ""));

    return activeAfter > 0;
}

void MainComponent::drainCallbackAuditRing()
{
    // Message thread. Pops are discarded by design; every record was already
    // folded into the accumulator on the audio thread.
    CallbackAuditRecord drained;
    while (callbackAuditRing_.tryPop (drained)) {}
}

void MainComponent::inputWatchdogTick()
{
   #if JUCE_ANDROID
    // Evidence for device ANRs: this heartbeat stops if JUCE's GUI thread
    // becomes blocked. Never run the Windows device-reopen watchdog or
    // sandbox maintenance on Android.
    __android_log_print(ANDROID_LOG_INFO, "APEX_ANDROID_BOOT",
                        "UI heartbeat inputs=%d audioCallbacks=%lld",
                        cachedEnabledAudioInputChannels_.load(std::memory_order_acquire),
                        static_cast<long long>(audioCallbackTickCounter_.load(std::memory_order_relaxed)));
    return;
   #endif
    // ── Callback audit: drain and report from message thread (5-second interval) ──
    if (callbackAuditEnabled_)
    {
        const int64_t now = juce::Time::getHighResolutionTicks();
        const double ticksPerSecond = static_cast<double> (juce::Time::getHighResolutionTicksPerSecond());
        const double elapsed = static_cast<double> (now - callbackAuditLastDrainTicks_) / ticksPerSecond;

        if (elapsed >= 5.0 || callbackAuditLastDrainTicks_ == 0)
        {
            callbackAuditLastDrainTicks_ = now;

            CallbackAuditRecord drained;
            while (callbackAuditRing_.tryPop (drained)) {}

            auto snap = callbackAuditAccumulator_.snapshot (callbackAuditRing_.getOverflowCount());

            auto* dev = getOwnedDeviceManager().getCurrentAudioDevice();
            const double sampleRate = dev != nullptr ? dev->getCurrentSampleRate() : 0.0;
            const int blockSize = dev != nullptr ? dev->getCurrentBufferSizeSamples() : 0;
            const int xruns = deviceManager.getXRunCount();

            juce::Logger::writeToLog ("[APEX-CALLBACK-AUDIT] callbacks=" + juce::String (snap.callbacks)
                + " deadlineMisses=" + juce::String (snap.deadlineMisses)
                + " maxConsecutiveMisses=" + juce::String (snap.maximumConsecutiveMisses)
                + " ringOverflow=" + juce::String (snap.ringOverflows)
                + " engineOverruns=" + juce::String (snap.engineOverruns)
                + " lateDeliveries=" + juce::String (snap.lateDeliveries)
                + " p50=" + juce::String (snap.p50, 4)
                + " p95=" + juce::String (snap.p95, 4)
                + " p99=" + juce::String (snap.p99, 4)
                + " p99.9=" + juce::String (snap.p999, 4)
                + " p99.99=" + juce::String (snap.p9999, 4)
                + " max=" + juce::String (snap.maximum, 4)
                + " intervalMax=" + juce::String (snap.intervalMaximum, 4)
                + " cpu=" + juce::String (deviceManager.getCpuUsage() * 100.0, 1) + "%"
                + " xruns=" + juce::String (xruns)
                + " sampleRate=" + juce::String (sampleRate, 1)
                + " blockSize=" + juce::String (blockSize)
                + " streamGen=" + juce::String (callbackAuditStreamGeneration_));

            // Separate cumulative ApplicationCore-call totals; these may
            // include several prepared chunks per delivered device block.
            const auto shadow = appCore_.getPlaylistShadowTotals();
            juce::Logger::writeToLog("[APEX-PLAYLIST-SHADOW] scope=application_calls"
                + juce::String(" outer_blocked=") + juce::String((juce::int64)shadow.outerBlocked)
                + " known_legacy=" + juce::String((juce::int64)shadow.knownLegacy)
                + " incomplete=" + juce::String((juce::int64)shadow.incomplete)
                + " candidate=" + juce::String((juce::int64)shadow.candidate)
                + " production_enabled=0");

            // Slowest-callback forensics: which stage consumed the time and
            // in what session context (transport/tracks/graph generation).
            if (snap.maxRecord.durationTicks > 0)
            {
                static const char* stageNames[kCallbackAuditStageCount] =
                    { "input", "rec", "click", "monTrim", "engine", "master", "clickSum", "ctrlRoom" };
                juce::String stages;
                for (size_t s = 0; s < (size_t) kCallbackAuditStageCount; ++s)
                {
                    const double ms = 1000.0 * (double) snap.maxRecord.stageTicks[s] / ticksPerSecond;
                    stages += stageNames[s];
                    stages += "=" + juce::String (ms, 3) + "ms";
                    if (s + 1 < (size_t) kCallbackAuditStageCount) stages += " ";
                }
                juce::Logger::writeToLog ("[APEX-CALLBACK-AUDIT-MAX] seq=" + juce::String ((juce::int64) snap.maxRecord.sequence)
                    + " total=" + juce::String (1000.0 * (double) snap.maxRecord.durationTicks / ticksPerSecond, 3) + "ms"
                    + " interval=" + juce::String (1000.0 * (double) snap.maxRecord.intervalTicks / ticksPerSecond, 3) + "ms"
                    + " n=" + juce::String ((int) snap.maxRecord.numSamples)
                    + " flags=" + juce::String ((int) snap.maxRecord.flags)
                    + " tracks=" + juce::String ((int) snap.maxRecord.contextTrackCount)
                    + " graphV=" + juce::String ((juce::int64) snap.maxRecord.contextGraphVersion)
                    + " stages=[" + stages + "]");
            }

            if (callbackAuditOutputPath_.isNotEmpty())
            {
                juce::DynamicObject::Ptr root = new juce::DynamicObject();
                root->setProperty ("callbacks", static_cast<juce::int64> (snap.callbacks));
                root->setProperty ("deadlineMisses", static_cast<juce::int64> (snap.deadlineMisses));
                root->setProperty ("maximumConsecutiveMisses", static_cast<juce::int64> (snap.maximumConsecutiveMisses));
                root->setProperty ("ringOverflows", static_cast<juce::int64> (snap.ringOverflows));
                root->setProperty ("p50", snap.p50);
                root->setProperty ("p95", snap.p95);
                root->setProperty ("p99", snap.p99);
                root->setProperty ("p999", snap.p999);
                root->setProperty ("p9999", snap.p9999);
                root->setProperty ("maximum", snap.maximum);
                root->setProperty ("intervalMaximum", snap.intervalMaximum);
                root->setProperty ("engineOverruns", static_cast<juce::int64> (snap.engineOverruns));
                root->setProperty ("lateDeliveries", static_cast<juce::int64> (snap.lateDeliveries));
                if (snap.maxRecord.durationTicks > 0)
                {
                    juce::DynamicObject::Ptr maxObj = new juce::DynamicObject();
                    maxObj->setProperty ("sequence", static_cast<juce::int64> (snap.maxRecord.sequence));
                    maxObj->setProperty ("durationTicks", static_cast<juce::int64> (snap.maxRecord.durationTicks));
                    maxObj->setProperty ("intervalTicks", static_cast<juce::int64> (snap.maxRecord.intervalTicks));
                    maxObj->setProperty ("numSamples", static_cast<juce::int64> (snap.maxRecord.numSamples));
                    maxObj->setProperty ("flags", static_cast<juce::int64> (snap.maxRecord.flags));
                    maxObj->setProperty ("trackCount", static_cast<juce::int64> (snap.maxRecord.contextTrackCount));
                    maxObj->setProperty ("graphVersion", static_cast<juce::int64> (snap.maxRecord.contextGraphVersion));
                    juce::DynamicObject::Ptr stageObj = new juce::DynamicObject();
                    static const char* stageNames[kCallbackAuditStageCount] =
                        { "input", "recording", "click", "monitorTrim", "engine", "masterBus", "clickSum", "controlRoom" };
                    for (size_t s = 0; s < (size_t) kCallbackAuditStageCount; ++s)
                        stageObj->setProperty (stageNames[s], static_cast<juce::int64> (snap.maxRecord.stageTicks[s]));
                    maxObj->setProperty ("stageTicks", juce::var (stageObj.get()));
                    root->setProperty ("maxRecord", juce::var (maxObj.get()));
                }
                root->setProperty ("cpuPercent", deviceManager.getCpuUsage() * 100.0);
                root->setProperty ("xruns", xruns);
                root->setProperty ("sampleRate", sampleRate);
                root->setProperty ("blockSize", blockSize);
                root->setProperty ("streamGeneration", static_cast<juce::int64> (callbackAuditStreamGeneration_));
                // Message-thread hardware evidence: observed device identity
                // and diagnostic totals, not a production activation token.
                root->setProperty ("deviceType", getOwnedDeviceManager().getCurrentAudioDeviceType());
                root->setProperty ("deviceName", dev != nullptr ? dev->getName() : juce::String());
                root->setProperty ("deviceOpen", dev != nullptr && dev->isOpen());
                root->setProperty ("devicePlaying", dev != nullptr && dev->isPlaying());
                root->setProperty ("transportPlaying", appCore_.getTransport().isPlaying());
                root->setProperty ("transportRecording", appCore_.getTransport().isRecording());
                const auto nativeShadow = appCore_.getPlaylistNativeShadowTotals();
                root->setProperty ("nativeShadowCallbacks", static_cast<juce::int64>(nativeShadow.callbacks));
                root->setProperty ("nativeShadowIndependent", static_cast<juce::int64>(nativeShadow.independentCalls));
                root->setProperty ("nativeShadowStartups", static_cast<juce::int64>(nativeShadow.startupCalls));
                root->setProperty ("nativeShadowSamples", static_cast<juce::int64>(nativeShadow.startupSamples));
                root->setProperty ("productionEnabled", false);

                const auto jsonString = juce::JSON::toString (juce::var (root.get()), true);
                const auto file = juce::File (callbackAuditOutputPath_);
                file.getParentDirectory().createDirectory();
                const auto tempPath = callbackAuditOutputPath_ + ".tmp";
                juce::FileOutputStream ofs (tempPath);
                if (ofs.openedOk())
                {
                    ofs.writeText (jsonString, false, false, nullptr);
                    ofs.flush();
                    juce::File (tempPath).moveFileTo (callbackAuditOutputPath_);
                }
            }
        }
    }

    // Drain recording-transition counters (RT-safe counters → message-thread Logger).
    appCore_.drainRecGuardCounters();

    // C5: destroy plugins retired from non-message threads (never via callSync).
    DAW::PluginChainCore::drainRetiredPlugins();

    // Phase D: sandbox worker death/hang detection + bounded automatic restart
    // (control plane only; the audio thread only observes the existing gate).
    appCore_.serviceSandboxWorkers();

    // Never touch the device while the device panel owns it or while a take
    // is rolling - a device restart mid-take would destroy the recording.
    if (audioSuspendedForDevicePanel_)
        return;
    if (appCore_.getTransport().isRecording() || appCore_.getRecordingEngine().isRecording())
        return;

    auto* dev = getOwnedDeviceManager().getCurrentAudioDevice();
    if (dev == nullptr)
        return;

    // Topology-change reprepare (previously the flag was set in the realtime
    // callback but never consumed — I/O changes such as S/MUX mode or custom
    // I/O matrix edits were silently clamped until the next device restart).
    // Guarded identically to the watchdog below: never while the panel owns
    // the device or a take is rolling. Uses the proven repair path, which
    // forces a device restart so audioDeviceAboutToStart re-reads the true
    // channel topology and re-prepares the input buffers.
    if (needsInputBufferReprepare_.exchange(false, std::memory_order_acq_rel))
    {
        juce::Logger::writeToLog("[APEX-INPUT-FIX] input topology changed - forcing reprepare");
        ensureInputChannelsActive("topology-change");
        return;
    }

   #if JUCE_IOS
    // Core Audio and JUCE handle route changes and interruptions. Leave an
    // absent input alone instead of forcing desktop reopen attempts.
    return;
   #endif

    const int activeIn = dev->getActiveInputChannels().countNumberOfSetBits();

    if (activeIn > 0)
    {
        if (!inputWatchdogWasHealthy_)
            juce::Logger::writeToLog("[APEX-INPUT-WATCHDOG] input healthy: "
                + juce::String(activeIn) + " active channel(s) on " + dev->getName());
        inputWatchdogWasHealthy_ = true;
        inputWatchdogRepairAttempts_ = 0;
        return;
    }

    inputWatchdogWasHealthy_ = false;

    if (inputWatchdogRepairAttempts_ >= kMaxInputWatchdogRepairAttempts)
        return; // exhausted - preflight/record path will surface the warning

    ++inputWatchdogRepairAttempts_;
    juce::Logger::writeToLog("[APEX-INPUT-WATCHDOG] active inputs = 0 on " + dev->getName()
        + " - repair attempt " + juce::String(inputWatchdogRepairAttempts_)
        + "/" + juce::String(kMaxInputWatchdogRepairAttempts));

    if (ensureInputChannelsActive("watchdog"))
    {
        const int repaired = getEnabledAudioInputChannelCount();
        cachedEnabledAudioInputChannels_.store(repaired, std::memory_order_release);
        appCore_.setHardwareInputChannelCount(repaired);
        inputWatchdogRepairAttempts_ = 0;
        inputWatchdogWasHealthy_ = true;
        juce::Logger::writeToLog("[APEX-INPUT-WATCHDOG] repair OK - "
            + juce::String(repaired) + " input channel(s) active");
    }
}

void MainComponent::releaseResources()
{
    appCore_.releaseResources();
}

#if JUCE_ANDROID || JUCE_IOS
void MainComponent::refreshMobileInsets()
{
    if (lastMobileWorkspace_ != mobileSafeBounds()) resized();
}

void MainComponent::refreshWindowEdges(bool sidesOnly)
{
    auto* parent = getParentComponent();
    if (parent == nullptr) return;
    const auto strips = DAW::mobile::windowEdges(parent->getWidth(), parent->getHeight(),
        {getX(), getY(), getWidth(), getHeight()});
    const auto dirty = [parent](DAW::mobile::PanelBounds s)
    {
        if (s.width > 0 && s.height > 0) parent->repaint(s.x, s.y, s.width, s.height);
    };
    dirty(strips.left);
    dirty(strips.right);
    if (!sidesOnly) { dirty(strips.top); dirty(strips.bottom); }
}

// Called by the mobile shell in window coordinates. Use the same live lane
// geometry as the arranger, including zoom, expanded takes and vertical scroll.
// No image copies, clip traversal, polling or painting over interactive pixels.
void MainComponent::paintWindowEdges(juce::Graphics& g, int w, int h) const
{
    const auto strips = DAW::mobile::windowEdges(w, h, {getX(), getY(), getWidth(), getHeight()});
    const auto& c = DAW::Theme::getInstance().apex.color;
    const auto fill = [&g](DAW::mobile::PanelBounds s, juce::Colour colour)
    {
        if (s.width <= 0 || s.height <= 0) return;
        g.setColour(colour);
        g.fillRect(s.x, s.y, s.width, s.height);
    };
    const bool header = menuBar_ && !menuBar_->getBounds().isEmpty() && menuBar_->isVisible();
    fill(strips.top, header ? c.deepestB : c.deepestA);
    fill(strips.bottom, c.deepestA);
    for (const auto& side : {strips.left, strips.right})
    {
        if (side.width <= 0 || side.height <= 0) continue;
        const juce::Rectangle<int> edge(side.x, side.y, side.width, side.height);
        if (!g.clipRegionIntersects(edge)) continue;
        juce::Graphics::ScopedSaveState save(g);
        if (!g.reduceClipRegion(edge)) continue;
        g.fillAll(c.deepestA);
        const auto band = [&](int y, int height, juce::Colour colour)
        {
            fill({side.x, getY() + y, side.width, height}, colour);
        };
        if (header)
        {
            const int end = menuBar_->getBottom();
            band(0, end, c.deepestB);
            band(end - 1, 1, c.borderSoftB);
        }
        if (transportBar_ && transportBar_->isVisible() && transportBar_->getHeight() > 0)
        {
            const int top = getY() + transportBar_->getY();
            const int bottom = getY() + transportBar_->getBottom();
            if (::DAW::graphics::isLite())
            {
                g.setColour(c.deepestB);
            }
            else
            {
                g.setGradientFill(juce::ColourGradient(c.deepestB, 0.0f, (float)top,
                                                       c.deepestA, 0.0f, (float)bottom, false));
            }
            g.fillRect(side.x, top, side.width, bottom - top);
            if (transportBar_->getBottom() <= mobileSafeBounds().getBottom())
                band(transportBar_->getBottom() - 2, 2, c.borderSoftB);
        }
        if (!header || !timelineViewport_ || !timelineViewport_->isShowing() || !arrangement_) continue;
        const auto* core = arrangement_->getCore();
        if (!core) continue;
        const int top = getLocalPoint(timelineViewport_.get(), juce::Point<int>()).y;
        const int start = top + core->arrangementContentTop();
        const int end = top + timelineViewport_->getViewHeight();
        if (end <= start) continue;
        if (side.x == getRight())
        {
            const auto safe = mobileSafeBounds();
            const bool wide = DAW::mobile::workspace(safe.getWidth(), safe.getHeight(), false).wideDeck;
            const int ruler = DAW::mobile::arrangementRulerHeight(false, wide);
            band(start - ruler, ruler, c.panelA);
            band(start - 1, 1, c.borderSoftB);
        }
        if (!g.reduceClipRegion(side.x, getY() + start, side.width, end - start)) continue;
        const int scroll = timelineViewport_->getViewPositionY();
        const int count = juce::jmax(3, arrangement_->getNumLanes());
        int first = core->getLaneIndexForY(scroll + core->arrangementContentTop());
        if (first < 0) first = juce::jmax(0, core->getInlineExpandedLaneIndex());
        for (int i = first; i < count; ++i)
        {
            const int laneH = core->getPhysicalLaneHeight(i);
            if (laneH <= 0) continue;
            const int y = top + core->getLaneTopForIndex(i) - scroll;
            if (y >= end) break;
            if (i % 2 == 0) band(y, laneH, c.panelA);
            band(y + laneH - 1, 1, c.borderSoftA);
        }
    }
}
#endif

void MainComponent::paint(juce::Graphics& g)
{
    auto& apex = DAW::Theme::getInstance().apex;

    // APEX signal-core base: the near-black creative space.
    g.fillAll(apex.color.deepestA);

   #if JUCE_ANDROID || JUCE_IOS
    // Continue the menu background up to the camera while all header
    // widgets and the readouts stay inside the usable width.
    if (menuBar_ && menuBar_->isVisible() && menuBar_->getX() > 0 && !menuBar_->getBounds().isEmpty())
    {
        g.setColour(apex.color.deepestB);
        g.fillRect(0, 0, menuBar_->getX(), menuBar_->getBottom());
        g.setColour(apex.color.borderSoftB);
        g.fillRect(0, menuBar_->getBottom() - 1, menuBar_->getX(), 1);
    }
   #endif

    // ── Recovery banner (functional warning; amber semantics preserved) ──────
    if (recoveryBannerVisible_)
    {
        auto bannerBounds = juce::Rectangle<int>(0, kMenuH + kTransportH, getWidth(), 22);
        g.setColour(DAW::Theme::getInstance().colors.warning.darker(0.25f).withAlpha(0.90f));
        g.fillRect(bannerBounds);
        g.setColour(apex.color.textPrimary);
        g.setFont(juce::Font(12.0f, juce::Font::bold));
        g.drawText("  Recovered autosave - Save As recommended",
                   bannerBounds.reduced(4, 0),
                   juce::Justification::centredLeft, true);
    }

    // ── Autosave status text (bottom-right corner, subtle) ───────────────────
    if (autosaveStatusText_.isNotEmpty())
    {
        g.setColour(apex.color.textMuted);
        g.setFont(juce::Font(10.5f));
        g.drawText(autosaveStatusText_,
                   getLocalBounds().reduced(8, 4),
                   juce::Justification::bottomRight, true);
    }

    // Track list / timeline separator — magenta→violet signal hairline.
    // Starts below the top command/control zone (menu bar + transport).
    if (trackListWindow_ && trackListWindow_->isVisible() && trackListW_ > 0)
    {
        const int x = trackListWindow_->getRight();
        const float top = (float)(kMenuH + kTransportH);
        if (::DAW::graphics::isLite())
        {
            g.setColour(apex.color.borderSoftB);
        }
        else
        {
            g.setColour(apex.color.deepestB.withAlpha(0.9f));
            g.fillRect((float)x - 2.0f, top, 4.0f, (float)getHeight() - top);

            juce::ColourGradient sep(apex.color.magenta.withAlpha(0.60f), (float)x, top,
                                     apex.color.violet.withAlpha(0.45f),  (float)x, (float)getHeight(), false);
            g.setGradientFill(sep);
        }
        g.drawLine((float)x, top, (float)x, (float)getHeight(), 1.5f);
    }
}

void MainComponent::fitSettingsWindow()
{
    if (!settingsPanel_) return;
    if (!usesPhoneMixerPresentation())
    {
        settingsPanel_->setBounds(getLocalBounds().reduced(120, 70));
        return;
    }
    const auto safe = mobileSafeBounds();
    const auto panel = DAW::mobile::settingsWindow(safe.getWidth(), safe.getHeight());
    settingsPanel_->setBounds(safe.getX() + panel.x, panel.y, panel.width, panel.height);
}

void MainComponent::resized()
{
    const auto safeArea = mobileSafeBounds();
    if (usesPhoneMixerPresentation() && lastMobileWorkspace_ != safeArea)
    {
        lastMobileWorkspace_ = safeArea;
        // A fold can change the coordinate system without a rotation.
        if (mixerPanel_)
        {
            mixerWidthGesture_.cancel();
            mixerScrollGesture_.cancel();
        }
        offscreenRefreshCache_.active = false;
        if (lastMobileWorkspace_.isEmpty()) return;
    }
    const auto cardArea = safeArea.reduced(8);
    linkAudio_.setBounds(cardArea.withSizeKeepingCentre(juce::jmin(480,cardArea.getWidth()),juce::jmin(240,cardArea.getHeight())));
    instrumentalAnalysis_.setBounds(cardArea.withSizeKeepingCentre(juce::jmin(440,cardArea.getWidth()),juce::jmin(210,cardArea.getHeight())));
   #if JUCE_ANDROID || JUCE_IOS
    if (createSequenceWindow_)
        createSequenceWindow_->setBounds(localAreaToGlobal(cardArea));
   #endif
    if (songwriter_ && songwriter_->isVisible())
    {
        const auto safe = safeArea.reduced(8).withTrimmedTop(52).withTrimmedBottom(64);
        if (songwriter_->isPhoneBubble()) songwriter_->setBounds(songwriter_->getBounds().constrainedWithin(safeArea));
        else if (usesPhoneMixerPresentation() && !songwriter_->isMinimized()) songwriter_->setBounds(safeArea);
        else if (!safe.isEmpty()) songwriter_->setBounds(songwriter_->getBounds().constrainedWithin(safe));
    }
    // ── One authoritative inner content rectangle ─────────────────────────
    // The top-level window shell (see MainWindow in Main.cpp) insets this
    // component by the shell frame thickness, so every child — including the
    // timeline's scrollbars — stays fully inside the outer border. Major
    // sections are derived from this single rectangle by vertical division:
    //   1. APEX header (custom title bar: menus + window controls)
    //   2. TransportBar (top command/control zone)
    //   3. main workspace (track list + timeline; docked mixer at its bottom)
    // No section positions itself from unrelated magic constants.
    auto area = safeArea;

    if (scanDialog_)
        scanDialog_->setBounds(area);
    if (startupPanel_)
        startupPanel_->setBounds(safeArea);
    if (projectBrowser_)
        projectBrowser_->setBounds(safeArea);
    if (loadingOverlay_)
        loadingOverlay_->setBounds(getLocalBounds());

    if (quitSafetyDialog_)
        quitSafetyDialog_->setBounds(safeArea);

    // Desktop keeps its original layout. Mobile transport stays at
    // the bottom for thumb reach and leaves the Arrangement dominant.
    const bool phoneLayout = usesPhoneMixerPresentation();
    if (phoneLayout) fitPhoneAudioDevicePanel();
    if (phoneLayout && mixerWindow_ && trackList_ && mixerPanel_
        && wasPortraitMixer_ != portraitMixerLayout())
    {
        wasPortraitMixer_ = portraitMixerLayout();
        const bool open = inlineMixOpen_ || mixerWindow_->isVisible();
        setInlineMixOpen(wasPortraitMixer_ && open);
        if (!wasPortraitMixer_ && open)
        {
            mixerWindow_->restoreIfMinimized();
            mixerWindow_->setVisible(true);
            mixerWindow_->toFront(false);
        }
    }
    const bool maximizedMixer = mixerWindow_ && mixerWindow_->isVisible()
        && !mixerDocked_ && mixerWindow_->isMaximized();
    const auto workspace = DAW::mobile::workspace(safeArea.getWidth(), safeArea.getHeight(), maximizedMixer);
    const bool compactHeader = phoneLayout && workspace.portrait
        && safeArea.getHeight() >= 254 && safeArea.getWidth() >= 220
        && !DAW::BeatMakingFeaturePolicy::kPianoRollEnabled;
    const bool landscapeDeck = phoneLayout && workspace.wideDeck;
    // Let the frame occupy the camera-side extension, retaining the
    // complete usable width of the folded and expanded track controls.
    const int trackInset = landscapeDeck && !workspace.immersive ? safeArea.getX() : 0;
    if (arrangement_ && arrangement_->getCore())
        arrangement_->getCore()->setCompactPhoneHeader(compactHeader, landscapeDeck);
    const bool canFoldHeaders = phoneLayout && !inlineMixOpen_;
    const bool foldedHeaders = canFoldHeaders && phoneTrackHeadersFolded_;
    if (trackList_)
    {
        trackList_->setLeadingSafeInset(trackInset);
        trackList_->setCompactPhoneHeader(compactHeader, landscapeDeck);
        trackList_->setHeaderFolding(canFoldHeaders, foldedHeaders);
        if (transportBar_)
            transportBar_->setMixerPositionHost(trackList_->mixerPositionHost(inlineMixOpen_ && portraitMixerLayout()));
    }
    const bool immersiveMixer = phoneLayout ? workspace.immersive : maximizedMixer;
    if (mixerWindow_ && mixerPanel_ && !phoneLayout)
        mixerWindow_->setMobileRoutingVisualsEnabled(
            mixerPanel_->areCablesVisible() || mixerPanel_->isOffscreenForceVisible());
    if (mixerWindow_ && mixerWindow_->isEmbedded() != immersiveMixer)
        mixerWindow_->setEmbedded(immersiveMixer);
    auto menuRow = area.removeFromTop(phoneLayout ? 44 : kMenuH);
    if (phoneLayout) area = safeArea.withTrimmedTop(workspace.top);
    if (menuBar_)
        menuBar_->setBounds(immersiveMixer ? juce::Rectangle<int>() : menuRow);
    if (immersiveMixer) area = safeArea;

    if (transportBar_)
    {
        if (phoneLayout)
        {
            const auto& r = workspace.readouts;
            auto deck = area.removeFromBottom(workspace.transport);
            const bool premium = r.width > 0 && r.height > 0;
            const int leading = premium ? safeArea.getX() : 0;
            const int bottom = premium ? getHeight() - safeArea.getBottom() : 0;
            transportBar_->setPremiumPhoneHeader(*this,
                {r.x + leading, r.y, r.width, r.height}, landscapeDeck, immersiveMixer,
                leading, 0, bottom);
            transportBar_->setBounds(deck.withLeft(deck.getX() - leading)
                                         .withBottom(deck.getBottom() + bottom));
        }
        else
        {
            transportBar_->setPremiumPhoneHeader(*this, {}, false, immersiveMixer);
            transportBar_->setBounds(area.removeFromTop(kTransportH));
        }
    }

    if (inputTrimPanelManager_)
        inputTrimPanelManager_->setAvailableBounds(area.reduced(8));

    if (bubblegumTaskbar_)
        bubblegumTaskbar_->setBounds({});
    if (bubbleTaskbar_)
    {
        if (phoneLayout)
            bubbleTaskbar_->setPhoneWorkspace(*this, safeArea.withBottom(area.getBottom()));
        else
            bubbleTaskbar_->setBounds(getLocalBounds());
    }

    const auto bubbleSize = 54;
    const auto timelineBubbleSize = DAW::TimelineBubble::kBubbleSize;
    if (mixerBubble_)
    {
        // Always keep the bubble component covering the whole window so drag works.
        // MixerBubble draws the circle at its own internal bubbleX_/bubbleY_.
        // If we clamp its bounds to a tiny square, it cannot be moved outside it.
        mixerBubble_->setBounds(getLocalBounds());
        if (!mixerBubble_->wasDraggedByUser())
            mixerBubble_->resized();
    }
    if (timelineBubble_)
        timelineBubble_->setBounds(safeArea.getRight() - timelineBubbleSize - 86, safeArea.getBottom() - timelineBubbleSize - 76,
                                   timelineBubbleSize, timelineBubbleSize);
    if (markerBubble_)
        markerBubble_->setBounds(safeArea);
    if (bubblegumOrb_)
    {
        // "Sends" lives in the bottom touch transport. The desktop B orb
        // steals a 54x54 hit area from a narrow phone Arrangement.
        if (phoneLayout)
            bubblegumOrb_->setVisible(false);
        else
            bubblegumOrb_->setBounds(getWidth() - bubbleSize - 18,
                                     92, bubbleSize, bubbleSize);
    }
    if (masterBubble_)
        masterBubble_->setBounds(safeArea.getX() + 84, safeArea.getBottom() - bubbleSize - 76, bubbleSize, bubbleSize);

    // TrackLens peak bubble - top-right, only auto-position if not manually dragged
    {
        const int bw = DAW::SelectedTrackPeakBubbleComponent::preferredWidth();
        const int bh = DAW::SelectedTrackPeakBubbleComponent::preferredHeight();
        const int margin = 12;
        if (!peakBubble_.wasDraggedByUser())
            peakBubble_.setTopLeftPosition(getWidth() - bw - margin,
                                           kMenuH + kTransportH + margin);
    }

    auto content = area;
    if (mixerDocked_ && mixerPanel_ && mixerViewport_.isVisible())
    {
       #if JUCE_ANDROID
        // Device-independent responsive split: reserve timeline working
        // space while exposing real faders. Do not reserve ANY mixer height
        // after View > Mixer hides it.
        const int visibleMixerHeight = juce::jmin(
            juce::jmax(0, content.getHeight() - 120),
            juce::jmax(180, juce::roundToInt(content.getHeight() * 0.46)));
       #else
        const int visibleMixerHeight = mixerH_;
       #endif
        auto mixerArea = content.removeFromBottom(visibleMixerHeight);
        if (monitorSection_)
            monitorSection_->setBounds(mixerArea.removeFromRight(DAW::MonitorSectionUI::kPreferredWidth));

        dockedCableFooter_ = mixerPanel_->areCablesVisible() ? 48 : 0;
        mixerArea.removeFromBottom(dockedCableFooter_);
        mixerViewport_.setBounds(mixerArea);
        // MixerPanel::rebuildStrips() owns the Master-aware content width.
        // Keep the PC chassis tip in the visible region above the scrollbar,
        // matching the floating Mixer's layout, even after a channel is added.
       #if JUCE_ANDROID || JUCE_IOS
        mixerPanel_->setSize(mixerPanel_->getWidth(), mixerArea.getHeight());
       #else
        mixerPanel_->setSize(mixerPanel_->getWidth(),
                             juce::jmax(1, mixerArea.getHeight() - mixerViewport_.getScrollBarThickness()));
       #endif
    }

    // Dedicated PLAYLISTS work area occupies real workspace height instead
    // of covering existing tracks in a floating modal-ish rectangle.
    juce::Rectangle<int> playlistDock;
    if (!inlineMixOpen_ && playlistPanel_ && playlistPanel_->isVisible()
        && playlistPanel_->getParentComponent() == this
        && timelineWindow_ && timelineWindow_->isVisible()
        && content.getHeight() >= 380)
    {
        const int desired = juce::jlimit(160, 460,
            juce::roundToInt((double)content.getHeight() * 0.45));
        const int dockHeight = juce::jmin(desired, content.getHeight() - 200);
        playlistDock = content.removeFromBottom(dockHeight);
    }

    if (trackListWindow_ && trackListWindow_->isVisible() && trackListW_ > 0
        && (inlineMixOpen_ || !trackListWindow_->isMaximized()))
    {
        // Scale mobile tracks against the active window, including tablet split views.
        // A tiny split-screen viewport still reserves a sliver for Arrangement.
        const int trackWidth = inlineMixOpen_
            ? juce::jmin(content.getWidth(), juce::jmax(160, juce::roundToInt(
                DAW::mobile::quickMixTrackWidth(content.getWidth()) * mixerWidthGesture_.portraitWidthScale())))
            : phoneLayout
            ? DAW::mobile::phoneTrackListWidth(trackListW_, content.getWidth(), foldedHeaders)
            : trackListW_;
        const auto tracks = content.removeFromLeft(trackWidth);
        trackListWindow_->setBounds(tracks.withLeft(tracks.getX() - trackInset));
    }

    if (timelineWindow_)
        timelineWindow_->setBounds(content);

    updateTimelineViewportContentBounds();

    if (mixerWindow_ && !mixerDocked_ && !portraitMixerLayout())
    {
        if (phoneLayout)
        {
            const auto fit = phoneMixerFit();
            if (fit.safe.width > 0 && fit.safe.height > 0)
            {
                mixerWindow_->setResizeLimitsArea({fit.safe.x, fit.safe.y, fit.safe.width, fit.safe.height});
                mixerWindow_->setMinimumSize(fit.minimumWidth, fit.minimumHeight);
                const auto current = mixerWindow_->getBounds();
                const DAW::mobile::PanelBounds currentBounds{
                    current.getX(), current.getY(),
                    current.getWidth(), current.getHeight() };
                if (immersiveMixer)
                    mixerWindow_->setBounds(area);
                else if (!mixerWindowPlaced_)
                    setDefaultMixerWindowBounds();
                else if (mixerWindow_->isMaximized())
                    mixerWindow_->setBounds(fit.safe.x, fit.safe.y, fit.safe.width, fit.safe.height);
                else if (!mixerWindow_->isMinimized())
                {
                    auto next = mobileMixerPlacement_.resolve(fit, currentBounds);
                    if (mixerWindow_->followsContentWidth())
                    {
                        next.width = fit.window.width;
                        next = DAW::mobile::constrainFloatingMixerPlacement(fit, next);
                    }
                    mixerWindow_->setBounds(next.x, next.y, next.width, next.height);
                }
            }
        }
        else if (immersiveMixer)
            mixerWindow_->setBounds(area);
        else if (!mixerWindowPlaced_)
            setDefaultMixerWindowBounds();
        else if (mixerPanel_ && mixerWindow_->followsContentWidth())
        {
            const int margin = juce::jlimit(0, 40, (getWidth() - DAW::FloatingWindowBase::kMinW) / 2);
            mixerWindow_->fitToChannels(mixerPanel_->getDefaultVisibleContentWidth(), margin, getWidth() - margin * 2);
        }
    }

    if (playlistPanel_ && playlistPanel_->getParentComponent() == this)
    {
        if (inlineMixOpen_)
            playlistPanel_->setBounds({});
        else if (!playlistDock.isEmpty())
        {
            // In the normal left-TrackList arrangement, take labels occupy
            // 161px of its space; the take waveform plot starts exactly at
            // the native arranger's x=0 in screen coordinates.
            const int left = trackListWindow_ && trackListWindow_->isVisible()
                && trackListW_ >= 161 && !trackListWindow_->isMaximized()
                    ? juce::jmax(safeArea.getX(), content.getX() - 161)
                    : playlistDock.getX();
            playlistPanel_->setBounds(left, playlistDock.getY(),
                                      juce::jmax(0, playlistDock.getRight() - left),
                                      playlistDock.getHeight());
        }
        else
        {
            // Keep access on exceptionally short windows without corrupting
            // existing timeline layout or taking negative viewport height.
            const int pw = juce::jmin(920, juce::jmax(430, safeArea.getWidth() - 70));
            const int ph = juce::jmin(560, juce::jmax(240, safeArea.getHeight() - 150));
            if (phoneLayout)
                playlistPanel_->setBounds(area.withSizeKeepingCentre(juce::jmin(pw, area.getWidth()),
                                                                     juce::jmin(ph, area.getHeight())));
            else
                playlistPanel_->setBounds(juce::jmax(0, (getWidth() - pw) / 2),
                                          kMenuH + kTransportH + 18, pw, ph);
        }
        syncPlaylistTimeline();
    }

    // After rotation, an open Clip Properties/clip FX dialog must not keep
    // stale landscape/portrait bounds over the persistent phone Transport.
    if (phoneLayout && clipPropertiesWindow_ && clipPropertiesWindow_->isVisible())
    {
        const auto fit = phoneClipFit();
        if (fit.window.width > 0 && fit.window.height > 0)
        {
            const auto current = clipPropertiesWindow_->getBounds();
            if (!DAW::mobile::phoneClipPropertiesFits(
                    fit, { current.getX(), current.getY(),
                           current.getWidth(), current.getHeight() }))
                clipPropertiesWindow_->setBounds(
                    fit.window.x, fit.window.y, fit.window.width, fit.window.height);
        }
    }

    if (pianoRollWindow_ && pianoRollWindow_->getBounds().isEmpty())
        pianoRollWindow_->setBounds(getLocalBounds().reduced(90, 70));

    updateSlimeAttachedPosition();
    if (pluginBrowser_)
        pluginBrowser_->setPhonePresentation(phoneLayout);
    if (browserChrome_)
        browserChrome_->setPhonePresentation(phoneLayout);
    if (browserChrome_ && browserChrome_->isVisible()
        && (phoneLayout || !browserChrome_->isMaximized()))
    {
        if (phoneLayout)
        {
            // FX Browser must not use desktop's fixed width or top Transport
            // offset on phones. Leave the persistent bottom Transport clear
            // through portrait/landscape and split-window resize.
            const auto current = browserChrome_->getBounds();
            const auto bounds = DAW::mobile::fitPhonePluginBrowserPlacement(
                safeArea.getWidth(), getHeight(), phoneChromeBottom(), getHeight() - area.getBottom(),
                { current.getX() - safeArea.getX(), current.getY(), current.getWidth(), current.getHeight() },
                browserChrome_->isMaximized());
            browserChrome_->setBounds(safeArea.getX() + bounds.x, bounds.y, bounds.width, bounds.height);
        }
        else
            browserChrome_->setBounds(24, kMenuH + kTransportH + 18,
                                     340, juce::jmin(560, getHeight() - 150));
    }

    if (settingsPanel_ && settingsPanel_->isVisible())
        fitSettingsWindow();


    cableOverlay_.setBounds(getLocalBounds());
    offscreenEndpoint_.setBounds(getLocalBounds());
    // Mobile routing visibility is derived from the user's preference and
    // the dedicated floating-mixer lane in refreshBubblegumOffscreenState().
   #if JUCE_DEBUG
    // Left of the custom title-bar window controls so the overlay never covers
    // the minimize / maximize / close buttons.
    fpsOverlay_.setBounds(getWidth() - 70 - 160, 6, 60, 20);
   #endif

   #if JUCE_ANDROID || JUCE_IOS
    if (phoneLayout && bubblegumPanel_)
    {
        // The Sends panel shares the same header/Transport reservations as
        // the floating Mixer and FX Browser, including after phone rotation.
        bubblegumPanel_->setPhoneSafeInsets(
            phoneChromeBottom(), phoneBottomReserve(), safeArea.getX());
        bubblegumPanel_->constrainPhonePanelToParent();
    }
   #endif

   #if JUCE_ANDROID || JUCE_IOS
    refreshWindowEdges(false);
   #endif
    refreshBubblegumOffscreenState();
}

void MainComponent::setDefaultMixerWindowBounds()
{
    if (!mixerWindow_ || !mixerPanel_)
        return;
    mixerWindow_->resetWidthFit();

   #if JUCE_ANDROID || JUCE_IOS
    if (usesPhoneMixerPresentation())
    {
        const auto fit = phoneMixerFit();
        if (fit.window.width <= 0 || fit.window.height <= 0)
            return;
        mobileMixerPlacement_.reset(fit);
        mixerWindow_->setMinimumSize(fit.minimumWidth, fit.minimumHeight);
        mixerWindow_->setBounds(fit.window.x, fit.window.y,
                                fit.window.width, fit.window.height);
        mixerWindowPlaced_ = true;
        if (phoneMixerSettings_ && phoneMixerSettings_->getBoolValue("landscapeFullscreen",
                false))
        {
            mixerWindow_->applySnapMode(DAW::FloatingWindowBase::SnapMode::Maximized);
            mixerWindow_->setBounds(fit.safe.x, fit.safe.y, fit.safe.width, fit.safe.height);
        }
        return;
    }
   #endif

    const int windowY = juce::jmax(kMenuH + kTransportH + 20,
                                   getHeight() - 380);

    const int margin = juce::jlimit(0,40,(getWidth()-DAW::FloatingWindowBase::kMinW)/2);
    const int width = mixerWindow_->fittedWidth(mixerPanel_->getDefaultVisibleContentWidth(),
        getWidth() > 0 ? getWidth() - margin * 2 : std::numeric_limits<int>::max());
    const int x = juce::jmax(margin,juce::jmin(80,getWidth()-width-margin));
    mixerWindow_->setBounds(x, windowY, width, 320);
    mixerWindowPlaced_ = true;
}

void MainComponent::syncPlaylistTimeline()
{
    if (!playlistPanel_ || !playlistPanel_->isVisible()
        || !timelineViewport_ || !arrangement_)
        return;
    const double pps = juce::jmax(1.0, arrangement_->getPixelsPerSecond());
    const double projectRate = juce::jmax(1.0, appCore_.getCurrentSampleRate());
    // The take editor lives IN the horizontally scrolled arrangement,
    // not in screen space. The viewport already scrolls its x=0 origin.
    // An additional first-visible-sample offset would double-scroll clips.
    juce::ignoreUnused(projectRate);
    playlistPanel_->followArrangementTimeline(0.0, pps);
}

void MainComponent::syncTimelineViewportPosition()
{
    if (!timelineViewport_ || !arrangement_ || arrangement_->isApplyingZoom())
        return;
    const auto origin = timelineViewport_->getViewPosition();
   #if JUCE_ANDROID || JUCE_IOS
    if (origin.y != arrangement_->getVerticalScrollOffset()) refreshWindowEdges(true);
   #endif
    arrangement_->setViewportScrollOffsets(origin.x, origin.y);
    if (trackList_)
        trackList_->setScrollOffset(origin.y);
}

void MainComponent::sizeTimelineContent(bool updateHeight)
{
    if (!arrangement_ || !timelineViewport_)
        return;
    const auto pps = arrangement_->getPixelsPerSecond();
    const int width = ArrangementEditor::TimelineZoomController::contentWidth(
        juce::jmax(30.0, lastTimelineContentLengthSeconds_), pps, timelineViewport_->getWidth());
    int height = arrangement_->getHeight();
    if (updateHeight)
    {
        int contentHeight = arrangement_->getCore() ? arrangement_->getCore()->arrangementContentTop() : 80;
        const int trackCount = juce::jmax(1, arrangement_->getNumLanes());
        for (int i = 0; i < trackCount; ++i)
            contentHeight += arrangement_->getLaneHeight(i);
        height = juce::jmax(juce::jmax(1, timelineViewport_->getHeight()) + 1, contentHeight);
    }
    arrangement_->setSize(width, height);
}

void MainComponent::updateTimelineViewportContentBounds()
{
    if (!arrangement_)
        return;

    DAW::SamplePosition lastClipEnd = 0;
    double projectLengthSeconds = 30.0;
    // Use the same timebase as the clips, including before audio starts.
    const auto sampleRate = arrangement_->getEngineSampleRate();
    for (auto* clip : appCore_.getClipManager().getAllClips())
    {
        if (clip == nullptr)
            continue;

        lastClipEnd = juce::jmax(lastClipEnd, clip->getEndPosition());
        const double clipEndSeconds = (double)clip->getEndPosition() / sampleRate;
        projectLengthSeconds = juce::jmax(projectLengthSeconds, clipEndSeconds + 2.0);
    }

    if (transportBar_) transportBar_->arrangementEnd = lastClipEnd;

    // The timeline must never clamp at the last clip: the playhead and the
    // loop-region end also deserve scroll room, otherwise scrubbing/looping
    // past the material hits a hard scrollbar limit.
    const double playheadSeconds =
        (double) appCore_.getTransport().getPosition() / sampleRate;
    const auto loopRange = appCore_.getTransport().getLoopRange();
    projectLengthSeconds = juce::jmax(projectLengthSeconds,
        (double) loopRange.second / sampleRate + 2.0);
    // Pass only clip/loop extent to the phone runway policy. Including
    // playhead+2s first would defeat its near-end threshold on every tick.
    if (usesPhoneMixerPresentation())
        projectLengthSeconds = DAW::mobile::timelinePhonePlaybackExtentSeconds(
            projectLengthSeconds, playheadSeconds);
    else
        projectLengthSeconds = juce::jmax(projectLengthSeconds, playheadSeconds + 2.0);
    lastTimelineContentLengthSeconds_ = projectLengthSeconds;

    sizeTimelineContent();
    syncTimelineViewportPosition();
    syncPlaylistTimeline();
}

void MainComponent::positionChanged(DAW::SamplePosition newPosition)
{
    // The phone starts with a ten-minute virtual timeline instead of the
    // old 30-second "page". Grow once with two minutes of warning so a long
    // live recording never encounters the end of the scrollable Viewport.
    // Do this on the message thread, not in the audio callback.
    if (!arrangement_)
        return;
    const double sampleRate = arrangement_->getEngineSampleRate();
    const double playheadSeconds = (double) newPosition / sampleRate;
    // Do not repeat an expensive viewport resize at 60 Hz if the transport
    // reports an invalid/out-of-range position during route or project restore.
    if (!std::isfinite(playheadSeconds) || playheadSeconds < 0.0 || playheadSeconds > 86400.0)
        return;
    const double warning = usesPhoneMixerPresentation()
        ? DAW::mobile::kTimelinePhoneGrowthWarningSeconds : 2.0;
    if (playheadSeconds + warning > lastTimelineContentLengthSeconds_)
        updateTimelineViewportContentBounds();
}


void MainComponent::transportStateChanged()
{
    if (mixerPanel_ != nullptr)
    {
        auto& transport = appCore_.getTransport();
        mixerPanel_->setTransportActive(transport.isPlaying() || transport.isRecording());
    }
}

void MainComponent::mouseDown(const juce::MouseEvent&)
{
    grabKeyboardFocus();
}

void MainComponent::mouseDrag(const juce::MouseEvent&)
{
}

void MainComponent::mouseMove(const juce::MouseEvent&)
{
}

void MainComponent::dismissQuitDialog()
{
    quitSafetyDialogOpen_ = false;
   #if JUCE_IOS
    quitSafetyDialog_->exitModalState(0);
   #endif
    if (quitSafetyDialog_) quitSafetyDialog_->setVisible(false);
    repaint();
}

bool MainComponent::canCloseCurrentProject()
{
    if (appCore_.getTransport().isRecording() || appCore_.getRecordingEngine().isRecording()
        || activeExportLifecycleGeneration_ != 0 || projectDocumentBusy_
        || (loadingOverlay_ && loadingOverlay_->hasActiveLoad())
        || (arrangement_ && arrangement_->hasPendingAudioImport()))
    {
        DAW::UI::ApexMessageDialog::show(*this, "Project still in use",
            "Finish recording, importing or exporting before closing the project.");
        return false;
    }
    return true;
}

#if JUCE_IOS
void MainComponent::queueConfirmedIOSExit(bool discard)
{
    // On iOS JUCE quit() invokes the termination delegate synchronously.
    // Leave the button/Files callback first so its owner can safely be destroyed.
    // Going through systemRequestedQuit here would ask the same question twice.
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this),
                                     session = projectSession_, discard]
    {
        if (!safe || safe->projectSession_ != session || safe->quitSafetyDialogOpen_
            || !safe->canCloseCurrentProject())
            return;
        auto& core = safe->appCore_;
        if (!discard && (core.getProjectManager().isDirty() || core.getAutosaveManager().isUserDirty()))
        {
            // An edit arrived between successful publication and this turn.
            safe->requestQuitFromWindowClose();
            return;
        }
        if (discard)
            core.getAutosaveManager().onProjectLoaded();
        juce::JUCEApplicationBase::quit();
    });
}
#endif

bool MainComponent::requestQuitFromWindowClose()
{
   #if JUCE_IOS
    // Explicit Project > Exit always asks, including after an autosave and
    // for a project with no dirty flag. Only the confirmation may quit.
    if (quitSafetyDialogOpen_ || !quitSafetyDialog_ || !canCloseCurrentProject())
        return false;
    quitSafetyDialogOpen_ = true;
    quitSafetyDialog_->setBounds(mobileSafeBounds());
    quitSafetyDialog_->enterModalState(true);
    quitSafetyDialog_->toFront(true);
   #else
    if (!appCore_.getProjectManager().isDirty())
        return true;

    quitSafetyDialogOpen_ = true;
    if (quitSafetyDialog_)
    {
        quitSafetyDialog_->setVisible(true);
        quitSafetyDialog_->toFront(true);
    }
   #endif
    return false;
}

bool MainComponent::keyPressed(const juce::KeyPress& key)
{
    if (!DAW::KeyBindingManager::focusAcceptsShortcuts(key)) return false;
    // Space is handled exclusively through KeyBindingManager -> ActionID::TransportPlayStop
    // to avoid double-firing (direct call + action dispatch in same keyPressed).

    // Quick Send mode: Delete removes the send from the source to the selected
    // track; Escape exits the mode. Both take priority over the generic
    // multi-selection delete/escape below.
    if (quickSendMode_.isActive())
    {
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            quickSendDeleteSend();
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            exitQuickSendMode();
            return true;
        }
    }

    // Delete: if multiple tracks selected, delete all selected (non-master)
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        const auto& selTracks = multiSelection_.getSelected(DAW::SelectionKind::Track);
        if (selTracks.size() > 1)
        {
            auto& tm = appCore_.getTrackManager();
            std::vector<juce::String> toDelete;
            for (const auto& t : selTracks)
                if (auto* track = tm.getTrack(t.trackId))
                    if (!track->isMaster())
                        toDelete.push_back(t.trackId);

            if (!toDelete.empty())
            {
                auto options = juce::MessageBoxOptions()
                    .withIconType(juce::MessageBoxIconType::WarningIcon)
                    .withTitle("Delete Selected Tracks")
                    .withMessage("Delete " + juce::String(toDelete.size()) + " selected tracks?")
                    .withButton("Delete")
                    .withButton("Cancel")
                    .withAssociatedComponent(this);

                juce::Component::SafePointer<MainComponent> safeThis(this);
                juce::AlertWindow::showAsync(options, [safeThis, toDelete, session = projectSession_](int result)
                {
                    if (result != 1 || !safeThis || safeThis->projectSession_ != session) return;
                    safeThis->deleteTracksAsOneTopologyTransaction(toDelete);
                });
                return true;
            }
        }
    }

    // Escape: clear multi-selection
    if (key == juce::KeyPress::escapeKey)
    {
        if (multiSelection_.count(DAW::SelectionKind::Track) > 1 ||
            multiSelection_.count(DAW::SelectionKind::Clip) > 0 ||
            multiSelection_.count(DAW::SelectionKind::PluginSlot) > 0)
        {
            auto primaryTrack = multiSelection_.getPrimaryTarget(DAW::SelectionKind::Track);
            multiSelection_.clear();
            if (primaryTrack.isValid())
                multiSelection_.selectSingle(primaryTrack);
            syncTrackSelectionVisuals();
            return true;
        }
    }

    // Arrow navigation / Arrange zoom are handled by the KeyListener
    // (keyPressed(key, component)) so they run BEFORE any focused scrollbar
    // consumes the arrows.
    return DAW::KeyBindingManager::getInstance().handleKeyPress(key);
}

bool MainComponent::keyPressed(const juce::KeyPress& key, juce::Component*)
{
    using K = juce::KeyPress;
    const int code = key.getKeyCode();
    if (code != K::leftKey && code != K::rightKey && code != K::upKey && code != K::downKey)
        return false;
    const bool inMixer = isMixerOpen() && hasMixerKeyboardFocus();
    return DAW::KeyBindingManager::getInstance().handleKeyPress(key, inMixer ? "mixer" : "global");
}

bool MainComponent::hasMixerKeyboardFocus() const
{
    auto* fc = juce::Component::getCurrentlyFocusedComponent();
    if (fc == nullptr)
        return false;
    if (fc == this)
        return true;
    if (mixerDocked_)
        return mixerViewport_.isParentOf(fc);
    if (mixerWindow_ != nullptr && mixerWindow_->isParentOf(fc))
        return true;
    // The Bubblegum send panel participates in the mixer workflow.
    if (bubblegumPanel_ != nullptr && bubblegumPanel_->isParentOf(fc))
        return true;
    return false;
}

void MainComponent::applyTimelineZoom(bool isVertical, bool zoomIn)
{
    if (arrangement_ && timelineViewport_)
        arrangement_->zoomStep(isVertical, zoomIn);
}

void MainComponent::parentHierarchyChanged()
{
   #if JUCE_ANDROID || JUCE_IOS
    // The boot handoff sizes the unmounted DAW before it has a parent.
    // Reapply the internal insets even when attaching preserves that size.
    if (getParentComponent() != nullptr && mobileSafeBounds() != lastMobileWorkspace_)
    {
        resized();
        return;
    }
   #endif
    refreshBubblegumOffscreenState();
}

void MainComponent::visibilityChanged()
{
    refreshBubblegumOffscreenState();

    // Fire recovery prompt exactly once, after the component is on-screen
    if (isVisible() && !recoveryPromptFired_)
    {
        recoveryPromptFired_ = true;
        juce::Component::SafePointer<MainComponent> safeThis(this);
        juce::MessageManager::callAsync([safeThis]()
        {
            if (auto* self = safeThis.getComponent())
            {
                self->appCore_.checkAndShowRecoveryPromptIfNeeded(self);

                if (self->appCore_.isRecoveredProject())
                {
                    self->recoveryBannerVisible_ = true;
                    self->repaint();
                }
            }
        });
    }
}

void MainComponent::undoHistoryChanged()
{
    // Every push/undo/redo mutates project state - keep dirty tracking and
    // autosave in sync exactly like manual edits do (pro-DAW behavior:
    // undoing back past the save point still counts as "modified").
    // clearHistory() also lands here with both stacks empty (project load) -
    // that must NOT dirty the freshly loaded project.
    auto& cm = DAW::CommandManager::getInstance();
    if (cm.canUndo() || cm.canRedo())
        appCore_.markProjectDirty("undo_history");

    // Live-update the menu bar's Undo/Redo labels + enabled states and the
    // toolbar arrow buttons.
    if (menuBar_)
        menuBar_->repaint();

    if (historyPanel_)
        historyPanel_->repaint();
}

void MainComponent::startPluginScanIfNeeded()
{
    if (scanStarted_ || scanDialog_ == nullptr)
        return;

   #if JUCE_IOS && JUCE_PLUGINHOST_AU
    // Refresh only component metadata. Open extensions on demand.
    appCore_.getPluginScanner().refreshIOSAudioUnits();
    if (pluginBrowser_) pluginBrowser_->refresh();
   #endif

    // Startup is a navigation decision, NOT a plugin-scan completion event.
    // Present the existing New/Open/Recent/Rescan page on every normal launch,
    // including an empty or damaged plugin cache and a slow/hung third-party scan.
    if (startupPanel_ && startupPanelMayBeShown_)
    {
        startupPanel_->setProjectName("APEX");
        startupPanel_->setPluginInfo(
            appCore_.getPluginScanner().getKnownPlugins().getNumTypes(),
            appCore_.getPluginScanner().getFailureStore().getCount());
        startupPanel_->addRecentFile(appCore_.getProjectManager().getProjectFile());
        startupPanel_->setBounds(mobileSafeBounds());
        startupPanel_->setVisible(true);
        startupPanel_->toFront(false);
    }

    scanStarted_ = true;
   #if JUCE_ANDROID
    // Built-in effects are already registered. First launch must not schedule
    // desktop VST3 discovery on the mobile message thread.
    juce::Logger::writeToLog("[APEX-ANDROID-BOOT] bypass desktop auto plugin scan");
    return;
   #elif JUCE_IOS
    juce::Logger::writeToLog("[APEX-IOS-BOOT] bypass desktop auto plugin scan");
    return;
   #endif
    auto& scanner = appCore_.getPluginScanner();
    const bool hasCachedPlugins = scanner.getCache().getCount() > 0
        || scanner.getKnownPlugins().getNumTypes() > 0;
    if (hasCachedPlugins)
        return; // Persisted registry is ready; manual Rescan stays available.

    appendMainStartupTrace("startPluginScanIfNeeded.page-presented");
    // Give JUCE an actual opportunity to draw New/Open/Recent before starting
    // the non-essential first-run VST discovery. The scan still runs normally,
    // remains fully available via Rescan, and never blocks the start page.
    // This is presentation deferral, NOT a fake splash/progress timer.
    juce::Component::SafePointer<MainComponent> safeForInitialScan(this);
    juce::Timer::callAfterDelay(250, [safeForInitialScan]
    {
        auto* self = safeForInitialScan.getComponent();
        if (self == nullptr || self->scanDialog_ == nullptr)
            return;
        auto& scanner = self->appCore_.getPluginScanner();
        if (scanner.isScanning()
            || scanner.getCache().getCount() > 0
            || scanner.getKnownPlugins().getNumTypes() > 0)
            return; // A user-triggered Rescan or restored cache won the race.
        appendMainStartupTrace("startPluginScanIfNeeded.begin");
        self->scanDialog_->startScan(false, false);
        appendMainStartupTrace("startPluginScanIfNeeded.after-startScan");
    });
}

#if JUCE_WINDOWS || (JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK)
bool MainComponent::prepareTimelineNavigationBenchmark(bool withClip, bool deepZoom, bool reference,
                                                       TimelineBenchmarkTransport mode, bool retainedViewport,
                                                       bool rulerReplay)
{
    // Benchmark mode only populates a disposable, empty session.
    if (!arrangement_ || !timelineViewport_ || !timelineWindow_ || !trackList_ || !trackListWindow_)
        return false;
    if (!appCore_.getProjectManager().getProjectFile().getFullPathName().isEmpty()
        || !appCore_.getClipManager().getAllClips().isEmpty())
        return false;
    startupPanelMayBeShown_ = false;
    if (startupPanel_)
        startupPanel_->dismiss();
    if (mixerWindow_)
        mixerWindow_->setVisible(false);
    timelineWindow_->setVisible(true);
   #if JUCE_WINDOWS
    timelineWindow_->setBufferedToImage(reference);
    trackListWindow_->setBufferedToImage(reference);
    juce::ignoreUnused(retainedViewport);
   #elif JUCE_ANDROID
    arrangement_->getCore()->setViewportPaintCacheEnabled(retainedViewport);
   #endif
    trackList_->setDirectHeightZoomPaintForBenchmark(!reference);

   #if JUCE_WINDOWS
    if (mode == TimelineBenchmarkTransport::Playing)
    {
        // Feed the shared engine from the replay's buffer clock. Windows CI
        // can have no output endpoint. Remove hardware callbacks first.
        inputWatchdog_.stopTimer();
        shutdownAudio();
        cachedEnabledAudioInputChannels_.store(0, std::memory_order_release);
        prepareToPlay(timelineBenchmarkBlockSize, timelineBenchmarkSampleRate);
        arrangement_->setEngineSampleRate(timelineBenchmarkSampleRate);
    }
   #endif

    auto& tracks = appCore_.getTrackManager();
    while (tracks.getNumTracks() < 12)
        if (tracks.createTrack("UI benchmark lane") == nullptr)
            break;

    if (withClip)
    {
        const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("apex-ui-benchmark", ".wav");
        auto output = file.createOutputStream();
        juce::WavAudioFormat format;
        const double sr = arrangement_ ? arrangement_->getEngineSampleRate() : 44100.0;
        std::unique_ptr<juce::AudioFormatWriter> writer(output == nullptr ? nullptr
            : format.createWriterFor(output.release(), sr, 1, 16, {}, 0));
        if (writer != nullptr)
        {
            juce::AudioBuffer<float> block(1, 4096);
            const int length = (int)(sr * 24.0);
            bool written = true;
            for (int start = 0; start < length && written; start += block.getNumSamples())
            {
                const int count = juce::jmin(block.getNumSamples(), length - start);
                for (int i = 0; i < count; ++i)
                {
                    const double t = (start + i) / sr;
                    block.setSample(0, i, (float)(0.7 * std::sin(t * 1382.30076758)
                        * (0.2 + 0.8 * std::abs(std::sin(t * 2.3)))));
                }
                written = writer->writeFromAudioSampleBuffer(block, 0, count);
            }
            writer.reset();
            if (written)
            {
                juce::Array<juce::File> files;
                files.add(file);
                // The REC navigation replay deliberately starts near 29s
                // to cross the old bar-15/30s scroll limit. Keep a *regular*
                // WAV clip visible in that region on a separate, unarmed
                // track so the benchmark can independently assert that both
                // imported waveforms and the LIVE recording waveform paint
                // throughout the pan. Previously the reference WAV ended
                // at 24s, so the generic waveform assertion failed despite
                // successful live-take drawing.
                auto* track = mode == TimelineBenchmarkTransport::Recording
                    && tracks.getNumTracks() > 1 ? tracks.getTrack(1)
                    : (tracks.getNumTracks() > 0 ? tracks.getTrack(0)
                                                : tracks.createTrack("UI benchmark"));
                const DAW::SamplePosition insertAt = mode == TimelineBenchmarkTransport::Recording
                    ? static_cast<DAW::SamplePosition>(sr * 28.0) : 0;
                if (track != nullptr)
                    DAW::CommandManager::getInstance().execute(
                        std::make_unique<DAW::ImportAudioFilesCommand>(tracks,
                            appCore_.getClipManager(), appCore_.getAudioFileManager(),
                            std::move(files), track->getID(), insertAt, sr));
            }
        }
    }
    resized();
    updateTimelineViewportContentBounds();
    if (deepZoom && arrangement_)
        arrangement_->getCore()->zoomTo({ 9'000.0, 240.0 }, {});
    if (rulerReplay)
    {
        // At 120 BPM this puts bar 34 at the left and bar 37 at the
        // right, idling at the same ruler scale in both A/B runs.
        auto* core = arrangement_->getCore();
        const auto width = static_cast<double>(timelineViewport_->getViewWidth());
        const auto pps = width / (2.0 * 3.68);
        core->zoomTo({ pps, static_cast<double>(core->getZoom().getTrackHeightPx()) }, {});
        timelineViewport_->setViewPosition(juce::roundToInt(66.0 * pps) - 4, 0);
        syncTimelineViewportPosition();
    }
    TimelinePaintMetrics::reset();
    TimelinePaintMetrics::active.store(true, std::memory_order_relaxed);
    if (mode == TimelineBenchmarkTransport::Recording)
    {
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("apex-ui-recording", {});
        auto* track = tracks.getTrack(0);
        if (track == nullptr || !dir.createDirectory().wasOk())
            return false;
        appCore_.getRecordingEngine().setProjectDirectory(dir);
        track->setInputSource(0, true);
        track->setArmed(true);

        // Regression for a real user report: at 120 BPM the ruler reaches
        // bar 15 (~28 seconds), then Android used to clamp horizontal pan
        // during REC until Stop finalized the audio clip. Start the
        // disposable emulator take at 29s and pan past the old 30s edge.
        // Keep the *initial viewport* half a second behind the take start:
        // at 29.0s the 1.5s warm-up can put all newly grown recording
        // columns to the left of the viewport after a pan, making a visible-
        // waveform assertion nondeterministic despite uninterrupted audio.
        // Starting at 28.5s still crosses the old limit during the gesture
        // while keeping newly recorded columns in the visible viewport.
        // Do NOT seek or change any real user session outside benchmark mode.
        arrangement_->seekToSeconds(29.0);
        timelineViewport_->setViewPosition(
            juce::roundToInt(28.5 * arrangement_->getPixelsPerSecond()), 0);
        syncTimelineViewportPosition();
    }
    repaint();
    return !withClip || !appCore_.getClipManager().getAllClips().isEmpty();
}

bool MainComponent::startTimelineNavigationBenchmarkTransport(TimelineBenchmarkTransport mode)
{
    auto& transport = appCore_.getTransport();
    if (mode == TimelineBenchmarkTransport::Recording)
    {
        transport.record();
        return appCore_.getRecordingEngine().isActivelyRecording();
    }
    if (mode == TimelineBenchmarkTransport::Playing)
        transport.play();
    return true;
}

juce::var MainComponent::timelineNavigationBenchmarkState(bool finishPhase)
{
    auto* state = new juce::DynamicObject();
    state->setProperty("scrollX", timelineViewport_ ? timelineViewport_->getViewPositionX() : -1);
    state->setProperty("scrollY", timelineViewport_ ? timelineViewport_->getViewPositionY() : -1);
    state->setProperty("viewWidth", timelineViewport_ ? timelineViewport_->getViewWidth() : 0);
    state->setProperty("timelineContentSeconds", lastTimelineContentLengthSeconds_);
    state->setProperty("timelineContentWidth", arrangement_ ? arrangement_->getWidth() : 0);
    state->setProperty("pps", arrangement_ ? arrangement_->getPixelsPerSecond() : 0.0);
    state->setProperty("laneHeight", arrangement_ ? arrangement_->getCore()->getZoom().getTrackHeightPx() : 0);
    state->setProperty("tracksWindowBuffered",
        trackListWindow_ && trackListWindow_->getCachedComponentImage() != nullptr);
    state->setProperty("timelineWindowBuffered",
        timelineWindow_ && timelineWindow_->getCachedComponentImage() != nullptr);
    state->setProperty("directRowPaint", trackList_ && trackList_->isDirectHeightZoomPaintForBenchmark());
    if (const auto* firstRow = trackList_ ? trackList_->getRow(0) : nullptr)
        state->setProperty("trackHeaderHeight", firstRow->getHeight());
    state->setProperty("clips", appCore_.getClipManager().getAllClips().size());
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        state->setProperty("backend", peer->getAvailableRenderingEngines()[peer->getCurrentRenderingEngine()]);
   #elif JUCE_ANDROID && defined(APEX_ANDROID_GPU_ARRANGER) && APEX_ANDROID_GPU_ARRANGER
    const auto gpuFrames = androidGpuFrames_.rendered.load(std::memory_order_relaxed);
    state->setProperty("backend", androidGpuContext_.isAttached() && gpuFrames > 0 ? "OpenGL" : "software");
    state->setProperty("gpuFrames", gpuFrames);
   #else
    state->setProperty("backend", "software");
   #endif
    state->setProperty("rebuilds", static_cast<juce::int64>(TimelinePaintMetrics::arrangementRendererRebuilds.load()));
    state->setProperty("waveformRefreshes", static_cast<juce::int64>(TimelinePaintMetrics::waveformRefreshes.load()));
    state->setProperty("waveformPaints", static_cast<juce::int64>(TimelinePaintMetrics::waveformDrawCalls.load()));
    state->setProperty("waveformBatchedPaints", static_cast<juce::int64>(TimelinePaintMetrics::waveformBatchedPaints.load()));
    state->setProperty("waveformCachedDraws", static_cast<juce::int64>(TimelinePaintMetrics::waveformCachedDraws.load()));
    state->setProperty("graphicsQuality", DAW::graphics::name(DAW::graphics::quality()));
    state->setProperty("graphicsAuto", DAW::graphics::followsDevice);
    state->setProperty("waveformPeaksWalked", static_cast<juce::int64>(TimelinePaintMetrics::waveformPeaksWalked.load()));
    // A paint() entry alone does not prove that source peaks were ready or visible.
    // Export the actual visible audio-cache readiness for the Android runtime gauntlet.
    if (arrangement_ != nullptr)
    {
        const auto ready = arrangement_->getCore()->getVisibleWaveformReadinessForDiagnostics();
        state->setProperty("visibleAudioWaveforms", ready.visibleAudioRenderers);
        state->setProperty("readyAudioWaveforms", ready.ready);
    }
    state->setProperty("liveWaveformPaints", static_cast<juce::int64>(TimelinePaintMetrics::liveRecordingWaveformPaints.load()));
    state->setProperty("masterPreviewDirtyPixels", static_cast<juce::int64>(TimelinePaintMetrics::masterPreviewDirtyPixels.load()));
    state->setProperty("masterPreviewUpdateCalls", static_cast<juce::int64>(TimelinePaintMetrics::masterPreviewUpdateCalls.load()));
    state->setProperty("masterPreviewPaintCalls", static_cast<juce::int64>(TimelinePaintMetrics::masterPreviewPaintCalls.load()));
    state->setProperty("masterPreviewRepaintCalls", static_cast<juce::int64>(TimelinePaintMetrics::masterPreviewRepaintCalls.load()));
    state->setProperty("masterPreviewBinsDrawn", static_cast<juce::int64>(TimelinePaintMetrics::masterPreviewBinsDrawn.load()));
   #if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
    state->setProperty("masterPreviewSuppressedForBenchmark",
                       juce::isApexAndroidMasterPreviewBenchSuppressed());
   #endif
    state->setProperty("scrollClipChecks", static_cast<juce::int64>(TimelinePaintMetrics::arrangementScrollClipIterations.load()));
    state->setProperty("arrangerReusePixels", static_cast<juce::int64>(TimelinePaintMetrics::arrangerReusePixels.load()));
    state->setProperty("arrangerRasterPixels", static_cast<juce::int64>(TimelinePaintMetrics::arrangerRasterPixels.load()));
    state->setProperty("arrangerPreparedPixels", static_cast<juce::int64>(TimelinePaintMetrics::arrangerPreparedPixels.load()));
    state->setProperty("arrangerCacheCopyPixels", static_cast<juce::int64>(TimelinePaintMetrics::arrangerCacheCopyPixels.load()));
    state->setProperty("arrangerCacheRebases", static_cast<juce::int64>(TimelinePaintMetrics::arrangerCacheRebases.load()));
    state->setProperty("scrollEvents", static_cast<juce::int64>(TimelinePaintMetrics::arrangementScrollEvents.load()));
    auto& transport = appCore_.getTransport();
    state->setProperty("playing", transport.isPlaying());
    state->setProperty("recording", transport.isRecording());
    state->setProperty("playheadFrames", static_cast<juce::int64>(transport.getPosition()));
   #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
    state->setProperty("framePacing", juce::isApexAndroidFramePacingEnabled());
    state->setProperty("audioCallbacks", static_cast<juce::int64>(audioCallbackTickCounter_.load(std::memory_order_relaxed)));
    state->setProperty("audioXRuns", getOwnedDeviceManager().getXRunCount());
    #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK && defined(APEX_OBOE_TAKE_COUNTERS)
    // The legacy total combines endpoint errors and late JUCE slices. Read
    // each counter on the message thread without resetting take diagnostics.
    auto& manager = getOwnedDeviceManager();
    DAW::TakeDiagnostics::Snapshot audio;
    const auto generation = audioResourceReleaseState_.getGeneration();
    if (auto* device = manager.getCurrentAudioDevice();
        device != nullptr && audioResourceReleaseState_.canApplyPreparation(generation))
    {
        audio.device = generation;
        audio.stream = device->getTakeStreamGeneration();
        audio.rate = juce::roundToInt(device->getCurrentSampleRate());
        audio.block = device->getCurrentBufferSizeSamples();
        audio.queue = device->getOutputQueueSizeSamples();
        audio.cpu = manager.getCallbackOverruns();
        audio.hasInput = cachedEnabledAudioInputChannels_.load(std::memory_order_acquire) > 0;
        if (audio.hasInput)
        {
            audio.gaps = device->getLiveInputShortReads();
           #if defined(APEX_CAPTURE_RESERVE)
            audio.lost = device->getMissingInputFrames();
           #endif
        }
       #if defined(APEX_OBOE_NATIVE_BUDGET)
        audio.nativeFrames = device->getObservedCallbackFrames();
        audio.nativeCalls = device->getNativeCallbackCount();
        audio.nativeLate = device->getNativeOverruns();
       #endif
        // Endpoint counts come from a separate poll. A torn or uninitialised
        // poll is unavailable, even if one of its counts happened to be zero.
        audio.poll = device->getTakePollSequence();
        if (audio.hasInput) audio.input = device->getCaptureXRuns();
        audio.output = device->getPlaybackXRuns();
        if (audio.poll == 0 || (audio.poll & 1u) != 0 || device->getTakePollSequence() != audio.poll)
        {
            audio.poll = 0;
            audio.input = audio.output = -1;
        }
        if (!audio.valid() || device->getTakeStreamGeneration() != audio.stream
            || !audioResourceReleaseState_.canApplyPreparation(generation))
            audio = {};
    }
    state->setProperty("audioGeneration", static_cast<juce::int64>(audio.device));
    state->setProperty("audioStream", static_cast<juce::int64>(audio.stream));
    state->setProperty("audioPoll", static_cast<juce::int64>(audio.poll));
    state->setProperty("audioRate", audio.rate);
    state->setProperty("audioBlock", audio.block);
    state->setProperty("audioQueue", audio.queue);
    state->setProperty("callbackOverruns", audio.cpu);
    state->setProperty("nativeFrames", audio.nativeFrames);
    state->setProperty("nativeCalls", audio.nativeCalls);
    state->setProperty("nativeLate", audio.nativeLate);
    state->setProperty("captureXRuns", audio.input);
    state->setProperty("playbackXRuns", audio.output);
    state->setProperty("lostInputFrames", audio.lost);
    state->setProperty("inputGaps", audio.gaps);
    #endif
   #endif
    if (auto* track = appCore_.getTrackManager().getTrack(0))
    {
        auto& waveform = track->getLiveRecordWaveform();
        state->setProperty("recordedFrames", static_cast<juce::int64>(waveform.getRecordedSpan().length));
        state->setProperty("recordingInputAvailable", waveform.isInputAvailable());
    }
    state->setProperty("windowWidth", getWidth());
    state->setProperty("windowHeight", getHeight());
    state->setProperty("timelineWidth", arrangement_ ? arrangement_->getWidth() : 0);
    const auto addTiming = [&](const juce::Identifier& name, SampleRing& ring)
    {
        if (finishPhase)
        {
            const auto stats = ring.computePercentiles();
            auto* timing = new juce::DynamicObject();
            timing->setProperty("count", static_cast<int>(ring.size()));
            timing->setProperty("p50", stats.p50_ns / 1.0e6);
            timing->setProperty("p95", stats.p95_ns / 1.0e6);
            timing->setProperty("worst", static_cast<double>(stats.worst_ns) / 1.0e6);
            state->setProperty(name, juce::var(timing));
        }
        else
        {
            ring.reset();
        }
    };
    addTiming("zoomMs", TimelinePaintMetrics::viewportZoomDurationNs);
    addTiming("arrangerPaintMs", TimelinePaintMetrics::paintDurationNs);
    addTiming("arrangerOverlayMs", TimelinePaintMetrics::paintChildrenDurationNs);
    addTiming("waveformMs", TimelinePaintMetrics::waveformDurationNs);
    addTiming("masterPreviewUpdateMs", TimelinePaintMetrics::masterPreviewUpdateDurationNs);
    addTiming("masterPreviewPaintMs", TimelinePaintMetrics::masterPreviewPaintDurationNs);
    addTiming("clipNameMs", TimelinePaintMetrics::clipNameDurationNs);
    return juce::var(state);
}
#endif

#if JUCE_WINDOWS
void MainComponent::replayTimelineWheel(float horizontal, float vertical, juce::ModifierKeys modifiers)
{
    auto* core = arrangement_->getCore();
    const auto focusInView = timelineViewport_->getLocalBounds().getCentre();
    const auto focus = core->getLocalPoint(timelineViewport_.get(), focusInView).toFloat();
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(), focus,
        modifiers, 0.f, 0.f, 0.f, 0.f, 0.f, core, core, now, focus, now, 0, false);
    juce::MouseWheelDetails wheel {};
    wheel.deltaX = horizontal;
    wheel.deltaY = vertical;
    wheel.isSmooth = true;
    core->mouseWheelMove(event, wheel);
}
#endif

#if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
// Explicit emulator replay only. Compare three independent points on the
// existing message-thread tick: command, device cursor and hosted FX clock.
// All logging stays outside the audio thread and outside device builds.
void MainComponent::enableAndroidSeekProbe()
{
    if (!arrangement_) return;
    auto previous = std::move(arrangement_->onTransportTick);
    arrangement_->onTransportTick = [this, previous = std::move(previous), last = juce::uint32{}]() mutable
    {
        if (previous) previous();
        const auto now = juce::Time::getMillisecondCounter();
        if (now - last < 100u) return;
        last = now;
        const auto& transport = appCore_.getTransport();
        const auto snapshot = appCore_.getPluginPlayheadInfoCore().getPlayhead()->getPosition();
        if (!snapshot || !snapshot->getTimeInSamples()) return;
        __android_log_print(ANDROID_LOG_INFO, "APEX_SEEK",
            "epoch=%u target=%lld cursor=%lld plugin=%lld rate=%d callbacks=%u ms=%u playing=%d",
            static_cast<unsigned>(transport.playlistTransportEpoch()),
            static_cast<long long>((juce::int64)appCore_.getState().transportPosition.getValue()),
            static_cast<long long>(transport.getPosition()),
            static_cast<long long>(*snapshot->getTimeInSamples()),
            juce::roundToInt(appCore_.getCurrentSampleRate()),
            static_cast<unsigned>(audioCallbackTickCounter_.load(std::memory_order_relaxed)),
            static_cast<unsigned>(now), transport.isPlaying() ? 1 : 0);
    };
}

juce::Rectangle<int> MainComponent::androidUiBenchmarkBounds() const
{
    if (timelineViewport_ == nullptr)
        return {};
    const auto logical = timelineViewport_->getScreenBounds().withTrimmedTop(90).toFloat();
    return juce::Desktop::getInstance().getDisplays().logicalToPhysical(logical).toNearestInt();
}
#endif

void MainComponent::openPianoRollForClip(DAW::MidiClip& clip)
{
    juce::ignoreUnused(clip);
    // DISABLED (product decision): the piano roll is a beat-making surface
    // and is hidden. The wiring stays in place so double-clicks on MIDI clips
    // remain inert instead of opening an editor; re-enable by restoring the
    // body below.
    // if (!pianoRollWindow_) return;
    // pianoRollWindow_->setMidiClip(&clip);
    // pianoRollWindow_->setVisible(true);
    // if (pianoRollWindow_->getBounds().isEmpty())
    //     pianoRollWindow_->setBounds(getLocalBounds().reduced(90, 70));
    // pianoRollWindow_->toFront(true);
}

void MainComponent::showExportAudioDialog()
{
    const auto makeFormatMenu = [](int base)
    {
        juce::PopupMenu menu;
        menu.addItem(base + 1, "WAV - 16-bit PCM");
        menu.addItem(base + 2, "WAV - 24-bit PCM");
        menu.addItem(base + 3, "WAV - 32-bit float");
        menu.addSeparator();
        menu.addItem(base + 4, "AIFF - 16-bit PCM");
        menu.addItem(base + 5, "AIFF - 24-bit PCM");
        menu.addItem(base + 6, "FLAC - 16-bit lossless");
        menu.addItem(base + 7, "FLAC - 24-bit lossless");
        menu.addItem(base + 8, "Ogg Vorbis - high quality");
        return menu;
    };

    juce::PopupMenu menu;
    menu.addSubMenu("Full Mix", makeFormatMenu(0));
    menu.addSeparator();
    menu.addSubMenu("Stems - Individual Tracks (Pre-Master)", makeFormatMenu(100));
    menu.addSubMenu("Stems - Folder Buses (Pre-Master)", makeFormatMenu(200));
    menu.addSubMenu("Stems - Tracks + Folder Buses (Pre-Master)", makeFormatMenu(300));

    juce::Component::SafePointer<MainComponent> safeThis(this);
    ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options(), [safeThis](int choice)
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr || choice <= 0)
            return;

        const int scope = choice / 100;
        const int formatChoice = choice % 100;
        DAW::ExportSettings settings;
        settings.content = scope == 0 ? DAW::ExportContent::FullMix : DAW::ExportContent::Stems;
        settings.tailSeconds = 4.0;
        settings.qualityIndex = 8;

        switch (formatChoice)
        {
            case 1: settings.format = DAW::ExportAudioFormat::Wav; settings.bitDepth = 16; break;
            case 2: settings.format = DAW::ExportAudioFormat::Wav; settings.bitDepth = 24; break;
            case 3: settings.format = DAW::ExportAudioFormat::Wav; settings.bitDepth = 32; break;
            case 4: settings.format = DAW::ExportAudioFormat::Aiff; settings.bitDepth = 16; break;
            case 5: settings.format = DAW::ExportAudioFormat::Aiff; settings.bitDepth = 24; break;
            case 6: settings.format = DAW::ExportAudioFormat::Flac; settings.bitDepth = 16; settings.qualityIndex = 5; break;
            case 7: settings.format = DAW::ExportAudioFormat::Flac; settings.bitDepth = 24; settings.qualityIndex = 5; break;
            case 8: settings.format = DAW::ExportAudioFormat::OggVorbis; settings.bitDepth = 32; settings.qualityIndex = 8; break;
            default: return;
        }

        if (settings.content == DAW::ExportContent::Stems)
        {
            auto& tm = self->appCore_.getTrackManager();
            auto& folders = self->appCore_.getFolderBus();
            const bool includeTracks = scope == 1 || scope == 3;
            const bool includeFolders = scope == 2 || scope == 3;

            for (int i = 0; i < tm.getNumTracks(); ++i)
            {
                auto* track = tm.getTrack(i);
                if (track == nullptr || track->isMaster())
                    continue;

                const bool isFolder = track->getRole() == DAW::TrackRole::FolderBus;
                if ((isFolder && !includeFolders) || (!isFolder && !includeTracks))
                    continue;
                // Generic Aux/Bus return stems need a separate upstream-tap
                // policy. Do not mislabel them as individual source tracks.
                if (!isFolder && (track->getRole() == DAW::TrackRole::Aux
                                  || track->getRole() == DAW::TrackRole::Bus))
                    continue;

                DAW::StemExportTarget target;
                target.trackId = track->getID();
                target.displayName = track->getName();
                target.kind = isFolder ? DAW::StemTargetKind::FolderBus : DAW::StemTargetKind::Track;
                target.sourceTrackIds.push_back(track->getID());
                if (isFolder)
                    for (const auto& descendant : folders.getAllDescendants(track->getID()))
                        target.sourceTrackIds.push_back(descendant);
                settings.stemTargets.push_back(std::move(target));
            }
            if (settings.stemTargets.empty())
            {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                    "No Stem Targets", "This project has no tracks matching that stem category.");
                return;
            }
        }

        const auto desktop = juce::File::getSpecialLocation(juce::File::userDesktopDirectory);
        const auto projectName = self->appCore_.getProjectManager().getProjectName();
        const auto defaultPath = settings.content == DAW::ExportContent::Stems
            ? desktop.getChildFile(projectName + " Stems")
            : desktop.getChildFile(projectName + exportFormatExtension(settings.format));
        const auto wildcard = settings.content == DAW::ExportContent::Stems
            ? juce::String("*") : "*" + exportFormatExtension(settings.format);
        auto chooser = std::make_shared<juce::FileChooser>(
            settings.content == DAW::ExportContent::Stems ? "Name Stem Package" : "Export Audio",
            defaultPath, wildcard);

        chooser->launchAsync(juce::FileBrowserComponent::saveMode
                             | juce::FileBrowserComponent::canSelectFiles
                             | (settings.content == DAW::ExportContent::FullMix
                                ? juce::FileBrowserComponent::warnAboutOverwriting : 0),
            [safeThis, chooser, settings = std::move(settings)](const juce::FileChooser& fc) mutable
            {
                auto* owner = safeThis.getComponent();
                if (owner == nullptr)
                    return;
                auto destination = fc.getResult();
                if (destination == juce::File{})
                    return;

                if (settings.content == DAW::ExportContent::FullMix)
                {
                    const auto expected = exportFormatExtension(settings.format);
                    if (!destination.getFileExtension().equalsIgnoreCase(expected))
                        destination = destination.withFileExtension(expected);
                    settings.outputFile = destination;
                }
                else
                {
                    if (destination.getFileExtension().isNotEmpty())
                        destination = destination.withFileExtension({});
                    settings.outputDirectory = destination;
                }
                owner->startAudioExport(std::move(settings), destination);
            });
    });
}

void MainComponent::startAudioExport(DAW::ExportSettings settings, const juce::File& displayDestination)
{
    if (activeExportLifecycleGeneration_ != 0
        || (exportRenderCore_ && exportRenderCore_->isExportRunning()))
        return;
    if (appCore_.getTransport().isRecording()
        || appCore_.getRecordingEngine().isRecording())
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
            "Export Unavailable", "Stop recording and allow the current take to finish saving before exporting.");
        return;
    }
    if (exportRenderCore_)
        cancelAndJoinExportBeforeAudioRelease();

    if (DAW::TrackPlaylistCompCore::hasActiveAudition(appCore_.getTrackManager()))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
            "Export Unavailable", "Stop playlist audition before exporting. Export uses the Main Playlist on each track.");
        return;
    }
    // Synchronize derived visibility before starting the worker; Main and
    // Comp Target are not changed. UI playlist edits remain blocked until
    // the export lifecycle releases its ownership.
    DAW::TrackPlaylistCompCore::publishPlaybackVisibility(
        appCore_.getTrackManager(),appCore_.getClipManager());

    DAW::AudioResourceReleaseStateCore::Generation claimedDeviceGeneration = 0;
    {
        const juce::ScopedLock lock(audioDevicePreparationLock_);
        claimedDeviceGeneration = audioResourceReleaseState_.claimExport();
    }
    if (claimedDeviceGeneration == 0)
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
            "Export Unavailable", "Start an audio device before exporting.");
        return;
    }

    exportRenderCore_ = std::make_unique<DAW::ExportRenderCore>(appCore_, std::move(settings));
    const auto exportGeneration = ++exportLifecycleGeneration_;
    activeExportLifecycleGeneration_ = exportGeneration;
    auto* progressWindow = new DAW::ExportProgressWindow(*exportRenderCore_, displayDestination, this);
    exportProgressWindow_ = progressWindow;
    juce::Component::SafePointer<DAW::ExportProgressWindow> safeProgressWindow(progressWindow);
    juce::Component::SafePointer<MainComponent> safeThis(this);

    const bool started = exportRenderCore_->startExport(
        [safeProgressWindow, safeThis, exportGeneration](DAW::ExportRenderCore::Result result) mutable
        {
            if (auto* main = safeThis.getComponent(); main && main->exportRenderCore_
                && main->activeExportLifecycleGeneration_ == exportGeneration)
            {
                main->exportRenderCore_->publishFreezeOnMessageThread(result);
               #if JUCE_ANDROID
                if (main->exportRenderCore_->isFreeze())
                    __android_log_print(ANDROID_LOG_INFO, "APEX_FREEZE", "action=complete success=%d cancelled=%d",
                        static_cast<int>(result.success), static_cast<int>(result.cancelled));
               #endif
            }
            if (auto* window = safeProgressWindow.getComponent()) window->exportFinished(result);
            if (auto* main = safeThis.getComponent()) main->finishExportOnMessageThread(exportGeneration);
        });
    if (!started)
    {
        progressWindow->prepareForOwnerShutdown();
        exportProgressWindow_ = nullptr;
        exportRenderCore_.reset();
        finishExportOnMessageThread(exportGeneration);
    }
}
