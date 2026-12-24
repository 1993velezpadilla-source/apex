#pragma once
#include <JuceHeader.h>
#include <initializer_list>
#include "MobilePanelGeometry.h"
#include "TouchIntent.h"
#include "FloatingGlass.h"
#include "../ApexHoldRipple.h"
#include "../ThemeCore/Theme.h"

namespace DAW::phoneui
{
// Original, resolution-independent APEX line glyphs. No emoji, bitmap or OS icons.
enum class Glyph { Select, Split, Razor, Eraser, Draw, Glue, Mute, Stretch, Zoom,
    Scrub, Snap, Lock, Eye, SelectAll, Duplicate, Delete, ZoomIn, ZoomOut, Start,
    Loop, Return, Automation, Meter, Metronome, CountIn, Volume, Arm, Playlist,
    Fx, Mixer, Sends, Tools, Close, Normalize, Pin, MultiSelect, Brush, Play, Stop, Record, Undo, Redo };

inline Glyph glyphFor(const juce::String& label)
{
    const auto s = label.toLowerCase();
    if (s == "pin" || s == "pinned") return Glyph::Pin;
    if (s.startsWith("normalize")) return Glyph::Normalize;
    if (s.startsWith("multiple select")) return Glyph::MultiSelect;
    if (s.startsWith("select all")) return Glyph::SelectAll;
    if (s.startsWith("select")) return Glyph::Select;
    if (s.startsWith("split") || s.startsWith("cut")) return Glyph::Split;
    if (s.startsWith("razor")) return Glyph::Razor;
    if (s.startsWith("eraser")) return Glyph::Eraser;
    if (s.startsWith("draw")) return Glyph::Draw;
    if (s.startsWith("brush")) return Glyph::Brush;
    if (s.startsWith("glue")) return Glyph::Glue;
    if (s.startsWith("mute") || s.startsWith("click mute") || s.startsWith("metronome mute")) return Glyph::Mute;
    if (s.startsWith("stretch")) return Glyph::Stretch;
    if (s.startsWith("zoom in")) return Glyph::ZoomIn;
    if (s.startsWith("zoom out")) return Glyph::ZoomOut;
    if (s.startsWith("zoom")) return Glyph::Zoom;
    if (s.startsWith("time scrub") || s.startsWith("scrub")) return Glyph::Scrub;
    if (s.startsWith("snap")) return Glyph::Snap;
    if (s.startsWith("lock")) return Glyph::Lock;
    if (s.startsWith("free view")) return Glyph::Eye;
    if (s.startsWith("duplicate")) return Glyph::Duplicate;
    if (s.startsWith("delete")) return Glyph::Delete;
    if (s == "play / stop") return Glyph::Play;
    if (s == "stop") return Glyph::Stop;
    if (s == "record") return Glyph::Record;
    if (s == "undo") return Glyph::Undo;
    if (s == "redo") return Glyph::Redo;
    if (s.startsWith("go to start") || s == "skip to start") return Glyph::Start;
    if (s.startsWith("loop")) return Glyph::Loop;
    if (s.startsWith("return")) return Glyph::Return;
    if (s.startsWith("automation")) return Glyph::Automation;
    if (s.startsWith("time signature")) return Glyph::Meter;
    if (s.startsWith("count-in")) return Glyph::CountIn;
    if (s.startsWith("click volume") || s.startsWith("metronome volume")) return Glyph::Volume;
    if (s.startsWith("click") || s.startsWith("metronome")) return Glyph::Metronome;
    if (s.startsWith("auto arm")) return Glyph::Arm;
    if (s.startsWith("auto playlist")) return Glyph::Playlist;
    if (s.startsWith("fx")) return Glyph::Fx;
    if (s.startsWith("mixer")) return Glyph::Mixer;
    if (s.startsWith("sends")) return Glyph::Sends;
    if (s.startsWith("close")) return Glyph::Close;
    return Glyph::Tools;
}

inline void drawGlyph(juce::Graphics& g, Glyph glyph, juce::Rectangle<float> bounds, juce::Colour ink)
{
    const float size = juce::jmin(bounds.getWidth(), bounds.getHeight());
    if (size <= 0.f) return;
    const auto b = bounds.withSizeKeepingCentre(size, size);
    juce::Graphics::ScopedSaveState save(g);
    g.addTransform(juce::AffineTransform::scale(size / 24.f).translated(b.getX(), b.getY()));
    g.setColour(ink);
    juce::Path p;
    const auto line = [&](float x1,float y1,float x2,float y2) { p.startNewSubPath(x1,y1); p.lineTo(x2,y2); };
    const auto chain = [&](std::initializer_list<juce::Point<float>> points) {
        bool first=true; for (const auto pt:points) { if(first) p.startNewSubPath(pt); else p.lineTo(pt); first=false; }
    };
    const auto circle = [&](float x,float y,float r) { p.addEllipse(x-r,y-r,2*r,2*r); };
    const auto box = [&](float x,float y,float w,float h) { p.addRoundedRectangle(x,y,w,h,1.5f); };
    const auto speaker = [&] { chain({{3,9},{7,9},{11,5},{11,19},{7,15},{3,15},{3,9}}); };
    switch(glyph)
    {
        case Glyph::MultiSelect:
        {
            // Two dashed outlines, with the nearer tile occluding the back one.
            juce::Path outlines, strokes;
            outlines.startNewSubPath(6.6f, 16.6f);
            outlines.lineTo(4.f, 16.6f);
            outlines.quadraticTo(1.8f, 16.6f, 1.8f, 14.4f);
            outlines.lineTo(1.8f, 4.f);
            outlines.quadraticTo(1.8f, 1.8f, 4.f, 1.8f);
            outlines.lineTo(14.4f, 1.8f);
            outlines.quadraticTo(16.6f, 1.8f, 16.6f, 4.f);
            outlines.lineTo(16.6f, 6.6f);
            outlines.addRoundedRectangle(7.f, 7.f, 15.f, 15.f, 2.5f);
            const float dash[] = { 4.3f, 1.65f };
            juce::PathStrokeType(1.8f, juce::PathStrokeType::curved)
                .createDashedStroke(strokes, outlines, dash, 2);
            g.fillPath(strokes);
            return;
        }
        case Glyph::Play: chain({{6,3},{20,12},{6,21},{6,3}}); break;
        case Glyph::Stop: box(5,5,14,14); break;
        case Glyph::Record: g.fillEllipse(5.f,5.f,14.f,14.f); break;
        case Glyph::Undo: case Glyph::Redo:
        {
            const float dir = glyph == Glyph::Undo ? 1.f : -1.f;
            p.startNewSubPath(12.f - dir*8.f, 10.f);
            p.cubicTo(12.f + dir*8.f, 1.f, 12.f + dir*13.f, 17.f, 12.f - dir, 20.f);
            line(12.f-dir*8.f,4.f,12.f-dir*8.f,10.f);
            line(12.f-dir*8.f,10.f,12.f-dir*2.f,11.f);
            break;
        }
        case Glyph::Select: chain({{5,3},{19,12},{12,13},{9,20},{5,3}}); break;
        case Glyph::Split: circle(6,18,3); circle(18,18,3); chain({{8,16},{19,3}}); chain({{16,16},{5,3}}); break;
        case Glyph::Razor: chain({{3,15},{15,3},{21,9},{9,21},{3,15}}); line(8,12,12,16); line(12,8,16,12); break;
        case Glyph::Eraser: chain({{3,14},{13,4},{21,12},{13,20},{9,20},{3,14}}); line(8,9,16,17); line(13,20,22,20); break;
        case Glyph::Draw: chain({{4,20},{5,15},{16,4},{20,8},{9,19},{4,20}}); line(14,6,18,10); break;
        case Glyph::Brush:
            p.startNewSubPath(9.f, 12.f);
            p.cubicTo(11.f, 8.f, 18.f, 2.f, 20.f, 3.f);
            p.cubicTo(22.f, 5.f, 16.f, 11.f, 12.f, 15.f);
            p.closeSubPath();
            p.startNewSubPath(9.f, 12.f);
            p.cubicTo(4.f, 11.f, 6.f, 18.f, 2.f, 19.f);
            p.cubicTo(7.f, 21.f, 12.f, 20.f, 12.f, 15.f);
            line(12, 9, 15, 12);
            break;
        case Glyph::Glue: chain({{9,15},{6,18},{3,15},{9,9},{12,12}}); chain({{12,12},{15,6},{18,3},{21,6},{15,12},{12,12}}); line(8,16,16,8); break;
        case Glyph::Mute: speaker(); line(15,9,21,15); line(21,9,15,15); break;
        case Glyph::Stretch: line(3,5,3,19); line(21,5,21,19); line(5,12,19,12); chain({{8,8},{4,12},{8,16}}); chain({{16,8},{20,12},{16,16}}); break;
        case Glyph::Zoom: case Glyph::ZoomIn: case Glyph::ZoomOut:
            circle(10,10,6); line(14.5f,14.5f,21,21);
            if(glyph!=Glyph::Zoom) line(7,10,13,10);
            if(glyph==Glyph::ZoomIn) line(10,7,10,13);
            break;
        case Glyph::Scrub: chain({{2,12},{5,12},{7,5},{10,19},{13,8},{16,15},{18,12},{22,12}}); line(12,2,12,22); break;
        case Glyph::Snap: chain({{5,4},{10,4},{10,13},{14,13},{14,4},{19,4},{19,14},{16,19},{8,19},{5,14},{5,4}}); line(5,8,10,8); line(14,8,19,8); break;
        case Glyph::Lock: box(5,10,14,11); p.startNewSubPath(8,10); p.lineTo(8,7); p.cubicTo(8,1,16,1,16,7); p.lineTo(16,10); line(12,14,12,17); break;
        case Glyph::Eye: p.startNewSubPath(2,12); p.quadraticTo(12,0,22,12); p.quadraticTo(12,24,2,12); circle(12,12,3); break;
        case Glyph::SelectAll: chain({{3,8},{3,3},{8,3}}); chain({{16,3},{21,3},{21,8}}); chain({{21,16},{21,21},{16,21}}); chain({{8,21},{3,21},{3,16}}); box(8,8,8,8); break;
        case Glyph::Duplicate: box(8,8,12,12); chain({{5,16},{4,16},{4,4},{16,4},{16,5}}); break;
        case Glyph::Delete: line(3,6,21,6); chain({{6,6},{7,21},{17,21},{18,6}}); chain({{9,6},{9,3},{15,3},{15,6}}); line(10,10,10,17); line(14,10,14,17); break;
        case Glyph::Start: line(5,4,5,20); chain({{19,5},{8,12},{19,19},{19,5}}); break;
        case Glyph::Loop: chain({{4,11},{4,7},{19,7},{16,4}}); line(19,7,16,10); chain({{20,13},{20,17},{5,17},{8,20}}); line(5,17,8,14); break;
        case Glyph::Return: chain({{8,4},{3,9},{8,14}}); p.startNewSubPath(3,9); p.lineTo(15,9); p.cubicTo(24,9,23,20,15,20); p.lineTo(10,20); break;
        case Glyph::Automation: chain({{3,18},{9,7},{15,14},{21,4}}); circle(3,18,1.5f); circle(9,7,1.5f); circle(15,14,1.5f); circle(21,4,1.5f); break;
        case Glyph::Meter: chain({{7,3},{4,8},{10,8}}); line(9,3,9,11); line(3,13,21,13); chain({{16,15},{13,19},{20,19}}); line(18,15,18,22); break;
        case Glyph::Metronome: chain({{8,4},{16,4},{21,21},{3,21},{8,4}}); line(12,17,19,5); circle(12,17,1.4f); line(16,8,20,10); break;
        case Glyph::CountIn: circle(12,13,8); line(12,13,12,8); line(12,13,16,13); line(9,2,15,2); break;
        case Glyph::Volume: speaker(); p.startNewSubPath(14,8); p.quadraticTo(19,12,14,16); p.startNewSubPath(17,5); p.quadraticTo(25,12,17,19); break;
        case Glyph::Arm: circle(12,12,9); g.fillEllipse(8.f,8.f,8.f,8.f); break;
        case Glyph::Playlist: box(4,5,16,4); box(4,11,12,4); box(4,17,9,4); break;
        case Glyph::Fx: chain({{4,18},{8,18},{12,6},{17,6}}); line(7,11,15,11); chain({{16,12},{21,19}}); line(21,12,16,19); break;
        case Glyph::Mixer: for(float x : {5.f,12.f,19.f}) line(x,3,x,21); box(3,7,4,4); box(10,13,4,4); box(17,5,4,4); break;
        case Glyph::Sends: circle(5,12,2); chain({{7,12},{12,12},{12,5},{19,5}}); chain({{12,12},{12,19},{19,19}}); chain({{16,2},{19,5},{16,8}}); chain({{16,16},{19,19},{16,22}}); break;
        case Glyph::Tools: chain({{14,3},{10,7},{10,10},{3,17},{7,21},{14,14},{17,14},{21,10},{21,6},{17,10},{14,7},{14,3}}); break;
        case Glyph::Pin: chain({{9,3},{19,13},{15,13},{11,17},{7,17},{7,13},{11,9},{9,3}}); line(7,17,3,21); break;
        case Glyph::Close: line(6,6,18,18); line(18,6,6,18); break;
        case Glyph::Normalize: line(3,3,21,3); line(3,21,21,21); chain({{3,12},{6,12},{8,7},{11,18},{14,6},{17,12},{21,12}}); break;
    }
    g.strokePath(p, juce::PathStrokeType(1.65f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// Contextual help describes the actual implemented behavior, not an aspirational feature.
inline juce::String toolHint(const juce::String& label)
{
    const auto name = label.toLowerCase();
    switch (glyphFor(label))
    {
        case Glyph::MultiSelect: return "Tap clips or tracks to add or remove them. Tap the button again to edit the group.";
        case Glyph::Select: return "Tap to select a clip. Drag a selected clip to move it; swipe or pinch to navigate.";
        case Glyph::Split: return name.startsWith("split touch") ? "Switch finger input between aim-and-swipe and direct tap. Mouse and pen remain direct." : "Mouse: click to cut. Touch: position the line, lift your finger, then drag the scissors to the bottom of the clip to cut. Snap applies.";
        case Glyph::Eraser: return "Tap or click a clip to delete it. Undo restores the edit.";
        case Glyph::Draw: return "Add points to a visible, unmuted automation lane. Does not create empty audio clips.";
        case Glyph::Brush: return "Select a track and drag across its automation lane to draw a continuous line. Tap Brush again or choose Draw or Eraser to turn it off.";
        case Glyph::Glue: return "Select two or more loaded audio clips on one track, save the project and stop transport. Glue preserves gaps; unsupported processing is refused.";
        case Glyph::Mute: return name.contains("metronome") || name.contains("click")
            ? "Silence the metronome without changing its playback or recording mode."
            : "Tap or click a clip to toggle its mute state without deleting it.";
        case Glyph::Stretch: return "Select a clip, then drag its left or right edge to change its duration.";
        case Glyph::Zoom: return "Tap or click to zoom into the timeline. Pinch on touch; Alt-click zooms out on desktop.";
        case Glyph::ZoomIn: return "Increase horizontal timeline magnification.";
        case Glyph::ZoomOut: return "Decrease horizontal timeline magnification.";
        case Glyph::Scrub: return "Seek to a timeline position. This is playhead seeking, not audible scrub preview.";
        case Glyph::Snap: return "Choose the grid resolution used for supported timing edits.";
        case Glyph::Lock: return "Lock horizontal timeline navigation while keeping vertical navigation available.";
        case Glyph::Eye: return "Navigate the arrangement without editing clips.";
        case Glyph::SelectAll: return "Select the clips in the arrangement.";
        case Glyph::Duplicate: return "Create a copy of the selected clip using the Edit command.";
        case Glyph::Delete: return "Delete the selected clip or clips using the Edit command.";
        case Glyph::Start: return "Move the playhead to the beginning of the project.";
        case Glyph::Loop: return "Repeat playback inside the current loop range.";
        case Glyph::Return: return "Return to the previous playback start position when stopping.";
        case Glyph::Automation: return "Toggle the automation recording arm.";
        case Glyph::Meter: return "Shows the project's current meter. Changing meter is not supported here yet.";
        case Glyph::Metronome: return "Cycle the click between Off, recording only, and always on.";
        case Glyph::CountIn: return "Choose zero, one, two or four count-in bars before recording.";
        case Glyph::Volume: return "Adjust metronome loudness independently of the mix.";
        case Glyph::Arm: return "Toggle the arranger's automatic arm behavior.";
        case Glyph::Playlist: return "Toggle automatic playlist creation when recording takes.";
        case Glyph::Fx: return "Open the effects browser.";
        case Glyph::Normalize: return "Toggle peak normalization for this clip; the original source file is preserved.";
        case Glyph::Tools: return "Open Editing and Transport tools.";
        default: return {};
    }
}

class ToolHintCard final : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onDismiss;
    void show(const juce::String& name, const juce::String& explanation)
    {
        title_ = name; text_ = explanation;
        setTitle(name); setDescription(explanation);
        setVisible(true); repaint(); startTimer(5000);
    }
    void setAnchor(int x, bool below = false)
    {
        if (anchorX_ != x || below_ != below)
        {
            anchorX_ = x;
            below_ = below;
            repaint();
        }
    }
    void showFor(juce::Component& owner, juce::Rectangle<int> bounds,
                 const juce::String& title, const juce::String& description)
    {
        auto* host = owner.getTopLevelComponent();
        if (!host || !owner.isShowing()) return;
        const auto b = host->getLocalArea(&owner, bounds);
        const auto fit = mobile::phoneFloatingToolHint(host->getWidth(), host->getHeight(),
            {b.getX(), b.getY(), b.getWidth(), b.getHeight()}, true);
        if (fit.bounds.height <= 0) return;
        for (auto* child : host->getChildren())
            if (auto* old = dynamic_cast<ToolHintCard*>(child))
                old->dismiss();
        if (getParentComponent() != host) host->addChildComponent(this);
        setAlwaysOnTop(true);
        setBounds(fit.bounds.x, fit.bounds.y, fit.bounds.width, fit.bounds.height);
        setAnchor(fit.tipX, fit.below);
        show(title, description);
        toFront(false);
    }
    void dismiss()
    {
        stopTimer();
        if (!isVisible()) return;
        setVisible(false);
        if (onDismiss) onDismiss();
    }
    void paint(juce::Graphics& g) override
    {
        const auto& a = Theme::getInstance().apex;
        if (getWidth() < 100 || getHeight() < 40) return;
        const auto r = getLocalBounds().toFloat().reduced(5.f,4.f).withTrimmedBottom(8.f);
        const auto violet = juce::Colour::fromRGB(157, 91, 210);
        juce::Path shape;
        if (anchorX_ < 0)
            shape.addRoundedRectangle(r, 12.f);
        else
        {
            const auto l = r.getX(), t = r.getY(), rr = r.getRight(), b = r.getBottom();
            constexpr float c = 12.f;
            const auto x = juce::jlimit(l+c+7.f, rr-c-7.f, float(anchorX_));
            shape.startNewSubPath(l+c,t);
            shape.lineTo(rr-c,t); shape.quadraticTo(rr,t,rr,t+c);
            shape.lineTo(rr,b-c); shape.quadraticTo(rr,b,rr-c,b);
            shape.lineTo(x+7.f,b); shape.lineTo(x,b+7.f); shape.lineTo(x-7.f,b);
            shape.lineTo(l+c,b); shape.quadraticTo(l,b,l,b-c);
            shape.lineTo(l,t+c); shape.quadraticTo(l,t,l+c,t);
            shape.closeSubPath();
        }
        if (below_)
            shape.applyTransform(juce::AffineTransform::verticalFlip(float(getHeight())));
        // Lightweight vector-only glow: no blur images, allocation
        // caches, or animation invalidation on the arranger.
        for (int stroke = 7; stroke >= 3; stroke -= 2)
        {
            g.setColour(a.color.magenta.withAlpha(0.045f));
            g.strokePath(shape,juce::PathStrokeType(float(stroke)));
        }
        juce::ColourGradient fill(a.color.magenta.darker(0.78f).withAlpha(1.f),
            r.getX(),r.getY(),a.color.deepestA,r.getRight(),r.getBottom(),false);
        fill.addColour(0.27,a.color.panelB.interpolatedWith(violet,0.15f));
        g.setGradientFill(fill); g.fillPath(shape);
        juce::ColourGradient rim(a.color.magentaBright,r.getX(),r.getBottom(),
            a.color.cyan,r.getRight(),r.getY(),false);
        rim.addColour(.55,violet);
        g.setGradientFill(rim); g.strokePath(shape,juce::PathStrokeType(1.15f));
        auto content = r.translated(0.f, below_ ? 8.f : 0.f).reduced(9.f,5.f);
        auto badge = content.removeFromLeft(38.f).withSizeKeepingCentre(32.f,32.f);
        g.setColour(a.color.magenta.withAlpha(0.12f)); g.fillRoundedRectangle(badge,8.f);
        g.setColour(a.color.magenta.withAlpha(0.38f)); g.drawRoundedRectangle(badge,8.f,0.8f);
        phoneui::drawGlyph(g,phoneui::glyphFor(title_),badge.reduced(6.f),a.color.magentaBright);
        content.removeFromLeft(4.f);
        g.setColour(violet.withAlpha(0.42f));
        g.drawVerticalLine(int(content.getX()),content.getY()+3.f,content.getBottom()-3.f);
        content.removeFromLeft(7.f);
        auto closeZone = content.removeFromRight(20.f);
        auto close = closeZone.withHeight(20.f).withSizeKeepingCentre(16.f,16.f);
        g.setColour(a.color.textSecondary.withAlpha(0.16f)); g.fillEllipse(close);
        phoneui::drawGlyph(g,phoneui::Glyph::Close,close.reduced(2.f),a.color.textPrimary);
        auto heading = content.removeFromTop(17.f);
        g.setFont(juce::Font(juce::FontOptions(13.f,juce::Font::bold)));
        g.setColour(a.color.textPrimary);
        g.drawFittedText(title_,heading.toNearestInt(),juce::Justification::centredLeft,1,0.78f);
        g.setColour(a.color.textPrimary.interpolatedWith(a.color.cyan,0.23f));
        g.setFont(juce::Font(juce::FontOptions(11.f)));
        g.drawFittedText(text_,content.toNearestInt(),juce::Justification::topLeft,3,0.78f);
    }
    void mouseDown(const juce::MouseEvent&) override { dismiss(); }
    void timerCallback() override
    {
        // No grid reflow, so timeout is safe during pressed input.
        dismiss();
    }
private:
    juce::String title_, text_;
    int anchorX_ = -1;
    bool below_ = false;
};

class ToolButton : public juce::TextButton, private juce::Timer
{
public:
    explicit ToolButton(const juce::String& name = {}) : juce::TextButton(name) {}
    bool compactHeader = false;
    juce::String activeToolLabel;
    void setActiveToolLabel(const juce::String& label) { if (activeToolLabel != label) { activeToolLabel = label; repaint(); } }
    bool editingGrid = false;
    bool toolsPanelGlass = false;
    bool commandAvailable = true;
    bool allowCommand() const noexcept { return commandAvailable && !suppressClick_; }
    std::function<void(const juce::String&, const juce::String&)> onHint;
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.source.isTouch())
        {
            startScreen_ = e.getScreenPosition();
            if (!touch_.begin(e.source.getIndex())) { cancelPress(); return; }
        }
        if (onHint && isEnabled() && !e.mods.isRightButtonDown()
            && toolHint(getButtonText().replace(" (Active)", "")).isNotEmpty())
        {
            gesture_.begin(e.source.getIndex());
            if (gesture_.cancelled || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1)
                cancelPress();
            else
            {
                suppressClick_ = false;
                ripple_.begin(e, hintMs, dragSlop);
                startTimer(hintMs);
            }
        }
        juce::TextButton::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (e.source.isTouch())
        {
            const auto delta = (e.getScreenPosition()-startScreen_).toFloat();
            touch_.travel(e.source.getIndex(), delta.x, delta.y);
            if (touch_.phase == TouchIntent::Phase::cancelled) cancelPress();
        }
        if (gesture_.down)
        {
            gesture_.move(e.source.getIndex(),e.getDistanceFromDragStartX(),e.getDistanceFromDragStartY());
            if (gesture_.cancelled || e.getDistanceFromDragStart() > dragSlop) cancelPress();
        }
        juce::TextButton::mouseDrag(e);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        stopTimer();
        ripple_.cancel();
        if (gesture_.down)
        {
            gesture_.move(e.source.getIndex(),e.getDistanceFromDragStartX(),e.getDistanceFromDragStartY());
            suppressClick_ = !gesture_.release(e.source.getIndex())
                          || e.getDistanceFromDragStart() > dragSlop || e.getLengthOfMousePress() >= hintMs;
        }
        // A scrolled child can stay directly under the finger. Its local
        // position therefore cannot distinguish a swipe from a command.
        if (e.source.isTouch())
        {
            const auto delta = (e.getScreenPosition()-startScreen_).toFloat();
            auto* vp = findParentComponentOfClass<juce::Viewport>();
            if (!touch_.tap(e.source.getIndex(),delta.x,delta.y) || (vp && vp->isCurrentlyScrollingOnDrag()))
                suppressClick_ = true;
        }
        juce::Component::SafePointer<ToolButton> self(this);
        juce::TextButton::mouseUp(e);
        if (self) self->suppressClick_ = false;
    }
    void visibilityChanged() override
    {
        if (!isShowing()) { stopTimer(); ripple_.cancel(); gesture_.reset(); touch_.clear(); suppressClick_ = false; }
    }
    void timerCallback() override
    {
        stopTimer();
        if (!isShowing() || !isEnabled() || !isMouseButtonDown(true)
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1 || !gesture_.hold())
        {
            cancelPress();
            return;
        }
        suppressClick_ = true;
        const auto label = getButtonText().replace(" (Active)", "");
        const auto description = toolHint(label);
        if (onHint && description.isNotEmpty()) onHint(label,description);
    }
private:
    static constexpr int hintMs = 480, dragSlop = 8;
    ::apex::HoldRipple ripple_;
    void cancelPress()
    {
        stopTimer();
        ripple_.cancel();
        gesture_.cancelled = true;
        suppressClick_ = true;
    }
    mobile::ToolHintGesture gesture_;
    bool suppressClick_ = false;
    TouchIntent touch_;
    juce::Point<int> startScreen_;
public:
    void paintButton(juce::Graphics& g, bool hover, bool down) override
    {
        const auto& a = Theme::getInstance().apex;
        auto r = getLocalBounds().toFloat().reduced(2.f);
        const auto raw = getButtonText();
        const bool active = raw == "Pinned" || raw.endsWith(" (Active)") || raw.endsWith(": On")
            || raw == "Click: Record" || raw == "Click: All" || raw == "Metronome: Record" || raw == "Metronome: All";
        const auto label = raw.replace(" (Active)", "");
        const bool state = label.containsChar(':');
        auto name = state ? label.upToFirstOccurrenceOf(":", false, false) : label;
        auto value = state ? label.fromFirstOccurrenceOf(":", false, false).trim() : juce::String{};
        if (name == "Click") name = "Metronome";
        const auto ink = (!isEnabled() || !commandAvailable) ? a.color.textSecondary.withAlpha(0.6f) : active ? a.color.magentaBright : a.color.textPrimary;
        if (toolsPanelGlass)
        {
            const bool available = isEnabled() && commandAvailable;
            floatingglass::button(g, compactHeader ? r.reduced(0.f,3.f) : r,
                                  available && active, available && (down || hover));
        }
        else if (isEnabled() && commandAvailable && (active || down || hover))
        {
            g.setColour(active ? a.color.magenta.withAlpha(0.12f) : a.color.panelB.brighter(0.08f));
            g.fillRoundedRectangle(r, 8.f);
        }
        if (!toolsPanelGlass && active && isEnabled() && commandAvailable)
        {
            g.setColour(a.color.magenta);
            g.fillRoundedRectangle(r.withWidth(2.f).reduced(0.f, 7.f), 1.f);
        }
        const auto accent = toolsPanelGlass ? a.color.magentaBright.interpolatedWith(a.color.textPrimary,.38f) : a.color.magentaBright;
        if (editingGrid || compactHeader)
        {
            if (toolsPanelGlass)
                r = compactHeader ? r.reduced(2.f,4.f) : r.reduced(4.f,2.f);
            const auto icon = r.removeFromTop(compactHeader ? (toolsPanelGlass ? 18.f : 23.f) : 29.f);
            drawGlyph(g, glyphFor(compactHeader && activeToolLabel.isNotEmpty() ? activeToolLabel : raw), icon.withSizeKeepingCentre(compactHeader ? 18.f : 23.f, compactHeader ? 18.f : 23.f), ink);
            g.setColour(active && isEnabled() && commandAvailable ? accent : ink);
            g.setFont(juce::Font(juce::FontOptions(compactHeader ? 10.f : 11.f)));
            g.drawFittedText(label, r.toNearestInt(), juce::Justification::centred, 2, 0.80f);
        }
        else
        {
            auto icon = r.removeFromLeft(32.f);
            drawGlyph(g, glyphFor(raw), icon.withSizeKeepingCentre(21.f,21.f), (isEnabled() && commandAvailable) ? ink : a.color.textSecondary);
            auto text = r.reduced(3.f, 1.f);
            g.setColour((isEnabled() && commandAvailable) ? a.color.textPrimary : a.color.textSecondary);
            g.setFont(juce::Font(juce::FontOptions(12.f)));
            if(state)
            {
                auto top = text.removeFromTop(text.getHeight()*0.53f);
                g.drawFittedText(name, top.toNearestInt(), juce::Justification::centredLeft, 1, 0.78f);
                g.setColour(active ? accent : a.color.textSecondary);
                g.setFont(juce::Font(juce::FontOptions(11.f)));
                g.drawFittedText(value, text.toNearestInt(), juce::Justification::centredLeft, 1, 0.78f);
            }
            else g.drawFittedText(name, text.toNearestInt(), juce::Justification::centredLeft, 2, 0.78f);
        }
    }
};

class MultipleSelectButton final : public ToolButton
{
public:
    bool floatingMixerGlass = false;
    MultipleSelectButton() : ToolButton("Multiple Select")
    {
        setTooltip(toolHint(getButtonText()));
        setDescription(getTooltip());
        onHint = [this](const juce::String& title, const juce::String& message)
        {
            auto* host = getTopLevelComponent();
            if (!host || host == this) return;
            if (!help_) help_ = std::make_unique<juce::BubbleMessageComponent>();
            help_->setInterceptsMouseClicks(false, false);
            help_->setAllowedPlacement(juce::BubbleComponent::above | juce::BubbleComponent::below);
            host->addAndMakeVisible(*help_);
            juce::AttributedString text;
            const auto& colours = Theme::getInstance().apex.color;
            text.append(title + "\n", juce::Font(juce::FontOptions(14.f, juce::Font::bold)), colours.magentaBright);
            text.append(message, juce::Font(juce::FontOptions(13.f)), colours.textPrimary);
            help_->setColour(juce::BubbleComponent::backgroundColourId, colours.panelB);
            help_->setColour(juce::BubbleComponent::outlineColourId, colours.borderSoftA);
            help_->showAt(this, text, 3400);
            help_->setBounds(help_->getBounds().constrainedWithin(host->getLocalBounds()));
        };
    }

