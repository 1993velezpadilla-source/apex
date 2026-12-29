#pragma once
#include <JuceHeader.h>
#include <initializer_list>

namespace DAW::phoneui
{
// Original, resolution-independent APEX line glyphs. No emoji, bitmap or OS icons.
enum class Glyph { Select, Split, Razor, Eraser, Draw, Glue, Mute, Stretch, Zoom,
    Scrub, Snap, Lock, Eye, SelectAll, Duplicate, Delete, ZoomIn, ZoomOut, Start,
    Loop, Return, Automation, Meter, Metronome, CountIn, Volume, Arm, Playlist,
    Fx, Mixer, Sends, Tools, Close, Normalize, Pin, MultiSelect, Brush, Play, Stop, Record, Undo, Redo, Freeze };

inline void drawGlyph(juce::Graphics& g, Glyph glyph, juce::Rectangle<float> bounds, juce::Colour ink, float stroke = 1.65f)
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
        case Glyph::Freeze:
        {
            juce::Path arm;
            arm.startNewSubPath(12.f,12.f); arm.lineTo(12.f,2.f);
            arm.startNewSubPath(9.f,3.7f); arm.lineTo(12.f,6.6f); arm.lineTo(15.f,3.7f);
            for (int i=0; i<6; ++i)
                p.addPath(arm, juce::AffineTransform::rotation(i * juce::MathConstants<float>::pi / 3.f, 12.f, 12.f));
            break;
        }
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
            juce::PathStrokeType(stroke + .15f, juce::PathStrokeType::curved)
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
    g.strokePath(p, juce::PathStrokeType(stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

}
