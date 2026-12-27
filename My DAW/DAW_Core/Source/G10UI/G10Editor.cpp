#include "../CommandCore/PluginEditScope.h"
#include "G10Editor.h"
#include "../UICore/GraphicsQuality.h"
#include "G10LookAndFeel.h"
#include "../G10Core/G10Processor.h"
#include "../PluginHostCore/ApexEvoEyeStamp.h"

namespace APEX {
namespace G10 {

namespace
{
// Deliberately irregular, sparse lifetimes: no opening cascade and no visible
// marching pattern. Each eye blinks only every ~29-43 seconds; the first
// events are distributed over the first half-minute.
constexpr int kFirstBlinkMs[10] {
    4800, 17700, 9300, 26400, 13800, 32100, 21500, 6900, 28900, 15400
};
constexpr int kBlinkIntervalMs[10] {
    31000, 37000, 29000, 41000, 34000, 43000, 32000, 39000, 35000, 40000
};
}

// ============================================================================
// Content owns the responsive controls. A viewport only scrolls if a host
// offers less vertical space than usable controls require.
// ============================================================================

class G10Editor::Content final : public juce::Component
{
public:
    explicit Content (G10Editor& owner) : owner_ (owner) {}

    void paint (juce::Graphics& g) override { owner_.paintContent (g); }

private:
    G10Editor& owner_;
};

juce::Component* G10Editor::getContent() noexcept { return content_.get(); }

G10Editor::G10Editor (G10Processor& processor)
    : juce::AudioProcessorEditor (processor),
      processor_ (processor),
      content_ (std::make_unique<Content> (*this))
{
    addAndMakeVisible (viewport_);
    viewport_.setViewedComponent (content_.get(), false);
    viewport_.setScrollBarsShown (true, false);
    viewport_.setScrollBarThickness (10);
    viewport_.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::nonHover);
    setResizable (true, false);
    setResizeLimits (kMinEditorW, kMinEditorH, kMaxEditorW, kMaxEditorH);

    // ---- Analyzer -----------------------------------------------------------
    content_->addAndMakeVisible (analyzer_);
    analyzer_.setFifo (processor.getAnalyzerFifo());
    analyzer_.setSampleRate (processor.getSampleRate());

