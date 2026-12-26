#pragma once

#include "ApexSelectionSheet.h"
#include "MobileWorkspace.h"
#include <JuceHeader.h>
#include <thread>
#include "../DeviceCore/DeviceSessionCore.h"
#if JUCE_IOS
 #include "../DeviceCore/IOSMicrophone.h"
 #include <limits>
#endif
#if JUCE_ANDROID
 #include "../DeviceCore/TakeDiagnosticsCore.h"
#endif
#include "../ThemeCore/Theme.h"
#include "../VocalTuneUI/ApexTuneColors.h"
#include "CursorThemeCore.h"

namespace DAW {

class AudioDevicePanelUI : public juce::Component
                       #if JUCE_ANDROID || JUCE_IOS
                         , private juce::Timer
                       #endif
{
public:
    AudioDevicePanelUI(DeviceSessionCore& session,
                       DevicePanelModelCore& model,
                       juce::AudioDeviceManager& deviceManager,
                       std::function<void()> beforeDeviceMutation)
        : session_(session),
          model_(model),
          deviceManager_(deviceManager),
          beforeDeviceMutation_(std::move(beforeDeviceMutation))
    {
        setOpaque(true);

       #if JUCE_ANDROID && defined(APEX_PREVIEW_BUILD)
        configureLabel(titleLabel_, juce::String::fromUTF8 (u8"AUDIO DEVICE 😈  #")
                                      + juce::String(APEX_PREVIEW_BUILD));
        titleLabel_.setMinimumHorizontalScale(0.8f);
       #else
        configureLabel(titleLabel_, juce::String::fromUTF8 (u8"AUDIO DEVICE 😈"));
       #endif
        titleLabel_.setFont(juce::Font(13.0f, juce::Font::bold));
        addAndMakeVisible(titleLabel_);
        configureLabel(outputReading_, {});
        outputReading_.setJustificationType(juce::Justification::centredRight);
        outputReading_.setMinimumHorizontalScale(0.75f);
        outputReading_.setTooltip("Digital output after monitoring, before system volume");
        addAndMakeVisible(outputReading_);

        configureLabel(statusLabel_, {});
        statusLabel_.setJustificationType(juce::Justification::centredLeft);
        statusLabel_.setMinimumHorizontalScale(0.7f);
        addAndMakeVisible(statusLabel_);
       #if JUCE_ANDROID
        configureLabel(lastTakeLabel_, {});
        lastTakeLabel_.setJustificationType(juce::Justification::centredLeft);
        lastTakeLabel_.setMinimumHorizontalScale(0.75f);
        addAndMakeVisible(lastTakeLabel_);
       #if defined(APEX_OBOE_MIC_SYNC)
        configureButton(micSync_, "Mic Sync");
        addChildComponent(micSync_);
        micSync_.setTooltip("Correct sustained timing drift between the active input and output gradually.");
        micSync_.onClick = [this]
        {
            if (recordingNow_ || applyInFlight_) return;
            if (auto* d = deviceManager_.getCurrentAudioDevice())
                if (d->getMicSyncMode() >= 0)
                    d->setMicSyncEnabled(d->getMicSyncMode() == 0);
            refreshMicSync();
        };
       #endif
        setLastTake({});
       #endif

        configureLabel(backendLabel_, "Backend");
        configureLabel(outputLabel_, "Output");
        configureLabel(outputChannelsLabel_, "Output Pair");
        configureLabel(inputLabel_, "Input");
        configureLabel(sampleRateLabel_, "Sample Rate");
        configureLabel(bufferLabel_, "Buffer");

        addAndMakeVisible(backendLabel_);
        addAndMakeVisible(outputLabel_);
        addAndMakeVisible(outputChannelsLabel_);
        addAndMakeVisible(inputLabel_);
        addAndMakeVisible(sampleRateLabel_);
        addAndMakeVisible(bufferLabel_);

        configureCombo(backendBox_);
        configureCombo(outputBox_);
        configureCombo(outputChannelsBox_);
        configureCombo(inputBox_);
        configureCombo(sampleRateBox_);
        configureCombo(bufferBox_);

        addAndMakeVisible(backendBox_);
        addAndMakeVisible(outputBox_);
        addAndMakeVisible(outputChannelsBox_);
        addAndMakeVisible(inputBox_);
        addAndMakeVisible(sampleRateBox_);
        addAndMakeVisible(bufferBox_);
       #if JUCE_IOS
        // Keep the JUCE backend identifier for rate/buffer validation.
        // Only the native route selectors are presented to the musician.
        outputBox_.setVisible(false);
        inputBox_.setVisible(false);
        configureCombo(routeOutput_);
        configureCombo(routeInput_);
        addAndMakeVisible(routeOutput_);
        addAndMakeVisible(routeInput_);
        routeInput_.onChange=[this] { applyRoute(true); };
        routeOutput_.onChange=[this] { applyRoute(false); };
       #endif

        configureButton(applyButton_, "Apply");
        configureButton(advancedButton_, juce::String::fromUTF8 (u8"Advanced…"));
        configureButton(configureAsioButton_, juce::String::fromUTF8 (u8"Configure…"));
        configureButton(closeButton_, juce::String::fromUTF8 (u8"×"));

        applyButton_.onClick = [this] { applyPendingRequest(); };
        advancedButton_.onClick = [this]
        {
            if (onOpenAdvancedPanel)
                onOpenAdvancedPanel();
        };
        configureAsioButton_.onClick = [this] { showAsioControlPanel(); };
        closeButton_.onClick = [this] { closePanel(); };

        addAndMakeVisible(applyButton_);
        addAndMakeVisible(advancedButton_);
        addAndMakeVisible(configureAsioButton_);
        addAndMakeVisible(closeButton_);

        backendBox_.onChange = [this] { backendChanged(); };
        outputBox_.onChange = [this] { controlsChanged(); };
        outputChannelsBox_.onChange = [this] { outputChannelsChanged(); };
        inputBox_.onChange = [this] { controlsChanged(); };
        sampleRateBox_.onChange = [this] { timingChanged(); };
        bufferBox_.onChange = [this] { timingChanged(); };

        // No refreshFromSnapshot() here: visibilityChanged() performs the
        // one-scan-per-open refresh, avoiding a double device scan on first show.
    }

   #if JUCE_ANDROID
    // Android reuses the desktop-only Output Pair row, leaving live stream
    // telemetry and Apply errors visible independently of the previous take.
   #if defined(APEX_OBOE_MIC_SYNC)
    void refreshMicSync()
    {
        auto* d = deviceManager_.getCurrentAudioDevice();
        const int mode = d != nullptr ? d->getMicSyncMode() : -1;
        if (micSync_.isVisible() != (mode >= 0))
        {
            micSync_.setVisible(mode >= 0);
            resized();
        }
        micSync_.setEnabled(!recordingNow_ && !applyInFlight_);
        micSync_.setButtonText(mode > 0 ? "Mic Sync  Auto" : "Mic Sync  Off");
        micSync_.setToggleState(mode > 0, juce::dontSendNotification);
    }
   #endif
    void setLastTake(const TakeDiagnostics::Report& r, bool recording = false)
    {
        const bool justStopped = recordingNow_ && !recording;
        recordingNow_ = recording;
        if (recording)
        {
            lastTakeLabel_.setColour(juce::Label::textColourId, Col::VocalTune::text());
            lastTakeLabel_.setText("Recording   /   Take summary available after Stop", juce::dontSendNotification);
           #if defined(APEX_OBOE_MIC_SYNC)
            micSync_.setEnabled(false);
           #endif
            return;
        }
        using Status = TakeDiagnostics::Report::Status;
        juce::String text = "Last take   ";
        const auto value = [](int n) { return n < 0 ? juce::String("--") : juce::String(n); };
        const auto queue = [&](int n) { return value(n > 0 ? n : -1); };
        const bool showDsp = (r.block == 32 || r.block == 64) && r.dsp.total() > 0;
        switch (r.status)
        {
            case Status::empty:       text += "No recording yet"; break;
            case Status::unavailable: text += "Counters unavailable"; break;
            case Status::changed:     text += "Audio stream changed"; break;
            case Status::measured:
                text += juce::String(r.rate) + " Hz   Req " + juce::String(r.block)
                      + "   Q " + queue(r.initialQueue);
                if (r.finalQueue != r.initialQueue) text += " > " + queue(r.finalQueue);
                if (r.nativeFrames > 0) text += "   CB " + value(r.nativeFrames);
                if (r.dsp.maximum > 0) text += "   DSP " + value(r.dsp.maximum);
                text += "\nGaps " + value(r.gaps) + "   XRuns In " + value(r.input)
                      + "  Out " + value(r.output) + "   Late " + value(r.cpu)
                      + "/" + (r.callbacks ? juce::String(static_cast<juce::int64>(r.callbacks)) : juce::String("--"));
                if (r.nativeCalls >= 0)
                    text += "\nCB late " + value(r.nativeLate) + "/" + value(r.nativeCalls);
                if (showDsp)
                {
                    const auto share = [&](std::uint64_t count) -> juce::String
                    {
                        const int t = r.dsp.tenthsOfPercent(count);
                        if (t == 0 && count != 0) return "<0.1%";
                        if (t == 1000 && count != r.dsp.total()) return ">99.9%";
                        return (t % 10 == 0 ? juce::String(t / 10) : juce::String(t / 10.0, 1)) + "%";
                    };
                    text += r.nativeCalls >= 0 ? "   DSP" : "\nDSP";
                    // Include the requested size even at 0%. An unsplit
                    // 96-frame delivery differs from a 64 + 32 split.
                    if (r.dsp.at16 > 0)
                        text += " 16 " + share(r.dsp.at16);
                    if (r.block == 32 || r.dsp.at32 > 0)
                        text += " 32 " + share(r.dsp.at32);
                    if (r.block == 64 || r.dsp.at64 > 0)
                        text += " 64 " + share(r.dsp.at64);
                    if (r.dsp.at96 > 0)
                        text += " 96 " + share(r.dsp.at96);
                    if (r.dsp.other > 0)
                        text += " " + (r.dsp.otherSize > 0 ? value(r.dsp.otherSize) : juce::String("Other"))
                              + " " + share(r.dsp.other);
                }
                else if (r.nativeCalls >= 0)
                    text += "   Clip fades " + value(r.clipFades);
                {
                    const auto ms = [&](int n) { return (n < 0 || r.rate <= 0) ? juce::String("--")
                        : juce::String(n * 1000.0 / r.rate, 1); };
                    text += "\nMic ms " + ms(r.micStart) + " > " + ms(r.micEnd)
                          + "  Peak " + ms(r.micPeak) + "   Sync " + value(r.corrected);
                    if (r.reserve > 0) text += "/" + value(r.stretch);
                    if (r.reserve >= 0)
                        text += "\nReserve " + value(r.reserve) + "   Bridged " + value(r.bridged)
                              + "   Lost " + value(r.lost);
                    if (showDsp && r.nativeCalls >= 0)
                        text += "   Clip fades " + value(r.clipFades);
                }
                break;
        }
        if (r.status != Status::empty)
        {
            const auto frames = [](std::int64_t n) { return n < 0 ? juce::String("--") : juce::String(static_cast<juce::int64>(n)); };
            text += "\nWAV   Pad " + frames(r.padded) + "   Reject " + frames(r.rejected)
                  + "   Missing " + frames(r.missing);
            if (r.jumps >= 0 && r.signalPaths != 0)
            {
                const auto path = r.signalPaths == 1 ? "Dry" : (r.signalPaths == 2 ? "Post FX" : "Mixed");
                text += "\nREC  " + juce::String(path)
                      + (r.input > 0 ? "   Input overrun   Jumps " : "   Suspect jumps ")
                      + frames(r.jumps);
                if (r.firstJump >= 0 && r.rate > 0 && r.status == Status::measured)
                    text += "   First " + juce::String(static_cast<double>(r.firstJump) / r.rate, 3) + " s";
            }
        }
        lastTakeLabel_.setColour(juce::Label::textColourId,
            r.hasEvents() ? juce::Colour(0xffffbf69u) : Col::VocalTune::text());
        lastTakeLabel_.setText(text, juce::dontSendNotification);
        if (justStopped && isShowing() && !applyInFlight_)
        {
            timerCallback();
            startTimerHz(2);
        }
    }

    // The processing limit, observed callback and driver queue are separate.
    // I/O is a timestamp estimate, not a physical loopback measurement.
    static juce::String captureIoSummary(juce::AudioDeviceManager& manager)
    {
        auto* device = manager.getCurrentAudioDevice();
        if (device == nullptr || !device->isOpen()) return {};
        const auto rate = device->getCurrentSampleRate();
        if (rate <= 0) return {};
        const auto ms = [rate](int samples) -> juce::String
        {
            if (samples <= 0) return "--";
            return juce::String(1000.0 * samples / rate, 1);
        };
        const auto frames = device->getCurrentBufferSizeSamples();
        const auto queue = device->getOutputQueueSizeSamples();
        const auto shortReads = device->getLiveInputShortReads();
        const auto count = [](int n) { return n >= 0 ? juce::String(n) : juce::String("--"); };
        const auto observed = device->getObservedCallbackFrames();
        const auto modes = device->getDuplexPerformanceModes();
        juce::String live = "Live   Max " + juce::String(frames);
       #if defined(APEX_OBOE_LIVE_AUTO)
        const auto group = device->getApexLiveGroup();
        if ((frames == 32 || frames == 64) && group >= frames)
            live = "Live  Auto " + juce::String(frames) + "  DSP cap " + juce::String(group);
       #endif
        juce::String idleTrim;
       #if defined(APEX_OBOE_IDLE_RECOVERY)
        if (const auto n = device->getApexIdleTrimmed(); n > 0)
            idleTrim = "  Idle trim " + juce::String(n);
       #endif
        return live + "   CB "
            + (observed > 0 ? juce::String(observed) : juce::String("--"))
            + "   Q " + (queue > 0 ? juce::String(queue) : juce::String("--"))
            + "   " + modes
            + "\nI/O ~" + ms(device->getInputLatencyInSamples()) + "/"
            + ms(device->getOutputLatencyInSamples()) + " ms   "
            + juce::String(device->getActiveInputChannels().countNumberOfSetBits()) + "ch  B"
            + juce::String(device->getCaptureBurst()) + "  Cap" + juce::String(device->getCaptureCapacity()) + idleTrim
            + "\nGaps " + count(shortReads) + "   XRuns In " + count(device->getCaptureXRuns())
            + "  Out " + count(device->getPlaybackXRuns()) + "   Late " + count(manager.getCallbackOverruns());
    }

   #endif

   #if JUCE_IOS
    std::function<bool()> recordingInProgress;
   #endif
    void visibilityChanged() override
    {
        outputReading_.attach(isShowing() ? deviceManager_.getOutputLevelGetter()
                                          : juce::AudioDeviceManager::LevelMeter::Ptr{});
       #if JUCE_ANDROID || JUCE_IOS
        stopTimer();
       #endif
        if (isVisible())
        {
            // One fresh scan per panel-open: picks up hot-plugged/removed
            // devices without rescanning on every control interaction.
            model_.invalidateDeviceCache();
            session_.invalidateScanCache();

            // PAINT-FIRST OPEN: the device scan (ASIO4ALL especially) can block
            // for hundreds of ms. Show the panel frame immediately with a
            // loading status, then populate one tick later so the user sees
            // the panel open instantly instead of a frozen click.
            statusLabel_.setText("Loading devices...", juce::dontSendNotification);
            repaint();
            if (auto* peer = getPeer())
                peer->performAnyPendingRepaintsNow();

            juce::Component::SafePointer<AudioDevicePanelUI> safe(this);
            juce::MessageManager::callAsync([safe]
            {
                if (auto* self = safe.getComponent())
                {
                    if (!self->isVisible())
                        return;
                    self->refreshFromSnapshot();
                }
            });

            // Ensure panel-level key handling works even when a child has focus.
            setWantsKeyboardFocus(true);
            grabKeyboardFocus();
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        // Ensure common dialog keys work even when a child control has focus.
        if (key == juce::KeyPress::escapeKey)
        {
            // Esc always closes immediately, discarding un-applied edits.
            if (!applyInFlight_)
            {
                pendingRequest_ = session_.snapshotCurrent();
                setVisible(false);
                if (onPanelClosed)
                    onPanelClosed();
            }
            return true;
        }

        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::F10Key)
        {
            if (!applyInFlight_)
                applyPendingRequest();
            return true;
        }

        return false;
    }

    std::function<void()> onSettingsConfirmed;
    std::function<void()> onPanelClosed;
    std::function<void()> onOpenAdvancedPanel;

    void paint(juce::Graphics& g) override
    {
        g.fillAll(Col::VocalTune::background());

        auto bounds = getLocalBounds().toFloat();
        g.setColour(Col::VocalTune::panelDivider().withAlpha(0.9f));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 8.0f, 1.0f);

       #if JUCE_IOS
        auto header = bounds.removeFromTop(44.0f);
       #else
        auto header = bounds.removeFromTop(38.0f);
       #endif
        g.setColour(Col::VocalTune::toolbarBg().withAlpha(0.95f));
        g.fillRoundedRectangle(header, 8.0f);
        g.setColour(Col::VocalTune::panelDivider().withAlpha(0.85f));
        g.drawLine(header.getX(), header.getBottom(), header.getRight(), header.getBottom(), 1.0f);
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        if (!applyInFlight_ || applyProgress_ <= 0.0f)
            return;

        auto area = applyButton_.getBounds().toFloat();
        if (area.isEmpty())
            return;

        const float pad = 2.0f;
        auto bar = area.reduced(pad);
        const float r = 6.0f;

        g.setColour(Col::VocalTune::toolbarBg().withAlpha(0.65f));
        g.fillRoundedRectangle(bar, r);

        auto fill = bar;
        fill.setWidth(bar.getWidth() * juce::jlimit(0.0f, 1.0f, applyProgress_));
        g.setColour(Col::VocalTune::panelDivider().withAlpha(0.9f));
        g.fillRoundedRectangle(fill, r);

        g.setColour(Col::VocalTune::panelDivider().withAlpha(0.9f));
        g.drawRoundedRectangle(bar, r, 1.0f);
    }

