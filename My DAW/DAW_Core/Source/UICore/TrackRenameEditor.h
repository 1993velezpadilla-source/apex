#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "MixerHardware.h"

namespace DAW
{
// This component exists only for the duration of an inline rename. It owns
// no Track, and only dispatches a completed edit on the message thread.
class TrackRenameEditor final : public juce::Component
{
public:
    using Rect = juce::Rectangle<int>;
    struct Layout { Rect text, accept, cancel; };

    // At very low zoom the editor temporarily occupies the primary row.
    // It must never reach the track's virtual playlist/take rows below it.
    static bool usesWholeRow(int height) noexcept { return height < 50; }

    static Rect boundsFor(int width, int height) noexcept
    {
        const int lane = usesWholeRow(height) ? height : height / 2;
        const auto pad = hardware::headerInsets((float)width, (float)height);
        const int inset = juce::jmin((int)pad.x, juce::jmax(width / 12, (width - 80) / 2));
        const int h = juce::jmin(width < 150 ? 72 : 40, lane - (lane >= 44 ? 4 : 2));
        return {inset, (lane - h + 1) / 2, juce::jmax(0, width - 2 * inset), juce::jmax(0, h)};
    }

    static Layout layoutFor(Rect area) noexcept
    {
        // Give narrow portrait rows the full text width. The two key faces
        // are centred over separate, larger hit areas on the second line.
        if (area.getHeight() >= 44)
        {
            const auto text = area.removeFromTop(area.getHeight() * 46 / 100);
            const auto accept = area.removeFromLeft(area.getWidth() / 2);
            return {text, accept, area};
        }
        const int side = juce::jmin(40, area.getHeight() + 6, area.getWidth() / 4);
        const auto cancel = area.removeFromRight(side);
        const auto accept = area.removeFromRight(side);
        return {area, accept, cancel};
    }

    explicit TrackRenameEditor(const juce::String& initialName)
    {
        setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(editor);
        addAndMakeVisible(accept);
        addAndMakeVisible(cancel);
        editor.setName("Track name");
        editor.setMultiLine(false);
        editor.setJustification(juce::Justification::centredLeft);
        editor.setIndents(0, 0);
        editor.setBorder(juce::BorderSize<int>(1, 5, 1, 5));
        editor.setColour(juce::TextEditor::textColourId, juce::Colour(0xfffaf9f5));
        editor.setColour(juce::TextEditor::highlightColourId, juce::Colour(0xff745837));
        editor.setColour(juce::TextEditor::highlightedTextColourId, juce::Colours::white);
        editor.setColour(juce::CaretComponent::caretColourId, juce::Colour(0xffffdb94));
        editor.setFont(juce::Font(juce::FontOptions(14.f)));
        editor.setText(initialName, false);
        accept.onClick = editor.onReturnKey = [this] { close(true); };
        cancel.onClick = editor.onEscapeKey = [this] { close(false); };
        juce::Desktop::getInstance().addGlobalMouseListener(this);
    }

    ~TrackRenameEditor() override
    {
        juce::Desktop::getInstance().removeGlobalMouseListener(this);
    }

    void begin()
    {
        toFront(false);
        editor.grabKeyboardFocus();
        editor.selectAll();
    }

    void resized() override
    {
        const auto l = layoutFor(getLocalBounds());
        const auto fontSize = juce::jlimit(10.f, 15.f, l.text.getHeight() * .62f);
        if (editor.getFont().getHeight() != fontSize)
            editor.applyFontToAllText(juce::Font(juce::FontOptions(fontSize)));
        editor.setBounds(l.text);
        accept.setBounds(l.accept);
        cancel.setBounds(l.cancel);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this && !isParentOf(e.eventComponent))
            close(true);
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey) return false;
        close(false);
        return true;
    }

    void focusOfChildComponentChanged(FocusChangeType) override
    {
        if (!closing && !hasKeyboardFocus(true))
            juce::MessageManager::callAsync([weak = juce::Component::SafePointer<TrackRenameEditor>(this)]
            {
                if (weak && !weak->hasKeyboardFocus(true)) weak->close(true);
            });
    }

    void close(bool save)
    {
        if (closing) return;
        closing = true;
        const auto name = save ? editor.getText().trim() : juce::String{};
        setVisible(false);
        // The owner can remove this component or rebuild all track rows.
        // Let the originating key, pointer or focus event unwind first.
        juce::MessageManager::callAsync([weak = juce::Component::SafePointer<TrackRenameEditor>(this), name]
        {
            if (!weak) return;
            auto done = weak->finish;
            if (done) done(name);
        });
    }

    std::function<void(const juce::String&)> finish;

private:
    struct NameField final : juce::TextEditor
    {
        void paint(juce::Graphics& g) override
        {
            const auto box = getLocalBounds().toFloat().reduced(.8f, 1.5f);
            if (box.isEmpty()) return;
            g.setGradientFill(juce::ColourGradient::vertical(
                juce::Colour(0xff050507), juce::Colour(0xff19191d), box));
            g.fillRoundedRectangle(box, 4.f);
            g.setColour(juce::Colour(hasKeyboardFocus(true) ? 0xffeacc96 : 0xff77767a));
            g.drawRoundedRectangle(box, 4.f, 1.f);
        }
        void paintOverChildren(juce::Graphics&) override {} // No second native outline.
    } editor;

    struct ActionKey final : juce::Button
    {
        explicit ActionKey(bool save)
            : juce::Button(save ? "Confirm rename" : "Cancel rename"), confirm(save)
        {
            setTooltip(getName());
            setMouseClickGrabsKeyboardFocus(false);
        }

        void paintButton(juce::Graphics& g, bool hover, bool down) override
        {
            const auto b = getLocalBounds().toFloat().reduced(1.6f);
            const float size = juce::jmin(b.getWidth(), b.getHeight());
            if (size < 4.f) return;
            const auto colour = juce::Colour(confirm ? 0xff79f4b6 : 0xffff8893);
            hardware::key(g, b, {}, down || hasKeyboardFocus(false), colour, false, hover);
            auto c = b.getCentre();
            c.y += (down ? .01f : -.025f) * size;
            juce::Path glyph;
            if (confirm)
            {
                glyph.startNewSubPath(c.x - .23f*size, c.y);
                glyph.lineTo(c.x - .07f*size, c.y + .16f*size);
                glyph.lineTo(c.x + .24f*size, c.y - .17f*size);
            }
            else
            {
                const float d = .17f*size;
                glyph.startNewSubPath(c.x - d, c.y - d);
                glyph.lineTo(c.x + d, c.y + d);
                glyph.startNewSubPath(c.x - d, c.y + d);
                glyph.lineTo(c.x + d, c.y - d);
            }
            g.setColour(down ? juce::Colours::white : colour);
            g.strokePath(glyph, juce::PathStrokeType(juce::jmax(1.4f, .084f*size),
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        const bool confirm;
    } accept{true}, cancel{false};
    bool closing = false;
};
}