    // ---- Mini Clean EQ interactive surface (overlay on the analyzer) --------
    // The surface is parameter-agnostic; the model binds it to the canonical
    // G10Parameter objects through the host-automation gesture pipeline.
    eqSurface_ = std::make_unique<ApexInteractiveEQSurface>();
    eqSurface_->setViewportIgnoreDragFlag (true);
    {
        using Surface = ApexInteractiveEQSurface;
        using MiniEq = G10MiniEqCore;
        Surface::Model model;
        model.minFreqHz = G10SpectrumAnalyzerComponent::kMinFreqHz;
        model.maxFreqHz = G10SpectrumAnalyzerComponent::kMaxFreqHz;
        model.normToFreq = &MiniEq::bellHzFromNorm;
        model.freqToNorm = &MiniEq::bellNormFromHz;
        model.gainNormToDb = &MiniEq::bellGainDbFromNorm;
        model.dbToGainNorm = &MiniEq::bellNormFromGainDb;
        model.qNormToQ = &MiniEq::bellQFromNorm;
        model.qToQNorm = &MiniEq::bellNormFromQ;
        model.qMin = MiniEq::kBellMinQ;
        model.qMax = MiniEq::kBellMaxQ;
        model.hpfNormToHz = &MiniEq::hpfHzFromNorm;
        model.lpfNormToHz = &MiniEq::lpfHzFromNorm;
        model.maxBells = MiniEq::kMaxBells;
        model.defaultQNorm = MiniEq::bellNormFromQ (MiniEq::kBellDefaultQ);
        model.nominalMagnitude = [this] (float hz, float sr)
        {
            MiniEq::Targets t;
            t.hpfNorm = processor_.getG10Parameter (kHpf)->getValue();
            t.lpfNorm = processor_.getG10Parameter (kLpf)->getValue();
            t.bypass = false;
            for (int b = 0; b < MiniEq::kMaxBells; ++b)
            {
                const int base = kBell1Enabled + b * 4;
                t.bell[b].enabled = processor_.getG10Parameter (base)->getBool();
                t.bell[b].freqNorm = processor_.getG10Parameter (base + 1)->getValue();
                t.bell[b].gainDb = processor_.getG10Parameter (base + 2)->getUnitsValue();
                t.bell[b].qNorm = processor_.getG10Parameter (base + 3)->getValue();
            }
            return processor_.getMiniEq().getNominalMagnitude (hz, sr, t);
        };

        auto paramSetter = [] (G10Parameter* p, float value, bool start, bool end)
        {
            if (p == nullptr)
                return;
            if (start) p->beginChangeGesture();
            p->setValueNotifyingHost (value);
            if (end) p->endChangeGesture();
        };

        model.getHpfNorm = [this] { return processor_.getG10Parameter (kHpf)->getValue(); };
        model.setHpfNorm = [this, paramSetter] (float v, bool s, bool e)
        { paramSetter (processor_.getG10Parameter (kHpf), v, s, e); };
        model.getLpfNorm = [this] { return processor_.getG10Parameter (kLpf)->getValue(); };
        model.setLpfNorm = [this, paramSetter] (float v, bool s, bool e)
        { paramSetter (processor_.getG10Parameter (kLpf), v, s, e); };

        for (int b = 0; b < MiniEq::kMaxBells; ++b)
        {
            const int base = kBell1Enabled + b * 4;
            const int bypassIdx = kBell1Bypass + b; // v3 individual bypass
            auto& bell = model.bells[b];
            bell.getEnabled  = [this, base] { return processor_.getG10Parameter (base)->getValue(); };
            bell.getFreqNorm = [this, base] { return processor_.getG10Parameter (base + 1)->getValue(); };
            bell.getGainNorm = [this, base] { return processor_.getG10Parameter (base + 2)->getValue(); };
            bell.getQNorm    = [this, base] { return processor_.getG10Parameter (base + 3)->getValue(); };
            bell.setEnabled  = [this, base, paramSetter] (float v, bool s, bool e)
            { paramSetter (processor_.getG10Parameter (base), v, s, e); };
            bell.setFreqNorm = [this, base, paramSetter] (float v, bool s, bool e)
            { paramSetter (processor_.getG10Parameter (base + 1), v, s, e); };
            bell.setGainNorm = [this, base, paramSetter] (float v, bool s, bool e)
            { paramSetter (processor_.getG10Parameter (base + 2), v, s, e); };
            bell.setQNorm    = [this, base, paramSetter] (float v, bool s, bool e)
            { paramSetter (processor_.getG10Parameter (base + 3), v, s, e); };
            bell.getBypassed = [this, bypassIdx] { return processor_.getG10Parameter (bypassIdx)->getValue(); };
            bell.setBypassed = [this, bypassIdx, paramSetter] (float v, bool s, bool e)
            { paramSetter (processor_.getG10Parameter (bypassIdx), v, s, e); };
        }

        model.enabledBellCount = [this]
        {
            int count = 0;
            for (int b = 0; b < G10MiniEqCore::kMaxBells; ++b)
                if (processor_.getG10Parameter (kBell1Enabled + b * 4)->getBool())
                    ++count;
            return count;
        };
        model.createBellAt = [this] (float freqNorm, float gainNorm)
        {
            ::DAW::PluginEditScope editBatch;
            for (int b = 0; b < G10MiniEqCore::kMaxBells; ++b)
            {
                const int base = kBell1Enabled + b * 4;
                auto* enabled = processor_.getG10Parameter (base);
                if (enabled->getBool())
                    continue;
                enabled->beginChangeGesture();
                enabled->setValueNotifyingHost (1.0f);
                enabled->endChangeGesture();
                auto* freq = processor_.getG10Parameter (base + 1);
                freq->beginChangeGesture();
                freq->setValueNotifyingHost (freqNorm);
                freq->endChangeGesture();
                // Gain from the double-click Y (X → Frequency, Y → Gain).
                auto* gain = processor_.getG10Parameter (base + 2);
                gain->beginChangeGesture();
                gain->setValueNotifyingHost (gainNorm);
                gain->endChangeGesture();
                auto* q = processor_.getG10Parameter (base + 3);
                q->beginChangeGesture();
                q->setValueNotifyingHost (G10MiniEqCore::bellNormFromQ (G10MiniEqCore::kBellDefaultQ));
                q->endChangeGesture();
                return true;
            }
            return false;
        };
        model.removeBell = [this] (int bellIndex)
        {
            const int base = kBell1Enabled + bellIndex * 4;
            if (auto* enabled = processor_.getG10Parameter (base))
            {
                enabled->beginChangeGesture();
                enabled->setValueNotifyingHost (0.0f);
                enabled->endChangeGesture();
            }
        };

        eqSurface_->setModel (std::move (model));
        eqSurface_->setSampleRate (processor.getSampleRate());
        analyzer_.setInteractiveSurface (eqSurface_.get());
    }

