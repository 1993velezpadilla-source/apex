#pragma once
#include <JuceHeader.h>
#include "G10SpectrumAnalyzerComponent.h"
#include "../G10Core/G10Types.h"
#include "G10BandFaderComponent.h"
#include "G10RotaryKnobComponent.h"
#include "G10LevelMeterComponent.h"
#include "../EQCore/ApexInteractiveEQSurface.h"

namespace APEX {
namespace G10 {

class G10Processor;

// ============================================================================
// G10Editor — responsive native graphic EQ. The viewport fills the host;
// controls reflow into two rows of five bands on narrow/tall surfaces and a
// single row on wide surfaces. No editor/content transform shrinks touch
// targets. A short host can scroll vertically without stealing fader drags.
//
// Scheduler contract: ONE editor-level Timer drives the analyzer MEASUREMENT
// (~30 Hz FFT) and the eye-blink DECISIONS. The visual PRESENTATION of both
// (spectrum interpolation + the ~220 ms blink squash) runs on APEX's
// display-aware ApexPresentationClock (60-144 Hz), so G10 never caps the DAW
// to 30 FPS and never creates a timer storm. Eyes blink sparsely and
// staggered; during a blink ONLY the blinking eye's local bounds are
// repainted. When the editor is hidden the timer is stopped, the analyzer
// releases its presentation subscription and the audio thread stops pushing
// (no analyzer work, no blinking, no repaints).
//
// Parameter contract: every control edits through G10Parameter::setValue()
// (the canonical JUCE pipeline). The editor implements AudioProcessorListener
// so automation / host changes repaint the matching control.
//
// Thread contract: everything here runs on the message thread. The audio
// thread only ever sees the analyzer FIFO push (gated by analyzerActive_).
// ============================================================================

class G10Editor final : public juce::AudioProcessorEditor,
                        public juce::Timer,
                        public juce::AudioProcessorListener
{
public:
    explicit G10Editor (G10Processor& processor);
    ~G10Editor() override;

    // ---- Resize participation (host contract) ------------------------------
    static constexpr int kMinEditorW = 300;
    static constexpr int kMinEditorH = 260;
    static constexpr int kMaxEditorW = 2400;
    static constexpr int kMaxEditorH = 2000;

    /** Responsive content uses native logical pixels; retained for host probes. */
    float getContentScale() const noexcept { return contentScale_; }

    /** Responsive content child, in native editor coordinates. */
    juce::Component* getContent() noexcept;

    /** The interactive Mini Clean EQ surface (owned by this editor). */
    ApexInteractiveEQSurface* getAnalyzerSurface() noexcept { return eqSurface_.get(); }

    /** The band fader for a musical band (0..9 = DEEP..AIR). */
    G10BandFaderComponent* getBandFader (int bandIndex) noexcept
    {
        return (bandIndex >= 0 && bandIndex < 10) ? faders_[bandIndex].get() : nullptr;
    }

    /** INPUT level meter (beside the INPUT knob). */
    G10LevelMeterComponent* getInputMeter() noexcept { return inputMeter_.get(); }

    /** OUTPUT level meter (beside the OUTPUT knob). */
    G10LevelMeterComponent* getOutputMeter() noexcept { return outputMeter_.get(); }

    // ---- AudioProcessorEditor ---------------------------------------------
    void paint (juce::Graphics&) override;
    void resized() override;

    // ---- Timer (single editor-level scheduler) -----------------------------
    void timerCallback() override;

    // ---- AudioProcessorListener --------------------------------------------
    void audioProcessorParameterChanged (juce::AudioProcessor*, int parameterIndex, float newValue) override;
    void audioProcessorChanged (juce::AudioProcessor*, const juce::AudioProcessorListener::ChangeDetails&) override {}

    // ---- Visibility ----------------------------------------------------------
    void visibilityChanged() override;

private:
    class Content;
    friend class Content;

    void startSchedulerIfVisible();
    void stopScheduler();
    void updateBlinkScheduler();
    void refreshAllFromParameters();
    void layoutContent();
    /** Paints identity and separators in the current content bounds. */
    void paintContent (juce::Graphics&);

    G10Processor& processor_;

    juce::Viewport viewport_;
    std::unique_ptr<Content> content_;
    int headerHeight_ = 62;
    int stripTop_ = 507;
    float contentScale_ = 1.0f;

    G10SpectrumAnalyzerComponent analyzer_;
    std::unique_ptr<ApexInteractiveEQSurface> eqSurface_;
    std::unique_ptr<G10BandFaderComponent> faders_[10];
    std::unique_ptr<G10RotaryKnobComponent> inputKnob_;
    std::unique_ptr<G10RotaryKnobComponent> outputKnob_;
    std::unique_ptr<G10LevelMeterComponent> inputMeter_;
    std::unique_ptr<G10LevelMeterComponent> outputMeter_;

    // Control strip: INPUT knob | BYPASS toggle | OUTPUT knob. The APEX
    // color (D1B + I1) is canonical (always active) and quality is internal
    // (realtime 2x / offline 4x), so ANALOG/QUALITY have no GUI controls.
    juce::TextButton bypassButton_;
    juce::LookAndFeel_V4 lookAndFeel_;

    // Blink scheduler state (GUI thread only). The scheduler only DECIDES
    // when a blink starts; the ~220 ms animation runs on the presentation
    // clock inside G10EyeHandleComponent.
    int blinkNextMs_[10] = {};
    int schedulerElapsedMs_ = 0;
    bool pausedByParent_ = false;
    bool skipLowAnalysisTick_ = false;
    double lastCurveRate_ = -1.0;
    juce::Rectangle<int> lastCurveBounds_;
    float lastCurveValues_[kNumParams - kHpf] {};

    // Parameter-change dirty flags. AudioProcessorListener callbacks are NOT
    // guaranteed to arrive on the message thread, so parameterChanged() only
    // sets an atomic bit; the 30 Hz timer consumes the flags and repaints on
    // the GUI thread. No locks, no allocation in the callback.
    std::atomic<uint32_t> dirtyFlags_ { 0 };
    void consumeDirtyFlags();
    void refreshControl (int parameterIndex);
};

} // namespace G10
} // namespace APEX
