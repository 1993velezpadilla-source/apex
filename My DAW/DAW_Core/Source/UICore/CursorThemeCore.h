#pragma once

#include <JuceHeader.h>
#include "ApexToolGlyph.h"
#include <cmath>
#include <cstdint>
#include <functional>

// NOTE: This header is deliberately platform-neutral — it never includes
// <windows.h> so that any translation unit can use the flow cursors without
// inheriting Windows' 16-bit-era macros (small/near/far/min/max). All Win32
// native-handle plumbing lives in Main.cpp.

namespace DAW {

/** APEX cursor theme — "flow" generation.
 *
 *  Cursors are rendered procedurally at runtime so they always match the
 *  APEX signal-core aesthetic: dark navy bodies, magenta/pink flow
 *  gradients, violet glows and cyan signal accents. Colours are hard-coded
 *  APEX palette constants so this header never touches Theme::getInstance()
 *  (keeps unit-test static initialization fully independent).
 *
 *  On Windows a global 30 Hz cursor override also swaps ANY operating-system
 *  standard cursor (scrollbars, text editors, popup menus, plugin windows)
 *  for its APEX twin, so the custom theme is applied everywhere — including
 *  surfaces that JUCE controls internally.
 *
 *  MESSAGE THREAD only — built once on first use and cached.
 */
class CursorThemeCore
{
public:
    enum class CursorKind
    {
        Arrow, Crosshair, Hand, DragHand, GrabHandB, IBeam,
        ResizeNS, ResizeWE, ResizeNWSE, ResizeNESW, SizeAll, Wait,
        Scissors, RazorArea, EraseTool, DrawTool, GlueTool, MuteTool,
        StretchTool, ZoomTool, ScrubTool, MultiTool, BrushTool, CurveTool,
        NumKinds
    };

    // ── APEX flow cursors ─────────────────────────────────────────────────

    static juce::MouseCursor getDefaultArrow()  { static const auto c = buildArrow();   return c; }
    static juce::MouseCursor getCrosshair()     { static const auto c = buildCrosshair(); return c; }
    // Open hand — same magenta/pink identity as the arrow (no colour shifting
    // to whatever is under the cursor).
    static juce::MouseCursor getHand()          { static const auto c = buildHand(true);   return c; }
    // Closed grab hand — used during drags and while the button is held.
    static juce::MouseCursor getDraggingHand()  { static const auto c = buildHand(false);  return c; }
    /** Deeper grab pose — second frame of the squeeze pulse. */
    static juce::MouseCursor getGrabPulseB()    { static const auto c = buildGrabB();     return c; }

    /** Return the rendered artwork (image + hotspot) for a cursor kind, so a
     *  platform layer (Main.cpp) can build native handles without re-drawing.
     *  Forces the matching cursor to be built if it has not been yet. */
    static bool getCursorArtwork(CursorKind kind, juce::Image& outImage, int& outHotX, int& outHotY)
    {
        switch (kind)
        {
        case CursorKind::Arrow:      getDefaultArrow(); break;
        case CursorKind::Crosshair:  getCrosshair();    break;
        case CursorKind::Hand:       getHand();         break;
        case CursorKind::DragHand:   getDraggingHand(); break;
        case CursorKind::GrabHandB:  getGrabPulseB();   break;
        case CursorKind::IBeam:      getIBeam();        break;
        case CursorKind::ResizeNS:   getResizeNS();     break;
        case CursorKind::ResizeWE:   getResizeWE();     break;
        case CursorKind::ResizeNWSE: getResizeNWSE();   break;
        case CursorKind::ResizeNESW: getResizeNESW();   break;
        case CursorKind::SizeAll:    getSizeAll();      break;
        case CursorKind::Wait:       getWait();         break;
        default:
            if (kind < CursorKind::Scissors || kind >= CursorKind::NumKinds) return false;
            getToolCursor(kind);
            break;
        }
        auto& a = artworkFor(kind);
        if (! a.img.isValid())
            return false;
        outImage = a.img;
        outHotX  = a.hotX;
        outHotY  = a.hotY;
        return true;
    }
    // Logical bounds and the hotspot stay at 32 points on a Retina surface.
    static juce::Image imageForDisplay(CursorKind kind)
    {
        auto& a = artworkFor(kind);
        return a.retina.isValid() ? a.retina : a.img;
    }

    /** Decode our cached image cursors for a platform that has no native
     * custom-cursor drawing for styluses. Never substitute system artwork. */
    static CursorKind kindForCursor(const juce::MouseCursor& cursor)
    {
        // Calling a cursor factory to compare handles rasterises that entire
        // design. On the first pen hover only inspect already-built cursors.
        for (int i = 0; i < static_cast<int>(CursorKind::NumKinds); ++i)
        {
            const auto kind = static_cast<CursorKind>(i);
            if (matches(cursor, kind))
                return kind == CursorKind::GrabHandB ? CursorKind::DragHand : kind;
        }
        return CursorKind::Arrow;
    }

    static bool matches(const juce::MouseCursor& cursor, CursorKind kind)
    {
        if (kind == CursorKind::NumKinds) return false;
        const auto& art = artworkFor(kind);
        return art.img.isValid() && cursor == art.cursor;
    }