    // ---- Band faders ----------------------------------------------------------
    for (int b = 0; b < 10; ++b)
    {
        faders_[b] = std::make_unique<G10BandFaderComponent> (
            processor.getG10Parameter (kBand31 + b), b);
        content_->addAndMakeVisible (*faders_[b]);

    }

    // ---- Control strip ---------------------------------------------------------
    inputKnob_ = std::make_unique<G10RotaryKnobComponent> (
        processor.getG10Parameter (kInput), "INPUT");
    outputKnob_ = std::make_unique<G10RotaryKnobComponent> (
        processor.getG10Parameter (kOutput), "OUTPUT");
    content_->addAndMakeVisible (*inputKnob_);
    content_->addAndMakeVisible (*outputKnob_);
    // Meters and knobs share the responsive footer, outside the fader lanes.
    inputMeter_ = std::make_unique<G10LevelMeterComponent>();
    outputMeter_ = std::make_unique<G10LevelMeterComponent>();
    content_->addAndMakeVisible (*inputMeter_);
    content_->addAndMakeVisible (*outputMeter_);
    // Toggle: BYPASS only (native button, parameter-driven). ANALOG and
    // QUALITY are canonical/internal and have no GUI controls.
    auto makeToggleButton = [this] (juce::TextButton& b, const juce::String& label)
    {
        b.setButtonText (label);
        b.setClickingTogglesState (true);
        b.setColour (juce::TextButton::buttonColourId, G10Colors::ctlInactive());
        b.setColour (juce::TextButton::buttonOnColourId, G10Colors::ctlAccent());
        b.setLookAndFeel (&lookAndFeel_);
        content_->addAndMakeVisible (b);
    };
    makeToggleButton (bypassButton_, "BYPASS");

    // Bind the bypass toggle to its parameter (canonical setValue path with
    // host gesture semantics: begin -> notify -> end, balanced).
    bypassButton_.onClick = [this]
    {
        if (auto* p = processor_.getG10Parameter (kBypass))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (bypassButton_.getToggleState() ? 1.0f : 0.0f);
            p->endChangeGesture();
        }
    };

    // ---- Parameter listener ----------------------------------------------------
    processor_.addListener (this);

    // ---- Blink scheduler: sparse, irregular first blink per eye -----------------
    for (int b = 0; b < 10; ++b)
        blinkNextMs_[b] = kFirstBlinkMs[b];

    setSize (G10Layout::kWidth, G10Layout::kHeight);
    refreshAllFromParameters();
    startSchedulerIfVisible();
}

G10Editor::~G10Editor()
{
    stopScheduler();
    processor_.setAnalyzerActive (false);
    analyzer_.setPresentationActive (false);
    analyzer_.resetForVisibilityBoundary();
    processor_.removeListener (this);
}

// ============================================================================
// Scheduler
// ============================================================================

void G10Editor::startSchedulerIfVisible()
{
    if (isVisible() && ! isTimerRunning())
        startTimerHz (30);
}

void G10Editor::stopScheduler()
{
    if (isTimerRunning())
        stopTimer();
}

