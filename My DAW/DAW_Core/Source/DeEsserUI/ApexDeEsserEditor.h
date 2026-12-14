#pragma once
#include <JuceHeader.h>
#include "../DeEsserCore/ApexDeEsserProcessor.h"
#include "../PluginHostCore/ApexSpaceLookAndFeel.h"
#include "../UICore/ApexPresentationClock.h"
#include <array>

namespace APEX::DeEsser
{
// Larger responsive dials share the APEX materials without changing other editors.
class DialSkin final : public juce::LookAndFeel_V4
{
public:
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
                          float position, float start, float end, juce::Slider& slider) override
    {
        const float radius = juce::jlimit(10.f, 66.f, juce::jmin(w, h) * .36f);
        const float cx = x + w * .5f, cy = y + h * .5f;
        const auto body = juce::Rectangle<float>(radius * 2, radius * 2).withCentre({cx, cy});
        const auto colour = slider.getName() == "THRESHOLD" ? APEX::SpaceUI::accent() : APEX::SpaceUI::violet();
        g.setColour(juce::Colour(0x88000000)); g.fillEllipse(body.translated(0, 4).expanded(3));
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff493753), body.getTopLeft(),
                                             juce::Colour(0xff15101e), body.getBottomRight(), false));
        g.fillEllipse(body);
        g.setColour(juce::Colour(0xff685475)); g.drawEllipse(body.reduced(3), .8f);
        auto arc = [&](float finish, juce::Colour c, float width) {
            juce::Path p; p.addCentredArc(cx, cy, radius + 3, radius + 3, 0, start, finish, true);
            g.setColour(c); g.strokePath(p, juce::PathStrokeType(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };
        const float angle = start + (end - start) * position;
        arc(end, juce::Colour(0xff3c2c49), 3);
        arc(angle, colour.withAlpha(.12f), 7); arc(angle, colour, 2.5f);
        g.setColour(juce::Colour(0xfff1eaf8));
        g.drawLine(cx + std::sin(angle) * radius * .62f, cy - std::cos(angle) * radius * .62f,
                   cx + std::sin(angle) * radius * .85f, cy - std::cos(angle) * radius * .85f, 2);
    }
};