    static juce::MouseCursor getIBeam()         { static const auto c = buildIBeam();    return c; }
    static juce::MouseCursor getResizeNS()      { static const auto c = buildResizeAxis(0.0f,     CursorKind::ResizeNS);   return c; }
    static juce::MouseCursor getResizeWE()      { static const auto c = buildResizeAxis(1.570796f, CursorKind::ResizeWE);   return c; }
    // The base artwork is a vertical double-arrow. Rotation -45° moves the
    // upper head to the top-left (NW) and the lower head to the bottom-right
    // (SE) — the NW-SE diagonal used by the top-left / bottom-right corners.
    // Rotation +45° produces the NE-SW diagonal for top-right / bottom-left.
    static juce::MouseCursor getResizeNWSE()    { static const auto c = buildResizeAxis(-0.785398f, CursorKind::ResizeNWSE); return c; }
    static juce::MouseCursor getResizeNESW()    { static const auto c = buildResizeAxis(0.785398f, CursorKind::ResizeNESW); return c; }
    static juce::MouseCursor getSizeAll()       { static const auto c = buildSizeAll();    return c; }
    static juce::MouseCursor getWait()          { static const auto c = buildWait();       return c; }

    /** Map any standard cursor type to its APEX-flow twin. */
    static juce::MouseCursor getStandard(juce::MouseCursor::StandardCursorType type)
    {
        switch (type)
        {
        case juce::MouseCursor::NormalCursor:            return getDefaultArrow();
        case juce::MouseCursor::CrosshairCursor:         return getCrosshair();
        case juce::MouseCursor::PointingHandCursor:      return getDefaultArrow();
        case juce::MouseCursor::DraggingHandCursor:      return getDraggingHand();
        case juce::MouseCursor::IBeamCursor:             return getIBeam();
        case juce::MouseCursor::WaitCursor:              return getWait();
        case juce::MouseCursor::LeftRightResizeCursor:   return getResizeWE();
        case juce::MouseCursor::UpDownResizeCursor:      return getResizeNS();
        case juce::MouseCursor::UpDownLeftRightResizeCursor: return getSizeAll();
        case juce::MouseCursor::LeftEdgeResizeCursor:
        case juce::MouseCursor::RightEdgeResizeCursor:   return getResizeWE();
        case juce::MouseCursor::TopEdgeResizeCursor:
        case juce::MouseCursor::BottomEdgeResizeCursor:  return getResizeNS();
        case juce::MouseCursor::TopLeftCornerResizeCursor:
        case juce::MouseCursor::BottomRightCornerResizeCursor: return getResizeNWSE();
        case juce::MouseCursor::TopRightCornerResizeCursor:
        case juce::MouseCursor::BottomLeftCornerResizeCursor:  return getResizeNESW();
        case juce::MouseCursor::CopyingCursor:           return getDefaultArrow();
        default:                                         return juce::MouseCursor(type);
        }
    }

    /** Apply the APEX default arrow to a root component. */
    static void applyDefaultCursorTo(juce::Component& root)
    {
        root.setMouseCursor(getDefaultArrow());
    }

    /** Start the global Windows cursor override. Safe to call multiple times;
     *  idempotent. Covers JUCE-internal standard cursors (scrollbars, text
     *  editors, popups) and any OS-standard cursor anywhere, including plugin
     *  windows. Implementation lives in Main.cpp (Win32 only). */
   #if JUCE_WINDOWS
    static void startGlobalOverride();
   #else
    // Win32 WM_SETCURSOR / HCURSOR override cannot run on Android.
    // The cross-platform JUCE LookAndFeel cursor theme remains available.
    static void startGlobalOverride() {}
   #endif

    /** Install the global APEX cursor theme.
     *  1) Makes ApexCursorLookAndFeel the default LookAndFeel so EVERY JUCE
     *     component resolves standard cursor types to their APEX-flow twins
     *     at the LookAndFeel level (deterministic — JUCE re-evaluates the
     *     cursor on every mouse move / component enter, so there is no
     *     polling race with WM_SETCURSOR). Components that never call
     *     setMouseCursor() (transport buttons, mixer chrome, plugin browser,
     *     side panels, …) would otherwise show the OS default arrow, because
     *     JUCE 8 only inherits a parent's cursor when the child's cursor is
     *     MouseCursor::ParentCursor.
     *  2) Starts the Win32 override that additionally swaps OS-standard
     *     cursors on native surfaces (plugin editor content, other threads).
     *  Message thread only. Idempotent. */
    static void installGlobalCursorTheme();