    void resized() override
    {
       #if JUCE_IOS
        // Apply the same logical sizes that MainComponent used to centre
        // this panel. UIKit safe insets were already removed by MainWindow.
        const auto panel = mobile::iosDevicePanel(getWidth(), getHeight());
        const auto rect = [](mobile::PanelBounds b)
        {
            return juce::Rectangle<int>(b.x,b.y,b.width,b.height);
        };
        const auto field = [&rect](mobile::PanelBounds b, juce::Label& label, juce::ComboBox& box)
        {
            auto row = rect(b);
            label.setBounds(row.removeFromLeft(juce::jmin(96,b.width / 2)));
            box.setBounds(row);
        };
        titleLabel_.setBounds(rect(panel.title));
        outputReading_.setBounds(rect(panel.meter));
        closeButton_.setBounds(rect(panel.close));
        field(panel.backend, backendLabel_, backendBox_);
        field(panel.output, outputLabel_, routeOutput_);
        field(panel.input, inputLabel_, routeInput_);
        field(panel.rate, sampleRateLabel_, sampleRateBox_);
        field(panel.buffer, bufferLabel_, bufferBox_);
        outputChannelsLabel_.setVisible(false);
        outputChannelsBox_.setVisible(false);
        configureAsioButton_.setVisible(false);
        statusLabel_.setBounds(rect(panel.status));
        auto actions = rect(panel.apply);
        advancedButton_.setVisible(bool(onOpenAdvancedPanel));
        if (onOpenAdvancedPanel)
        {
            advancedButton_.setBounds(actions.removeFromLeft(actions.getWidth() / 2 - 4));
            actions.removeFromLeft(8);
        }
        applyButton_.setBounds(actions);
        return;
       #endif
        auto area = getLocalBounds().reduced(12);
        auto header = area.removeFromTop(28);
        closeButton_.setBounds(getWidth() - 38, 8, 26, 26);
       #if JUCE_ANDROID && defined(APEX_OBOE_MIC_SYNC)
        micSync_.setBounds(closeButton_.getX() - 110, 7, 102, 28);
        header.setRight((micSync_.isVisible() ? micSync_.getX() : closeButton_.getX()) - 8);
       #else
        header.setRight(closeButton_.getX() - 8);
       #endif
        outputReading_.setBounds(header.removeFromRight(100));
        titleLabel_.setBounds(header);

        area.removeFromTop(8);

        layoutRow(area, backendLabel_, backendBox_);
        layoutRow(area, outputLabel_, outputBox_);
       #if JUCE_ANDROID
        lastTakeLabel_.setBounds(area.removeFromTop(108));
        outputChannelsLabel_.setVisible(false);
        outputChannelsBox_.setVisible(false);
       #else
        layoutRow(area, outputChannelsLabel_, outputChannelsBox_);
       #endif
        layoutRow(area, inputLabel_, inputBox_);
        layoutRow(area, sampleRateLabel_, sampleRateBox_);
        layoutRow(area, bufferLabel_, bufferBox_);

        area.removeFromTop(8);
        // Full-width status row — the old 88px sliver truncated "Applying…"
        // and every error message, making Apply feedback look broken.
       #if JUCE_ANDROID
        statusLabel_.setBounds(16, getHeight() - 80, getWidth() - 32, 44);
       #else
        statusLabel_.setBounds(16, getHeight() - 66, getWidth() - 32, 22);
       #endif
        const int y = getHeight() - 34;
        configureAsioButton_.setBounds(getWidth() - 132, y, 120, 26);
        applyButton_.setBounds(getWidth() - 228, y, 92, 26);
        advancedButton_.setBounds(getWidth() - 328, y, 96, 26);
    }

private:
   #if JUCE_IOS
    ::DAW::UI::ApexChoiceBox routeInput_,routeOutput_;
    ios::AudioRoute routes_;
    ios::InputRoute preferredMic_;
    int nextMicId_ = 1;
    void timerCallback() override
    {
        if (!isVisible() || applyInFlight_ || routeInput_.isPopupActive() || routeOutput_.isPopupActive()) return;
        auto next=ios::audioRoute();
        auto output=juce::String::fromUTF8(next.output.c_str());
        if (output.isEmpty()) output="No active output";
        if (routeOutput_.getNumItems()==0 || routeOutput_.getItemText(0)!=output)
        {
            routeOutput_.clear(juce::dontSendNotification);
            routeOutput_.addItem(output,1);
            routeOutput_.addItem("Use system audio route",2);
        }
        routeOutput_.setSelectedId(1,juce::dontSendNotification);
        bool rebuild=next.inputs.size()!=routes_.inputs.size();
        for (size_t i=0; !rebuild && i<next.inputs.size(); ++i)
        {
            auto& a=next.inputs[i];
            auto& b=routes_.inputs[i];
            rebuild=a.port!=b.port || a.source!=b.source || a.name!=b.name;
        }
        if (rebuild)
        {
            if (!preferredMic_.port.empty())
            {
                bool connected=false;
                for (const auto& mic : next.inputs)
                    if (mic.port==preferredMic_.port && mic.source==preferredMic_.source) connected=true;
                if (!connected) preferredMic_={};
            }
            routeInput_.clear(juce::dontSendNotification);
            // The touch sheet can complete asynchronously after a hot-plug.
            // Never let its old row ID select a replacement microphone.
            for (const auto& mic : next.inputs)
            {
                routeInput_.addItem(juce::String::fromUTF8(mic.name.c_str()), nextMicId_);
                nextMicId_ = nextMicId_ == (std::numeric_limits<int>::max)() ? 1 : nextMicId_ + 1;
            }
        }
        routeInput_.setTextWhenNothingSelected(next.inputs.empty() ? "No input available" : "Choose microphone");
        routeInput_.setSelectedItemIndex(next.current,juce::dontSendNotification);
        routes_=std::move(next);
        const bool enabled=!recordingInProgress || !recordingInProgress();
        routeInput_.setEnabled(enabled && !routes_.inputs.empty());
        routeOutput_.setEnabled(enabled);
    }

