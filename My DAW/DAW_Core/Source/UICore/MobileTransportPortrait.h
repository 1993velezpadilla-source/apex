#pragma once

// JUCE-independent portrait phone transport geometry, in component logical units.
// The six transport buttons get their own row; the two quick-access buttons
// share the bottom row with Click, floating Mixer and Bubblegum Sends.
namespace DAW::mobile
{
struct PortraitTransportBounds { int x, y, width, height; };
// New portrait deck. Five essential actions are never dropped: undo, redo,
// play, stop and record. Skip and Loop are also reachable from Tools.
struct PremiumPhoneDeck
{
    PortraitTransportBounds undo{}, redo{}, skip{}, play{}, stop{}, record{}, loop{};
    PortraitTransportBounds mixer{}, fx{}, sends{};
};
constexpr PremiumPhoneDeck premiumPhoneDeck(int w, int h) noexcept
{
    PremiumPhoneDeck out{};
    if (w < 220 || h < 88) return out;
    const bool skip = w >= 336, loop = w >= 288;
    const int count = 5 + int(skip) + int(loop);
    const int row = h / 2;
    int i = 0;
    const auto next = [&]() constexpr -> PortraitTransportBounds
    {
        const int x = int(static_cast<long long>(i) * w / count);
        ++i;
        const int right = int(static_cast<long long>(i) * w / count);
        return {x, 0, right - x, row};
    };
    out.undo = next(); out.redo = next();
    if (skip) out.skip = next();
    out.play = next(); out.stop = next(); out.record = next();
    if (loop) out.loop = next();
    const int one = w / 3, two = int(2LL * w / 3);
    out.mixer = {0, row, one, h - row};
    out.fx = {one, row, two - one, h - row};
    out.sends = {two, row, w - two, h - row};
    return out;
}

// Phone landscape keeps history at the left, playback in the middle of the
// remaining band and panel shortcuts at the right. Extra width becomes space
// between groups instead of stretching icons or their hit regions.
constexpr PremiumPhoneDeck landscapePhoneDeck(int w, int h) noexcept
{
    PremiumPhoneDeck out{};
    if (w < 440 || h < 44) return out;
    const int slot = w / 11 < 44 ? 44 : (w / 11 > 60 ? 60 : w / 11);
    const int inset = (w - 10 * slot) / 2 < 8 ? (w - 10 * slot) / 2 : 8;
    const auto cell = [&](int x) { return PortraitTransportBounds{x, 0, slot, h}; };
    out.undo = cell(inset);
    out.redo = cell(inset + slot);
    const int nav = w - inset - 3 * slot;
    out.mixer = cell(nav);
    out.fx = cell(nav + slot);
    out.sends = cell(nav + 2 * slot);
    const int start = (inset + 2 * slot + nav - 5 * slot) / 2;
    out.skip = cell(start);
    out.play = cell(start + slot);
    out.stop = cell(start + 2 * slot);
    out.record = cell(start + 3 * slot);
    out.loop = cell(start + 4 * slot);
    return out;
}

struct PortraitTransportLayout
{
    PortraitTransportBounds transport[6]{};
    PortraitTransportBounds fx{}, browser{}, mixer{}, sends{}, click{};
    PortraitTransportBounds key{}, tempo{}, clock{}, automation{};
};

// Mirrors the portrait top readout row in TransportBar without JUCE.
// A clipped optional readout is hidden rather than accepting a zero-width tap.
constexpr PortraitTransportLayout portraitReadoutLayout(int w, int h) noexcept
{
    PortraitTransportLayout out{};
    if (w <= 12 || h < 144) return out;
    constexpr int margin = 6, gap = 3;
    // At 144..155 units, the action row is already 44+ high; keep the
    // interactive top readouts equally finger-sized without crossing rows.
    const int rowH = (h - 4 * margin) / 3 < 44 ? 44 : (h - 4 * margin) / 3;
    int cursor = margin;
    int remaining = w - 2 * margin;
    const auto take = [&](int wanted, int minimum) -> PortraitTransportBounds
    {
        // Never expose a sliver as a tappable readout during split-screen resize.
        if (remaining < minimum) return {};
        const int width = remaining < wanted ? remaining : wanted;
        const PortraitTransportBounds r{cursor, margin, width, rowH};
        cursor += width;
        remaining -= width;
        const int spacing = remaining < gap ? remaining : gap;
        cursor += spacing;
        remaining -= spacing;
        return r;
    };
    const int keyW = w / 5 < 54 ? 54 : (w / 5 > 95 ? 95 : w / 5);
    const int tempoW = w / 5 < 54 ? 54 : (w / 5 > 85 ? 85 : w / 5);
    const int clockW = w / 4 < 82 ? 82 : (w / 4 > 130 ? 130 : w / 4);
    // Reserve a tappable clock before optional key/tempo readouts. At narrow
    // split-screen widths the old greedy order hid the essential clock while
    // leaving key and tempo visible.
    if (remaining >= keyW + gap + 44)
        out.key = take(keyW, 44);
    if (remaining >= tempoW + gap + 44)
        out.tempo = take(tempoW, 44);
    out.clock = take(clockW, 44);
    const auto automation = take(72, 46);
    // Do not expose a sub-44-unit Automation hit target during resize.
    // TransportBar uses this rectangle directly for the JUCE button.
    if (automation.width >= 46 && automation.height >= 48)
        out.automation = {automation.x + 1, automation.y + 2,
                          automation.width - 2, automation.height - 4};
    return out;
}

constexpr PortraitTransportLayout portraitTransportLayout(int viewportW, int viewportH) noexcept
{
    PortraitTransportLayout out{};
    if (viewportW <= 12 || viewportH <= 24)
        return out;

    constexpr int margin = 6;
    constexpr int verticalMargin = 3; // 44-unit touch rows at a 144-unit deck.
    constexpr int gap = 3;
    const int usableW = viewportW - 2 * margin;
    const int rowH = (viewportH - 4 * verticalMargin) / 3;
    const int actionsY = 2 * verticalMargin + rowH;
    const int bottomY = 3 * verticalMargin + 2 * rowH;

    const int actionGap = usableW / 7 < gap ? usableW / 7 : gap;
    const int actionW = (usableW - 5 * actionGap) / 6;
    for (int i = 0; i < 6; ++i)
    {
        const int inset = actionW > 2 ? 1 : 0;
        out.transport[i] = { margin + i * (actionW + actionGap) + inset,
                             actionsY, actionW - 2 * inset, rowH };
    }

    const int bottomGap = usableW / 5 < gap ? usableW / 5 : gap;
    const int controlsW = usableW - 4 * bottomGap;
    const int minActionW = controlsW / 4 < 44 ? controlsW / 4 : 44;
    const int extra = controlsW - 4 * minActionW;
    const int clickW = extra < 132 ? extra : 132;
    const int mixerExtra = (extra - clickW) / 2 < 36 ? (extra - clickW) / 2 : 36;
    const int mixerW = minActionW + mixerExtra;

    int x = margin;
    // Narrow split-screen decks can leave less than a finger-sized Click
    // target. Hide it instead of exposing an accidental 1..43-unit tap.
    // Preserve the reserved slot so FX/Browser/Mixer/Sends do not jump.
    if (clickW >= 44 && rowH >= 44)
        out.click = { x, bottomY, clickW, rowH };
    x += clickW + bottomGap;
    // During split-screen or keyboard-inset collapse, never expose tiny
    // shortcut hit targets. Preserve the slot positions for resize recovery.
    const bool shortcutsTouchable = minActionW >= 44 && rowH >= 44;
    if (shortcutsTouchable) out.fx = { x, bottomY, minActionW, rowH };
    x += minActionW + bottomGap;
    if (shortcutsTouchable) out.browser = { x, bottomY, minActionW, rowH };
    x += minActionW + bottomGap;
    if (shortcutsTouchable) out.mixer = { x, bottomY, mixerW, rowH };
    x += mixerW + bottomGap;
    if (shortcutsTouchable) out.sends = { x, bottomY, mixerW, rowH };
    return out;
}

/** Compact phone deck: six transport actions in the lower row, while the
 *  upper row reserves FX, Browser, floating Mixer and Sends first.
 *  No audio state, routing, or desktop/iPad geometry is involved.
 */
constexpr PortraitTransportLayout compactPhoneTransportLayout(int w, int h) noexcept
{
    PortraitTransportLayout out{};
    if (w < 20 || h < 8) return out;
    constexpr int margin = 2, gap = 3;
    const int usable = w - 2 * margin;
    const int rowH = (h - 3 * margin) / 2;
    // On 88..93-unit inset decks, preserve a 44-unit transport row while
    // optional top-row controls remain hidden. Do not change taller layouts.
    const int actionH = h >= 88 && rowH < 44 ? 44 : rowH;
    const int actionY = actionH > rowH ? h - actionH : 2 * margin + rowH;
    // Recover finger-sized actions in 268..294-unit split-screen decks by
    // spending decorative gaps/insets before shrinking the six hit targets.
    // Below 268 units, six 44-unit actions physically cannot fit in one row.
    const int actionGap = usable >= 264 && usable < 291
        ? ((usable - 264) / 5 < gap ? (usable - 264) / 5 : gap)
        : gap;
    const int actionW = (usable - 5 * actionGap) / 6;
    for (int i = 0; i < 6; ++i)
    {
        const int inset = w >= 295 && actionW > 2 ? 1 : 0;
        out.transport[i] = { margin + i * (actionW + actionGap) + inset,
                             actionY, actionW - 2 * inset, actionH };
    }
    // A four-shortcut row needs 189 logical units including margins/gaps.
    // Below that width, hide the shortcuts rather than exposing sub-44 taps.
    // Keep the readout allocation anchored to the right edge.
    const int slot = usable >= 185 ? 44 : 0;
    const int controlsW = 4 * slot + 3 * gap;
    const int controlsX = margin + usable - controlsW;
    if (slot >= 44 && rowH >= 44)
    {
        out.fx = { controlsX, margin, slot, rowH };
        out.browser = { controlsX + slot + gap, margin, slot, rowH };
        out.mixer = { controlsX + 2 * (slot + gap), margin, slot, rowH };
        out.sends = { controlsX + 3 * (slot + gap), margin, slot, rowH };
    }

    // Keyboard/safe-area collapse: never leave 1..43-unit-high interactive
    // readouts (Clock/Tempo/Key/Automation/Click) on the compact top row.
    // The six transport actions remain unchanged pending narrow-deck navigation.
    if (rowH < 44) return out;

    const int readoutRight = controlsX - gap;
    int cursor = margin;
    auto take = [&](int wanted, int minimum) -> PortraitTransportBounds
    {
        const int available = readoutRight - cursor;
        if (available < minimum) return {};
        const int width = available < wanted ? available : wanted;
        const PortraitTransportBounds r{ cursor, margin, width, rowH };
        cursor += width + gap;
        return r;
    };
    // Clock is essential; other readouts appear only with usable hit areas.
    out.clock = take(130, 54);
    out.tempo = take(85, 54);
    out.key = take(95, 54);
    // A narrow keyboard/inset deck must not expose an undersized arm target.
    // Preserve the readout cursor allocation so adjacent controls do not jump.
    const auto automation = take(72, 44);
    if (automation.height >= 44)
        out.automation = automation;
    out.click = take(132, 44);
    return out;
}
}
