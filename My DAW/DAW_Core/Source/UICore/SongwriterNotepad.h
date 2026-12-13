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
        addAndMakeVisible(editor_);
        load(project);
    }
    std::function<void()> onLyricsEdited;
    void load(const ProjectManager& project) { editor_.setText(project.getLyrics(), false); }
private:
    void layoutContent() override { editor_.setBounds(getContentArea().reduced(6)); }
    juce::TextEditor editor_;
};
}