    // Use the Tools panel artwork on every input device. The small cyan
    // cross marks the exact edit coordinate without covering it with the tool.
    static juce::MouseCursor getToolCursor(CursorKind kind)
    {
        using G = phoneui::Glyph;
        static constexpr G glyphs[] = {
            G::Split, G::Razor, G::Eraser, G::Draw, G::Glue, G::Mute,
            G::Stretch, G::Zoom, G::Scrub, G::MultiSelect, G::Brush, G::Automation
        };
        static_assert(sizeof(glyphs)/sizeof(*glyphs) == int(CursorKind::NumKinds) - int(CursorKind::Scissors));
        if (kind < CursorKind::Scissors || kind >= CursorKind::NumKinds) return getDefaultArrow();
        auto& art = artworkFor(kind);
        if (art.img.isValid()) return art.cursor;
        const auto glyph = glyphs[int(kind) - int(CursorKind::Scissors)];
        art.retina = juce::Image(juce::Image::ARGB, 64, 64, true);
        {
            juce::Graphics g(art.retina);
            g.addTransform(juce::AffineTransform::scale(2.f));
            const juce::Rectangle<float> box(6.f, 6.f, 25.f, 25.f);
            phoneui::drawGlyph(g, glyph, box, juce::Colour(0xff120c25), 4.9f);
            phoneui::drawGlyph(g, glyph, box, juce::Colour(0xffed369d), 2.95f);
            phoneui::drawGlyph(g, glyph, box.translated(0.f,-.35f), juce::Colour(0xfffff1fc), 1.55f);
            for (const float w : { 3.2f, 1.55f })
            {
                g.setColour(juce::Colour(w > 2.f ? 0xff090d22 : 0xff70fffc));
                g.drawLine(1.f, 4.f, 7.f, 4.f, w);
                g.drawLine(4.f, 1.f, 4.f, 7.f, w);
            }
        }
        art.img = art.retina.rescaled(32,32,juce::Graphics::highResamplingQuality);
        art.hotX = art.hotY = 4;
        art.cursor = juce::MouseCursor(art.retina, 4, 4, 2.f);
        return art.cursor;
    }

private:
    CursorThemeCore() = delete;

    // Hard-coded APEX palette (mirrors ThemeCore palette constants).
    static constexpr juce::uint32 kMagenta       = 0xFFFF1678;
    static constexpr juce::uint32 kMagentaBright = 0xFFFF2A91;
    static constexpr juce::uint32 kPink          = 0xFFFF3D9F;
    static constexpr juce::uint32 kViolet        = 0xFF813CFF;
    static constexpr juce::uint32 kVioletBright  = 0xFFA34CFF;
    static constexpr juce::uint32 kCyan          = 0xFF00C8FF;
    static constexpr juce::uint32 kDeepestB      = 0xFF070A10;
    static constexpr juce::uint32 kPanelA        = 0xFF0A0D15;
    static constexpr juce::uint32 kPanelC        = 0xFF111522;

    static constexpr int kSize = 32;

    static juce::Colour col(juce::uint32 argb) { return juce::Colour(argb); }

    static juce::Image makeCanvas()
    {
        juce::Image img(juce::Image::ARGB, kSize, kSize, true);
        img.clear(juce::Rectangle<int>(0, 0, kSize, kSize), juce::Colours::transparentBlack);
        return img;
    }

    struct CursorArtwork
    {
        juce::Image img, retina;
        juce::MouseCursor cursor;
        int hotX = 0;
        int hotY = 0;
    };

    static CursorArtwork& artworkFor(CursorKind kind)
    {
        static CursorArtwork arts[(int) CursorKind::NumKinds];
        return arts[(int) kind];
    }

    static juce::MouseCursor makeCursor(CursorKind kind,
                                        std::function<void(juce::Graphics&)> draw,
                                        int hotX, int hotY)
    {
        auto img = makeCanvas();
        juce::Graphics g(img);
        draw(g);
        auto cursor = juce::MouseCursor(img, juce::jlimit(0, kSize - 1, hotX),
                                             juce::jlimit(0, kSize - 1, hotY));
        auto& a = artworkFor(kind);
        a.img  = img;
        a.cursor = cursor;
        a.hotX = juce::jlimit(0, kSize - 1, hotX);
        a.hotY = juce::jlimit(0, kSize - 1, hotY);
        return cursor;
    }

    static void glowStroke(juce::Graphics& g, const juce::Path& p,
                           juce::Colour colour, float baseWidth)
    {
        for (int i = 3; i >= 1; --i)
        {
            g.setColour(colour.withAlpha(0.05f + 0.05f * (float) (3 - i)));
            g.strokePath(p, juce::PathStrokeType(
                baseWidth * (1.0f + (float) (3 - i) * 0.9f)));
        }
    }

    static void fillFlowBody(juce::Graphics& g, const juce::Path& p,
                             float x1, float y1, float x2, float y2)
    {
        juce::ColourGradient body(
            col(kPanelC).brighter(0.08f), x1, y1,
            col(kDeepestB), x2, y2, false);
        body.addColour(0.45f, col(kPanelA));
        g.setGradientFill(body);
        g.fillPath(p);
    }

    static void edgeFlow(juce::Graphics& g, const juce::Path& p,
                         juce::Colour edge, float width)
    {
        glowStroke(g, p, col(kViolet), width);
        g.setColour(edge);
        g.strokePath(p, juce::PathStrokeType(width));
        g.setColour(juce::Colours::white.withAlpha(0.28f));
        g.strokePath(p, juce::PathStrokeType(juce::jmax(0.5f, width * 0.45f)));
    }

    // ── Builders ──────────────────────────────────────────────────────────