    void applyRoute(bool input)
    {
        if (applyInFlight_ || (recordingInProgress && recordingInProgress())) { timerCallback(); return; }
        const int index=routeInput_.getSelectedItemIndex();
        if (input && (index<0 || index>=(int)routes_.inputs.size())) { timerCallback(); return; }
        if (!input && routeOutput_.getSelectedId()!=2) return;
        if (beforeDeviceMutation_) beforeDeviceMutation_();
        const auto error=input ? ios::selectInput(routes_.inputs[(size_t)index]) : ios::restoreSystemOutput();
        if (error.empty() && input) preferredMic_=routes_.inputs[(size_t)index];
        if (!error.empty()) statusLabel_.setText(juce::String::fromUTF8(error.c_str()),juce::dontSendNotification);
        else if (onSettingsConfirmed) onSettingsConfirmed();
        timerCallback();
    }
   #endif
    void configureLabel(juce::Label& label, const juce::String& text)
    {
        label.setText(text, juce::dontSendNotification);
        label.setColour(juce::Label::textColourId, Col::VocalTune::text());
        label.setFont(juce::Font(11.0f));
    }

    void configureCombo(juce::ComboBox& box)
    {
        box.setColour(juce::ComboBox::backgroundColourId, Col::VocalTune::toolbarBg());
        box.setColour(juce::ComboBox::textColourId, Col::VocalTune::text());
        box.setColour(juce::ComboBox::outlineColourId, Col::VocalTune::panelDivider());
        box.setColour(juce::ComboBox::arrowColourId, Col::VocalTune::text());
        box.setTextWhenNothingSelected({});
    }

