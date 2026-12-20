#pragma once
#include <JuceHeader.h>
#include "NotesNavigation.h"
#include "KineticScroll.h"

namespace DAW
{
// JUCE's default TextEditor interprets a drag as extending the selection.
// Defer the caret and virtual keyboard until we know the user meant to edit.
class NotesEditor final : public juce::TextEditor, private juce::Timer
{
public:
    NotesEditor()
    {
        setMouseClickGrabsKeyboardFocus(false);
        for (auto* child : getChildren())
            if (auto* v = dynamic_cast<juce::Viewport*>(child))
            {
                viewport_ = v;
                v->setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
                break;
            }
        jassert(viewport_ != nullptr);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || !viewport_)
        {
            stopScrolling();
            grabKeyboardFocus();
            juce::TextEditor::mouseDown(e);
            return;
        }
        beginTouch(e.x, e.y);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || !viewport_) return juce::TextEditor::mouseDrag(e);
        dragTouch(e.x, e.y, e.getLengthOfMousePress());
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || !viewport_) return juce::TextEditor::mouseUp(e);
        endTouch(e.x, e.y, e.getLengthOfMousePress());
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        stopScrolling();
        juce::TextEditor::mouseWheelMove(e, wheel);
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        stopScrolling();
        return juce::TextEditor::keyPressed(key);
    }

    void beginTouch(int x, int y)
    {
        interrupted_ = scroll_.active();
        stopTimer();
        drag_.begin(x, y, viewport_->getViewPositionY());
        scroll_.begin(drag_.initialScroll, juce::Time::getMillisecondCounterHiRes());
    }

    void dragTouch(int x, int y, int ms)
    {
        const auto old = drag_.mode;
        const auto mode = drag_.move(x, y, ms);
        if (mode == Mode::select)
        {
            if (old != mode)
            {
                anchor_ = getTextIndexAt(drag_.x, drag_.y);
                grabKeyboardFocus();
                newTransaction();
            }
            const auto end = getTextIndexAt(x, y);
            setHighlightedRegion({std::min(anchor_,end), std::max(anchor_,end)});
        }
        else if (mode == Mode::scroll)
        {
            viewport_->setViewPosition(0, drag_.scrollAt(y));
            scroll_.sample(viewport_->getViewPositionY(), juce::Time::getMillisecondCounterHiRes());
        }
    }

    void endTouch(int x, int y, int ms)
    {
        if (drag_.mode == Mode::pending) dragTouch(x,y,ms);
        if (drag_.mode == Mode::scroll)
        {
            scroll_.release(juce::Time::getMillisecondCounterHiRes());
            if (scroll_.active()) startTimerHz(60);
            return;
        }
        scroll_.stop();
        // A tap to brake the page must not place the caret or summon the keyboard.
        if (drag_.mode == Mode::pending && !interrupted_)
        {
            const int index = getTextIndexAt(x,y);
            grabKeyboardFocus();
            newTransaction();
            setCaretPosition(index);
        }
    }

private:
    using Mode = NotesNavigation::Drag::Mode;
    NotesNavigation::Drag drag_;
    juce::Viewport* viewport_ = nullptr;
    int anchor_ = 0;
    KineticScroll scroll_;
    bool interrupted_ = false;

    void stopScrolling()
    {
        scroll_.stop();
        stopTimer();
    }

    void timerCallback() override
    {
        auto* text = viewport_->getViewedComponent();
        if (!isShowing() || !text || viewport_->getVerticalScrollBar().isMouseButtonDown())
            return stopScrolling();
        const auto limit = std::max(0, text->getHeight() - viewport_->getMaximumVisibleHeight());
        const auto y = scroll_.advance(viewport_->getViewPositionY(), 0, limit,
                                       juce::Time::getMillisecondCounterHiRes());
        viewport_->setViewPosition(0, juce::roundToInt(y));
        if (!scroll_.active()) stopTimer();
    }
};

class NotesRuler final : public juce::Component, private juce::Timer
{
public:
    using Timeline = NotesNavigation::Timeline;
    std::function<Timeline()> read;
    std::function<void(double)> seek;
    std::function<void(bool,bool)> onState;

    NotesRuler()
    {
        setName("NotesRuler");
        setMouseClickGrabsKeyboardFocus(false);
    }

    void visibilityChanged() override
    {
        if (isShowing()) refresh();
        else { stopTimer(); dragging_ = false; }
    }
    void parentHierarchyChanged() override { visibilityChanged(); }

