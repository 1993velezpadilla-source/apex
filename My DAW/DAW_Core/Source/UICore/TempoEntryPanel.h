#pragma once
#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <optional>

namespace DAW {

class TempoEntryPanel final : public juce::Component
{
public:
    TempoEntryPanel(double current, std::function<void(double)> change)
        : changeTempo_(std::move(change))
    {
        setSize(238, 146);
        addAndMakeVisible(entry_);
        addAndMakeVisible(tap_);
        addAndMakeVisible(apply_);
        entry_.setTitle("Tempo in BPM");
        entry_.setFont(juce::FontOptions(24.f, juce::Font::bold));
        entry_.setJustification(juce::Justification::centredLeft);
        entry_.setMultiLine(false);
        entry_.setSelectAllWhenFocused(true);
        entry_.setKeyboardType(juce::TextInputTarget::decimalKeyboard);
        entry_.setInputRestrictions(12);
        entry_.setText(formatBpm(current), false);
        entry_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff191925));
        entry_.setColour(juce::TextEditor::textColourId, juce::Colour(0xfffaf5fa));
        entry_.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colour(0xffff549e));
        entry_.onTextChange = [this] { apply_.setEnabled(readEntry().has_value()); };
        entry_.onReturnKey = [this] { apply(); };
        entry_.onEscapeKey = [this] { dismiss(); };
        tap_.setTriggeredOnMouseDown(true);
        tap_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff3b2b40));
        apply_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff823157));
        tap_.onClick = [this] { tapAt(juce::Time::getMillisecondCounterHiRes()); };
        apply_.onClick = [this] { apply(); };
    }

    static juce::String formatBpm(double bpm)
    {
        auto text = juce::String(bpm, 9).trimCharactersAtEnd("0");
        return text.endsWithChar('.') ? text + "0" : text;
    }

    void resized() override
    {
        entry_.setBounds(12, 36, getWidth() - 24, 45);
        auto buttons = getLocalBounds().reduced(12, 0).withY(90).withHeight(44);
        tap_.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2));
        apply_.setBounds(buttons.withTrimmedLeft(8));
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(juce::Colour(0xff101019));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 10.f);
        g.setFont(juce::FontOptions(15.f, juce::Font::bold));
        g.setColour(juce::Colour(0xffffbad8));
        g.drawText("Tempo", 12, 4, 80, 29, juce::Justification::centredLeft);
        g.setFont(12.f);
        g.setColour(juce::Colour(0xffc1bdc9));
        g.drawText("20 - 999 BPM", 90, 4, getWidth()-102, 29, juce::Justification::centredRight);
    }

    void tapAt(double now)
    {
        const double interval = now - lastTap_;
        if (lastTap_ >= 0.0 && interval < 60000.0 / 999.0) return;
        const bool newSequence = lastTap_ < 0.0 || interval > 3000.0;
        lastTap_ = now;
        if (newSequence)
        {
            used_ = next_ = 0;
            tap_.setButtonText("Tap again");
            return;
        }
        intervals_[next_] = interval;
        next_ = (next_ + 1) % intervals_.size();
        used_ = std::min(used_ + 1, intervals_.size());
        double sum = 0.0;
        for (size_t i = 0; i < used_; ++i) sum += intervals_[i];
        const double bpm = std::round(600000.0 * used_ / sum) / 10.0;
        entry_.setText(formatBpm(bpm), false);
        apply_.setEnabled(true);
        tap_.setButtonText("Tap tempo");
        changeTempo_(bpm);
    }

private:
    std::optional<double> readEntry() const
    {
        const auto value = entry_.getText().trim().replaceCharacter(',', '.');
        if (value.isEmpty() || !value.containsOnly("0123456789.")
            || value.indexOfChar('.') != value.lastIndexOfChar('.')) return {};
        const double bpm = value.getDoubleValue();
        if (bpm < 20.0 || bpm > 999.0) return {};
        return bpm;
    }
    void dismiss()
    {
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
    }
    void apply()
    {
        if (const auto bpm = readEntry())
        {
            dismiss();
            changeTempo_(*bpm);
        }
    }

    std::function<void(double)> changeTempo_;
    juce::TextEditor entry_;
    juce::TextButton tap_{"Tap tempo"}, apply_{"Apply"};
    std::array<double, 5> intervals_{};
    size_t used_ = 0, next_ = 0;
    double lastTap_ = -1.0;
};
}