    static juce::MouseCursor buildArrow()
    {
        return makeCursor(CursorKind::Arrow, [](juce::Graphics& g)
        {
            juce::Path p;
            p.startNewSubPath(2.5f, 2.5f);
            p.cubicTo(9.0f, 7.0f, 15.0f, 11.0f, 21.0f, 14.0f);
            p.lineTo(16.5f, 18.5f);
            p.cubicTo(19.0f, 21.0f, 21.5f, 24.0f, 23.5f, 27.5f);
            p.cubicTo(20.5f, 25.5f, 17.5f, 22.5f, 14.5f, 20.0f);
            p.cubicTo(11.0f, 16.0f, 8.0f, 15.5f, 5.5f, 17.5f);
            p.cubicTo(4.0f, 12.5f, 3.0f, 7.5f, 2.5f, 2.5f);
            p.closeSubPath();

            fillFlowBody(g, p, 2.0f, 2.0f, 24.0f, 28.0f);
            edgeFlow(g, p, col(kMagentaBright), 1.3f);

            const float dx = 25.6f, dy = 29.6f, r = 1.7f;
            g.setColour(col(kCyan).withAlpha(0.25f));
            g.fillEllipse(dx - r * 2.2f, dy - r * 2.2f, r * 4.4f, r * 4.4f);
            g.setColour(col(kCyan).withAlpha(0.95f));
            g.fillEllipse(dx - r, dy - r, r * 2.0f, r * 2.0f);
        }, 3, 3);
    }

    static juce::MouseCursor buildCrosshair()
    {
        return makeCursor(CursorKind::Crosshair, [](juce::Graphics& g)
        {
            constexpr float cx = 16.0f, cy = 16.0f;

            juce::Path ring;
            ring.addEllipse(cx - 9.0f, cy - 9.0f, 18.0f, 18.0f);
            glowStroke(g, ring, col(kMagenta), 1.6f);
            g.setColour(col(kMagentaBright).withAlpha(0.95f));
            g.strokePath(ring, juce::PathStrokeType(1.5f));
            juce::Path core;
            core.addEllipse(cx - 6.2f, cy - 6.2f, 12.4f, 12.4f);
            g.setColour(col(kDeepestB).withAlpha(0.85f));
            g.fillPath(core);

            const float armOuter = 13.5f;
            for (int i = 0; i < 4; ++i)
            {
                const float ang = (float) i * 1.57079633f;
                const float dx = std::cos(ang), dy = std::sin(ang);
                juce::Path arm;
                arm.startNewSubPath(cx + dx * 9.0f, cy + dy * 9.0f);
                arm.lineTo(cx + dx * armOuter, cy + dy * armOuter);
                arm.lineTo(cx + dx * (armOuter - 2.2f) + dy * 1.6f,
                           cy + dy * (armOuter - 2.2f) - dx * 1.6f);
                arm.closeSubPath();
                g.setColour(col(kCyan).withAlpha(0.95f));
                g.fillPath(arm);
            }
            for (int i = 0; i < 4; ++i)
            {
                const float ang = (float) i * 1.57079633f + 0.78539816f;
                const float dx = std::cos(ang), dy = std::sin(ang);
                g.setColour(col(kCyan).withAlpha(0.55f));
                g.drawLine(cx + dx * 8.5f, cy + dy * 8.5f,
                           cx + dx * 10.5f, cy + dy * 10.5f, 1.2f);
            }
            g.setColour(col(kMagenta).withAlpha(0.30f));
            g.fillEllipse(cx - 3.4f, cy - 3.4f, 6.8f, 6.8f);
            g.setColour(juce::Colours::white.withAlpha(0.95f));
            g.fillEllipse(cx - 1.1f, cy - 1.1f, 2.2f, 2.2f);
        }, 16, 16);
    }