    void configureButton(juce::TextButton& button, const juce::String& text)
    {
        button.setButtonText(text);
        button.setColour(juce::TextButton::buttonColourId, Col::VocalTune::panelDivider());
        button.setColour(juce::TextButton::textColourOffId, Col::VocalTune::text());
        button.setColour(juce::TextButton::textColourOnId, Col::VocalTune::text());
    }

    void layoutRow(juce::Rectangle<int>& area, juce::Label& label, juce::ComboBox& combo)
    {
        auto row = area.removeFromTop(36);
        label.setBounds(row.removeFromLeft(96));
        combo.setBounds(row.reduced(0, 4));
    }

    DeviceRequest panelSnapshot() const
    {
        auto current = session_.snapshotCurrent();
       #if JUCE_WINDOWS
        // A driver panel can change its buffer independently of JUCE's
        // cached setup. Reading the active device must not restart it.
        if (auto* device = deviceManager_.getCurrentAudioDevice(); device && device->isOpen())
            if (const int actual = device->getCurrentBufferSizeSamples(); actual > 0)
                current.bufferSize = actual;
       #endif
        return current;
    }

    void refreshFromSnapshot()
    {
        pendingRequest_ = panelSnapshot();

        setComboItems(backendBox_, model_.getTypeNames());
        selectComboText(backendBox_, pendingRequest_.typeName, false);

        repopulateDeviceLists();
        repopulateRateAndBufferLists(false);

        const bool valid = updateStatusFromValidation();
       #if JUCE_IOS
        juce::ignoreUnused(valid);
        if (isVisible()) { timerCallback(); startTimerHz(1); }
       #elif JUCE_ANDROID
        if (isVisible() && valid
            && DAW::DevicePanelModelCore::usesAndroidOboeCapabilities(pendingRequest_.typeName))
        {
            timerCallback();
            startTimerHz(2);
        }
       #else
        juce::ignoreUnused(valid);
       #endif
    }

