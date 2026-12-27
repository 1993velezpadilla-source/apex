#pragma once

// Included by MixerHardware.h after the shared drawing primitives. All sizes
// are logical screen coordinates. Hit targets remain owned by MixerStrip.
namespace DAW::hardware
{
namespace metal
{
using Colour = juce::Colour;
using Ramp = juce::ColourGradient;

inline juce::Path octagon(Box b, float cut)
{
    const float x = b.getX(), y = b.getY(), r = b.getRight(), d = b.getBottom();
    juce::Path p;
    p.startNewSubPath(x + cut, y);
    p.lineTo(r - cut, y); p.lineTo(r, y + cut);
    p.lineTo(r, d - cut); p.lineTo(r - cut, d);
    p.lineTo(x + cut, d); p.lineTo(x, d - cut);
    p.lineTo(x, y + cut); p.closeSubPath();
    return p;
}

// The brushed face is rotationally symmetric, so the studio reflections stay
// still while the index turns. Share a few density buckets across all tracks.
// Only the inner material uses a sampled ramp. Both rims stay vector sharp.
inline juce::Image turnedFace(float diameter)
{
    const int n = diameter <= 64.f ? 64 : diameter <= 128.f ? 128 : diameter <= 256.f ? 256 : 512;
    constexpr juce::int64 material = 0x4150584449410000LL;
    auto face = juce::ImageCache::getFromHashCode(material + n);
    if (face.isValid()) return face;
    face = juce::Image(juce::Image::ARGB, n, n, true, juce::SoftwareImageType{});
    {
        juce::Image::BitmapData data(face, juce::Image::BitmapData::writeOnly);
        const float radius = n * .5f;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
            {
                const float u = (x + .5f - radius) / radius;
                const float v = (y + .5f - radius) / radius;
                const float rr = u*u + v*v;
                if (rr > 1.f) continue;
                const float r = std::sqrt(rr);
                const float reflection = (2.f*u*v*.98f + (u*u - v*v)*.2f) / rr;
                const float lobe = reflection * reflection;
                const float grain = std::sin(r * radius * 2.7f) * 1.4f;
                const float exposure = 21.f + lobe * (14.f + 43.f * lobe*lobe)
                                     * (.93f - .21f*v) + grain - rr * 5.f;
                const auto shade = static_cast<juce::uint8>(exposure);
                data.setPixelColour(x, y, Colour::fromRGB(shade, shade, (juce::uint8)(shade + 2)));
            }
    }
    juce::ImageCache::addImageToCache(face, material + n);
    return face;
}
} // namespace metal

inline void paintFaderFinish(juce::Graphics& g, const juce::Path& body,
                             float w, float h, float stroke)
{
    using namespace metal;
    if (flatAndroidFinish())
    {
        g.setColour(Colour(0xff87838d));
        g.fillPath(body);
        g.setColour(Colour(0xffcbc8d1));
        g.strokePath(body, juce::PathStrokeType(stroke));
        return;
    }
    if (!liteHardware && graphics::quality() != graphics::Quality::Low)
    {
        g.setColour(Colour(0x96000000));
        g.strokePath(body, juce::PathStrokeType(stroke*2.5f, juce::PathStrokeType::curved));
    }
    auto satin = Ramp::vertical(Colour(0xff605e65), 0.f, Colour(0xff39353a), h);
    satin.addColour(.22, Colour(0xffd2cfd2));
    satin.addColour(.25, Colour(0xfffaf8fa));
    satin.addColour(.26, Colour(0xff625e64));
    satin.addColour(.38, Colour(0xff38333a));
    satin.addColour(.48, Colour(0xff999298));
    satin.addColour(.51, Colour(0xff332d34));
    satin.addColour(.61, Colour(0xff625d63));
    satin.addColour(.74, Colour(0xfffcf9fa));
    satin.addColour(.76, Colour(0xff69666c));
    g.setGradientFill(satin);
    g.fillPath(body);
    auto shine = Ramp::horizontal(Colour(0x85000000), 0.f, Colour(0x77000000), w);
    shine.addColour(.13, Colour(0x54ffffff));
    shine.addColour(.32, Colour(0x2906060a));
    shine.addColour(.58, Colour(0x30ffffff));
    shine.addColour(.84, Colour(0x1b111015));
    g.setGradientFill(shine);
    g.fillPath(body);
    auto facets = Ramp::vertical(Colour(0xffeae8e9), .02f*h, Colour(0xff383539), .98f*h);
    facets.addColour(.22, Colour(0xff87838b));
    facets.addColour(.26, Colour(0xff27242b));
    facets.addColour(.45, Colour(0xffa09ba1));
    facets.addColour(.52, Colour(0xff413e45));
    facets.addColour(.67, Colour(0xff8f8d92));
    facets.addColour(.74, Colour(0xffe7e5e7));
    facets.addColour(.8, Colour(0xff68656c));
    juce::Path cheek;
    cheek.startNewSubPath(.11f*w, .01f*h);
    cheek.lineTo(.08f*w,.18f*h); cheek.lineTo(.20f*w,.26f*h);
    cheek.lineTo(.18f*w,.50f*h); cheek.lineTo(.20f*w,.74f*h);
    cheek.lineTo(.08f*w,.82f*h); cheek.lineTo(.11f*w,.99f*h);
    cheek.lineTo(.01f*w,.69f*h); cheek.lineTo(.09f*w,.50f*h);
    cheek.lineTo(.01f*w,.31f*h); cheek.closeSubPath();
    const auto reflect = juce::AffineTransform::scale(-1.f, 1.f).translated(w, 0.f);
    g.setGradientFill(facets);
    g.fillPath(cheek); g.fillPath(cheek, reflect);
    g.setGradientFill(Ramp::vertical(Colour(0xe8ffffff), 0.f, Colour(0x6627272b), h));
    g.strokePath(body, juce::PathStrokeType(stroke));
    g.setColour(Colour(0x99ffffff));
    g.strokePath(cheek, juce::PathStrokeType(stroke*.72f));
    g.strokePath(cheek, juce::PathStrokeType(stroke*.72f), reflect);
}

inline void fader(juce::Graphics& g, Box b, bool horizontal, bool down)
{
    if (b.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    using namespace metal;
    // The horizontal head has shorter shoulders. The illuminated centre is
    // always on the exact value, including the two end stops.
    const float axis = horizontal ? b.getWidth() : b.getHeight();
    const float across = horizontal ? b.getHeight() : b.getWidth();
    const float h = juce::jmin(axis, across * (horizontal ? 1.56f : 1.96f));
    const float w = juce::jmin(across, axis * (horizontal ? .84f : .66f));
    if (w < 1.f || h < 1.f) return;
    if constexpr (liteHardware)
    {
        const auto cap = b.withSizeKeepingCentre(horizontal ? h : w, horizontal ? w : h);
        g.setColour(Colour(down ? 0xffffd4e3 : 0xffe1e5ee));
        g.fillRect(cap);
        // Keep the stripe centred on the value, without rotating the canvas.
        g.setColour(Colour(0xff15171e));
        g.fillRect(cap.withSizeKeepingCentre(horizontal ? 4.f : w, horizontal ? w : 4.f));
        g.setColour(Colour(0xffff4788));
        g.fillRect(cap.withSizeKeepingCentre(horizontal ? 2.f : w, horizontal ? w : 2.f));
        return;
    }
    const float stroke = juce::jlimit(.5f, 1.25f, .024f*w);
    g.addTransform(juce::AffineTransform::translation(-.5f*w, -.5f*h)
        .rotated(horizontal ? -juce::MathConstants<float>::halfPi : 0.f)
        .translated(b.getCentreX(), b.getCentreY()));

    juce::Path body;
    body.startNewSubPath(.11f*w, .01f*h);
    body.lineTo(.89f*w, .01f*h);
    body.lineTo(.99f*w, .31f*h); body.lineTo(.91f*w, .5f*h);
    body.lineTo(.99f*w, .69f*h); body.lineTo(.89f*w, .99f*h);
    body.lineTo(.11f*w, .99f*h); body.lineTo(.01f*w, .69f*h);
    body.lineTo(.09f*w, .5f*h); body.lineTo(.01f*w, .31f*h);
    body.closeSubPath();
    paintFaderFinish(g, body, w, h, stroke);
    const float groove = juce::jmax(.86f, w*(horizontal ? .065f : .064f));
    const float inset = horizontal ? .06f*w : .20f*w;
    const juce::Line<float> guide(inset, h*.5f, w-inset, h*.5f);
    g.setColour(Colour(0xe1120d14));
    g.drawLine(guide, groove*1.75f);
    light(g, Colour(0xffff007f), guide, groove*1.24f);
    g.setColour(Colour(down ? 0xffffe4f5 : 0xffff8bcc));
    g.drawLine(guide, groove*.52f);
}

inline void key(juce::Graphics& g, Box b, const juce::String& label, bool active,
                juce::Colour accent, bool arm, bool hovered)
{
    using namespace metal;
    const float w = juce::jmin(b.getWidth(), 1.22f*b.getHeight());
    const float h = juce::jmin(b.getHeight(), .95f*w);
    if (w < 3.f || h < 3.f) return;
    juce::Graphics::ScopedSaveState save(g);
    const auto outline = b.withSizeKeepingCentre(w,h);
    const auto top = outline.reduced(.071f*h).translated(0.f, (active ? .008f : -.026f)*h);
    const auto ink = arm ? Colour(0xffff233e) : accent;
    if constexpr (liteHardware)
    {
        g.setColour(active ? ink : Colour(hovered ? 0xff929bad : 0xff424755));
        g.fillRect(outline);
        const auto face = Colour(0xff252833);
        g.setColour(active ? face.interpolatedWith(ink, .3f) : face);
        g.fillRect(outline.reduced(1.f));
    }
    else
    {
        const auto edge = octagon(outline, .17f*h);
        const auto cap = octagon(top, .135f*h);
        if (!liteHardware && graphics::quality() != graphics::Quality::Low)
        {
            g.setColour(Colour(0x96000000));
            g.strokePath(edge, juce::PathStrokeType(juce::jmin(3.f, .085f*h)));
        }
        if (flatAndroidFinish())
        {
            g.setColour(Colour(0xff77747f));
            g.fillPath(edge);
            g.setColour(Colour(0xff323239));
            g.fillPath(cap);
        }
        else
        {
            auto bevel = Ramp::vertical(Colour(0xffe7e5e6), Colour(0xff101014), outline);
            bevel.addColour(.11, Colour(0xff66656a)); bevel.addColour(.19, Colour(0xff302f32));
            bevel.addColour(.77, Colour(0xff6d6a6b)); bevel.addColour(.84, Colour(0xffacabaf));
            bevel.addColour(.9, Colour(0xff242429));
            g.setGradientFill(bevel);
            g.fillPath(edge);
            g.setGradientFill(Ramp::vertical(Colour(0xff464548), Colour(0xff242425), top));
            g.fillPath(cap);
        }
        if (active || hovered)
        {
            g.setColour(active ? ink.withAlpha(.39f) : Colour(0x1dffffff));
            g.fillPath(cap);
        }
        g.setColour(active ? ink : Colour(0x9009080a));
        g.strokePath(cap, juce::PathStrokeType(juce::jlimit(.54f,1.3f,.027f*h)));
    }
    if (arm)
    {
        const auto led = top.withSizeKeepingCentre(.395f*h,.395f*h);
        if (active)
        {
            if (!liteHardware && graphics::quality() != graphics::Quality::Low)
            {
                g.setColour(ink.withAlpha(.26f)); g.fillEllipse(led.expanded(.08f*h));
            }
            g.setColour(ink); g.fillEllipse(led);
        }
        else
        {
            g.setColour(Colour(0xffff5668));
            g.drawEllipse(led.reduced(.035f*h), juce::jmax(.9f,.067f*h));
        }
        return;
    }
    g.setColour(active ? juce::Colours::white : Colour(0xffefeff2));
    if (label.startsWithChar(0x2022) || label == "..." || label.startsWithChar(0x2026))
    {
        const auto dot = top.withSizeKeepingCentre(.125f*h, .125f*h);
        for (int i = -1; i <= 1; ++i)
            g.fillEllipse(dot.translated(i*.245f*h, 0.f));
        return;
    }
    g.setFont(juce::Font(juce::FontOptions(juce::jmax(7.f,.655f*h))));
    g.drawFittedText(label, top.toNearestInt(), juce::Justification::centred, 1, .7f);
}

inline float panDialAngle(float value) noexcept
{
    return juce::jlimit(-1.f, 1.f, value) * (juce::MathConstants<float>::pi * .75f);
}

inline void dial(juce::Graphics& g, Box b, float value)
{
    using namespace metal;
    const float d = juce::jmin(.60f*b.getWidth(), .84f*b.getHeight());
    if (d < 3.f) return;
    juce::Graphics::ScopedSaveState save(g);
    const auto rim = b.withSizeKeepingCentre(d,d).translated(0.f,.047f*d);
    const float cx = rim.getCentreX(), cy = rim.getCentreY();
    const auto cyan = Colour(0xff01f1fa);
    if (!liteHardware && graphics::quality() != graphics::Quality::Low)
    {
        g.setColour(Colour(0xb5000000));
        g.fillEllipse(rim.expanded(.025f*d).translated(0.f,.016f*d));
    }
    if constexpr (liteHardware)
    {
        g.setColour(Colour(0xff252833));
        g.fillEllipse(rim);
    }
    else if (flatAndroidFinish())
    {
        g.setColour(Colour(0xff8e8e97));
        g.fillEllipse(rim);
        g.setColour(Colour(0xff242429));
        g.fillEllipse(rim.reduced(.053f*d));
    }
    else
    {
        auto steel = Ramp::vertical(Colour(0xffa9a6a5), Colour(0xff5c5a5a), rim);
        steel.addColour(.18, Colour(0xffefeded)); steel.addColour(.44, Colour(0xff565359));
        steel.addColour(.64, Colour(0xff343336)); steel.addColour(.88, Colour(0xffb5b1b2));
        g.setGradientFill(steel);
        g.fillEllipse(rim);
        g.setColour(Colour(0xff101014));
        g.fillEllipse(rim.reduced(.035f*d));
        const auto face = rim.reduced(.053f*d);
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        g.setOpacity(1.f);
        g.drawImage(turnedFace(face.getWidth()*scale), face);
        g.setGradientFill(Ramp::vertical(Colour(0x70ffffff), Colour(0xaa000000), face));
        g.drawEllipse(face, juce::jmax(.5f,.012f*d));
    }
    // One signed angle drives both the twelve-o'clock LED arc and the index.
    // The last lit segment ends on the index, including at either hard stop.
    const float sweep = panDialAngle(1.f);
    const float angle = panDialAngle(value);
    const float amount = std::abs(angle);
    const int segments = d >= 28.f ? 12 : 7;
    const float step = sweep / segments, radius = .582f*d;
    const float stripWidth = juce::jmax(.82f, .032f*d);
    const juce::PathStrokeType stroke(stripWidth);
    juce::Path sockets, lit;
    for (int i = 0; i < segments; ++i)
    {
        const float first = i * step;
        const float next = i + 1 == segments ? sweep : (i + 1) * step;
        const float gap = i + 1 == segments ? 0.f : .21f*step;
        const float end = next - gap;
        sockets.addCentredArc(cx,cy,radius,radius,0.f,first,end,true);
        sockets.addCentredArc(cx,cy,radius,radius,0.f,-end,-first,true);
        if (amount > first)
        {
            // Open the separator once the next segment starts, so the
            // illuminated edge never stalls in a dark gap as the dial turns.
            const float separation = juce::jlimit(0.f, gap, amount - next);
            const float tip = juce::jmin(amount, next - separation);
            if (angle > 0.f) lit.addCentredArc(cx,cy,radius,radius,0.f,first,tip,true);
            else             lit.addCentredArc(cx,cy,radius,radius,0.f,-tip,-first,true);
        }
    }
    g.setColour(Colour(0xff36373b));
    g.strokePath(sockets, stroke);
    if (!lit.isEmpty())
    {
        g.setColour(cyan);
        g.strokePath(lit, stroke);
    }
    const auto pointer = juce::Point<float>(std::sin(angle), -std::cos(angle)) * d;
    const juce::Line<float> index(rim.getCentre()+pointer*.135f, rim.getCentre()+pointer*.484f);
    const float width = juce::jmax(1.3f,.061f*d);
    if (!liteHardware && graphics::quality() != graphics::Quality::Low)
    {
        g.setColour(cyan.withAlpha(.14f)); g.drawLine(index, 1.75f*width);
    }
    g.setColour(cyan); g.drawLine(index, width);
    if (b.getWidth() >= 34.f && d >= 13.f)
    {
        // Reserve the LED ring's full diameter, including its stroke. The
        // legends stay in the remaining gutters when the row is resized.
        const float inset = radius + .5f*stripWidth + juce::jmax(.8f,.025f*d);
        const float room = juce::jmin(.29f*d, .5f*b.getWidth() - inset);
        const auto legend = rim.withSizeKeepingCentre(room, juce::jmax(9.f,d*.39f));
        const float offset = inset + .5f*room;
        g.setFont(juce::Font(juce::FontOptions(juce::jlimit(7.5f, 18.f, d*.313f))));
        g.setColour(Colour(0xffe4e4e9));
        g.drawFittedText("L",legend.translated(-offset,0.f).toNearestInt(),juce::Justification::centred,1,.65f);
        g.drawFittedText("R",legend.translated( offset,0.f).toNearestInt(),juce::Justification::centred,1,.65f);
    }
}

inline void pan(juce::Graphics& g, Box b, float value)
{
    using namespace metal;
    if (b.getWidth() < 8.f || b.getHeight() < 5.f) return;
    juce::Graphics::ScopedSaveState save(g);
    value = juce::jlimit(-1.f, 1.f, value);
    const float h = juce::jmin(b.getHeight(), .56f*b.getWidth());
    b = b.withSizeKeepingCentre(b.getWidth(),h);
    const float labelHeight = juce::jlimit(7.5f, 19.f, h*.255f);
    const auto name = std::abs(value)<.005f ? juce::String("PAN")
        : juce::String(value < 0.f ? "L " : "R ") + juce::String(juce::roundToInt(100.f*std::abs(value)));
    const auto row = b.withHeight(.32f*h);
    g.setColour(Colour(0xffe5e5e9));
    g.setFont(juce::Font(juce::FontOptions(labelHeight)));
    if (h >= 17.f)
    {
        g.drawFittedText(name, row.toNearestInt(), juce::Justification::centred, 1, .7f);
        if (b.getWidth() > labelHeight*5.f)
        {
            const auto side = row.withSizeKeepingCentre(.18f*b.getWidth(), row.getHeight());
            g.drawText("L", side.translated(-.38f*b.getWidth(),0.f),juce::Justification::centred,false);
            g.drawText("R", side.translated( .38f*b.getWidth(),0.f),juce::Justification::centred,false);
        }
    }
    const float th = .525f*h, tw = .544f*th, cx = b.getCentreX();
    const float half = b.getWidth()*.5f - .60f*tw, y = b.getY() + .535f*h;
    const float drop = juce::jmin(.285f*h, .32f*half);
    juce::Path arc;
    arc.startNewSubPath(cx-half,y);
    arc.quadraticTo(cx,y+2.f*drop,cx+half,y);
    const float line = juce::jlimit(.87f, 2.2f, h*.028f);
    if constexpr (liteHardware)
    {
        g.setColour(Colour(0xffff4788));
    }
    else
    {
        const auto magenta = Colour(0xffff1b92), violet = Colour(0xffae46ff);
        auto neon = Ramp::horizontal(magenta,cx-half,violet,cx+half);
        neon.addColour(.42, Colour(0xffff70ce));
        neon.addColour(.66, Colour(0xffd185ff));
        if (!liteHardware && graphics::quality() != graphics::Quality::Low)
        {
            auto halo = neon;
            halo.multiplyOpacity(.085f);
            g.setGradientFill(halo);
            g.strokePath(arc, juce::PathStrokeType(line*5.f));
            g.strokePath(arc, juce::PathStrokeType(line*2.6f));
        }
        g.setGradientFill(neon);
    }
    g.strokePath(arc, juce::PathStrokeType(line));
    if (b.getWidth() >= 52.f && h >= 23.f)
    {
        g.setColour(Colour(0xffe3d7e7));
        for (int i = -3; i <= 3; ++i)
        {
            const float t = .225f*i;
            const float x = cx + half*t, yy = y + drop*(1.f - t*t);
            g.drawLine(x+.014f*h*t, yy-.057f*h, x-.05f*h*t, yy-.15f*h, line*.65f);
        }
    }
    const float x = cx + value*half;
    // Keep the tab under the L/R legends even at full deflection.
    const float cy = y + .059f*h + .38f*drop*(1.f-value*value);
    if constexpr (liteHardware)
    {
        g.setColour(Colour(0xffe1e5ee));
        g.fillRect(x - .5f*tw, cy - .5f*th, tw, th);
        g.setColour(Colour(0xff15171e));
        g.fillRect(x - .5f*line, cy - .4f*th, line, .8f*th);
        return;
    }
    juce::Path jewel;
    jewel.startNewSubPath(x-.24f*tw,cy-.5f*th);
    jewel.lineTo(x+.24f*tw,cy-.5f*th); jewel.lineTo(x+.5f*tw,cy-.16f*th);
    jewel.lineTo(x+.3f*tw,cy+.48f*th); jewel.lineTo(x-.3f*tw,cy+.48f*th);
    jewel.lineTo(x-.5f*tw,cy-.16f*th); jewel.closeSubPath();
    if (flatAndroidFinish())
    {
        g.setColour(Colour(0xff48424f));
        g.fillPath(jewel);
    }
    else
    {
        auto metalFace = Ramp::vertical(Colour(0xff625d67), cy-.5f*th, Colour(0xff28252b), cy+.48f*th);
        metalFace.addColour(.33, Colour(0xffefebf2)); metalFace.addColour(.36, Colour(0xff37313c));
        metalFace.addColour(.84, Colour(0xff776d7d));
        g.setColour(Colour(0xd8000000));
        g.strokePath(jewel, juce::PathStrokeType(line*2.15f));
        g.setGradientFill(metalFace); g.fillPath(jewel);
    }
    g.setColour(Colour(0xffd9cedd)); g.strokePath(jewel, juce::PathStrokeType(line*.56f));
    light(g,Colour(0xfffceffa),{x,cy-.415f*th,x,cy+.265f*th},line*.86f);
}
} // namespace DAW::hardware
