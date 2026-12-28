#pragma once
#include "../UICore/VisualRepaint.h"
#include <JuceHeader.h>
#include "../BubblegumKnobCore/NativeParameterSlider.h"
#include "../DeEsserCore/ApexDeEsserProcessor.h"
#include "../PluginHostCore/ApexInstrumentEffectLook.h"
#include "../UICore/ApexPresentationClock.h"
#include <array>

namespace APEX::DeEsser
{
// Both traces come from the high-band detector and gain computer.
class ReductionView final : public juce::Component
{
    DAW::graphics::VisualRepaint paintClock;
public:
    explicit ReductionView(const SpaceUI::InstrumentEffectLook& look) : skin(look)
    {
       #if defined(APEX_LITE) && APEX_LITE
        resetHistory();
       #endif
    }
   #if defined(APEX_LITE) && APEX_LITE
    void resetHistory() noexcept
    {
        history.fill(0);
        levels.fill(detectorFloor);
        reduction = pendingReduction = 0;
        detectorDb = pendingDetector = detectorFloor;
        accumulator = 0;
        write = 0;
        active = false;
    }
    float displayedDetectorDb() const noexcept { return detectorDb; }
    void advance(float measuredDb, bool receiving, double delta, float detectorGain)
   #else
    void advance(float measuredDb, bool receiving, double delta)
   #endif
    {
        const float dt = float(juce::jlimit(.001, .1, delta));
        const float target = receiving ? measuredDb : 0;
        reduction += (target - reduction) * (1 - std::exp(-dt / (target > reduction ? .018f : .18f)));
        active = receiving;
       #if defined(APEX_LITE) && APEX_LITE
        detectorDb = juce::Decibels::gainToDecibels(receiving ? detectorGain : 0.f, detectorFloor);
        // Keep peaks between 30 Hz columns, including ticks too short to
        // advance a column. Advance by elapsed time even at low refresh rates.
        pendingReduction = delta >= .2 ? target : juce::jmax(pendingReduction, target);
        pendingDetector = delta >= .2 ? detectorDb : juce::jmax(pendingDetector, detectorDb);
        accumulator += juce::jlimit(0., 8., delta) * 30.;
        if (accumulator >= 1.)
        {
            // Hold the last column between slow frames, but leave a gap
            // after a stall instead of stretching one observation across it.
            const auto last = (write + history.size() - 1) % history.size();
            while (accumulator >= 2.)
            {
                append(delta < .2 ? history[last] : 0.f, delta < .2 ? levels[last] : detectorFloor);
                accumulator -= 1.;
            }
            append(pendingReduction, pendingDetector);
            accumulator -= 1.;
            pendingReduction = 0;
            pendingDetector = detectorFloor;
        }
       #else
        accumulator += dt;
        // Fixed eight-second history, independent of display refresh rate.
        if (accumulator >= 1.0f / 30)
        {
            accumulator = std::fmod(accumulator, 1.0f / 30);
            history[write] = receiving ? measuredDb : 0;
            write = (write + 1) % history.size();
        }
       #endif
        if (paintClock.due()) repaint();
    }
    float displayedReduction() const noexcept { return reduction; }
    void paint(juce::Graphics& g) override
    {
        using namespace APEX::SpaceUI;
        skin.screen(g, getLocalBounds());
       #if defined(APEX_LITE) && APEX_LITE
        paintLite(g);
       #else
        const bool shortView = getHeight() < 190;
        const int inset = getWidth() < 350 ? 14 : 20;
        auto content = getLocalBounds().reduced(inset, 12);
        auto title = content.removeFromTop(18);
        text(g, "SIBILANCE REDUCTION", title, 10, skin.paper.withAlpha(.8f));
        auto value = content.removeFromTop(shortView ? 42 : 62);
        text(g, juce::String(reduction < .05f ? 0 : -reduction, 1),
             value.removeFromLeft(juce::jmin(shortView ? 96 : 130, value.getWidth() - 30)),
             shortView ? 34.f : 48.f, reduction > .1f ? skin.trace : skin.paper);
        text(g, "dB", value, 14, skin.paper.withAlpha(.8f));
        const juce::String status = !active ? "WAITING FOR AUDIO"
            : reduction > .1f ? "TAMING THE S" : "BELOW THRESHOLD";
        text(g, status, content.removeFromTop(18), 10,
             reduction > .1f ? skin.trace : skin.paper.withAlpha(.8f));
        auto plot = content.withTrimmedTop(shortView ? 8 : 16).withTrimmedBottom(18).toFloat();
        if (plot.getHeight() < 15) return;
        const auto y = [&](float db) { return plot.getY() + juce::jlimit(0.f, 18.f, db) / 18.f * plot.getHeight(); };
        const auto right = plot.getRight() - 24;
        for (int db : {0, 6, 12, 18})
        {
            g.setColour(skin.paper.withAlpha(.15f));
            g.drawHorizontalLine(juce::roundToInt(y(float(db))), plot.getX(), right);
            text(g, juce::String(db), {juce::roundToInt(right + 5), juce::roundToInt(y(float(db))) - 7, 22, 14}, 9, skin.paper.withAlpha(.8f));
        }
        juce::Path line;
        for (size_t i = 0; i < history.size(); ++i)
        {
            const float x = plot.getX() + float(i) / float(history.size() - 1) * (right - plot.getX());
            const float py = y(history[(write + i) % history.size()]);
            if (i == 0) line.startNewSubPath(x, py); else line.lineTo(x, py);
        }
        auto fill = line;
        fill.lineTo(right, plot.getY()); fill.lineTo(plot.getX(), plot.getY()); fill.closeSubPath();
        g.setGradientFill(juce::ColourGradient(skin.trace.withAlpha(.26f), plot.getTopLeft(),
                                             skin.paper.withAlpha(.03f), plot.getBottomLeft(), false));
        g.fillPath(fill);
        g.setColour(skin.trace.withAlpha(.10f)); g.strokePath(line, juce::PathStrokeType(6));
        g.setColour(skin.trace); g.strokePath(line, juce::PathStrokeType(1.8f));
        text(g, "8 seconds", {inset, getHeight() - 24, 100, 16}, 9, skin.paper.withAlpha(.8f));
        text(g, "NOW", {getWidth() - inset - 58, getHeight() - 24, 58, 16}, 9, skin.paper.withAlpha(.8f), juce::Justification::centredRight);
       #endif
    }
private:
   #if defined(APEX_LITE) && APEX_LITE
    void append(float attenuationDb, float levelDb) noexcept
    {
        history[write] = attenuationDb;
        levels[write] = levelDb;
        write = (write + 1) % history.size();
    }
    void paintLite(juce::Graphics& g) const
    {
        using namespace APEX::SpaceUI;
        const auto detectorInk = LitePluginPaint::rose;
        const auto label = skin.paper.withAlpha(.85f);
        const bool compact = getHeight() < 170;
        auto content = getLocalBounds().reduced(getWidth() < 350 ? 12 : 18, compact ? 6 : 10);
        if (getHeight() >= 110)
            text(g, "SIBILANCE REDUCTION", content.removeFromTop(16), 10, label);
        auto readout = content.removeFromTop(compact ? 26 : getHeight() < 200 ? 42 : 56);
        auto status = compact ? readout.removeFromRight(110) : content.removeFromTop(16);
        text(g, juce::String(reduction < .05f ? 0 : -reduction, 1) + " dB", readout,
             compact ? 22.f : getHeight() < 200 ? 34.f : 44.f, reduction > .1f ? skin.trace : skin.paper);
        text(g, !active ? "WAITING FOR AUDIO" : reduction > .1f ? "TAMING THE S" : "BELOW THRESHOLD",
             status, 10, reduction > .1f ? skin.trace : label,
             compact ? juce::Justification::centredRight : juce::Justification::centredLeft);

        auto key = content.removeFromBottom(16);
        text(g, "8 s", key.removeFromLeft(23), 10, label);
        text(g, "NOW", key.removeFromRight(27), 10, label, juce::Justification::centredRight);
        text(g, "DETECTOR dBFS", key.removeFromLeft(key.getWidth() / 2), 10, detectorInk, juce::Justification::centred);
        text(g, "REDUCTION dB", key, 10, skin.trace, juce::Justification::centred);

        const auto plot = content.reduced(21, 7).toFloat();
        if (plot.isEmpty()) return;
        for (int i = 0; i <= 3; ++i)
        {
            const int y = juce::roundToInt(plot.getY() + plot.getHeight() * i / 3.f);
            g.setColour(skin.paper.withAlpha(.15f));
            g.drawHorizontalLine(y, plot.getX(), plot.getRight());
            if (plot.getHeight() < 42 && i != 0 && i != 3) continue;
            text(g, juce::String(-24 * i), {content.getX(), y - 7, 20, 14}, 9, detectorInk);
            text(g, juce::String(6 * i), {content.getRight() - 20, y - 7, 20, 14},
                 9, skin.trace, juce::Justification::centredRight);
        }
        juce::Path trace;
        trace.preallocateSpace(int(history.size()) * 3);
        const auto drawTrace = [&](const auto& values, float range, juce::Colour ink)
        {
            trace.clear();
            for (size_t i = 0; i < values.size(); ++i)
            {
                const float x = plot.getX() + plot.getWidth() * float(i) / float(values.size() - 1);
                const float ratio = values[(write + i) % values.size()] / range;
                const float y = plot.getY() + juce::jlimit(0.f, 1.f, ratio) * plot.getHeight();
                if (i == 0) trace.startNewSubPath(x, y); else trace.lineTo(x, y);
            }
            g.setColour(ink);
            g.strokePath(trace, juce::PathStrokeType(1.8f));
        };
        drawTrace(levels, detectorFloor, detectorInk);
        drawTrace(history, 18.f, skin.trace);
    }
    static constexpr float detectorFloor = -72.f;
    std::array<float, 240> levels{};
    double accumulator = 0;
    float detectorDb = detectorFloor, pendingDetector = detectorFloor;
    float pendingReduction = 0;
   #else
    float accumulator = 0;
   #endif
    const SpaceUI::InstrumentEffectLook& skin;
    std::array<float, 240> history{};
    size_t write = 0;
    float reduction = 0;
    bool active = false;
};

class Editor final : public juce::AudioProcessorEditor,
                     private DAW::ApexPresentationClock::TickReceiver
                    #if defined(APEX_LITE) && APEX_LITE
                   , private juce::ComponentMovementWatcher
                    #endif
{
public:
    explicit Editor(Processor& p) : juce::AudioProcessorEditor(&p),
       #if defined(APEX_LITE) && APEX_LITE
        juce::ComponentMovementWatcher(this),
       #endif
        processor(p)
    {
        setOpaque(true); setLookAndFeel(&skin);
        addAndMakeVisible(reduction);
        for (int i = 0; i < 3; ++i)
        {
            auto& knob = knobs[size_t(i)];
            knob.setName(labels[i]);
            knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            skin.prepareDial(knob);
            knob.setViewportIgnoreDragFlag(true);
            addAndMakeVisible(knob);
            attachments[size_t(i)] = std::make_unique<Attachment>(p.parameters(), Processor::ids[i], knob);
            knob.textFromValueFunction = [i](double v) {
                return i == 0 ? juce::String(v / 1000, 2) + " kHz" : juce::String(v, 1) + " dB";
            };
            knob.valueFromTextFunction = [i](const juce::String& s) {
                const double value = s.getDoubleValue();
                return i == 0 && s.containsIgnoreCase("k") ? value * 1000 : value;
            };
            knob.setTooltip(tooltips[i]);
            const auto* parameter = p.parameters().getParameter(Processor::ids[i]);
            knob.setDoubleClickReturnValue(true, parameter->convertFrom0to1(parameter->getDefaultValue()));
            knob.updateText();
        }
        preset.setName("De-Esser preset");
        preset.setTooltip("Starting points for different voices. Adjust Threshold to your recording.");
        addAndMakeVisible(preset);
        preset.onClick = [this] {
            std::vector<DAW::UI::ApexSelectionSheet::Choice> choices;
            for (int i = 0; i < processor.getNumPrograms(); ++i)
                choices.push_back({i + 1, processor.getProgramName(i), presetHints[i], true});
            juce::Component::SafePointer<Editor> safe(this);
            DAW::UI::ApexSelectionSheet::show(preset, "De-Esser presets", std::move(choices),
                [safe](int id) { if (safe && id > 0) safe->choosePreset(id - 1); }, processor.getCurrentProgram() + 1);
        };
        setResizable(true, false);
        setResizeLimits(300, 320, 2560, 1800);
        setSize(760, 460);
        syncPreset();
        DAW::ApexPresentationClock::instance().addReceiver(this);
    }
    ~Editor() override
    {
        for (auto& dial : knobs) dial.finishTouch();
        DAW::ApexPresentationClock::instance().removeReceiver(this);
        setLookAndFeel(nullptr);
    }
    void choosePreset(int index)
    {
        if (index < 0 || index >= processor.getNumPrograms()) return;
        for (const auto* id : Processor::ids) processor.parameters().getParameter(id)->beginChangeGesture();
        processor.setCurrentProgram(index);
        for (const auto* id : Processor::ids) processor.parameters().getParameter(id)->endChangeGesture();
        syncPreset();
    }
    void paint(juce::Graphics& g) override
    {
        using namespace APEX::SpaceUI;
        skin.heading(g, {0, 0, getWidth(), headerHeight}, "De-Esser");
        for (int i = 0; i < 3; ++i)
        {
            auto bounds = knobs[size_t(i)].getBounds();
            text(g, labels[i], bounds.withY(bounds.getY() - 21).withHeight(18), 11,
                 i == 1 ? skin.accent : skin.ink, juce::Justification::centred);
            text(g, hints[i], {bounds.getX(), bounds.getBottom() + 2, bounds.getWidth(), 16}, 9,
                 skin.ink.withAlpha(.82f), juce::Justification::centred);
        }
        text(g, "Lower Threshold until the S feels natural.",
             {8, getHeight() - 28, getWidth() - 16, 20}, 11, skin.ink.withAlpha(.82f), juce::Justification::centred);
    }
    void resized() override
    {
        const int w = getWidth(), h = getHeight(), margin = w < 420 ? 10 : 16;
        const bool landscape = w >= 600 && h < 420;
        headerHeight = h < 350 ? 36 : 46;
        const int presetWidth = w < 500 ? w - 2 * margin : juce::jmin(300, w / 2);
        preset.setBounds(w - margin - presetWidth, headerHeight + 6, presetWidth, 44);
        const int top = preset.getBottom() + 10, bottom = h - 38;
        juce::Rectangle<int> controls;
        if (landscape)
        {
            const int plotWidth = juce::jlimit(230, 430, int(w * .45f));
            reduction.setBounds(margin, top, plotWidth, bottom - top);
            controls = {margin + plotWidth + 10, top, w - 2 * margin - plotWidth - 10, bottom - top};
        }
        else
        {
            const int available = bottom - top;
            const int dialHeight = juce::jlimit(90, 190, available * 2 / 5);
            reduction.setBounds(margin, top, w - 2 * margin, juce::jmax(1, available - dialHeight - 8));
            controls = {margin, reduction.getBottom() + 8, w - 2 * margin, dialHeight};
        }
        // Frequency -> threshold -> range, following the audible workflow.
        for (int i = 0; i < 3; ++i)
        {
            const int left = controls.getX() + controls.getWidth() * i / 3;
            const int right = controls.getX() + controls.getWidth() * (i + 1) / 3;
            auto bounds = juce::Rectangle<int>(left + 2, controls.getY() + 24,
                right - left - 4, juce::jmax(44, controls.getHeight() - 44));
            knobs[size_t(i)].setBounds(bounds);
            knobs[size_t(i)].setTextBoxStyle(juce::Slider::TextBoxBelow, false,
                juce::jmin(106, bounds.getWidth()), 24);
        }
        repaint();
    }
   #if !defined(APEX_LITE) || !APEX_LITE
    void visibilityChanged() override { updateActivity(); }
    void parentHierarchyChanged() override { updateActivity(); }
   #endif
    void advance(double delta)
    {
        const auto meter = processor.consumeMeter();
       #if defined(APEX_LITE) && APEX_LITE
        // A peak may have been exchanged just before the audio writer
        // published the next sequence number.
        const bool fresh = meter.sequence != lastSequence || meter.reductionDb > 0;
       #else
        const bool fresh = meter.sequence != lastSequence;
       #endif
        idleSeconds = fresh ? 0 : idleSeconds + delta;
        if (fresh) lastMeasured = juce::jmax(meter.reductionDb, meter.blockDb);
        lastSequence = meter.sequence;
       #if defined(APEX_LITE) && APEX_LITE
        reduction.advance(lastMeasured, idleSeconds < .2, delta, meter.detectorGain);
       #else
        reduction.advance(lastMeasured, idleSeconds < .2, delta);
       #endif
        syncPreset();
    }
    juce::Slider& control(int i) { return knobs[size_t(i)]; }
    ReductionView& visual() { return reduction; }
    juce::TextButton& presetButton() { return preset; }
private:
   #if defined(APEX_LITE) && APEX_LITE
    // The mobile host attaches the editor before showing its embedded
    // window. Watch ancestor visibility, including minimise and restore.
    void componentMovedOrResized(bool, bool) override {}
    void componentPeerChanged() override {}
    void componentVisibilityChanged() override { updateActivity(); }
    void onPresentationTick(double delta) override { if (active) advance(delta); }
   #else
    void onPresentationTick(double delta) override { advance(delta); }
   #endif
    void updateActivity()
    {
        const bool showing = isShowing();
        if (showing == active) return;
        active = showing;
        auto& clock = DAW::ApexPresentationClock::instance();
       #if defined(APEX_LITE) && APEX_LITE
        if (showing)
        {
            // Start from the next audio block. A peak collected while the
            // editor was closed has no timestamp in the visible history.
            lastSequence = processor.consumeMeter().sequence;
            lastMeasured = 0;
            idleSeconds = 1;
            reduction.resetHistory();
        }
       #endif
        if (showing) clock.requestContinuousUpdate(this); else clock.releaseContinuousUpdate(this);
    }
    void syncPreset()
    {
        const auto program = processor.getCurrentProgram();
        const bool modified = processor.modified();
        if (program == captionProgram && modified == captionModified) return;
        captionProgram = program;
        captionModified = modified;
        auto name = processor.getProgramName(program);
        if (modified) name += " *";
        name += "  " + juce::String::charToString(0x2304);
        if (preset.getButtonText() != name) preset.setButtonText(name);
    }
    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    inline static constexpr const char* labels[] = {"FREQUENCY", "THRESHOLD", "MAX REDUCTION"};
    inline static constexpr const char* hints[] = {"Where the S lives", "When to reduce", "How much at most"};
    inline static constexpr const char* tooltips[] = {
        "Choose where the harsh S sound starts. Double-tap to reset. Type Hz or kHz for precision.",
        "Lower this to catch more sibilance. Watch the reduction readout. Double-tap to reset.",
        "Limit high-frequency reduction to keep the voice natural. Double-tap to reset."};
    inline static constexpr const char* presetHints[] = {
        "Original settings", "Light control, up to 3 dB", "Everyday lead vocals, up to 6 dB",
        "Pronounced S sounds, up to 10 dB", "Upper sibilance, up to 4 dB",
        "Lower sh and ch sounds", "Up-front consonants", "Layered backing tracks",
        "Bright microphone peaks", "Light top-end control",
       #if defined(APEX_LITE) && APEX_LITE
        "Low-level vocals before gain or compression",
       #endif
    };
    static_assert(std::size(presetHints)==std::size(Processor::presetNames));
    int captionProgram = -1;
    bool captionModified = false;
    Processor& processor;
    SpaceUI::InstrumentEffectLook skin{SpaceUI::sibilanceFinish};
    ReductionView reduction{skin};
    std::array<DAW::NativeParameterSlider, 3> knobs;
    std::array<std::unique_ptr<Attachment>, 3> attachments;
    juce::TextButton preset;
    int headerHeight = 46;
    uint32_t lastSequence = 0;
    float lastMeasured = 0;
    double idleSeconds = 1;
    bool active = false;
};
inline juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
}