    // Both poses pivot at the centre of the palm. The wrist and its
    // signal light stay aligned as the thumb closes across the fingers.
    static void drawGlove(juce::Graphics& g, bool open, bool deep)
    {
        juce::Path h, creases, thumb;
        if (open)
        {
            h.startNewSubPath(11.2f, 26.1f);
            h.cubicTo(9.8f, 23.9f, 6.4f, 21.5f, 3.3f, 17.1f);
            h.cubicTo(1.6f, 14.6f, 4.2f, 12.6f, 6.4f, 14.3f);
            h.lineTo(9.7f, 17.1f);
            h.lineTo(7.3f, 7.7f);
            h.cubicTo(6.6f, 4.8f, 10.2f, 4.1f, 11.f, 6.6f);
            h.lineTo(13.2f, 13.2f);
            h.lineTo(13.1f, 4.4f);
            h.cubicTo(13.1f, 1.4f, 17.1f, 1.4f, 17.2f, 4.4f);
            h.lineTo(17.6f, 12.6f);
            h.lineTo(19.4f, 5.5f);
            h.cubicTo(20.2f, 2.9f, 23.9f, 3.8f, 23.3f, 6.6f);
            h.lineTo(21.8f, 14.1f);
            h.lineTo(25.1f, 9.3f);
            h.cubicTo(26.7f, 7.1f, 29.6f, 8.9f, 28.4f, 11.4f);
            h.lineTo(25.7f, 18.2f);
            h.cubicTo(24.7f, 21.7f, 23.4f, 23.4f, 22.1f, 26.1f);
            creases.startNewSubPath(9.7f, 17.1f);
            creases.quadraticTo(13.9f, 16.1f, 15.f, 20.6f);
            creases.startNewSubPath(17.7f, 16.4f);
            creases.lineTo(21.f, 16.8f);
        }
        else
        {
            const float y = deep ? 0.8f : 0.f;
            h.startNewSubPath(11.2f, 26.1f);
            h.cubicTo(10.f, 23.1f, 6.1f, 21.9f, 5.5f, 17.f);
            h.cubicTo(5.1f, 14.5f, 5.9f, 12.8f, 8.8f, 12.9f);
            h.lineTo(8.5f, 11.f+y);
            h.cubicTo(8.3f, 7.6f+y, 11.9f, 6.3f+y, 13.7f, 8.6f+y);
            h.cubicTo(14.8f, 5.1f+y, 19.2f, 5.8f+y, 19.6f, 8.8f+y);
            h.cubicTo(21.2f, 6.8f+y, 24.5f, 8.1f+y, 24.3f, 11.f+y);
            h.cubicTo(27.6f, 9.7f+y, 29.2f, 12.6f+y, 27.7f, 16.6f+y);
            h.cubicTo(26.3f, 21.8f, 23.1f, 22.6f, 22.1f, 26.1f);
            creases.startNewSubPath(13.7f, 8.6f+y);
            creases.lineTo(14.2f, 13.3f+y);
            creases.startNewSubPath(19.6f, 8.8f+y);
            creases.lineTo(19.4f, 14.3f+y);
            creases.quadraticTo(19.f, 16.6f+y, 16.8f, 16.5f+y);
            creases.startNewSubPath(24.3f, 11.f+y);
            creases.lineTo(23.7f, 15.5f+y);
            creases.quadraticTo(23.f, 18.3f+y, 19.7f, 16.3f+y);
            thumb.startNewSubPath(8.8f, 12.9f);
            thumb.cubicTo(11.6f, 13.1f, 16.4f, 14.5f, 16.5f, 16.3f);
            thumb.cubicTo(16.8f, 18.6f, 14.7f, 19.3f, 11.7f, 18.f);
        }
        h.quadraticTo(21.4f, 27.4f, 20.f, 27.4f);
        h.lineTo(13.1f, 27.4f);
        h.quadraticTo(11.7f, 27.4f, 11.2f, 26.1f);
        h.closeSubPath();
        using Stroke = juce::PathStrokeType;
        // A dark outside keyline preserves contrast over bright waveforms.
        g.setColour(col(kDeepestB).withAlpha(.93f));
        g.strokePath(h, Stroke(3.2f, Stroke::curved));
        juce::ColourGradient shell(col(0xff69214e), 10.f, open ? 3.f : 7.f,
                                    col(kDeepestB), 17.f, 26.f, false);
        shell.addColour(.48, col(0xff29142e));
        shell.addColour(.72, col(kPanelC));
        g.setGradientFill(shell);
        g.fillPath(h);
        juce::ColourGradient edge(col(0xffffb7db), 12.f, open ? 3.f : 6.f,
                                   col(0xffba46fb), 21.f, 27.f, false);
        edge.addColour(.38, col(kPink));
        edge.addColour(.74, col(kMagentaBright));
        g.setGradientFill(edge);
        g.strokePath(h, Stroke(1.52f, Stroke::curved));
        g.strokePath(creases, Stroke(1.13f, Stroke::curved, Stroke::rounded));
        if (!open)
        {
            g.setColour(col(kDeepestB));
            g.strokePath(thumb, Stroke(2.7f, Stroke::curved, Stroke::rounded));
            g.setColour(col(0xffff72b8));
            g.strokePath(thumb, Stroke(1.3f, Stroke::curved, Stroke::rounded));
        }
        g.setColour(col(kCyan).withAlpha(.20f));
        g.fillRoundedRectangle(11.2f, 22.6f, 10.7f, 3.9f, 1.9f);
        g.setColour(col(kCyan));
        g.fillRoundedRectangle(12.6f, 23.6f, 7.9f, 1.8f, .9f);
        g.setColour(col(0xffbcf7ff));
        g.fillRoundedRectangle(13.1f, 23.7f, 4.f, .7f, .35f);
    }

    static juce::MouseCursor buildHandPose(CursorKind kind, bool open, bool deep = false)
    {
        auto& a = artworkFor(kind);
        a.retina = juce::Image(juce::Image::ARGB, kSize * 2, kSize * 2, true);
        {
            juce::Graphics g(a.retina);
            g.addTransform(juce::AffineTransform::scale(2.f));
            drawGlove(g, open, deep);
        }
        a.img = a.retina.rescaled(kSize, kSize, juce::Graphics::highResamplingQuality);
        a.hotX = a.hotY = 16;
        a.cursor = juce::MouseCursor(a.retina, a.hotX, a.hotY, 2.f);
        return a.cursor;
    }

    static juce::MouseCursor buildHand(bool open)
    {
        return buildHandPose(open ? CursorKind::Hand : CursorKind::DragHand, open);
    }

    static juce::MouseCursor buildGrabB()
    {
        return buildHandPose(CursorKind::GrabHandB, false, true);
    }

    static juce::MouseCursor buildIBeam()
    {
        return makeCursor(CursorKind::IBeam, [](juce::Graphics& g)
        {
            juce::Path beam;
            beam.addRoundedRectangle(14.8f, 4.0f, 2.4f, 24.0f, 1.2f);
            beam.addRoundedRectangle(11.0f, 3.0f, 10.0f, 4.0f, 2.0f);
            beam.addRoundedRectangle(11.0f, 25.0f, 10.0f, 4.0f, 2.0f);
            glowStroke(g, beam, col(kMagenta), 1.4f);
            g.setColour(col(kCyan).withAlpha(0.95f));
            g.fillPath(beam);
            g.setColour(juce::Colours::white.withAlpha(0.55f));
            g.fillRect(14.8f, 6.0f, 1.0f, 20.0f);
        }, 16, 16);
    }