void G10Editor::visibilityChanged()
{
    pausedByParent_ = false;
    lastCurveRate_ = -1.0;
    skipLowAnalysisTick_ = false;
    if (isVisible())
    {
        // Visible: enable the analyzer producer, the UI scheduler and the
        // display-aware presentation subscription (spectrum + blink squash
        // render at the display rate; the FFT stays at ~30 Hz).
        processor_.setAnalyzerActive (false);
        analyzer_.resetForVisibilityBoundary();
        processor_.setAnalyzerActive (true);
        analyzer_.setPresentationActive (true);
        startSchedulerIfVisible();
        refreshAllFromParameters();
    }
    else
    {
        // Hidden: suspend blinking/analyzer ticks, release the presentation
        // subscription (no interpolation, no repaints) AND stop the audio
        // thread from filling the analyzer FIFO (no editor visible -> no
        // pushes). A hidden G10 costs almost nothing.
        processor_.setAnalyzerActive (false);
        stopScheduler();
        analyzer_.setPresentationActive (false);
        analyzer_.resetForVisibilityBoundary();
        for (int b = 0; b < 10; ++b)
            if (faders_[b] != nullptr)
                faders_[b]->cancelBlink();
    }
}

void G10Editor::timerCallback()
{
    // Some hosts hide the containing window without hiding its children.
    // Retain the one timer to notice the next reveal without running the FFT.
    if (getParentComponent() != nullptr && ! isShowing())
    {
        if (! pausedByParent_)
        {
            pausedByParent_ = true;
            processor_.setAnalyzerActive (false);
            analyzer_.setPresentationActive (false);
            for (auto& fader : faders_) fader->cancelBlink();
        }
        return;
    }
    if (pausedByParent_) visibilityChanged();
    const bool low = DAW::graphics::quality() == DAW::graphics::Quality::Low;

    // Consume parameter-change dirty flags on the message thread.
    consumeDirtyFlags();

    // Analyzer tick (GUI thread FFT; audio thread only pushed samples).
    // Refresh the sample rate every tick: a host rate change discards the
    // partially accumulated window inside setSampleRate, so windows computed
    // with stale frequency mapping are never displayed.
    const double rate = processor_.getSampleRate();
    analyzer_.setSampleRate (rate);
    if (! low || ! skipLowAnalysisTick_) analyzer_.tick();
    skipLowAnalysisTick_ = low && ! skipLowAnalysisTick_;

    // Mini Clean EQ surface: re-read the parameter model so host automation
    // moves nodes / the nominal curve without any mouse interaction, and the
    // curve tracks live edits at the measurement cadence.
    if (eqSurface_ != nullptr)
    {
        // Direct host automation need not emit a listener notification. Poll
        // its 17 scalars, but don't rebuild 257 response points when unchanged.
        const auto bounds = eqSurface_->getLocalBounds();
        bool changed = lastCurveRate_ != rate || lastCurveBounds_ != bounds;
        for (int i = kHpf; i < kNumParams; ++i)
        {
            const float value = processor_.getG10Parameter (i)->getValue();
            auto& previous = lastCurveValues_[i - kHpf];
            changed = changed || previous != value;
            previous = value;
        }
        lastCurveRate_ = rate;
        lastCurveBounds_ = bounds;
        eqSurface_->setSampleRate (rate);
        eqSurface_->refresh (changed);
    }

    // Level meters: read the audio-thread per-block peaks (relaxed atomic
    // handoff) and advance the display ballistics at the measurement cadence.
    if (inputMeter_ != nullptr)
        inputMeter_->setLevelDb (processor_.getInputMeterDb());
    if (outputMeter_ != nullptr)
        outputMeter_->setLevelDb (processor_.getOutputMeterDb());

    if (low)
    {
        for (auto& fader : faders_) fader->cancelBlink();
        return;
    }
    schedulerElapsedMs_ += 33;

    // Blink scheduler: sparse, staggered DECISIONS only. The ~220 ms squash
    // animation itself runs on the display-aware presentation clock inside
    // each eye (eye-local repaints), so blinks stay smooth at 60-144 Hz with
    // no permanent animation workload.
    for (int b = 0; b < 10; ++b)
    {
        if (schedulerElapsedMs_ < blinkNextMs_[b])
            continue;

        faders_[b]->startBlink();
        blinkNextMs_[b] = schedulerElapsedMs_ + kBlinkIntervalMs[b];
    }
}