   #if JUCE_ANDROID
    void timerCallback() override
    {
        if (!isVisible() || applyInFlight_) return;
       #if defined(APEX_OBOE_MIC_SYNC)
        refreshMicSync();
       #endif
        const auto text = captureIoSummary(deviceManager_);
        if (text.isNotEmpty() && statusLabel_.getText() != text)
            statusLabel_.setText(text, juce::dontSendNotification);
    }
   #endif

    static juce::String androidLiveLabel(int size)
    {
       #if JUCE_ANDROID && defined(APEX_OBOE_LIVE_AUTO)
        if (size == 32) return "32 (Auto 32/96)";
        if (size == 64) return "64 (Auto 64/96)";
       #endif
        return juce::String(size) + " (experimental)";
    }

    static juce::String bufferChoiceLabel(const juce::String& type, int size)
    {
        if (size < DeviceCapability::minimumBufferSize) return {};
        return DevicePanelModelCore::usesAndroidOboeCapabilities(type) && size < 192
            ? androidLiveLabel(size) : DevicePanelModelCore::formatBufferSizeLabel(size);
    }

    void setComboItems(juce::ComboBox& box, const juce::StringArray& items)
    {
        const juce::ScopedValueSetter<bool> guard(ignoreControlChanges_, true);
        box.clear(juce::dontSendNotification);
        int id = 1;
        for (const auto& item : items)
            box.addItem(item, id++);
    }

    void selectComboText(juce::ComboBox& box, const juce::String& text, bool allowCustomText)
    {
        const juce::ScopedValueSetter<bool> guard(ignoreControlChanges_, true);
        if (text.isEmpty())
        {
            box.setSelectedId(0, juce::dontSendNotification);
            if (allowCustomText)
                box.setText({}, juce::dontSendNotification);
            return;
        }

        const auto index = findComboItemIndex(box, text);
        if (index >= 0)
            box.setSelectedItemIndex(index, juce::dontSendNotification);
        else if (allowCustomText)
            box.setText(text, juce::dontSendNotification);
        else
            box.setSelectedId(0, juce::dontSendNotification);
    }

    int findComboItemIndex(const juce::ComboBox& box, const juce::String& text) const
    {
        for (int i = 0; i < box.getNumItems(); ++i)
            if (box.getItemText(i) == text)
                return i;

        return -1;
    }

    juce::AudioIODeviceType* findDeviceType(const juce::String& typeName) const
    {
        auto& types = deviceManager_.getAvailableDeviceTypes();

        for (auto* type : types)
            if (type != nullptr && type->getTypeName() == typeName)
                return type;

        return nullptr;
    }

    bool hasPendingExplicitDeviceSelection() const
    {
        const auto outputName = outputBox_.getText().trim();

        return outputName.isNotEmpty()
            && ! outputName.containsIgnoreCase("none")
            && outputName != DevicePanelModelCore::noDeviceSentinel();
    }

    bool hasPendingChanges() const
    {
        auto current = panelSnapshot();

        return !pendingRequest_.sameRoute(current)
            || juce::roundToInt(pendingRequest_.sampleRate) != juce::roundToInt(current.sampleRate)
            || pendingRequest_.bufferSize != current.bufferSize;
    }

    void repopulateDeviceLists()
    {
        const auto typeName = backendBox_.getText();
        setComboItems(outputBox_, model_.getOutputDevices(typeName));
        setComboItems(inputBox_, model_.getInputDevices(typeName));

        if (pendingRequest_.typeName != typeName)
            pendingRequest_.typeName = typeName;

        if (typeName.containsIgnoreCase("asio")
            && (pendingRequest_.outputDeviceName.trim().isEmpty()
                || pendingRequest_.outputDeviceName.containsIgnoreCase("none")))
        {
            pendingRequest_.outputDeviceName = DevicePanelModelCore::noDeviceSentinel();
        }

        selectComboText(outputBox_, pendingRequest_.outputDeviceName, false);
        repopulateOutputChannelChoices();
        selectComboText(inputBox_, pendingRequest_.inputDeviceName, false);
    }

    /** Fall back to a valid current size only. An external driver running
        below the minimum is reported in status, never as a custom choice. */
    void repopulateRateAndBufferLists(bool routeChanged)
    {
        const auto typeName = backendBox_.getText().isNotEmpty()
            ? backendBox_.getText() : pendingRequest_.typeName;
        const auto outputName = outputBox_.getText().isNotEmpty()
            ? outputBox_.getText() : pendingRequest_.outputDeviceName;

        const auto inputName = inputBox_.getText().isNotEmpty()
            ? inputBox_.getText() : pendingRequest_.inputDeviceName;
        availableRates_   = model_.getAvailableSampleRates (typeName, outputName, inputName);
        availableBuffers_ = model_.getAvailableBufferSizes (typeName, outputName, inputName);
        session_.setSupportedConfig (availableRates_, availableBuffers_);
        lastEnumeratedCapsKey_ = DAW::DevicePanelModelCore::rateBufferCapabilityKey(typeName, outputName, inputName);

        juce::StringArray rateItems;
        for (const double r : availableRates_)
            rateItems.add (juce::String (juce::roundToInt (r)));
        if (rateItems.isEmpty())
            rateItems.add (juce::String (juce::roundToInt (pendingRequest_.sampleRate)));
        setComboItems (sampleRateBox_, rateItems);

        juce::StringArray bufferItems;
        for (const int b : availableBuffers_)
            bufferItems.add (bufferChoiceLabel(typeName, b));
        if (bufferItems.isEmpty() && pendingRequest_.bufferSize >= DeviceCapability::minimumBufferSize)
            bufferItems.add (bufferChoiceLabel(typeName, pendingRequest_.bufferSize));
        setComboItems (bufferBox_, bufferItems);

        // Clearing a ComboBox also clears its displayed choice. Restore both
        // controls before another change can read blank text as zero. Keep
        // the actual desktop/iOS grant on refresh, even for a custom size.
        if (routeChanged || DevicePanelModelCore::usesAndroidOboeCapabilities(typeName))
        {
            pendingRequest_.sampleRate = DeviceCapability::timingForRouteChange(
                pendingRequest_.sampleRate, availableRates_);
            pendingRequest_.bufferSize = DeviceCapability::timingForRouteChange(
                pendingRequest_.bufferSize, availableBuffers_);
        }
        selectComboText(sampleRateBox_, juce::String(juce::roundToInt(pendingRequest_.sampleRate)), true);
        selectComboText(bufferBox_, bufferChoiceLabel(typeName, pendingRequest_.bufferSize), true);
    }