    static juce::MouseCursor buildResizeAxis(float rotationRadians, CursorKind kind)
    {
        return makeCursor(kind, [rotationRadians](juce::Graphics& g)
        {
            constexpr float cx = 16.0f, cy = 16.0f;
            const auto rot = juce::AffineTransform::rotation(rotationRadians, cx, cy);

            juce::Path arrows;
            arrows.startNewSubPath(cx, cy - 11.0f);
            arrows.lineTo(cx - 4.2f, cy - 2.5f);
            arrows.lineTo(cx + 4.2f, cy - 2.5f);
            arrows.closeSubPath();
            arrows.startNewSubPath(cx, cy + 11.0f);
            arrows.lineTo(cx - 4.2f, cy + 2.5f);
            arrows.lineTo(cx + 4.2f, cy + 2.5f);
            arrows.closeSubPath();
            arrows.addRoundedRectangle(cx - 1.1f, cy - 2.5f, 2.2f, 5.0f, 1.0f);

            juce::Path rotated = arrows;
            rotated.applyTransform(rot);

            glowStroke(g, rotated, col(kCyan), 1.5f);
            fillFlowBody(g, rotated, cx - 6.0f, cy - 12.0f, cx + 6.0f, cy + 12.0f);
            g.setColour(col(kMagentaBright).withAlpha(0.95f));
            g.strokePath(rotated, juce::PathStrokeType(1.2f));
            g.setColour(juce::Colours::white.withAlpha(0.85f));
            g.fillEllipse(cx - 1.0f, cy - 1.0f, 2.0f, 2.0f);
        }, 16, 16);
    }

    static juce::MouseCursor buildSizeAll()
    {
        return makeCursor(CursorKind::SizeAll, [](juce::Graphics& g)
        {
            constexpr float cx = 16.0f, cy = 16.0f;
            juce::Path arrows;
            arrows.startNewSubPath(cx, cy - 12.0f);
            arrows.lineTo(cx - 4.0f, cy - 4.0f);
            arrows.lineTo(cx + 4.0f, cy - 4.0f);
            arrows.closeSubPath();
            arrows.startNewSubPath(cx, cy + 12.0f);
            arrows.lineTo(cx - 4.0f, cy + 4.0f);
            arrows.lineTo(cx + 4.0f, cy + 4.0f);
            arrows.closeSubPath();
            arrows.startNewSubPath(cx - 12.0f, cy);
            arrows.lineTo(cx - 4.0f, cy - 4.0f);
            arrows.lineTo(cx - 4.0f, cy + 4.0f);
            arrows.closeSubPath();
            arrows.startNewSubPath(cx + 12.0f, cy);
            arrows.lineTo(cx + 4.0f, cy - 4.0f);
            arrows.lineTo(cx + 4.0f, cy + 4.0f);
            arrows.closeSubPath();

            glowStroke(g, arrows, col(kMagenta), 1.4f);
            fillFlowBody(g, arrows, cx - 12.0f, cy - 12.0f, cx + 12.0f, cy + 12.0f);
            g.setColour(col(kMagentaBright).withAlpha(0.95f));
            g.strokePath(arrows, juce::PathStrokeType(1.1f));
            g.setColour(col(kCyan).withAlpha(0.95f));
            g.fillEllipse(cx - 1.2f, cy - 1.2f, 2.4f, 2.4f);
        }, 16, 16);
    }

    static juce::MouseCursor buildWait()
    {
        return makeCursor(CursorKind::Wait, [](juce::Graphics& g)
        {
            constexpr float cx = 16.0f, cy = 16.0f;
            juce::Path ring;
            ring.addEllipse(cx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
            glowStroke(g, ring, col(kViolet), 1.4f);
            g.setColour(col(kVioletBright).withAlpha(0.90f));
            g.strokePath(ring, juce::PathStrokeType(1.4f));

            for (int i = 0; i < 8; ++i)
            {
                const float ang = (float) i * 0.78539816f;
                const float px = cx + std::cos(ang) * 8.0f;
                const float py = cy + std::sin(ang) * 8.0f;
                const float dotR = (i % 2 == 0) ? 1.9f : 1.2f;
                g.setColour(col(i % 3 == 0 ? kCyan : kMagentaBright).withAlpha(0.95f));
                g.fillEllipse(px - dotR, py - dotR, dotR * 2.0f, dotR * 2.0f);
            }
            g.setColour(juce::Colours::white.withAlpha(0.9f));
            g.fillEllipse(cx - 1.6f, cy - 1.6f, 3.2f, 3.2f);
        }, 16, 16);
    }

    // ── Global Windows override ────────────────────────────────────────────
    // Native Win32 handle plumbing lives in Main.cpp — this header stays
    // platform-neutral so including it never pulls in <windows.h> and header-
    // only TUs (unit tests) always link.
};

/** JUCE look-and-feel that themes EVERY cursor through CursorThemeCore.
 *
 *  JUCE 8 only inherits a parent's cursor when the child's cursor is
 *  MouseCursor::ParentCursor (LookAndFeel::getMouseCursorFor); a component
 *  that never calls setMouseCursor() therefore shows the OS standard arrow
 *  instead of the APEX arrow. This LAF maps every standard cursor type to
 *  its APEX-flow twin at the LookAndFeel level, so the custom theme is
 *  applied deterministically (JUCE re-evaluates the cursor on every mouse
 *  move) to every component, popup, menu, tooltip, scrollbar, text editor
 *  and list row — including surfaces that never set a cursor explicitly.
 *  Custom image cursors (e.g. CursorThemeCore's own) pass through unchanged.
 *
 *  Installed as the app default LookAndFeel; all APEX LookAndFeels derive
 *  from this class so their subtrees are themed too.
 */
class ApexCursorLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ApexCursorLookAndFeel()
    {
        setColour(juce::PopupMenu::backgroundColourId,juce::Colour(0xff151621));
        setColour(juce::PopupMenu::textColourId,juce::Colour(0xfff3eff9));
        setColour(juce::PopupMenu::highlightedBackgroundColourId,juce::Colour(0xff513153));
        setColour(juce::PopupMenu::highlightedTextColourId,juce::Colours::white);
        setColour(juce::PopupMenu::headerTextColourId,juce::Colour(0xffed80bb));
    }