// The plot is measured high-band attenuation, not a fabricated spectrum.
class ReductionView final : public juce::Component
{
public:
    void advance(float measuredDb, bool receiving, double delta)
    {
        const float dt = float(juce::jlimit(.001, .1, delta));
        const float target = receiving ? measuredDb : 0;
        reduction += (target - reduction) * (1 - std::exp(-dt / (target > reduction ? .018f : .18f)));
        active = receiving;
        accumulator += dt;
        // Fixed eight-second history, independent of display refresh rate.
        if (accumulator >= 1.0f / 30)
        {
            accumulator = std::fmod(accumulator, 1.0f / 30);
            history[write] = receiving ? measuredDb : 0;
            write = (write + 1) % history.size();
        }
        repaint();
    }
    float displayedReduction() const noexcept { return reduction; }
    void paint(juce::Graphics& g) override
    {
        using namespace APEX::SpaceUI;
        surface(g, getLocalBounds());
        const bool shortView = getHeight() < 190;
        const int inset = getWidth() < 350 ? 14 : 20;
        auto content = getLocalBounds().reduced(inset, 12);
        auto title = content.removeFromTop(18);
        text(g, "SIBILANCE REDUCTION", title, 10, muted());
        auto value = content.removeFromTop(shortView ? 42 : 62);
        text(g, juce::String(reduction < .05f ? 0 : -reduction, 1),
             value.removeFromLeft(juce::jmin(shortView ? 96 : 130, value.getWidth() - 30)),
             shortView ? 34.f : 48.f, reduction > .1f ? accent() : violet());
        text(g, "dB", value, 14, muted());
        const juce::String status = !active ? "WAITING FOR AUDIO"
            : reduction > .1f ? "TAMING THE S" : "BELOW THRESHOLD";
        text(g, status, content.removeFromTop(18), 10,
             reduction > .1f ? accent() : muted());
        auto plot = content.withTrimmedTop(shortView ? 8 : 16).withTrimmedBottom(18).toFloat();
        if (plot.getHeight() < 15) return;
        const auto y = [&](float db) { return plot.getY() + juce::jlimit(0.f, 18.f, db) / 18.f * plot.getHeight(); };
        const auto right = plot.getRight() - 24;
        for (int db : {0, 6, 12, 18})
        {
            g.setColour(juce::Colour(0xff30263d));
            g.drawHorizontalLine(juce::roundToInt(y(float(db))), plot.getX(), right);
            text(g, juce::String(db), {juce::roundToInt(right + 5), juce::roundToInt(y(float(db))) - 7, 22, 14}, 9, muted());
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
        g.setGradientFill(juce::ColourGradient(accent().withAlpha(.26f), plot.getTopLeft(),
                                             violet().withAlpha(.03f), plot.getBottomLeft(), false));
        g.fillPath(fill);
        g.setColour(accent().withAlpha(.10f)); g.strokePath(line, juce::PathStrokeType(6));
        g.setColour(accent()); g.strokePath(line, juce::PathStrokeType(1.8f));
        text(g, "8 seconds", {inset, getHeight() - 24, 100, 16}, 9, muted());
        text(g, "NOW", {getWidth() - inset - 58, getHeight() - 24, 58, 16}, 9, muted(), juce::Justification::centredRight);
    }
private:
    std::array<float, 240> history{};
    size_t write = 0;
    float reduction = 0, accumulator = 0;
    bool active = false;
};

class Editor final : public juce::AudioProcessorEditor,
                     private DAW::ApexPresentationClock::TickReceiver
{
public:
    explicit Editor(Processor& p) : juce::AudioProcessorEditor(&p), processor(p)
    {
        setOpaque(true); setLookAndFeel(&skin);
        addAndMakeVisible(reduction);
        for (int i = 0; i < 3; ++i)
        {
            auto& knob = knobs[size_t(i)];
            knob.setName(labels[i]);
            knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            APEX::SpaceUI::styleDial(knob);
            knob.setLookAndFeel(&dialSkin);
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
        DAW::ApexPresentationClock::instance().removeReceiver(this);
        for (auto& knob : knobs) knob.setLookAndFeel(nullptr);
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
        header(g, {0, 0, getWidth(), headerHeight}, "De-Esser");
        for (int i = 0; i < 3; ++i)
        {
            auto bounds = knobs[size_t(i)].getBounds();
            text(g, labels[i], bounds.withY(bounds.getY() - 21).withHeight(18), 11,
                 i == 1 ? accent() : muted(), juce::Justification::centred);
            text(g, hints[i], {bounds.getX(), bounds.getBottom() + 2, bounds.getWidth(), 16}, 9,
                 muted(), juce::Justification::centred);
        }
        text(g, "Lower Threshold until the S feels natural.",
             {8, getHeight() - 28, getWidth() - 16, 20}, 11, muted(), juce::Justification::centred);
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
    void visibilityChanged() override { updateActivity(); }
    void parentHierarchyChanged() override { updateActivity(); }
    void advance(double delta)
    {
        const auto meter = processor.consumeMeter();
        const bool fresh = meter.sequence != lastSequence;
        idleSeconds = fresh ? 0 : idleSeconds + delta;
        if (fresh) lastMeasured = juce::jmax(meter.reductionDb, meter.blockDb);
        lastSequence = meter.sequence;
        reduction.advance(lastMeasured, idleSeconds < .2, delta);
        syncPreset();
    }
    juce::Slider& control(int i) { return knobs[size_t(i)]; }
    ReductionView& visual() { return reduction; }
    juce::TextButton& presetButton() { return preset; }
private:
    void onPresentationTick(double delta) override { advance(delta); }
    void updateActivity()
    {
        const bool showing = isShowing();
        if (showing == active) return;
        active = showing;
        auto& clock = DAW::ApexPresentationClock::instance();
        if (showing) clock.requestContinuousUpdate(this); else clock.releaseContinuousUpdate(this);
    }
    void syncPreset()
    {
        auto name = processor.getProgramName(processor.getCurrentProgram());
        if (processor.modified()) name += " *";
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
        "Pronounced S sounds, up to 10 dB", "Upper sibilance, up to 4 dB"};
    Processor& processor;
    APEX::SpaceUI::LookAndFeel skin;
    DialSkin dialSkin;
    ReductionView reduction;
    std::array<juce::Slider, 3> knobs;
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