    juce::String capabilityKey() const
    {
        const auto typeName = backendBox_.getText().isNotEmpty()
            ? backendBox_.getText() : pendingRequest_.typeName;
        const auto outputName = outputBox_.getText().isNotEmpty()
            ? outputBox_.getText() : pendingRequest_.outputDeviceName;
        const auto inputName = inputBox_.getText().isNotEmpty()
            ? inputBox_.getText() : pendingRequest_.inputDeviceName;
        return DAW::DevicePanelModelCore::rateBufferCapabilityKey(typeName, outputName, inputName);
    }

    void repopulateOutputChannelChoices()
    {
        outputChannelChoices_ = model_.getOutputChannelChoices(pendingRequest_.typeName,
                                                               pendingRequest_.outputDeviceName);

        juce::StringArray labels;
        for (const auto& choice : outputChannelChoices_)
            labels.add(choice.label);

        setComboItems(outputChannelsBox_, labels);

        if (!pendingRequest_.typeName.containsIgnoreCase("asio"))
        {
            outputChannelsLabel_.setVisible(false);
            outputChannelsBox_.setVisible(false);
            return;
        }

        outputChannelsLabel_.setVisible(true);
        outputChannelsBox_.setVisible(true);

        const auto selectedText = getSelectedOutputChannelLabel();
        selectComboText(outputChannelsBox_, selectedText, false);
    }

    juce::String getSelectedOutputChannelLabel() const
    {
        if (pendingRequest_.useDefaultOutputChannels)
            return DevicePanelModelCore::defaultOutputChannelsSentinel();

        for (const auto& choice : outputChannelChoices_)
            if (!choice.useDefault && choice.channels == pendingRequest_.outputChannels)
                return choice.label;

        return {};
    }

    void backendChanged()
    {
        if (ignoreControlChanges_)
            return;

        pendingRequest_.typeName = backendBox_.getText();
        pendingRequest_.outputDeviceName = {};
        pendingRequest_.inputDeviceName = {};
        pendingRequest_.outputChannels.clear();
        pendingRequest_.useDefaultOutputChannels = true;

        if (pendingRequest_.typeName.containsIgnoreCase("asio"))
            pendingRequest_.outputDeviceName = DevicePanelModelCore::noDeviceSentinel();

        repopulateDeviceLists();
        repopulateRateAndBufferLists(true);
        updateStatusFromValidation();
    }

    void timingChanged()
    {
        if (ignoreControlChanges_ || applyInFlight_) return;
        pendingRequest_.sampleRate = sampleRateBox_.getText().getDoubleValue();
        pendingRequest_.bufferSize = bufferBox_.getText().getIntValue();
        updateStatusFromValidation();
    }

    void controlsChanged()
    {
        if (ignoreControlChanges_)
            return;

        pendingRequest_.typeName = backendBox_.getText();
        pendingRequest_.outputDeviceName = outputBox_.getText();
        pendingRequest_.inputDeviceName = inputBox_.getText();
        pendingRequest_.sampleRate = sampleRateBox_.getText().getDoubleValue();
        pendingRequest_.bufferSize = bufferBox_.getText().isNotEmpty() ? bufferBox_.getText().getIntValue() : 0;
        repopulateOutputChannelChoices();
        syncOutputChannelSelectionFromUI();
        // Re-enumerate capabilities only when the backend/device selection
        // actually changed — repopulating on every keystroke would wipe
        // text the user is typing into the editable combos.
        if (capabilityKey() != lastEnumeratedCapsKey_)
            repopulateRateAndBufferLists(true);
        updateStatusFromValidation();
    }

    void outputChannelsChanged()
    {
        if (ignoreControlChanges_)
            return;

        syncOutputChannelSelectionFromUI();
        updateStatusFromValidation();
    }

    void syncOutputChannelSelectionFromUI()
    {
        if (!pendingRequest_.typeName.containsIgnoreCase("asio"))
        {
            pendingRequest_.useDefaultOutputChannels = true;
            pendingRequest_.outputChannels.clear();
            return;
        }

        const auto selected = outputChannelsBox_.getText().trim();
        for (const auto& choice : outputChannelChoices_)
        {
            if (choice.label == selected)
            {
                pendingRequest_.useDefaultOutputChannels = choice.useDefault;
                pendingRequest_.outputChannels = choice.channels;
                return;
            }
        }

        pendingRequest_.useDefaultOutputChannels = true;
        pendingRequest_.outputChannels.clear();
    }

    bool updateStatusFromValidation()
    {
       #if JUCE_ANDROID
        stopTimer();
       #endif
        const auto validation = session_.validate(pendingRequest_);
        if (pendingRequest_.bufferSize > 0 && pendingRequest_.bufferSize < DeviceCapability::minimumBufferSize)
            statusLabel_.setText("Driver reports " + juce::String(pendingRequest_.bufferSize)
                                + " samples. Select 32 or higher.", juce::dontSendNotification);
        else if (validation.ok)
            statusLabel_.setText("Ready to apply.", juce::dontSendNotification);
        else
            statusLabel_.setText(validation.reason, juce::dontSendNotification);

        // Apply stays clickable — clicking with an invalid config surfaces the
        // reason loudly instead of a mysteriously dead button.
        applyButton_.setEnabled(!applyInFlight_);
        updateConfigureButtonVisibility();
        return validation.ok;
    }

    void updateConfigureButtonVisibility()
    {
        const bool isAsio = backendBox_.getText().containsIgnoreCase("asio");
       #if JUCE_IOS
        configureAsioButton_.setVisible(false);
       #else
        configureAsioButton_.setVisible(true);
       #endif
        configureAsioButton_.setEnabled(isAsio && hasPendingExplicitDeviceSelection());
        if (isAsio)
        {
            outputChannelsLabel_.setVisible(true);
            outputChannelsBox_.setVisible(true);
            outputChannelsBox_.setEnabled(!outputChannelChoices_.isEmpty());
        }
        else
        {
            outputChannelsLabel_.setVisible(false);
            outputChannelsBox_.setVisible(false);
        }
    }

