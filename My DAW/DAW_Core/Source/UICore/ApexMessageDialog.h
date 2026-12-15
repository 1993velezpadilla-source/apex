#pragma once
#include <JuceHeader.h>

namespace DAW::UI
{
// A modal child of the app surface. Bounds follow rotation and safe-area layout;
// text wraps inside the surface rather than widening a native AlertWindow.
class ApexMessageDialog final : public juce::Component
{
public:
    static void show(juce::Component& anchor, juce::String title, juce::String message,
                     juce::String accept = "OK", juce::String cancel = {},
                     std::function<void(int)> completion = {})
    {
        auto* root = anchor.getTopLevelComponent();
        if (auto* window = dynamic_cast<juce::ResizableWindow*>(root))
            if (window->getContentComponent()) root = window->getContentComponent();
        if (!root) return;
        auto* dialog = new ApexMessageDialog(std::move(title), std::move(message),
                                             std::move(accept), std::move(cancel), std::move(completion));
        root->addAndMakeVisible(dialog);
        dialog->setBounds(root->getLocalBounds());
        dialog->toFront(true);
        dialog->enterModalState(true, nullptr, true);
    }

    ApexMessageDialog(juce::String title, juce::String message, juce::String accept,
                      juce::String cancel, std::function<void(int)> completion)
        : title_(std::move(title)), completion_(std::move(completion))
    {
        body_.setMultiLine(true, true);
        body_.setReadOnly(true);
        body_.setCaretVisible(false);
        body_.setPopupMenuEnabled(false);
        body_.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        body_.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        body_.setColour(juce::TextEditor::textColourId, juce::Colours::white);
        body_.setFont(juce::Font(juce::FontOptions(15.0f)));
        body_.setText(message);
        addAndMakeVisible(body_);
        accept_.setButtonText(accept); cancel_.setButtonText(cancel);
        addAndMakeVisible(accept_); addChildComponent(cancel_);
        cancel_.setVisible(cancel.isNotEmpty());
        accept_.onClick = [this] { finish(1); };
        cancel_.onClick = [this] { finish(0); };
    }
    void parentSizeChanged() override { if (auto* p = getParentComponent()) setBounds(p->getLocalBounds()); }
    void resized() override
    {
        panel_ = juce::Rectangle<int>(juce::jmax(1, juce::jmin(480, getWidth() - 24)),
                                      juce::jmax(1, juce::jmin(310, getHeight() - 24)))
                    .withCentre(getLocalBounds().getCentre());
        auto a = panel_.reduced(16);
        a.removeFromTop(48);
        auto row = a.removeFromBottom(48);
        const int w = cancel_.isVisible() ? (row.getWidth() - 8) / 2 : row.getWidth();
        accept_.setBounds(row.removeFromLeft(w)); row.removeFromLeft(8);
        cancel_.setBounds(row);
        a.removeFromBottom(12); body_.setBounds(a);
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xb0000000));
        g.setColour(juce::Colour(0xff11131e)); g.fillRoundedRectangle(panel_.toFloat(), 12);
        g.setColour(juce::Colour(0xffc53684)); g.drawRoundedRectangle(panel_.toFloat(), 12, 1.5f);
        g.setColour(juce::Colours::white); g.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
        g.drawFittedText(title_, panel_.reduced(16).removeFromTop(40), juce::Justification::centredLeft, 2, 1.0f);
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey) { finish(0); return true; }
        return false;
    }
private:
    void finish(int result)
    {
        auto cb = std::move(completion_);
        exitModalState(result);
        if (cb) cb(result);
    }
    juce::String title_;
    std::function<void(int)> completion_;
    juce::Rectangle<int> panel_;
    juce::TextEditor body_;
    juce::TextButton accept_, cancel_;
};
}