// ============================================================================
// Parameter listener
// ============================================================================

void G10Editor::audioProcessorParameterChanged (juce::AudioProcessor*, int parameterIndex, float)
{
    // AudioProcessorListener callbacks are NOT guaranteed to arrive on the
    // message thread. Only record the change atomically; the 30 Hz timer
    // consumes the flags and repaints on the GUI thread. No locks, no
    // allocation, no GUI calls here.
    const int semanticIndex = processor_.getSemanticParameterIndex (parameterIndex);
    if (semanticIndex >= 0 && semanticIndex < kNumParams)
        dirtyFlags_.fetch_or (1u << (uint32_t) semanticIndex, std::memory_order_relaxed);
}

void G10Editor::consumeDirtyFlags()
{
    const uint32_t dirty = dirtyFlags_.exchange (0, std::memory_order_relaxed);
    if (dirty == 0)
        return;

    for (int i = 0; i < kNumParams; ++i)
        if ((dirty & (1u << (uint32_t) i)) != 0)
            refreshControl (i);
}

void G10Editor::refreshControl (int parameterIndex)
{
    if (parameterIndex >= kBand31 && parameterIndex <= kBand16k)
    {
        const int b = parameterIndex - kBand31;
        if (faders_[b] != nullptr)
            faders_[b]->refreshFromParameter();
    }
    else if (parameterIndex == kInput)
    {
        if (inputKnob_ != nullptr)
            inputKnob_->refreshFromParameter();
    }
    else if (parameterIndex == kOutput)
    {
        if (outputKnob_ != nullptr)
            outputKnob_->refreshFromParameter();
    }
    else if (parameterIndex == kBypass)
    {
        bypassButton_.setToggleState (processor_.getG10Parameter (kBypass)->getBool(), juce::dontSendNotification);
    }
}

void G10Editor::refreshAllFromParameters()
{
    for (int b = 0; b < 10; ++b)
        if (faders_[b] != nullptr)
            faders_[b]->refreshFromParameter();

    if (inputKnob_ != nullptr)
        inputKnob_->refreshFromParameter();
    if (outputKnob_ != nullptr)
        outputKnob_->refreshFromParameter();

    bypassButton_.setToggleState (processor_.getG10Parameter (kBypass)->getBool(), juce::dontSendNotification);
}

// ============================================================================
// Painting / layout
// ============================================================================

void G10Editor::paint (juce::Graphics& g)
{
    if constexpr (G10Colors::lite)
    {
        g.fillAll (G10Colors::shellOuter());
        return;
    }

    // Paint the complete native editor, including a short host's scroll area.
    const juce::Rectangle<int> bounds = getLocalBounds();
    juce::ColourGradient shell = juce::ColourGradient::vertical (
        G10Colors::shellInner(), G10Colors::shellOuter(), bounds.toFloat());
    g.setGradientFill (shell);
    g.fillRect (bounds);
}

void G10Editor::paintContent (juce::Graphics& g)
{
    const int w = content_->getWidth();
    // Spectrum, meter and fader repaints almost never touch the header.
    // Avoid shaping its text and constructing the eye stamp on those frames.
    if (! g.clipRegionIntersects ({ 0, 0, w, headerHeight_ + 1 }))
    {
        g.setColour (G10Colors::panelLine());
        g.drawHorizontalLine (stripTop_ - 4, 12.0f, (float) w - 12.0f);
        return;
    }
    const bool compact = headerHeight_ < 50;
    g.setColour (G10Colors::ctlAccent());
    g.fillEllipse (16.0f, compact ? 10.0f : 19.0f, 10.0f, 10.0f);
    g.setFont (G10Fonts::title().withHeight (compact ? 19.0f : 24.0f));
    g.setColour (G10Colors::textPrimary());
    g.drawText ("G10", 36, compact ? 3 : 8, 80, 28, juce::Justification::centredLeft);
    if (! compact)
    {
        g.setFont (G10Fonts::subtitle().withHeight (10.0f));
        g.setColour (G10Colors::textSecondary());
        g.drawText ("APEX GRAPHIC EQUALIZER", 37, 36, 230, 16, juce::Justification::centredLeft);
    }
    if (w > 700)
    {
        g.setFont (G10Fonts::micro().withHeight (10.0f));
        g.setColour (G10Colors::textSecondary());
        g.drawText ("10-BAND ANALOG EQ  /  POST-EQ", w - 390, compact ? 8 : 27,
                    230, 16, juce::Justification::centredRight);
    }
    APEX::Branding::EvoEyeStamp::paint (g,
        { (float) w - 130.0f, 2.0f, 114.0f, (float) headerHeight_ - 4.0f });
    g.setColour (G10Colors::panelLine());
    g.drawHorizontalLine (headerHeight_, 12.0f, (float) w - 12.0f);
    g.drawHorizontalLine (stripTop_ - 4, 12.0f, (float) w - 12.0f);
}