    void showAsioControlPanel()
    {
        if (session_.recordingActive())
        {
            statusLabel_.setText("Stop recording before configuring the driver.", juce::dontSendNotification);
            return;
        }
        const auto typeName = backendBox_.getText().trim();
        const auto outputName = outputBox_.getText().trim();
        auto inputName = inputBox_.getText().trim();

        if (! typeName.containsIgnoreCase("asio"))
        {
            statusLabel_.setText("Driver control panel is available only for ASIO devices.",
                                 juce::dontSendNotification);
            return;
        }

        if (! hasPendingExplicitDeviceSelection())
        {
            statusLabel_.setText("Select an ASIO device first.",
                                 juce::dontSendNotification);
            return;
        }

        if (inputName == DevicePanelModelCore::noDeviceSentinel())
            inputName.clear();

        DBG("[AudioDevicePanelUI] Configure requested. type=" + typeName
            + " out=" + outputName
            + " in=" + inputName);

        // Opening a driver control panel (ASIO4ALL especially) can block the
        // message thread for a while — show feedback NOW so the click never
        // feels dead.
        statusLabel_.setText("Opening driver control panel...", juce::dontSendNotification);
        statusLabel_.repaint();
        if (auto* peer = getPeer())
            peer->performAnyPendingRepaintsNow();

        if (hasPendingChanges())
        {
            DBG("[AudioDevicePanelUI] Configure committing pending ASIO selection before opening control panel.");

            const auto validation = session_.validate(pendingRequest_);
            if (!validation.ok)
            {
                DBG("[AudioDevicePanelUI] Configure blocked by validation error: " + validation.reason);
                statusLabel_.setText(validation.reason, juce::dontSendNotification);
                return;
            }

            const auto error = session_.commit(pendingRequest_);
            if (error.isNotEmpty())
            {
                DBG("[AudioDevicePanelUI] Configure commit failed: " + error);
                statusLabel_.setText(error, juce::dontSendNotification);
                return;
            }

            DBG("[AudioDevicePanelUI] Configure commit succeeded.");
            refreshFromSnapshot();

            if (onSettingsConfirmed)
                onSettingsConfirmed();
        }

        if (auto* currentDevice = deviceManager_.getCurrentAudioDevice())
        {
            const auto currentType = deviceManager_.getCurrentAudioDeviceType();

            if (currentType == typeName
                && currentDevice->getName() == outputName
                && currentDevice->hasControlPanel())
            {
                if (beforeDeviceMutation_)
                    beforeDeviceMutation_();
                currentDevice->showControlPanel();
                model_.invalidateDeviceCache();
                refreshFromSnapshot();
                return;
            }
        }

        auto* type = findDeviceType(typeName);
        if (type == nullptr)
        {
            statusLabel_.setText("ASIO device type not available.", juce::dontSendNotification);
            return;
        }

        // Reuse the session scan cache — a redundant scanForDevices() here cost
        // seconds with ASIO4ALL every time Configure was clicked.
        model_.ensureTypeScanned(typeName);
        std::unique_ptr<juce::AudioIODevice> tempDevice (type->createDevice(outputName, inputName));

        if (tempDevice == nullptr)
        {
            statusLabel_.setText("Could not open the selected ASIO driver control panel.",
                                 juce::dontSendNotification);
            return;
        }

        if (! tempDevice->hasControlPanel())
        {
            statusLabel_.setText("No ASIO control panel available for this device.",
                                 juce::dontSendNotification);
            return;
        }

        tempDevice->showControlPanel();

        // After the driver panel closes, rescan in case buffer size or
        // sample rate changed inside the driver's own settings.
        juce::Component::SafePointer<AudioDevicePanelUI> safe(this);
        juce::Timer::callAfterDelay(400, [safe]()
        {
            if (safe.getComponent() == nullptr)
                return;
            auto* self = safe.getComponent();
            if (auto* d = self->deviceManager_.getCurrentAudioDevice())
            {
                juce::AudioDeviceManager::AudioDeviceSetup setup;
                self->deviceManager_.getAudioDeviceSetup(setup);
                if (setup.bufferSize >= DeviceCapability::minimumBufferSize
                    && d->getCurrentBufferSizeSamples() >= DeviceCapability::minimumBufferSize)
                {
                    if (self->session_.recordingActive()) return;
                    if (self->beforeDeviceMutation_)
                        self->beforeDeviceMutation_();
                    self->deviceManager_.setAudioDeviceSetup(setup, true);
                }
            }
            self->model_.invalidateDeviceCache();
            self->refreshFromSnapshot();
        });
    }

    void applyPendingRequest()
    {
        DBG("[AudioDevicePanelUI] applyPendingRequest() ENTER");
        DBG("[AudioDevicePanelUI] Apply clicked. pending type=" + pendingRequest_.typeName
            + " out=" + pendingRequest_.outputDeviceName
            + " in=" + pendingRequest_.inputDeviceName
            + " sr=" + juce::String(juce::roundToInt(pendingRequest_.sampleRate))
            + " buf=" + juce::String(pendingRequest_.bufferSize));

        const auto validation = session_.validate(pendingRequest_);
        if (!validation.ok)
        {
            statusLabel_.setText(juce::String::fromUTF8 (u8"⚠ ") + validation.reason,
                                 juce::dontSendNotification);
            return;
        }

        beginApplyAsync();
    }