    void refresh()
    {
        if (!read) { stopTimer(); return; }
        const auto next = read();
        if (next.recording) dragging_ = false;
        if (next.playing != state_.playing || next.recording != state_.recording)
            if (onState) onState(next.playing, next.recording);
        // The transport is read on the message thread only. A parked ruler
        // just checks for external changes and never invalidates the lyrics.
        const int ms = next.playing || next.recording ? 50 : 250;
        if (!isShowing()) stopTimer();
        else if (getTimerInterval() != ms) startTimer(ms);
        if (next.extent() != state_.extent() || next.bpm != state_.bpm
            || next.recording != state_.recording)
            repaint();
        else
        {
            const int oldX = state_.pixel(state_.seconds,getWidth());
            const int newX = next.pixel(next.seconds,getWidth());
            if (oldX != newX)
                repaint(std::min(oldX,newX)-8,0,std::abs(newX-oldX)+17,getHeight());
        }
        state_ = next;
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        refresh();
        if (!seek || state_.recording) return;
        dragging_ = true;
        duration_ = state_.extent();
        moveTo(e.x);
    }
    void mouseDrag(const juce::MouseEvent& e) override { if (dragging_) moveTo(e.x); }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (dragging_ && e.x != lastX_) moveTo(e.x);
        dragging_ = false;
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds();
        g.setColour(juce::Colour(0xff171521));
        g.fillRoundedRectangle(bounds.toFloat(), 7.0f);
        const double perBar = 240.0 / std::max(1.0, state_.bpm);
        const int step = state_.barStep(getWidth());
        const int bottom = getHeight()-4;
        g.setFont(juce::FontOptions(12.f));
        for (int bar=0; bar*perBar < state_.extent(); bar+=step)
        {
            const int x = state_.pixel(bar*perBar,getWidth());
            g.setColour(juce::Colour(0xffb9b6c9));
            if (x+22 < getWidth())
                g.drawText(juce::String(bar+1), x+2, 1, 42, 17, juce::Justification::centredLeft);
            g.drawVerticalLine(x, float(bottom-14), float(bottom));
            g.setColour(juce::Colour(0xff625977));
            for (int i=1; i<4; ++i)
            {
                const double time = (bar+i*step*0.25)*perBar;
                if (time < state_.extent())
                    g.drawVerticalLine(state_.pixel(time,getWidth()), float(bottom-6), float(bottom));
            }
        }
        const float x = float(state_.pixel(state_.seconds,getWidth()));
        g.setColour(juce::Colour(state_.recording ? 0xffff514b : 0xffff398a));
        g.fillRect(x-1.f, 2.f, 2.f, float(bottom));
        juce::Path arrow;
        arrow.addTriangle(x-6, 2, x+6, 2, x, 10);
        g.fillPath(arrow);
    }

private:
    void timerCallback() override { refresh(); }
    void moveTo(int x)
    {
        if (!seek || !read || read().recording) { dragging_=false; return; }
        lastX_ = x;
        seek(Timeline::at(x,getWidth(),duration_));
        refresh();
    }
    Timeline state_;
    bool dragging_ = false;
    int lastX_ = 0;
    double duration_ = 0;
};

class NotesButton final : public juce::Button
{
public:
    enum Kind { undo, redo, home, play, stop, record };
    NotesButton(Kind k, const juce::String& label) : juce::Button(label), kind_(k)
    {
        setName("Notes" + label);
        setTooltip(label);
        setWantsKeyboardFocus(false);
        setMouseClickGrabsKeyboardFocus(false);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto centre = getLocalBounds().toFloat().getCentre();
        if (down || over || getToggleState())
        {
            g.setColour(juce::Colour(down ? 0xff75305b : 0xff342037));
            g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(3), 10);
        }
        g.setColour(juce::Colour(getToggleState() ? 0xffff559e : 0xfff1edf7).withAlpha(isEnabled()?1.f:0.4f));
        g.addTransform(juce::AffineTransform::translation(centre.x, centre.y));
        juce::Path p;
        switch (kind_)
        {
            case undo: case redo:
                p.startNewSubPath(-4,-10); p.lineTo(-10,-4); p.lineTo(-4,2);
                p.startNewSubPath(-10,-4); p.lineTo(2,-4); p.cubicTo(13,-4,13,10,1,10);
                if (kind_ == redo) p.applyTransform(juce::AffineTransform::scale(-1.f,1.f));
                g.strokePath(p,juce::PathStrokeType(2.2f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
                break;
            case home:
                g.fillRect(-10,-9,3,18); p.addTriangle(-7,0,8,-9,8,9); g.fillPath(p); break;
            case play: p.addTriangle(-6,-10,10,0,-6,10); g.fillPath(p); break;
            case stop: g.fillRect(-8,-8,16,16); break;
            case record:
                g.setColour(juce::Colour(0xffff514b));
                if (getToggleState())
                {
                    g.drawEllipse(-14.f,-14.f,28.f,28.f,2.f);
                    g.fillRoundedRectangle(-7.f,-7.f,14.f,14.f,3.f);
                }
                else g.fillEllipse(-9.f,-9.f,18.f,18.f);
                break;
        }
    }
private:
    Kind kind_;
};
}