void G10Editor::layoutContent()
{
    const int w = content_->getWidth();
    const int h = content_->getHeight();
    const bool stacked = w < 600;
    const bool shortView = ! stacked && h < 480;
    const int margin = w < 600 ? 10 : 24;
    headerHeight_ = shortView ? 32 : (stacked ? 54 : 62);
    const int footerHeight = shortView ? 74 : 102;
    stripTop_ = h - footerHeight;
    const int analyzerHeight = stacked ? juce::jlimit (128, 230, h / 4)
        : juce::jlimit (shortView ? 64 : 100, shortView ? 120 : 360,
            juce::roundToInt ((h - headerHeight_ - footerHeight) * (shortView ? 0.38f : 0.48f)));
    analyzer_.setBounds (margin, headerHeight_ + 6, w - margin * 2, analyzerHeight);
    analyzer_.setScaleHint (w < 600 ? 0.7f : 1.0f);

    const int rows = stacked ? 2 : 1;
    const int columns = stacked ? 5 : 10;
    const int top = analyzer_.getBottom() + 8;
    const int rowHeight = (stripTop_ - top - 6) / rows;
    const int bandWidth = w - margin * 2;
    for (int b = 0; b < 10; ++b)
    {
        if (faders_[b] == nullptr) continue;
        const int col = b % columns;
        const int left = margin + bandWidth * col / columns;
        const int right = margin + bandWidth * (col + 1) / columns;
        faders_[b]->setBounds (left, top + (b / columns) * rowHeight, right - left, rowHeight);
    }

    const int meterWidth = w < 360 ? 30 : (w < 600 ? 34 : 48);
    const int meterHeight = footerHeight - 10;
    const int knobWidth = w < 360 ? 60 : (w < 600 ? 66 : 90);
    inputMeter_->setBounds (margin, stripTop_ + 3, meterWidth, meterHeight);
    inputKnob_->setBounds (margin + meterWidth + 6, stripTop_ + 3, knobWidth, meterHeight);
    outputMeter_->setBounds (w - margin - meterWidth, stripTop_ + 3, meterWidth, meterHeight);
    outputKnob_->setBounds (w - margin - meterWidth - 6 - knobWidth, stripTop_ + 3,
                            knobWidth, meterHeight);
    const int bypassWidth = juce::jmin (100, w - 2 * (margin + meterWidth + knobWidth + 10));
    bypassButton_.setBounds ((w - bypassWidth) / 2, stripTop_ + (footerHeight - 42) / 2,
                              bypassWidth, 42);
    content_->repaint();
}

void G10Editor::resized()
{
    if (content_ == nullptr || inputMeter_ == nullptr) return;
    viewport_.setBounds (getLocalBounds());
    const bool stacked = getWidth() < 600;
    int h = juce::jmax (getHeight(), stacked ? 590 : 300);
    int w = getWidth() - (h > getHeight() ? viewport_.getScrollBarThickness() : 0);
    // A scrollbar can move a host just below the five-column breakpoint.
    // Resolve that width before choosing the minimum height for its rows.
    if (w < 600)
    {
        h = juce::jmax (getHeight(), 590);
        w = getWidth() - (h > getHeight() ? viewport_.getScrollBarThickness() : 0);
    }
    content_->setBounds (0, 0, juce::jmax (1, w), h);
    contentScale_ = 1.0f;
    layoutContent();
}

} // namespace G10
} // namespace APEX
