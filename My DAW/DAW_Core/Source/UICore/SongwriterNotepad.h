#pragma once
#include "../FloatingWindowCore/FloatingWindowBase.h"
#include "../ProjectCore/ProjectManager.h"
#include "../PluginHostCore/ApexSpaceLookAndFeel.h"
#include "NotesAppearance.h"
#include "NotesControls.h"

namespace DAW {
class SongwriterNotepad final : public FloatingWindowBase
{
public:
    explicit SongwriterNotepad(ProjectManager& project)
        : SongwriterNotepad(project.getLyrics(),[&project](const juce::String& text){project.setLyrics(text);}) {}
    SongwriterNotepad(const juce::String& initialText,std::function<void(const juce::String&)> write)
        : FloatingWindowBase("Notes"),write_(std::move(write))
    {
        setMinimumSize(300,250);setLookAndFeel(&skin_);
        editor_.setName("NotesText");editor_.setMultiLine(true,true);
        editor_.setReturnKeyStartsNewLine(true);
       #if JUCE_ANDROID || JUCE_IOS
        editor_.setScrollbarsShown(false);
       #endif
        editor_.setIndents(18,12);editor_.setFont(juce::FontOptions(17.f));
        editor_.setColour(juce::TextEditor::backgroundColourId,juce::Colours::transparentBlack);
        editor_.setColour(juce::TextEditor::outlineColourId,juce::Colours::transparentBlack);
        editor_.setColour(juce::TextEditor::focusedOutlineColourId,juce::Colours::transparentBlack);
        editor_.setColour(juce::TextEditor::textColourId,juce::Colour(0xfff1eaf8));
        editor_.setColour(juce::TextEditor::highlightColourId,juce::Colour(0xff663c8e));
        editor_.setColour(juce::CaretComponent::caretColourId,juce::Colour(0xffff68ad));
        // ASCII punctuation stays intact under every exporter/source encoding.
        editor_.setTextToShowWhenEmpty("Write your lyrics or notes...",juce::Colour(0xff9992aa));
        editor_.onTextChange=[this]{if(write_)write_(editor_.getText());if(onLyricsEdited)onLyricsEdited();};
        editor_.setText(initialText,false);
        close_.setName("NotesClose");minimize_.setName("NotesMinimize");restore_.setName("NotesRestore");
        close_.setTooltip("Close Notes");minimize_.setTooltip("Minimize to Notes bubble");restore_.setTooltip("Open Notes; drag to move");
        onCloseClicked=[this]{setVisible(false);};
        onMinimized=[this]{setBubble(true);};
        close_.onClick=[this]{setVisible(false);};
        minimize_.onClick=[this]{setBubble(true);};
        restore_.onClick=[this]{setBubble(false);editor_.grabKeyboardFocus();};
        undo_.setTooltip("Undo text edit");
        redo_.setTooltip("Redo text edit");
        undo_.onClick = [this] { editor_.undo(); };
        redo_.onClick = [this] { editor_.redo(); };
        home_.onClick = [this] { if (onHome) onHome(); ruler_.refresh(); };
        play_.onClick = [this] { if (onPlay) onPlay(); ruler_.refresh(); };
        stop_.onClick = [this] { if (onStop) onStop(); ruler_.refresh(); };
        record_.onClick = [this] { if (onRecord) onRecord(); ruler_.refresh(); };
        ruler_.onState = [this](bool playing, bool recording)
        {
            play_.setToggleState(playing, juce::dontSendNotification);
            if (record_.getToggleState() != recording)
            {
                record_.setToggleState(recording, juce::dontSendNotification);
                record_.setTooltip(recording ? "Stop recording" : "Record");
                repaint(getContentArea().reduced(8).removeFromTop(48));
            }
            play_.setEnabled(!recording);
            home_.setEnabled(!recording);
        };
        addAndMakeVisible(ruler_);
        for (auto* button : {&undo_, &redo_, &home_, &play_, &stop_, &record_})
            addAndMakeVisible(*button);
        addAndMakeVisible(close_);addAndMakeVisible(minimize_);addChildComponent(restore_);addAndMakeVisible(editor_);
    }
    ~SongwriterNotepad() override {setLookAndFeel(nullptr);}
    void setPhonePresentation(bool phone)
    {
       #if !JUCE_ANDROID && !JUCE_IOS
        editor_.setScrollbarsShown(!phone);
       #endif
        phone_=phone;setAlwaysOnTop(phone);setBubble(false);
    }
    bool isPhoneBubble() const noexcept {return phone_&&bubble_;}
    bool isNotesBubble() const noexcept {return bubble_;}
    std::function<void()> onLyricsEdited, onHome, onPlay, onStop, onRecord;
    void bindTimeline(std::function<NotesRuler::Timeline()> read, std::function<void(double)> seek)
    {
        ruler_.read = std::move(read);
        ruler_.seek = std::move(seek);
        ruler_.refresh();
    }
    void visibilityChanged() override
    {
        FloatingWindowBase::visibilityChanged();
        ruler_.visibilityChanged();
    }
    void load(const ProjectManager& project){editor_.setText(project.getLyrics(),false);}
    void paint(juce::Graphics& g) override
    {
        if(bubble_)return;
        if(!phone_)FloatingWindowBase::paint(g);else g.fillAll(juce::Colour(0xff0b0a12));
        auto area=getContentArea().reduced(8);
        auto header=area.removeFromTop(48);
        g.setColour(juce::Colour(0xff2b1830));
        g.fillRoundedRectangle(header.withWidth(32).toFloat().reduced(0,7), 10);
        NotesAppearance::icon(g,{float(header.getX()+4),float(header.getY()+11),22,27},juce::Colour(0xffff82bd));
        g.setColour(juce::Colour(0xfff1eaf8));g.setFont(juce::FontOptions(phone_?16.f:13.f));
        auto title=header.withTrimmedLeft(40).withTrimmedRight(102);
        if (record_.getToggleState())
        {
            auto badge=title.removeFromRight(46).withSizeKeepingCentre(42,22);
            g.setColour(juce::Colour(0xff4c1b29));
            g.fillRoundedRectangle(badge.toFloat(),7.f);
            g.setColour(juce::Colour(0xffff817d));
            g.setFont(juce::FontOptions(12.f,juce::Font::bold));
            g.drawText("REC",badge,juce::Justification::centred);
            g.setColour(juce::Colour(0xfff1eaf8));
            g.setFont(juce::FontOptions(phone_?16.f:13.f));
        }
        g.drawText(phone_ || title.getWidth()<110 ? "Notes" : "LYRICS & IDEAS",title,juce::Justification::centredLeft);
        area.removeFromTop(48);
        auto tray=area.removeFromBottom(52).withTrimmedTop(4);
        tray=tray.withSizeKeepingCentre(juce::jmin(440,tray.getWidth()),tray.getHeight());
        g.setColour(juce::Colour(0xff191625));
        g.fillRoundedRectangle(tray.toFloat(),13.f);
        g.setColour(juce::Colour(0xff44344d));
        g.drawVerticalLine(tray.getX()+tray.getWidth()/3, float(tray.getY()+12), float(tray.getBottom()-12));
        NotesAppearance::page(g,area);
    }
    void resized() override
    {
        FloatingWindowBase::resized();
        if(!phone_&&!bubble_&&!isMinimized()&&getWidth()>100&&getHeight()>100)expandedBounds_=getBounds();
    }
    void parentSizeChanged() override
    {
        if(auto* parent=getParentComponent())
        {
            if(bubble_)setBounds(getBounds().constrainedWithin(parent->getLocalBounds()));
            else if(phone_)setBounds(parent->getLocalBounds());
        }
    }
private:
    bool phone_=false,bubble_=false;
    std::function<void(const juce::String&)> write_;
    APEX::SpaceUI::LookAndFeel skin_;
    juce::Rectangle<int> expandedBounds_;
    juce::TextButton close_{"X"},minimize_{"-"};
    class BubbleButton final : public juce::TextButton
    {
    public:
        BubbleButton():juce::TextButton("Notes"){}
        juce::Point<int> savedPosition{-1,-1};
        void paintButton(juce::Graphics& g,bool over,bool down) override {NotesAppearance::bubble(g,getLocalBounds(),over,down);}
        void mouseDown(const juce::MouseEvent& e) override
        {
            dragging_=false;if(auto* parent=getParentComponent())origin_=parent->getPosition();
            down_=e.getScreenPosition();juce::TextButton::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            auto* panel=getParentComponent();if(!panel||!panel->getParentComponent())return;
            const auto delta=e.getScreenPosition()-down_;dragging_|=delta.getDistanceFromOrigin()>5;
            if(!dragging_)return;
            panel->setBounds(panel->getBounds().withPosition(origin_+delta).constrainedWithin(panel->getParentComponent()->getLocalBounds()));
            savedPosition=panel->getPosition();
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            if(dragging_){setState(juce::Button::buttonNormal);return;}
            juce::TextButton::mouseUp(e);
        }
    private:
        bool dragging_=false;juce::Point<int> down_,origin_;
    }restore_;
    void setBubble(bool bubble)
    {
        if(bubble&&!bubble_&&!phone_&&!isMinimized())expandedBounds_=getBounds();
        bubble_=bubble;minimized_=false;setEmbedded(phone_||bubble_);
        ruler_.setVisible(!bubble);
        for (auto* button : {&undo_, &redo_, &home_, &play_, &stop_, &record_})
            button->setVisible(!bubble);
        close_.setVisible(!bubble);minimize_.setVisible(!bubble);restore_.setVisible(bubble);editor_.setVisible(!bubble);
        if(auto* parent=getParentComponent())
        {
            if(bubble)
            {
                if(restore_.savedPosition.x<0)restore_.savedPosition={juce::jmax(0,parent->getWidth()-76),juce::jmax(0,parent->getHeight()-184)};
                setBounds(juce::Rectangle<int>(64,64).withPosition(restore_.savedPosition).constrainedWithin(parent->getLocalBounds()));
            }
            else if(phone_)setBounds(parent->getLocalBounds());
            else if(!expandedBounds_.isEmpty())setBounds(expandedBounds_.constrainedWithin(parent->getLocalBounds()));
        }
        layoutContent();repaint();
    }
    void layoutContent() override
    {
        if(bubble_){restore_.setBounds(getLocalBounds());return;}
        auto area=getContentArea().reduced(8);auto header=area.removeFromTop(48);
        close_.setBounds(header.removeFromRight(44).reduced(0,2));header.removeFromRight(6);
        minimize_.setBounds(header.removeFromRight(44).reduced(0,2));
        ruler_.setBounds(area.removeFromTop(44));
        area.removeFromTop(4);
        auto row = area.removeFromBottom(52).withTrimmedTop(4);
        row = row.withSizeKeepingCentre(juce::jmin(440,row.getWidth()),row.getHeight());
        int remaining = 6;
        for (auto* button : {&undo_, &redo_, &home_, &play_, &stop_, &record_})
            button->setBounds(row.removeFromLeft(row.getWidth()/remaining--));
        editor_.setBounds(area.reduced(3));
    }
    NotesEditor editor_;
    NotesButton undo_{NotesButton::undo,"Undo"}, redo_{NotesButton::redo,"Redo"},
                home_{NotesButton::home,"Return to start"}, play_{NotesButton::play,"Play"},
                stop_{NotesButton::stop,"Stop"}, record_{NotesButton::record,"Record"};
    NotesRuler ruler_;
};
}