    void drawPopupMenuBackground(juce::Graphics& g,int width,int height) override
    {
        g.fillAll(findColour(juce::PopupMenu::backgroundColourId));
        g.setColour(juce::Colour(0xff543758));
        g.drawRoundedRectangle(juce::Rectangle<float>(0.5f,0.5f,width-1.0f,height-1.0f),7.0f,1.0f);
    }

    void getIdealPopupMenuItemSize(const juce::String& text,bool separator,int standardHeight,
                                   int& width,int& height) override
    {
        juce::LookAndFeel_V4::getIdealPopupMenuItemSize(text,separator,standardHeight,width,height);
        if (!separator) height=juce::jmax(height,38);
    }

    // Mirror ScrollBar::updateThumbPosition, excluding the track that
    // performs page jumps and the buttons at either end.
    static bool thumbAt(juce::ScrollBar& bar, juce::Point<int> point)
    {
        const int length = bar.isVertical() ? bar.getHeight() : bar.getWidth();
        auto& laf = bar.getLookAndFeel();
        const int minSize = laf.getMinimumScrollbarThumbSize(bar);
        const int inset = laf.areScrollbarButtonsVisible() ? juce::jmin(laf.getScrollbarButtonSize(bar), length / 2) : 0;
        const int room = length - 2 * inset;
        const auto range = bar.getRangeLimit();
        const auto current = bar.getCurrentRange();
        if (length < 32 + minSize || room <= minSize || range.getLength() <= current.getLength()) return false;
        const int size = juce::jmax(minSize, juce::roundToInt(room * current.getLength() / range.getLength()));
        if (size >= room) return false;
        const int start = inset + juce::roundToInt((current.getStart() - range.getStart())
            * (room - size) / (range.getLength() - current.getLength()));
        const int p = bar.isVertical() ? point.y : point.x;
        return p >= start && p < start + size;
    }

    static bool grabDown(const juce::Component& component)
    {
        for (const auto& source : juce::Desktop::getInstance().getMouseSources())
        {
            if (!source.isMouse() || !source.isDragging() || source.getComponentUnderMouse() != &component) continue;
            const auto mods = source.getCurrentModifiers();
            if (mods.isLeftButtonDown() || mods.isMiddleButtonDown()) return true;
        }
        return false;
    }

    juce::MouseCursor getMouseCursorFor(juce::Component& component) override
    {
        auto cursor = juce::LookAndFeel::getMouseCursorFor(component);

        // A grab target owns the open pose until the press belongs to that
        // component. Do not close the hand on unrelated buttons or touch.
        if (CursorThemeCore::matches(cursor, CursorThemeCore::CursorKind::Hand)
            || CursorThemeCore::matches(cursor, CursorThemeCore::CursorKind::DragHand)
            || cursor == juce::MouseCursor::DraggingHandCursor)
            return grabDown(component) ? CursorThemeCore::getDraggingHand() : CursorThemeCore::getHand();

        if (cursor == juce::MouseCursor::NormalCursor)
        {
            if (auto* bar = dynamic_cast<juce::ScrollBar*>(&component))
            {
                if (grabDown(component))
                    return pressedThumb_ == bar ? CursorThemeCore::getDraggingHand() : CursorThemeCore::getDefaultArrow();
                if (thumbAt(*bar, bar->getMouseXYRelative())) return CursorThemeCore::getHand();
            }
            return CursorThemeCore::getDefaultArrow();
        }

        for (int t = juce::MouseCursor::NoCursor;
             t < juce::MouseCursor::NumStandardCursorTypes; ++t)
            if (cursor == (juce::MouseCursor::StandardCursorType) t)
                return CursorThemeCore::getStandard((juce::MouseCursor::StandardCursorType) t);

        return cursor;
    }

    // Capture the press zone, not the thumb's moving bounds, for the
    // entire drag. A page click must not become a grab as the thumb moves.
    inline static juce::Component::SafePointer<juce::ScrollBar> pressedThumb_;

