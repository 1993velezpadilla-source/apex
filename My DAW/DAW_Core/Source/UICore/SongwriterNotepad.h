#pragma once
#include "../FloatingWindowCore/FloatingWindowBase.h"
#include "../ProjectCore/ProjectManager.h"

namespace DAW {
class SongwriterNotepad final : public FloatingWindowBase
{
public:
    explicit SongwriterNotepad(ProjectManager& project)
        : FloatingWindowBase("Songwriter Notepad")
    {
        setMinimumSize(180, 110);
        editor_.setMultiLine(true, true);
        editor_.setReturnKeyStartsNewLine(true);
        editor_.setScrollbarsShown(true);
        editor_.setIndents(12, 8);
        editor_.setFont(juce::Font(juce::FontOptions(19.0f)));
        editor_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff151321));
        editor_.setTextToShowWhenEmpty("Write your lyrics…", juce::Colour(0xffa7a2b7));
        editor_.onTextChange = [this, &project] { project.setLyrics(editor_.getText()); if (onLyricsEdited) onLyricsEdited(); };
        onCloseClicked = [this] { setVisible(false); };
        addChildComponent(close_);
        addChildComponent(minimize_);
        addChildComponent(restore_);
        close_.onClick = [this] { setVisible(false); };
        minimize_.onClick = [this] { setBubble(true); };
        restore_.onClick = [this] { setBubble(false); editor_.grabKeyboardFocus(); };
        addAndMakeVisible(editor_);
        load(project);
    }
    void setPhonePresentation(bool phone)
    {
        phone_ = phone;
        setEmbedded(phone);
        setAlwaysOnTop(phone);
        setBubble(false);
    }
    bool isPhoneBubble() const noexcept { return phone_ && bubble_; }
    void paint(juce::Graphics& g) override
    {
        if (!phone_) { FloatingWindowBase::paint(g); return; }
        if (bubble_) return;
        g.fillAll(juce::Colour(0xff151321));
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(juce::FontOptions(16.f, juce::Font::bold)));
        g.drawText("Notepad",12,0,getWidth()-170,48,juce::Justification::centredLeft);
    }
    std::function<void()> onLyricsEdited;
    void load(const ProjectManager& project) { editor_.setText(project.getLyrics(), false); }
private:
    bool phone_ = false, bubble_ = false;
    juce::TextButton close_{"Close"}, minimize_{"Minimize"}, restore_{"Notes"};
    void setBubble(bool bubble)
    {
        bubble_ = bubble;
        close_.setVisible(phone_ && !bubble);
        minimize_.setVisible(phone_ && !bubble);
        restore_.setVisible(phone_ && bubble);
        editor_.setVisible(!bubble);
        if (phone_ && getParentComponent())
            setBounds(bubble ? juce::Rectangle<int>(8,48,56,48) : getParentComponent()->getLocalBounds());
        layoutContent();
        repaint();
    }
    void layoutContent() override
    {
        auto area = getContentArea();
        if (phone_)
        {
            restore_.setBounds(getLocalBounds());
            auto header = area.removeFromTop(48);
            close_.setBounds(header.removeFromRight(72).reduced(2));
            minimize_.setBounds(header.removeFromRight(78).reduced(2));
        }
        editor_.setBounds(area.reduced(6));
    }
    juce::TextEditor editor_;
};
}