    void beginApplyAsync()
    {
        DBG("[AudioDevicePanelUI] beginApplyAsync() ENTER");
        if (applyInFlight_)
            return;

       #if JUCE_ANDROID
        stopTimer();
       #endif
        applyInFlight_ = true;
        applyProgress_ = 0.0f;

        const auto request = pendingRequest_;
        setControlsEnabled(false);
        statusLabel_.setText(juce::String::fromUTF8 (u8"Applying…"), juce::dontSendNotification);
        applyButton_.setButtonText(juce::String::fromUTF8 (u8"Applying…"));
        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::WaitCursor));

        // Indeterminate progress animation: keep it cheap and deterministic.
        applyProgressTimer_.startTimerHz(60);

        // CRITICAL: force the "Applying…" frame onto the screen NOW.
        // repaint() alone only queues an invalidation — if the commit ran first
        // and blocked the message thread (ASIO4ALL init can take seconds), the
        // user never saw any feedback. This flush makes feedback deterministic.
        repaint();
        if (auto* peer = getPeer())
            peer->performAnyPendingRepaintsNow();

        const auto startedMs = juce::Time::getMillisecondCounterHiRes();

        // Commit must run on the JUCE message thread (AudioDeviceManager is not
        // thread-safe). Defer one tick so button-up/paint events fully settle.
        juce::Component::SafePointer<AudioDevicePanelUI> safe(this);
        juce::Timer::callAfterDelay(30, [safe, request, startedMs]()
        {
            if (auto* self = safe.getComponent())
                self->finishApply(request, startedMs);
        });
    }

    void finishApply(const DeviceRequest& request, double startedMs)
    {
        auto error = session_.commit(request);
       #if JUCE_IOS
        if (error.isEmpty() && !preferredMic_.port.empty() && (!recordingInProgress || !recordingInProgress()))
        {
            const auto failure=ios::selectInput(preferredMic_);
            if (!failure.empty())
            {
                preferredMic_={};
                error=juce::String::fromUTF8(failure.c_str());
            }
        }
       #endif
        const auto elapsedMs = juce::Time::getMillisecondCounterHiRes() - startedMs;

        applyInFlight_ = false;
        applyProgressTimer_.stopTimer();
        applyProgress_ = 0.0f;
        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor));
        repaint(applyButton_.getBounds());

        if (error.isNotEmpty())
        {
            DBG("[AudioDevicePanelUI] Apply failed: " + error);
            closeAfterApply_ = false;
            statusLabel_.setText(juce::String::fromUTF8 (u8"⚠ ") + error, juce::dontSendNotification);
            applyButton_.setButtonText("Apply");
            setControlsEnabled(true);
            return;
        }

        auto* device = deviceManager_.getCurrentAudioDevice();
        const auto activeType = deviceManager_.getCurrentAudioDeviceType();
        const auto activeDevice = device != nullptr ? device->getName() : request.outputDeviceName;
        const auto activeRate = device != nullptr ? device->getCurrentSampleRate() : request.sampleRate;
        const auto activeBuffer = device != nullptr ? device->getCurrentBufferSizeSamples() : request.bufferSize;

        const auto msText = elapsedMs >= 1.0 ? (" (" + juce::String((int) juce::roundToInt(elapsedMs)) + " ms)") : juce::String();
        statusLabel_.setText(juce::String::fromUTF8 (u8"✓ Applied: ") + activeType + " / " + activeDevice + " @ "
                                + juce::String(juce::roundToInt(activeRate)) + " Hz / "
                                + juce::String(activeBuffer) + " smp" + msText,
                             juce::dontSendNotification);

        DBG("[AudioDevicePanelUI] Apply succeeded. active type=" + activeType
            + " device=" + activeDevice
            + " sr=" + juce::String(juce::roundToInt(activeRate))
            + " buf=" + juce::String(activeBuffer)
            + " elapsedMs=" + juce::String(elapsedMs));

        model_.invalidateDeviceCache();
        refreshFromSnapshot();
        applyButton_.setButtonText("Apply");
        setControlsEnabled(true);

        if (onSettingsConfirmed)
            onSettingsConfirmed();

        const bool close = closeAfterApply_ && activeBuffer >= DeviceCapability::minimumBufferSize;
        closeAfterApply_ = false;
        if (close)
        {
            setVisible(false);
            if (onPanelClosed)
                onPanelClosed();
        }
    }

    void closePanel()
    {
        if (applyInFlight_)
        {
            statusLabel_.setText(juce::String::fromUTF8 (u8"Applying…"), juce::dontSendNotification);
            return;
        }

        if (hasPendingChanges())
        {
            DBG("[AudioDevicePanelUI] Close requested with pending changes.");

            const auto validation = session_.validate(pendingRequest_);
            if (!validation.ok)
            {
                DBG("[AudioDevicePanelUI] Close blocked by validation error: " + validation.reason);
                statusLabel_.setText(validation.reason + "  (fix or press Esc to discard)",
                                     juce::dontSendNotification);
                return;
            }

            closeAfterApply_ = true;
            applyPendingRequest();
            return;
        }

        setVisible(false);
        if (onPanelClosed)
            onPanelClosed();
    }

    void setControlsEnabled(bool enabled)
    {
       #if JUCE_IOS
        routeOutput_.setEnabled(enabled && (!recordingInProgress || !recordingInProgress()));
        routeInput_.setEnabled(routeOutput_.isEnabled() && !routes_.inputs.empty());
       #endif
        backendBox_.setEnabled(enabled);
        outputBox_.setEnabled(enabled);
        outputChannelsBox_.setEnabled(enabled && outputChannelsBox_.isVisible() && !outputChannelChoices_.isEmpty());
        inputBox_.setEnabled(enabled);
        sampleRateBox_.setEnabled(enabled);
        bufferBox_.setEnabled(enabled);
        applyButton_.setEnabled(enabled);
        if (enabled) updateConfigureButtonVisibility();
        closeButton_.setEnabled(enabled);
    }

    DeviceSessionCore& session_;
    DevicePanelModelCore& model_;
    juce::AudioDeviceManager& deviceManager_;
    std::function<void()> beforeDeviceMutation_;
    DeviceRequest pendingRequest_;
    juce::Array<DevicePanelModelCore::OutputChannelChoice> outputChannelChoices_;
    juce::Array<double> availableRates_;
    juce::Array<int> availableBuffers_;
    juce::String lastEnumeratedCapsKey_;
    bool ignoreControlChanges_ = false;

    // Observe JUCE's existing hardware-bound meter only while visible. This
    // stays active while editing pending values and never writes a gain.
    struct OutputReadout final : juce::Label, private juce::Timer
    {
        void attach(juce::AudioDeviceManager::LevelMeter::Ptr next)
        {
            stopTimer();
            meter = std::move(next);
            if (meter != nullptr) { timerCallback(); startTimerHz(5); }
        }
        void timerCallback() override
        {
            if (meter == nullptr) return;
            const auto db = juce::Decibels::gainToDecibels(meter->getCurrentLevel(), -100.0);
            setText("Out " + (db > -100.0 ? juce::String(db, 1) : juce::String("--"))
                    + " dBFS", juce::dontSendNotification);
        }
        juce::AudioDeviceManager::LevelMeter::Ptr meter;
    } outputReading_;
    juce::Label titleLabel_;
    juce::Label statusLabel_;
   #if JUCE_ANDROID
    juce::Label lastTakeLabel_;
    bool recordingNow_ = false;
   #if defined(APEX_OBOE_MIC_SYNC)
    juce::TextButton micSync_;
   #endif
   #endif
    juce::Label backendLabel_;
    juce::Label outputLabel_;
    juce::Label outputChannelsLabel_;
    juce::Label inputLabel_;
    juce::Label sampleRateLabel_;
    juce::Label bufferLabel_;

    ::DAW::UI::ApexChoiceBox backendBox_;
    ::DAW::UI::ApexChoiceBox outputBox_;
    ::DAW::UI::ApexChoiceBox outputChannelsBox_;
    ::DAW::UI::ApexChoiceBox inputBox_;
    ::DAW::UI::ApexChoiceBox sampleRateBox_;
    ::DAW::UI::ApexChoiceBox bufferBox_;

    juce::TextButton applyButton_;
    juce::TextButton advancedButton_;
    juce::TextButton configureAsioButton_;
    juce::TextButton closeButton_;

    bool applyInFlight_ = false;
    bool closeAfterApply_ = false;

    struct ApplyProgressTimer : public juce::Timer
    {
        explicit ApplyProgressTimer(AudioDevicePanelUI& owner) : owner_(owner) {}

        void timerCallback() override
        {
            if (!owner_.applyInFlight_)
            {
                stopTimer();
                owner_.applyProgress_ = 0.0f;
                owner_.repaint(owner_.applyButton_.getBounds());
                return;
            }

            // Ping-pong style indeterminate bar.
            // Keeps motion smooth without relying on paint cadence.
            const float speed = 0.02f;
            owner_.applyProgress_ += speed * owner_.applyProgressDir_;
            if (owner_.applyProgress_ >= 1.0f) { owner_.applyProgress_ = 1.0f; owner_.applyProgressDir_ = -1.0f; }
            if (owner_.applyProgress_ <= 0.0f) { owner_.applyProgress_ = 0.0f; owner_.applyProgressDir_ =  1.0f; }
            owner_.repaint(owner_.applyButton_.getBounds());
        }

        AudioDevicePanelUI& owner_;
    };

    ApplyProgressTimer applyProgressTimer_ { *this };
    float applyProgress_ = 0.0f;
    float applyProgressDir_ = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioDevicePanelUI)
};

} // namespace DAW