    /** Process-wide singleton. Leaked on purpose: it is stored raw by
     *  Desktop as the default LAF and must outlive the message thread. */
    static ApexCursorLookAndFeel& instance()
    {
        static ApexCursorLookAndFeel* inst = new ApexCursorLookAndFeel();
        return *inst;
    }
};

// JUCE does not re-evaluate an unchanged position on every button
// transition. Refresh immediately, even for a stationary press or release.
class GrabCursorRefresh final : private juce::MouseListener
{
public:
    GrabCursorRefresh() { juce::Desktop::getInstance().addGlobalMouseListener(this); }
    ~GrabCursorRefresh() override
    {
        juce::Desktop::getInstance().removeGlobalMouseListener(this);
        ApexCursorLookAndFeel::pressedThumb_ = nullptr;
    }
private:
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!e.source.isMouse()) return;
        auto* bar = dynamic_cast<juce::ScrollBar*>(e.eventComponent);
        ApexCursorLookAndFeel::pressedThumb_ = bar && ApexCursorLookAndFeel::thumbAt(*bar, e.getPosition()) ? bar : nullptr;
        auto source = e.source;
        if (!source.isUnboundedMouseMovementEnabled()) source.forceMouseCursorUpdate();
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isMouse()) return;
        ApexCursorLookAndFeel::pressedThumb_ = nullptr;
        auto source = e.source;
        if (!source.isUnboundedMouseMovementEnabled()) source.forceMouseCursorUpdate();
    }
};

/** iOS and Android share the same cached APEX artwork. Draw it above
    the current JUCE peer only for a real pen event. The
    component never participates in hit testing, focus or drag ownership. */
class PencilCursorOverlay final : private juce::Component
{
public:
    PencilCursorOverlay()
    {
        setInterceptsMouseClicks(false, false);
        setWantsKeyboardFocus(false);
        setAlwaysOnTop(true);
        juce::Desktop::getInstance().addGlobalMouseListener(this);
    }
    ~PencilCursorOverlay() override
    {
        juce::Desktop::getInstance().removeGlobalMouseListener(this);
    }

    void hide() { setVisible(false); }

private:
    void update(const juce::MouseEvent& event)
    {
        if (!event.source.isPen()) { hide(); return; }
        auto* target = event.eventComponent;
        auto* root = target != nullptr ? target->getTopLevelComponent() : nullptr;
        if (root == nullptr || !root->isShowing() || target == this)
        { hide(); return; }

        // The drag handler may have moved its own window by now. Reusing
        // target-relative coordinates would apply that displacement twice.
        const auto screen = event.source.isDragging() ? event.source.getScreenPosition().roundToInt()
                                                       : event.getScreenPosition();
        const auto position = root->getLocalPoint(nullptr, screen);
        if (!root->getLocalBounds().contains(position)) { hide(); return; }

        // Evaluate after the target handled the event, using its own
        // LookAndFeel (the main source on mobile is a finger).
        auto cursor = target->getLookAndFeel().getMouseCursorFor(*target);
        if (cursor == juce::MouseCursor::NoCursor) { hide(); return; }
        for (int t = juce::MouseCursor::NormalCursor; t < juce::MouseCursor::NumStandardCursorTypes; ++t)
            if (cursor == (juce::MouseCursor::StandardCursorType) t)
            { cursor = CursorThemeCore::getStandard((juce::MouseCursor::StandardCursorType) t); break; }

        auto kind = CursorThemeCore::kindForCursor(cursor);
        if (auto* bar = dynamic_cast<juce::ScrollBar*>(target);
            bar && bar->getMouseCursor() == juce::MouseCursor::NormalCursor)
        {
            if (!event.source.isDragging())
                penThumb_ = ApexCursorLookAndFeel::thumbAt(*bar, event.getPosition()) ? bar : nullptr;
            kind = penThumb_ == bar ? CursorThemeCore::CursorKind::Hand : CursorThemeCore::CursorKind::Arrow;
        }
        if (kind == CursorThemeCore::CursorKind::Hand || kind == CursorThemeCore::CursorKind::DragHand)
            kind = event.source.isDragging() ? CursorThemeCore::CursorKind::DragHand : CursorThemeCore::CursorKind::Hand;

        int hotX = 0, hotY = 0;
        if (!CursorThemeCore::getCursorArtwork(kind, image_, hotX, hotY)) { hide(); return; }
        if (getParentComponent() != root) root->addChildComponent(this);
        setBounds(position.x - hotX, position.y - hotY, image_.getWidth(), image_.getHeight());
        image_ = CursorThemeCore::imageForDisplay(kind);
        setVisible(true);
        toFront(false);
        repaint();
    }
    void paint(juce::Graphics& g) override { g.drawImage(image_, getLocalBounds().toFloat()); }
    void mouseEnter(const juce::MouseEvent& e) override { update(e); }
    void mouseMove(const juce::MouseEvent& e) override { update(e); }
    void mouseDown(const juce::MouseEvent& e) override
    {
        auto* bar = dynamic_cast<juce::ScrollBar*>(e.eventComponent);
        penThumb_ = bar && e.source.isPen() && ApexCursorLookAndFeel::thumbAt(*bar, e.getPosition()) ? bar : nullptr;
        update(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override { update(e); }
    void mouseUp(const juce::MouseEvent&) override { hide(); }
    void mouseExit(const juce::MouseEvent&) override { hide(); }
    juce::Component::SafePointer<juce::ScrollBar> penThumb_;
    juce::Image image_;
};

inline void CursorThemeCore::installGlobalCursorTheme()
{
    // 1) JUCE-level: every standard cursor resolves to its APEX twin
    //    deterministically at cursor-evaluation time (no polling race).
    juce::LookAndFeel::setDefaultLookAndFeel(&ApexCursorLookAndFeel::instance());
    // 2) Win32-level safety net for native surfaces (plugin editor content,
    //    OS-standard cursors on other threads).
    startGlobalOverride();
}

} // namespace DAW
