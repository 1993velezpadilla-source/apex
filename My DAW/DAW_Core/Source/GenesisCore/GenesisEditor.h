#pragma once
#include "../BubblegumKnobCore/DialSlider.h"
#include "../UICore/GraphicsQuality.h"
#include "../UICore/VisualRepaint.h"
#include "../PluginHostCore/ApexLitePluginPaint.h"

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <memory>

namespace APEX::Genesis {

class Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
    using Rect = juce::Rectangle<int>;
    using Box = juce::Rectangle<float>;
    using Colour = juce::Colour;
    using Graphics = juce::Graphics;
    using Align = juce::Justification;
    using State = juce::AudioProcessorValueTreeState;
    inline static const Colour silk { 0xfff8eee2 }, champagne { 0xffe8c69a }, rose { 0xffff529f },
                               dark { 0xff100f14 }, ash { 0xffaaa7b2 }, ice { 0xff86e1dd };

    static void label(Graphics& g, const juce::String& s, Rect r, float height, Colour c,
                      Align align = Align::centred, bool bold = true)
    {
        if (r.isEmpty()) return;
        g.setColour(c);
        g.setFont(juce::FontOptions(juce::jmin(height, float(r.getHeight())), bold ? juce::Font::bold : juce::Font::plain));
        g.drawFittedText(s, r, align, 1, 0.76f);
    }

    static void circle(Graphics& g, Box r, Colour top, Colour bottom, bool radial = false)
    {
        if (::DAW::graphics::isLite())
        {
            juce::ignoreUnused(bottom,radial);
            g.setColour(top);
        }
        else
        {
            g.setGradientFill(juce::ColourGradient(top, r.getCentreX(), radial ? r.getCentreY() : r.getY(),
                                                   bottom, r.getCentreX(), r.getBottom(), radial));
        }
        g.fillEllipse(r);
    }

    // The artwork and the hit region remain independent so the whole tile
    // can be dragged even when the physical dial is small.
    class Dial final : public ::DAW::DialSlider
    {
    public:
        void bind(State& state, const char* id, const char* caption, bool principal = false)
        {
            master = principal;
            setName(caption);
            setSliderStyle(juce::Slider::RotaryVerticalDrag);
            setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            setMouseDragSensitivity(principal ? 240 : 174);
            setVelocityBasedMode(false);
            attachment = std::make_unique<State::SliderAttachment>(state, id, *this);
        }

        void setActivity(float value)
        {
            const int next = juce::jlimit(0, 12, juce::roundToInt(12.0f * value));
            if (activity == next) return;
            activity = next;
            const int side = juce::jmin(getWidth(), getHeight());
            repaint(getLocalBounds().withSizeKeepingCentre(side, side));
        }