    void paintButton(juce::Graphics& g, bool hover, bool down) override
    {
        const auto& colours = Theme::getInstance().apex.color;
        const auto bounds = getLocalBounds().toFloat();
        const float iconSize = juce::jmin(22.f, bounds.getWidth() - 4.f, bounds.getHeight() - 4.f);
        const bool selected = getToggleState();
        if (floatingMixerGlass)
            floatingglass::button(g, bounds.reduced(2.f), selected, down || hover);
        else if (selected || down || hover)
        {
            const auto plate = bounds.withSizeKeepingCentre(juce::jmin(34.f, bounds.getWidth()),
                                                             juce::jmin(32.f, bounds.getHeight())).reduced(1.f);
            g.setColour(selected ? colours.magenta.withAlpha(.20f) : colours.panelB);
            g.fillRoundedRectangle(plate, 7.f);
            if (selected)
            {
                g.setColour(colours.magenta.withAlpha(.75f));
                g.drawRoundedRectangle(plate.reduced(.5f), 7.f, 1.f);
            }
        }
        drawGlyph(g, Glyph::MultiSelect, bounds.withSizeKeepingCentre(iconSize, iconSize),
                  selected ? colours.magentaBright : colours.textPrimary);
    }

private:
    std::unique_ptr<juce::BubbleMessageComponent> help_;
};

// Clip gain is bipolar around unity, not a percentage knob.
class ClipGainLook final : public juce::LookAndFeel_V4
{
public:
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
                          float pos, float start, float end, juce::Slider& slider) override
    {
        const auto& a = Theme::getInstance().apex;
        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        const float radius = juce::jmax(1.f, juce::jmin(w,h)*0.5f-12.f);
        const float zero = start + (end-start)*0.5f;
        const float angle = start + (end-start)*pos;
        const auto arc = [&](float from, float to, juce::Colour colour)
        {
            if (to-from < 0.001f) return;
            juce::Path p; p.addCentredArc(cx,cy,radius,radius,0.f,from,to,true);
            g.setColour(colour);
            g.strokePath(p,juce::PathStrokeType(5.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
        };
        const float inner = juce::jmax(0.f,radius-9.f);
        g.setColour(a.color.panelB); g.fillEllipse(cx-inner,cy-inner,2.f*inner,2.f*inner);
        arc(start,end,a.color.borderSoftA);
        arc(juce::jmin(zero,angle),juce::jmax(zero,angle),slider.getValue()<0.0 ? a.color.cyan : a.color.magenta);
        const auto point = [&](float r,float theta) { return juce::Point<float>(cx+r*std::sin(theta),cy-r*std::cos(theta)); };
        g.setColour(a.color.textSecondary); g.drawLine(juce::Line<float>(point(radius+5.f,zero),point(radius+9.f,zero)),1.5f);
        const auto tip=point(radius,angle); g.setColour(a.color.textPrimary); g.fillEllipse(tip.x-3.5f,tip.y-3.5f,7.f,7.f);
        g.setColour(a.color.textPrimary); g.setFont(juce::Font(juce::FontOptions(18.f,juce::Font::bold)));
        const auto text=std::abs(slider.getValue()) < 0.05 ? "UNITY" : (slider.getValue() < 0.0 ? "CUT" : "BOOST");
        g.setColour(a.color.textSecondary);
        g.setFont(juce::Font(juce::FontOptions(11.f,juce::Font::bold)));
        g.drawFittedText(text,juce::Rectangle<int>(x+12,(int)cy-10,w-24,20),juce::Justification::centred,1,0.7f);
    }
    void drawCallOutBoxBackground(juce::CallOutBox&, juce::Graphics& g,
                                  const juce::Path& path, juce::Image&) override
    {
        const auto& a=Theme::getInstance().apex;
        g.setColour(a.color.deepestA); g.fillPath(path);
        g.setColour(a.color.borderSoftA); g.strokePath(path,juce::PathStrokeType(1.f));
    }
};
inline ClipGainLook& clipGainLook() { static ClipGainLook look; return look; }

class KeyLook final : public juce::LookAndFeel_V4
{
public:
    void drawComboBox(juce::Graphics& g, int width, int height, bool,
                      int, int, int, int, juce::ComboBox&) override
    {
        const auto& a = Theme::getInstance().apex;
        const float x = (float)width - 11.f, y = (float)height * 0.5f;
        juce::Path p; p.startNewSubPath(x - 3.f, y - 2.f); p.lineTo(x, y + 2.f); p.lineTo(x + 3.f, y - 2.f);
        g.setColour(a.color.textSecondary);
        g.strokePath(p, juce::PathStrokeType(1.3f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    }
    juce::Font getComboBoxFont(juce::ComboBox&) override { return juce::Font(juce::FontOptions(12.f)); }
    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds(2, 0, juce::jmax(0,box.getWidth()-20),box.getHeight());
        label.setFont(getComboBoxFont(box));
    }
};

class VolumeLook final : public juce::LookAndFeel_V4
{
public:
    void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                          float sliderPos, float, float, juce::Slider::SliderStyle,
                          juce::Slider& slider) override
    {
        const auto& a = Theme::getInstance().apex;
        const float cy = y + height * 0.68f;
        const float left = (float)x + 10.f, right = (float)(x + width) - 10.f;
        if (right <= left) return;
        const float pos = juce::jlimit(left,right,sliderPos);
        floatingglass::button(g, slider.getLocalBounds().toFloat().reduced(2.f),
                              false, slider.isMouseOverOrDragging());
        g.setColour(a.color.borderSoftA); g.fillRoundedRectangle(left,cy-2.f,right-left,4.f,2.f);
        juce::ColourGradient level(a.color.magentaBright,left,cy,a.color.cyan,right,cy,false);
        level.addColour(.5,a.color.violetBright);
        g.setGradientFill(level);
        g.fillRoundedRectangle(left,cy-2.f,pos-left,4.f,2.f);
        g.fillEllipse(pos-5.f,cy-5.f,10.f,10.f);
        g.setColour(a.color.textPrimary);
        g.drawEllipse(pos-5.f,cy-5.f,10.f,10.f,1.f);
        g.setColour(a.color.textSecondary); g.setFont(juce::Font(juce::FontOptions(11.f)));
        g.drawText("Metronome volume", x+8,y,width-60,height/2,juce::Justification::centredLeft);
        g.setColour(a.color.textPrimary);
        g.drawText(juce::String((int)slider.getValue())+"%",x+width-50,y,42,height/2,juce::Justification::centredRight);
    }
};
} // namespace DAW::phoneui
