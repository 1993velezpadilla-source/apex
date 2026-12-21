#pragma once
#include "MobilePanelGeometry.h"
#include "MobileTransportPortrait.h"

namespace DAW::mobile
{
// Keep the menu clear of the camera. Transport owns the lower edge and
// Tracks owns the leading edge in landscape. The remaining interactive
// area is derived inside MainComponent from the same native safe insets.
constexpr PanelBounds mobileContentFrame(int w, int h, int left, int top, int right, int bottom) noexcept
{
    if (w <= 0 || h <= 0) return {};
    if (left < 0 || top < 0 || right < 0 || bottom < 0 ||
        left >= w || right >= w - left || top >= h || bottom >= h - top)
        return {0,0,w,h};
    const int x = w > h ? 0 : left;
    return {x,top,w-x-right,h-top};
}

// Decorative only. Partition the area OUTSIDE the actual mounted child.
// The camera may switch sides without a size change. Never guess the inset
// from a device name, orientation, aspect ratio or keyboard dimensions.
struct WindowEdges
{
    PanelBounds top{}, bottom{}, left{}, right{};
};

constexpr WindowEdges windowEdges(int w, int h, PanelBounds content) noexcept
{
    if (w <= 0 || h <= 0 || content.x < 0 || content.y < 0 ||
        content.width <= 0 || content.height <= 0 ||
        content.x > w - content.width || content.y > h - content.height) return {};
    const int r = content.x + content.width, b = content.y + content.height;
    return {{0,0,w,content.y}, {0,b,w,h-b},
            {0,content.y,content.x,content.height}, {r,content.y,w-r,content.height}};
}

// Logical dimensions of the current content view after native safe insets.
// One pass, independent of the device model, previous orientation and peer.
struct Workspace
{
    bool portrait{}, wideDeck{}, compactDeck{}, immersive{};
    PanelBounds readouts{};
    int top{}, transport{};
};

constexpr bool portraitWindow(int w, int h) noexcept { return w > 0 && h >= w; }

constexpr Workspace workspace(int w, int h, bool maximizedMixer) noexcept
{
    if (w <= 0 || h <= 0) return {};
    Workspace out{};
    out.portrait = portraitWindow(w, h);
    out.wideDeck = !out.portrait && w >= 440 && h >= 204;
    // Narrow split views can use two rows even when slightly wider than tall.
    out.compactDeck = !out.wideDeck && w >= 220 && h >= 248;
    out.immersive = out.wideDeck && maximizedMixer;
    out.top = minInt(44, h);
    if (out.wideDeck && w >= 640)
        out.readouts = {174, 0, w - 376, 44};
    else if (out.wideDeck || out.compactDeck)
    {
        out.readouts = {0, out.top, w, 44};
        out.top += 44;
    }
    // The hidden readout still selects the premium transport and Restore.
    if (out.immersive) out.top = 0;
    const int desired = out.wideDeck ? (stackedMixerTransport(w, out.immersive) ? 88 : 48)
                      : out.compactDeck ? 88 : (out.portrait ? 144 : 96);
    out.transport = minInt(desired, maxInt(0, h - out.top - 72));
    return out;
}

// Don't shrink a phone's settings panel by desktop margins on open or resize.
constexpr PanelBounds settingsWindow(int w, int h) noexcept
{
    if (w <= 0 || h <= 0) return {};
    const int width = minInt(800, w - 2 * minInt(8, w / 32));
    const int height = minInt(850, h - 2 * minInt(8, h / 48));
    return {(w - width) / 2, (h - height) / 2, width, height};
}

// iOS uses five Core Audio controls. A short window pairs input with output
// and rate with buffer before resorting to scaling the whole panel.
struct IosDevicePanel
{
    int width{}, height{};
    PanelBounds title{}, meter{}, close{}, backend{}, output{}, input{}, rate{}, buffer{}, status{}, apply{};
};

constexpr IosDevicePanel iosDevicePanel(int availableWidth, int availableHeight) noexcept
{
    const bool paired = availableWidth >= 420 && availableHeight < 372;
    const int w = paired ? minInt(660,availableWidth) : clampInt(availableWidth,264,460);
    const int h = paired ? 276 : 372;
    const int body = w - 24, half = (body - 12) / 2;
    const auto field = [=](int idx) constexpr -> PanelBounds
    {
        if (!paired || idx == 0) return {12,48 + idx * 48,body,44};
        return {idx % 2 ? 12 : w - half - 12,96 + ((idx - 1) / 2) * 48,half,44};
    };
    return {w,h, {12,0,w-164,44}, {w-152,0,100,44}, {w-44,0,44,44},
            field(0),field(1),field(2),field(3),field(4),
            {12,h-84,body,28}, {12,h-52,body,44}};
}

// Space BELOW the floating frame. Expand the strips into their former
// internal band. For very short windows prioritise the mixer and Transport.
constexpr int exteriorHeight(int available, int shellHeight) noexcept
{
    const int spare = available - shellHeight - 88;
    return spare < routingLaneMinimum ? 0 :
           minInt(spare,clampInt(available / 5, routingLaneMinimum, 76));
}

constexpr FloatingMixerFit workspaceMixer(int w, int h, int top, int bottom,
                                         int shellHeight, bool cables) noexcept
{
    auto fit = fitFloatingMixer(w,h,top,bottom);
    if (!cables || fit.safe.height <= 0) return fit;
    const int below = exteriorHeight(fit.safe.height, shellHeight);
    if (below > 0)
    {
        // Keep the normal floating size when the existing margin suffices.
        // When it doesn't, reserve the visible side tabs before constraining
        // a user drag, a saved placement or a split-screen resize.
        const auto inset = maxInt(fit.safe.x, minInt(32, maxInt(0,(w-200)/2)));
        fit.safe.x = inset;
        fit.safe.width = w - 2*inset;
        fit.minimumWidth = minInt(fit.minimumWidth, fit.safe.width);
        fit.window.width = minInt(fit.window.width, fit.safe.width);
        fit.window.x = (w-fit.window.width)/2;
    }
    fit.safe.height -= below;
    fit.minimumHeight = minInt(fit.minimumHeight, fit.safe.height);
    fit.window.height = minInt(fit.window.height,fit.safe.height);
    fit.window.y = fit.safe.y + (fit.safe.height - fit.window.height) / 2;
    return fit;
}

// Track user placement separately from the last constrained result. Folding
// down must not permanently replace a tablet's size with a phone-sized one.
struct MixerPlacement
{
    PanelBounds applied{}, preferred{};
    bool manual = false;
    static constexpr bool equal(PanelBounds a, PanelBounds b) noexcept
    {
        return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
    }
    constexpr PanelBounds reset(FloatingMixerFit fit) noexcept
    {
        manual = false;
        preferred = {};
        return applied = fit.window;
    }
    constexpr PanelBounds resolve(FloatingMixerFit fit, PanelBounds current) noexcept
    {
        if (fit.safe.width <= 0 || fit.safe.height <= 0) return {};
        if (applied.width > 0 && current.width > 0 && current.height > 0 && !equal(applied,current))
        {
            preferred = current;
            manual = true;
        }
        if (!manual) return applied = fit.window;
        auto next = preferred;
        if (next.width > fit.safe.width || next.height > fit.safe.height)
            return applied = fit.window;
        next.width = maxInt(next.width,fit.minimumWidth);
        next.height = maxInt(next.height,fit.minimumHeight);
        return applied = constrainFloatingMixerPlacement(fit,next);
    }
};
}