        void paint(Graphics& g) override
        {
            auto r = getLocalBounds();
            const auto size = juce::jlimit(10, 16, r.getHeight() / 8);
            // Keep the labels near the hardware on tall desktops, while the
            // whole component remains an active touch/drag area.
            const int spare = r.getHeight() - r.getWidth() - (master ? 90 : 76);
            if (spare > 0) r.reduce(0, spare / 2);
            auto caption = r.removeFromTop(size + 2);
            auto value = r.removeFromBottom(master ? juce::jlimit(14, 28, getHeight() / 7) : size + 3);
            const auto diameter = float(juce::jmin(r.getWidth(), r.getHeight())) - 2.0f;
            const auto v = getValue();
            const auto normal = float(valueToProportionOfLength(v));
            const auto centre = float(valueToProportionOfLength(juce::jlimit(getMinimum(), getMaximum(), 0.0)));
            const auto colour = master ? rose : champagne;

            label(g, getName(), caption, float(size), ash);
            const auto readout = master ? juce::String(juce::roundToInt(v)) + "%"
                                        : juce::String(v > 0.049 ? "+" : "") + juce::String(std::abs(v) < 0.05 ? 0.0 : v, 1)
                                            + (getWidth() >= 68 ? " dB" : "");
            label(g, readout, value, float(value.getHeight()), master ? colour : silk);
            const float x = r.toFloat().getCentreX(), y = r.toFloat().getCentreY();
            if (diameter < 24.0f)
            {
                if (r.getHeight() >= 4)
                {
                    auto slot = r.toFloat().withSizeKeepingCentre(float(r.getWidth()) * 0.76f, 3.0f);
                    g.setColour(ash.withAlpha(0.25f));
                    g.fillRoundedRectangle(slot, 1.5f);
                    g.setColour(colour);
                    g.fillRoundedRectangle(slot.withWidth(slot.getWidth() * normal), 1.5f);
                }
                return;
            }

            const auto radius = diameter * 0.5f;
            auto box = [x, y, radius](float scale) {
                float d = radius * scale;
                return Box(x - d, y - d, 2.0f * d, 2.0f * d);
            };
            constexpr auto sweep = 2.35f;
            auto angle = [](float n) { return (2.0f * n - 1.0f) * 2.35f; };
            auto tick = [&](float a, float inner, float outer, float weight, Colour c) {
                const float dx = radius * std::sin(a), dy = -radius * std::cos(a);
                g.setColour(c);
                g.drawLine(x + inner * dx, y + inner * dy, x + outer * dx, y + outer * dy, weight);
            };
            if (::DAW::graphics::isLite())
            {
                LitePluginPaint::dial(g,x,y,radius*.87f,-sweep,sweep,normal,colour,centre);
            }
            else
            {
                auto ring = [&](float start, float end, Colour c) {
                    if (std::abs(end - start) < 0.0001f) return;
                    juce::Path p;
                    p.addCentredArc(x, y, radius * 0.87f, radius * 0.87f, 0.0f,
                                    juce::jmin(start, end), juce::jmax(start, end), true);
                    g.setColour(c);
                    g.strokePath(p, juce::PathStrokeType(juce::jlimit(1.8f, 4.0f, radius * 0.06f),
                                                          juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                };
                if (diameter > 42.0f)
                {
                    const int count = diameter > 114.0f ? 40 : 12;
                    for (int i = 0; i <= count; ++i)
                    {
                        const bool major = i % (count / 4) == 0;
                        tick(angle(float(i) / float(count)), 0.945f, major ? 1.0f : 0.974f, major ? 1.5f : 0.9f,
                             major ? champagne : ash.withAlpha(0.55f));
                    }
                }
                ring(-sweep, sweep, Colour(0xff393740));
                ring(angle(centre), angle(normal), colour);
                circle(g, box(0.79f), Colour(0xff050509), Colour(0xff313038));
                circle(g, box(0.735f), champagne, Colour(0xff654f40));
                circle(g, box(0.701f), Colour(0xff3a3742), Colour(0xff111017));
            }
            if (master && diameter > 56.0f)
            {
                circle(g, box(0.62f), rose.withAlpha(0.19f + 0.22f * normal + 0.042f * float(activity)), rose.withAlpha(0.0f), true);
                juce::Path eye;
                const float w = radius * 0.49f, h = radius * 0.333f;
                eye.startNewSubPath(x - w, y);
                eye.cubicTo(x - w * 0.35f, y - h, x + w * 0.35f, y - h, x + w, y);
                eye.cubicTo(x + w * 0.35f, y + h, x - w * 0.35f, y + h, x - w, y);
                eye.closeSubPath();
                g.setColour(dark);
                g.fillPath(eye);
                g.setColour(champagne);
                g.strokePath(eye, juce::PathStrokeType(juce::jmax(1.2f, radius * 0.019f)));
                circle(g, box(0.211f), silk, rose, true);
                g.setColour(dark);
                g.fillEllipse(box(0.11f));
                g.setColour(silk);
                g.fillEllipse(box(0.042f).translated(-radius * 0.06f, -radius * 0.09f));
            }
            if (!::DAW::graphics::isLite())
            {
                tick(angle(normal), master ? 0.54f : 0.30f, 0.69f, juce::jlimit(1.7f, 4.0f, radius * 0.065f), colour);
            }
        }

    private:
        bool master = false;
        int activity = 0;
        std::unique_ptr<State::SliderAttachment> attachment;
    };

    class Switch final : public juce::TextButton
    {
    public:
        void bind(State& state, const char* id, const char* caption)
        {
            setName(caption);
            setButtonText(caption);
            setClickingTogglesState(true);
            attachment = std::make_unique<State::ButtonAttachment>(state, id, *this);
        }

        void paintButton(Graphics& g, bool hover, bool pressed) override
        {
            const bool active = getToggleState();
            auto body = getLocalBounds().toFloat().reduced(1.0f);
            const Colour c = active ? accent : ash;
            g.setColour(pressed ? c.withAlpha(0.28f) : active ? c.withAlpha(0.13f) : dark);
            g.fillRoundedRectangle(body, 6.0f);
            g.setColour(c.withAlpha(hover || hasKeyboardFocus(false) ? 0.90f : active ? 0.53f : 0.29f));
            g.drawRoundedRectangle(body, 6.0f, 1.0f);
            auto r = getLocalBounds().reduced(3, 3);
            if (getWidth() >= 115)
            {
                g.setColour(active ? c : Colour(0xff514c57));
                g.fillEllipse(r.removeFromLeft(24).toFloat().withSizeKeepingCentre(6.0f, 6.0f));
            }
            label(g, getButtonText(), r, getWidth() < 108 ? 12.0f : 15.0f, c);
        }

        Colour accent = champagne;
    private:
        std::unique_ptr<State::ButtonAttachment> attachment;
    };

    static void styleSelector(juce::ComboBox& choice)
    {
        choice.setColour(juce::ComboBox::backgroundColourId, dark);
        choice.setColour(juce::ComboBox::textColourId, silk);
        choice.setColour(juce::ComboBox::outlineColourId, Colour(0xff49444a));
        choice.setColour(juce::ComboBox::arrowColourId, champagne);
        choice.setJustificationType(Align::centred);
        choice.setScrollWheelEnabled(false);
    }

public:
    explicit Editor(Processor& p) : AudioProcessorEditor(&p), proc(p)
    {
        setOpaque(true);
        constexpr const char* ids[] = { "low", "mid", "high", "input", "drive", "output" };
        constexpr const char* names[] = { "Low", "Mid", "High", "Input", "Drive", "Output" };
        for (size_t i = 0; i < dials.size(); ++i)
        {
            dials[i].bind(p.state, ids[i], names[i]);
            addAndMakeVisible(dials[i]);
        }
        amount.bind(p.state, "amount", "AMOUNT", true);
        addAndMakeVisible(amount);

        character.bind(p.state, "character", "Character");
        limiter.bind(p.state, "limiter", "Limiter");
        external.bind(p.state, "external", "Sidechain");
        bypass.bind(p.state, "bypass", "Bypass");
        bypass.accent = rose;
        external.accent = ice;
        external.setTooltip("External sidechain for multiband dynamics");
        for (auto* button : { &character, &limiter, &external, &bypass })
            addAndMakeVisible(*button);

        quality.setName("Oversampling");
        quality.setTooltip("Oversampling");
        quality.addItemList(juce::StringArray { "1x", "2x", "4x", "8x" }, 1);
        qualityBinding = std::make_unique<State::ComboBoxAttachment>(p.state, "quality", quality);
        preset.setName("Factory preset");
        preset.setTextWhenNothingSelected("Custom");
        for (int i = 0; i < p.getNumPrograms(); ++i)
            preset.addItem(p.getProgramName(i), i + 1);
        programIndex = p.matchingPreset();
        preset.setSelectedItemIndex(programIndex, juce::dontSendNotification);
        preset.onChange = [this] {
            const int selected = preset.getSelectedItemIndex();
            if (selected >= 0 && selected < proc.getNumPrograms())
            {
                proc.setCurrentProgram(selected);
                programIndex = selected;
            }
        };
        for (auto* menu : { &quality, &preset })
        {
            styleSelector(*menu);
            addAndMakeVisible(*menu);
        }
        setResizable(true, false);
        setResizeLimits(300, 250, 1800, 1400);
        setSize(970, 470);
        startTimerHz(24);
    }

    ~Editor() override { stopTimer(); }

    void resized() override
    {
        const int w = getWidth(), h = getHeight();
        const bool stacked = h >= 445 && float(h) >= float(w) * 0.98f;
        const int gap = juce::jlimit(4, 16, juce::jmin(w, h) / (stacked ? 44 : 36));
        const int control = juce::jlimit(34, 49, h / (stacked ? 11 : 9));
        auto area = getLocalBounds().reduced(gap);
        auto head = area.removeFromTop(control);
        bypass.setBounds(head.removeFromRight(juce::jlimit(60, 120, w / 6)));
        head.removeFromRight(gap);
        preset.setBounds(head.removeFromRight(juce::jlimit(110, 280, int(0.48f * float(head.getWidth())))));
        title = head.reduced(gap / 2, 0);

        auto foot = area.removeFromBottom(control);
        const int unit = (foot.getWidth() - 3 * gap) / 4;
        quality.setBounds(foot.removeFromRight(juce::jlimit(57, 118, unit)));
        foot.removeFromRight(gap);
        const int width = (foot.getWidth() - 2 * gap) / 3;
        for (auto* button : { &character, &limiter, &external })
        {
            button->setBounds(foot.removeFromLeft(width));
            foot.removeFromLeft(gap);
        }
        area.reduce(0, gap);
        if (!stacked && w < 430)
        {
            // Split the two banks below the controls on very small host windows.
            // Keep the gain dials at least 44 x 44 even at the minimum size.
            auto banks = area.removeFromBottom(juce::jlimit(60, 98, area.getHeight() / 3));
            area.removeFromBottom(gap);
            panels[0] = banks.removeFromLeft((banks.getWidth() - gap) / 2);
            banks.removeFromLeft(gap);
            panels[1] = banks;
            amount.setBounds(area.removeFromRight(area.getWidth() * 38 / 100));
            const int height = area.getHeight() / 2;
            const int widthPerDial = area.getWidth() / 3;
            for (size_t pane = 0; pane < panels.size(); ++pane)
            {
                auto row = area.removeFromTop(height);
                auto meters = panels[pane].reduced(4, 1);
                const int line = meters.getHeight() / 3;
                for (size_t i = 0; i < 3; ++i)
                {
                    dials[pane * 3 + i].setBounds(row.removeFromLeft(widthPerDial));
                    bars[pane * 3 + i] = meters.removeFromTop(line);
                }
            }
            return;
        }
        if (stacked)
        {
            const int available = area.getHeight() - 2 * gap;
            const int row = juce::jmax(available / 3, 92 + 2 * (gap / 2));
            panels[1] = area.removeFromBottom(row);
            area.removeFromBottom(gap);
            panels[0] = area.removeFromBottom(row);
            area.removeFromBottom(gap);
            amount.setBounds(area);
        }
        else
        {
            const int side = (area.getWidth() - 2 * gap) * (w < 500 ? 38 : 35) / 100;
            panels[0] = area.removeFromLeft(side);
            panels[1] = area.removeFromRight(side);
            amount.setBounds(area.reduced(gap, 0));
        }
        for (size_t pane = 0; pane < panels.size(); ++pane)
        {
            auto body = panels[pane].reduced(gap / 2);
            auto meters = body.removeFromBottom(juce::jlimit(48, 118, body.getHeight() * 39 / 100));
            const int dialWidth = body.getWidth() / 3, rowHeight = meters.getHeight() / 3;
            for (size_t i = 0; i < 3; ++i)
            {
                const auto index = pane * 3 + i;
                dials[index].setBounds(body.removeFromLeft(dialWidth));
                bars[index] = meters.removeFromTop(rowHeight).reduced(gap / 2, 0);
            }
        }
    }

    void paint(Graphics& g) override
    {
        if (::DAW::graphics::isLite())
        {
            g.fillAll(LitePluginPaint::panel);
        }
        else
        {
            g.setGradientFill(juce::ColourGradient(Colour(0xff25232a), 0.0f, 0.0f, dark, 0.0f, float(getHeight()), false));
            g.fillAll();
        }
        auto r = title;
        if (r.getWidth() > 210)
            label(g, "APEX", r.removeFromLeft(60), 16.0f, champagne, Align::centredLeft);
        label(g, "GENESIS", r, getWidth() < 470 ? 19.0f : 28.0f, silk, Align::centredLeft);
        for (const auto& panel : panels)
        {
            if (::DAW::graphics::isLite())
            {
                if(g.clipRegionIntersects(panel))
                    LitePluginPaint::plate(g,panel.toFloat(),LitePluginPaint::canvas);
            }
            else
            {
                g.setColour(Colour(0xff15141a));
                g.fillRoundedRectangle(panel.toFloat(), 10.0f);
                g.setColour(Colour(0xff3b383f));
                g.drawRoundedRectangle(panel.toFloat().reduced(0.5f), 10.0f, 1.0f);
            }
        }
        for (size_t i = 0; i < bars.size(); ++i) paintMeter(g, i);
    }

    void sampleMeters()
    {
        auto decay = [](float old, float fresh) { return juce::jmax(fresh, old - 1.3f); };
        for (size_t i = 0; i < 3; ++i) readings[i] = decay(readings[i], proc.gr[i].exchange(0.0f));
        readings[4] = decay(readings[4], proc.limiterGr.exchange(0.0f));
        auto db = [](float v) { return juce::Decibels::gainToDecibels(v, -60.0f); };
        readings[3] = decay(readings[3], db(proc.inputPeak.exchange(0.0f)));
        readings[5] = decay(readings[5], db(proc.outputPeak.exchange(0.0f)));
        inputRms = db(proc.inputRms.load());
        outputRms = db(proc.outputRms.load());
        const bool ext = external.getToggleState();
        const auto status = ext ? (proc.sidechainActive.load() ? "SC Ext" : "SC Wait") : "SC Int";
        if (external.getButtonText() != status) external.setButtonText(status);
        const int program = proc.matchingPreset();
        if (program != programIndex && !preset.isPopupActive())
        {
            programIndex = program;
            preset.setSelectedItemIndex(program, juce::dontSendNotification);
        }
        amount.setActivity(bypass.getToggleState() ? 0.0f : (outputRms + 40.0f) / 34.0f);
        if (!paintClock.due()) return;
        for (size_t i = 0; i < bars.size(); ++i)
        {
            if (readings[i] != painted[i] || (i == 3 && inputRms != paintedInput)
                || (i == 5 && outputRms != paintedOutput))
                repaint(bars[i]);
        }
        painted = readings;
        paintedInput = inputRms;
        paintedOutput = outputRms;
    }

private:
    void timerCallback() override { if (isShowing()) sampleMeters(); }

    void paintMeter(Graphics& g, size_t i) const
    {
        auto r = bars[i];
        if (r.isEmpty()) return;
        if (::DAW::graphics::isLite() && !g.clipRegionIntersects(r.expanded(4))) return;
        constexpr const char* full[] = { "Low GR", "Mid GR", "High GR", "In Peak", "Limit GR", "Out Peak" };
        constexpr const char* compact[] = { "Lo", "Mid", "Hi", "In", "Lim", "Out" };
        const bool wide = r.getWidth() >= 205;
        const bool level = i == 3 || i == 5;
        const float v = readings[i];
        const float font = wide && r.getHeight() >= 20 ? 14.0f : 11.0f;
        label(g, wide ? full[i] : compact[i], r.removeFromLeft(wide ? 65 : 23), font, ash, Align::centredLeft);
        auto value = r.removeFromRight(wide ? 71 : 33);
        auto readout = level && v < -59.9f ? juce::String("-inf") : juce::String(std::abs(v)<0.05f ? 0.f : (level ? v : -v), 1);
        const auto colour = level ? (v > 0 ? rose : ice) : (i == 4 ? rose : champagne);
        label(g, readout + (wide ? " dB" : ""), value, font, level && v > 0 ? rose : silk, Align::centredRight);

        auto bar = r.toFloat().withSizeKeepingCentre(float(r.getWidth()), juce::jlimit(4.0f, 9.0f, r.getHeight() * 0.30f));
        auto fraction = [level](float n) { return juce::jlimit(0.0f, 1.0f, level ? (n + 60.0f) / 60.0f : n / 12.0f); };
        auto segment = [&](float from, float to) {
            return bar.withTrimmedLeft(bar.getWidth() * from).withWidth((to - from) * bar.getWidth());
        };
        g.setColour(Colour(0xff383640));
        g.fillRect(bar);
        if (level)
        {
            g.setColour(colour.withAlpha(0.85f));
            g.fillRect(segment(0.0f, fraction(i == 3 ? inputRms : outputRms)));
            g.setColour(colour);
            if (v > -60.0f) g.fillRect(bar.withX(bar.getX() + fraction(v) * (bar.getWidth() - 2.0f)).withWidth(2.0f).expanded(0.0f, 2.0f));
        }
        else
        {
            g.setColour(colour);
            g.fillRect(segment(1.0f - fraction(v), 1.0f));
            // Working range, 1 to 3 dB of gain reduction. A guide only.
            g.setColour(ice.withAlpha(0.75f));
            g.drawRect(segment(1.0f - fraction(3.0f), 1.0f - fraction(1.0f)).expanded(0.0f, 2.0f), 1.0f);
        }
    }

    Processor& proc;
    Dial amount;
    std::array<Dial, 6> dials;
    Switch character, limiter, external, bypass;
    juce::ComboBox preset, quality;
    std::unique_ptr<State::ComboBoxAttachment> qualityBinding;
    int programIndex = -1;
    Rect title;
    std::array<Rect, 2> panels {};
    std::array<Rect, 6> bars {};
    std::array<float, 6> readings { 0, 0, 0, -60, 0, -60 };
    DAW::graphics::VisualRepaint paintClock;
    std::array<float, 6> painted { 0, 0, 0, -60, 0, -60 };
    float paintedInput = -60, paintedOutput = -60;
    float inputRms = -60, outputRms = -60;
};

inline juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }

} // namespace APEX::Genesis
