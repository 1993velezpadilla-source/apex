#pragma once

namespace DAW::BubblegumMatrix
{
struct Button { int x{}, y{}, w{}, h{}; };

// A tablet does not have to expose mixer cables to use Sends > Matrix.
// Preserve the existing opt-in on phones and Android.
constexpr bool mobileEnabled(bool iPad, bool routingVisible) noexcept
{
    return iPad || routingVisible;
}

inline constexpr int labelledButtonWidth = 70;

constexpr Button button(int panelWidth, bool enabled, bool full, bool mobile = false) noexcept
{
    if (!enabled || panelWidth < 184) return {};
    if (mobile)
    {
        // Reserve 47 for Close, 44 for Pin and a gap. The eye also
        // toggles the Matrix in very narrow windows.
        if (panelWidth < 202) return {};
        const int width = panelWidth >= 288 ? labelledButtonWidth : 44;
        return {panelWidth - 94 - width, 8, width, 44};
    }
    const int wide = panelWidth >= 302 ? labelledButtonWidth : 40;
    return { panelWidth - 84 - wide, full ? 13 : 15, wide, 36 };
}

// Only the face sits below the curved rim. Keep the entire mobile target
// tappable, including the padding above and below the visible control.
constexpr Button buttonFace(int hitX, int hitWidth, bool pressed) noexcept
{
    if (hitWidth == 0) return {};
    const int width = hitWidth >= labelledButtonWidth ? 64 : 28;
    return { hitX + (hitWidth - width) / 2, pressed ? 21 : 20, width, pressed ? 22 : 24 };
}

// The same grid drives drawing, input, wheel and touch scrolling. The outer
// viewport owns the source tracks. Each card owns only its destinations.
inline constexpr int heading = 65;
inline constexpr int footer = 22;
inline constexpr int rowHeight = 48;
inline constexpr int inset = 11;
inline constexpr int rail = 14;
struct Grid
{
    int columns{}, width{}, rows{}, gap{}, left{}, height{}, top{};
};

constexpr Grid layout(int width, int height, int sources, int destinations) noexcept
{
    if (sources <= 0 || width < 1 || height < 1) return {};
    const int margin = width >= 310 ? 9 : 0;
    const int gap = 12;
    const int usable = width - margin * 2;
    const int fit = (usable + gap) / (294 + gap);
    const int columns = fit < 1 ? 1 : (fit < sources ? fit : sources);
    const int available = (usable + gap) / columns - gap;
    const int cardWidth = available < 404 ? available : 404;
    const int left = (width - columns * cardWidth - (columns - 1) * gap) / 2;
    const int bands = (sources + columns - 1) / columns;
    const int possible = (height - 16 + gap) / (heading + 4 * rowHeight + footer + gap);
    const int shown = possible < 1 ? 1 : (possible < bands ? possible : bands);
    const int bandHeight = (height - 16 + gap) / shown - gap;
    const int preferred = (bandHeight - heading - footer) / rowHeight;
    const int limit = preferred < 1 ? 1 : (preferred > 10 ? 10 : preferred);
    const int rows = destinations < 1 ? 1 : (destinations < limit ? destinations : limit);
    const int cardHeight = heading + rows * rowHeight + footer;
    return { columns, cardWidth, rows, gap, left, cardHeight, 8 };
}
} // namespace DAW::BubblegumMatrix
