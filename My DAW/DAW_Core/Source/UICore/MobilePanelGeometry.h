#pragma once
#include <limits>
#include <cstdint>
#include <cmath>

// JUCE-independent panel sizing logic (owning component logical units).
namespace DAW::mobile
{
#if defined(JUCE_IOS) && JUCE_IOS
bool isIPad() noexcept;
#endif
struct PanelBounds { int x, y, width, height; };

// Keep a non-zero fade editable even at sub-pixel zoom. Only the grip
// moves inward. Audio timing and the actual curve endpoints remain exact.
struct FadeGrip { float x=0, y=0; bool visible=false; };
inline FadeGrip fadeGrip(bool editing, bool incoming, float span, float gain,
                         int width, int height, int header) noexcept
{
    if (!editing || !(span>0.f) || width<100 || height-header<12) return {};
    // The square length targets are 14 units wide. At short spans the
    // midpoint would sit underneath a square. Leave a gap for touch and
    // separate the two midpoints even if both spans fill the clip.
    float x=std::fmin(width*.5f-8.f,std::fmax(14.f,span*.5f));
    float y=std::fmax(float(header+6),std::fmin(float(height-6),height-(height-header)*gain));
    if (span<42.f)
    {
        if (height-header>=28) y=std::fmax(y,float(header+22));
        else x=std::fmin(width*.5f-6.f,std::fmax(14.f,span)+7.f);
    }
    return {incoming ? x : width-x,y,true};
}

// Per strip. The owner only passes releases that began on its thumb.
// A completed pair consumes both taps, including on touch-enabled Windows.
struct FaderTapPair
{
    std::int64_t time = 0;
    int x = 0, y = 0;
    bool pending = false;
    constexpr void clear() noexcept { pending = false; }
    constexpr bool release(std::int64_t now, int px, int py, bool clean) noexcept
    {
        if (!clean) { clear(); return false; }
        const auto dt = now - time;
        const auto dx = std::int64_t(px) - x, dy = std::int64_t(py) - y;
        if (pending && dt > 0 && dt <= 360 && dx >= -22 && dx <= 22 && dy >= -22 && dy <= 22
            && dx * dx + dy * dy <= 22 * 22)
        {
            clear();
            return true;
        }
        time = now; x = px; y = py; pending = true;
        return false;
    }
};

// Inline mixer rows occupy the whole arranger workspace in portrait.
constexpr int quickMixTrackWidth(int available) noexcept
{
    return available > 0 ? available : 0;
}

// Share the pinned TRACKS strip with the transport in the portrait mixer.
// Reserve Quick Add first. Narrow split views shed text before the slider.
struct QuickMixHeader
{
    PanelBounds title{}, position{}, add{};
};
constexpr QuickMixHeader quickMixHeader(int width, int height, bool editing) noexcept
{
    if (width <= 0 || height <= 0) return {};
    const int h = height < 44 ? height : 44;
    const int add = width < 44 ? width : 44;
    const int room = width - add;
    const int wanted = editing ? 132 : 64;
    const int title = room < 96 ? 0 : room - 52 < wanted ? room - 52 : wanted;
    const int slider = room - title >= 44 ? room - title : 0;
    return {{0, 0, title, h}, {title, 0, slider, h}, {room, 0, add, h}};
}

struct QuickMixRow
{
    static constexpr int height = 96;
    static constexpr int minimumHeight = 64;
    PanelBounds name, value, clip, mute, solo, menu, pan, meter, fader, panLabel, meterTicks;
};

constexpr QuickMixRow quickMixRow(int width, int height = QuickMixRow::height) noexcept
{
    if (width < 160 || height < QuickMixRow::minimumHeight) return {};
    const int right = width - 8;
    const int levelX = width < 280 ? 104 : 132;
    const int levelW = right - levelX - 6;
    const auto y = [height](int value) constexpr
    {
        return static_cast<int>((static_cast<long long>(value) * height + QuickMixRow::height / 2)
                                / QuickMixRow::height);
    };
    const auto box = [y](int x, int top, int w, int bottom) constexpr
    {
        return PanelBounds{x, y(top), w, y(bottom) - y(top)};
    };
    return {box(12, 3, right - 126, 29), box(right - 112, 5, 60, 26),
            box(right - 50, 0, 54, 32), box(10, 30, 30, 60), box(42, 30, 30, 60),
            box(10, 61, 62, 93), box(73, 28, levelX - 75, 81),
            box(levelX, 51, levelW, 63), box(levelX, 64, levelW, 93),
            box(73, 83, levelX - 75, 95), box(levelX, 35, levelW, 49)};
}

// Classify the change in spacing and keep the same axis until release.
class PortraitMixerPinch
{
public:
    enum class Axis { pending, width, height };
    struct Step { Axis axis; float ratio; };

    void begin(float x, float y) noexcept
    {
        axis_ = Axis::pending;
        startX_ = x;
        startY_ = y;
    }

    Step move(float x, float y) noexcept
    {
        if (axis_ == Axis::pending)
        {
            const auto dx = separationChange(startX_, x);
            const auto dy = separationChange(startY_, y);
            const auto larger = dx > dy ? dx : dy;
            const auto smaller = dx < dy ? dx : dy;
            if (larger < 5.0f || (larger < 12.0f && larger < smaller * 1.25f))
                return {axis_, 1.0f};
            axis_ = dx >= dy ? Axis::width : Axis::height;
            previousSpan_ = axis_ == Axis::width ? startX_ : startY_;
        }

        const auto span = axis_ == Axis::width ? x : y;
        const auto before = previousSpan_;
        previousSpan_ = span;
        const bool usableSpan = before * span > 0.0f && std::abs(before) >= 12.0f && std::abs(span) >= 12.0f;
        return {axis_, usableSpan ? std::abs(span / before) : 1.0f};
    }

private:
    static float separationChange(float before, float after) noexcept
    {
        return std::abs(after) < 12.0f ? 0.0f : std::abs(std::abs(after) - std::abs(before));
    }

    Axis axis_ = Axis::pending;
    float startX_ = 0.0f, startY_ = 0.0f, previousSpan_ = 0.0f;
};

// Positioning and cutting are separate presses. A cut starts on the scissors,
// follows the finger vertically, and completes only at the end of its travel.
struct TouchBladeGesture
{
    bool active = false, armed = false, fromHandle = false;
    int source = -1, startX = 0, startY = 0, aimX = 0, travel = 0, requiredTravel = 0;
    constexpr void begin(int id, int x, int y, bool handle, int distance) noexcept
    {
        active = true; armed = false; fromHandle = handle;
        source = id; startX = aimX = x; startY = y; travel = 0;
        requiredTravel = distance > 0 ? distance : 1;
    }
    constexpr void move(int id, int x, int y) noexcept
    {
        if (!active) return;
        if (id != source) { cancel(); return; }
        const int dy = y - startY, dx = x - startX;
        const int absX = dx < 0 ? -dx : dx;
        // Repositioning the handle requires a fresh press to arm the cut.
        if (!armed && fromHandle && absX >= 10 && absX >= dy) fromHandle = false;
        if (!armed && fromHandle && dy >= 10 && dy > absX)
            armed = true;
        if (armed) travel = dy < 0 ? 0 : dy > requiredTravel ? requiredTravel : dy;
        else aimX = x;
    }
    constexpr bool release(int id, int x, int y) noexcept
    {
        move(id,x,y);
        const bool commit = active && armed && travel >= requiredTravel;
        cancel(); return commit;
    }
    constexpr void cancel() noexcept
    { active = armed = fromHandle = false; source = -1; travel = 0; }
};


// Direct-pointer scissors: horizontal positioning is reversible; a downward
// gesture freezes the cut coordinate. Only release beyond the commit threshold
// performs the edit. A second finger or changed navigation epoch cancels it.
struct SplitSwipeGesture
{
    int anchorX = 0, startY = 0, targetX = 0, source = -1;
    bool down = false, vertical = false, cancelled = false;
    constexpr void begin(int x, int y, int id) noexcept
    { anchorX = targetX = x; startY = y; source = id; down = true; vertical = cancelled = false; }
    constexpr void move(int x, int y, int id, bool valid) noexcept
    {
        if (!down || !valid || id != source) { cancelled = true; return; }
        const int dx = x - anchorX, dy = y - startY;
        const int absX = dx < 0 ? -dx : dx;
        if (!vertical && dy >= 12 && dy > absX)
            vertical = true;
        if (!vertical) { targetX = x; anchorX = x; }
    }
    constexpr bool release(int x, int y, int id, bool valid) noexcept
    {
        move(x,y,id,valid);
        const bool commit = down && !cancelled && vertical && y-startY >= 26;
        down = false; return commit;
    }
};


// Use a single atomic sample-position snapshot for both musical and elapsed
// time. The existing transport and ruler use a fixed four-beat meter.
struct TransportClockReadout
{
    int bar = 1;
    int beat = 1;
    std::int64_t milliseconds = 0;
};
constexpr TransportClockReadout transportClockReadout(std::int64_t samples, double sampleRate, double bpm) noexcept
{
    if (samples <= 0 || !(sampleRate >= 1.0 && sampleRate <= 768000.0)
        || !(bpm >= 20.0 && bpm <= 999.0)) return {};
    const double seconds = static_cast<double>(samples) / sampleRate;
    const double beats = seconds * bpm / 60.0;
    constexpr auto maxBeats = static_cast<double>((std::numeric_limits<int>::max)() - 1) * 4.0;
    const auto wholeBeats = static_cast<std::int64_t>(beats >= maxBeats ? maxBeats : beats);
    const double ms = seconds * 1000.0;
    constexpr auto maxMs = (std::numeric_limits<std::int64_t>::max)();
    return {static_cast<int>(wholeBeats / 4) + 1, static_cast<int>(wholeBeats % 4) + 1,
        ms >= static_cast<double>(maxMs) ? maxMs : static_cast<std::int64_t>(ms)};
}


// Shared mouse/touch gesture policy: a hold is help, never a command.
struct ToolHintGesture
{
    bool down = false, cancelled = false, shown = false;
    int source = -1;
    constexpr void begin(int id) noexcept
    {
        if (down) { cancelled = true; return; }
        down = true; cancelled = shown = false; source = id;
    }
    constexpr void move(int id, int dx, int dy) noexcept
    {
        if (id != source || dx < -8 || dx > 8 || dy < -8 || dy > 8) cancelled = true;
    }
    constexpr bool hold() noexcept
    {
        if (!down || cancelled || shown) return false;
        shown = true; return true;
    }
    constexpr bool release(int id) noexcept
    {
        const bool tap = down && source == id && !cancelled && !shown;
        reset(); return tap;
    }
    constexpr void reset() noexcept { down = cancelled = shown = false; source = -1; }
};


// Clip title bar: visible geometry and hit testing use the same calculation.
// A narrow region never receives invisible M/S/V actions.
struct ClipHeaderLayout
{
    int height, buttonWidth, buttonCount, nameX;
    constexpr PanelBounds button(int index) const noexcept
    {
        return index >= 0 && index < buttonCount
            ? PanelBounds{2 + index * (buttonWidth + 2), 0, buttonWidth, height}
            : PanelBounds{};
    }
};
constexpr ClipHeaderLayout clipHeaderLayout(int width, int height, bool phone, bool detailed, bool fades = false) noexcept
{
    if (width <= 0 || height <= 0) return {};
    const int wantedH = phone ? 24 : 20;
    const int cell = phone ? 27 : 20;
    const int half = height / 2 > 8 ? height / 2 : 8;
    const int cap = half < wantedH ? half : wantedH;
    const int head = cap < height ? cap : height;
    int count = 0;
    if (detailed && height >= wantedH + 16)
        for (int n = 1; n <= (fades ? 4 : 3); ++n)
            if (width >= 12 + n * (cell + 2)) count = n;
    return {head,cell,count,5+count*(cell+2)};
}


// Tools occupies only the available arranger band; the time/transport
// controls remain outside its overlay. The grid adapts to narrow phones.
constexpr PanelBounds premiumPhoneToolsPanel(int width, int height) noexcept
{
    if (width <= 12 || height <= 12) return {};
    const int w = width - 12 > 360 ? 360 : width - 12;
    const int h = height - 12 > 368 ? 368 : height - 12;
    return {width - w - 6, 6, w, h};
}
constexpr int premiumPhoneToolsColumns(int width, bool editing) noexcept
{
    return editing ? (width >= 280 ? 4 : 3) : 2;
}


// True floating tooltip in the host's coordinates. Tool grid geometry is
// deliberately not an output of this function. Showing help cannot reflow it.
struct PhoneFloatingToolHint
{
    PanelBounds bounds{};
    int tipX = -1;
    bool below = false;
};
constexpr PhoneFloatingToolHint phoneFloatingToolHint(int width, int height,
    PanelBounds tool, bool toolbar = false) noexcept
{
    constexpr int margin = 4, cardH = 76, tailInset = 24;
    if (width < 160 || height < cardH + margin || tool.width <= 0 || tool.height <= 0
        || tool.x < 0 || tool.y < 0
        || static_cast<long long>(tool.x) + tool.width > width
        || static_cast<long long>(tool.y) + tool.height > height)
        return {};
    const int cardW = width - 2*margin < 300 ? width - 2*margin : 300;
    const int centre = tool.x + tool.width/2;
    const int preferred = centre - cardW/2;
    const int left = preferred < margin ? margin
        : preferred > width-cardW-margin ? width-cardW-margin : preferred;
    // The panel stays above its grid. A top toolbar may use the free area
    // below it and clamp its tail at the first/last button near a screen edge.
    const bool below = tool.y < cardH + margin;
    int tip = centre-left;
    if (toolbar)
    {
        if (below && tool.y + tool.height > height - margin - cardH) return {};
        tip = tip < tailInset ? tailInset : tip > cardW-tailInset ? cardW-tailInset : tip;
    }
    else if (below || tip < tailInset || tip > cardW-tailInset) return {};
    return {{left,below ? tool.y+tool.height : tool.y-cardH,cardW,cardH},tip,below};
}
static_assert(phoneFloatingToolHint(390,844,{120,150,80,60}).bounds.y == 74);
static_assert(phoneFloatingToolHint(390,844,{120,150,80,60}).tipX
    + phoneFloatingToolHint(390,844,{120,150,80,60}).bounds.x == 160);
static_assert(phoneFloatingToolHint(390,844,{120,30,80,60}).bounds.height == 0);

// Only completed tool-selection actions close Smart mode. Pin and Transport
// are independent of help visibility; a hold must never dispatch a command.
constexpr bool smartToolsAutoClose(bool editing, bool pinned, bool keepOpen,
                                   bool commandExecuted) noexcept
{
    return editing && !pinned && !keepOpen && commandExecuted;
}
constexpr bool smartToolsInterceptOutside(bool pinned) noexcept { return !pinned; }
static_assert(smartToolsAutoClose(true,false,false,true));
static_assert(!smartToolsAutoClose(true,true,false,true));
static_assert(!smartToolsAutoClose(true,false,true,true));
static_assert(!smartToolsAutoClose(false,false,false,true));
static_assert(!smartToolsAutoClose(true,false,false,false));

// The existing Tools panel and viewport never depend on hint visibility.
// Shared by the arranger, track list and viewport extent calculations.
constexpr int arrangementToolbarHeight(bool compact, bool landscape=false) noexcept { return compact ? 0 : landscape ? 44 : 48; }
constexpr int arrangementRulerHeight(bool compact, bool landscape=false) noexcept { return compact ? 44 : landscape ? 20 : 32; }
constexpr int arrangementHeaderHeight(bool compact, bool landscape=false) noexcept
{
    return arrangementToolbarHeight(compact, landscape) + arrangementRulerHeight(compact, landscape);
}

// Physical lane positions and hit tests must share the same header origin.
// Expanded playlist pixels are virtual takes, not additional routing tracks.
constexpr int physicalLaneTop(int lane, int height, int expandedLane,
                              int expandedPixels, int header) noexcept
{
    return (header > 0 ? header : 0) + (lane > 0 ? lane : 0) * (height > 0 ? height : 1)
        + (expandedLane >= 0 && lane > expandedLane && expandedPixels > 0 ? expandedPixels : 0);
}
constexpr int physicalLaneAtY(int y, int height, int expandedLane,
                              int expandedPixels, int header) noexcept
{
    const int origin = header > 0 ? header : 0;
    if (y < origin) return -1;
    y -= origin;
    const int h = height > 0 ? height : 1;
    if (expandedLane >= 0 && expandedPixels > 0)
    {
        const int insertedAt = (expandedLane + 1) * h;
        if (y >= insertedAt && y < insertedAt + expandedPixels) return -1;
        if (y >= insertedAt + expandedPixels) y -= expandedPixels;
    }
    return y / h;
}


// Phone Arrangement keeps programmatic/swipe navigation without showing the
// desktop scrollbar/zoom chrome. Desktop and iPad retain both scrollbars.
struct TimelineViewportChrome
{
    bool showVerticalBar;
    bool showHorizontalBar;
    bool allowVerticalScrollWithoutBar;
    bool allowHorizontalScrollWithoutBar;
    bool showCornerZoom;
};
constexpr TimelineViewportChrome timelineViewportChrome(bool phone) noexcept
{
    return { !phone, !phone, phone, phone, !phone };
}

// TimelineViewport applies its own clamped wheel displacement. Letting JUCE's
// Viewport process that same wheel again can scroll twice on a phone. Keep the
// existing desktop/iPad wheel delegation unchanged.
// Trackpads and horizontal wheel gestures report deltaX without Shift.
// Phones must select the dominant gesture axis; Shift+vertical wheel is a
// horizontal navigation fallback for external keyboards. Desktop stays on
// its existing JUCE wheel policy.
struct TimelinePhoneWheelIntent
{
    bool horizontal;
    float delta;
};
// High-resolution trackpads may deliver spikes (or invalid values) while
// the phone Arrangement is zooming/rotating. Bound each wheel event to one
// unit so the existing viewport-relative step cannot jump across the song.
// Ignore non-finite wheel samples, including +/-Inf. Treating Inf as a
// clamped unit delta used to jump 65% of the viewport on a malformed event.
// Keep this constexpr for C++17 portable geometry tests.
constexpr float timelinePhoneFiniteWheelDelta(float delta) noexcept
{
    return delta >= -std::numeric_limits<float>::max()
        && delta <= std::numeric_limits<float>::max() ? delta : 0.0f;
}
constexpr float timelinePhoneBoundWheelDelta(float delta) noexcept
{
    const float finite = timelinePhoneFiniteWheelDelta(delta);
    return finite > 1.0f ? 1.0f : finite < -1.0f ? -1.0f : finite;
}
constexpr TimelinePhoneWheelIntent timelinePhoneWheelIntent(
    bool shift, float deltaX, float deltaY) noexcept
{
    // Select the dominant axis BEFORE bounding its magnitude. Otherwise
    // a large diagonal gesture (50, 20) becomes (1, 1) and wrongly pans Y.
    // Sanitize before choosing the dominant axis: a malformed X must not
    // suppress a valid Y gesture (and vice versa).
    const float x = timelinePhoneFiniteWheelDelta(deltaX);
    const float y = timelinePhoneFiniteWheelDelta(deltaY);
    if (shift)
        return { true, timelinePhoneBoundWheelDelta(x != 0.0f ? x : y) };
    const float absX = x < 0.0f ? -x : x;
    const float absY = y < 0.0f ? -y : y;
    const bool horizontal = absX > absY;
    return { horizontal, timelinePhoneBoundWheelDelta(horizontal ? x : y) };
}

// A zoom changes the Arrangement content dimensions without necessarily
// resizing the viewport. Old subpixel wheel carry belongs to the old scale;
// clear it before processing the next gesture to avoid post-zoom drift.
struct TimelinePhoneWheelCarryState
{
    double x = 0.0, y = 0.0;
    int contentWidth = -1, contentHeight = -1;
    double pixelsPerSecond = -1.0, laneHeight = -1.0;
    constexpr void reset() noexcept
    {
        x = y = 0.0;
        contentWidth = contentHeight = -1;
        pixelsPerSecond = laneHeight = -1.0;
    }
    constexpr void observeContentSize(int width, int height) noexcept
    {
        if (width != contentWidth || height != contentHeight)
        {
            x = y = 0.0;
            contentWidth = width;
            contentHeight = height;
        }
    }
    // Zoom may change while the integer content size remains unchanged
    // (e.g. minimum-width Arrangement at extreme zoom-out).
    constexpr void observeContentScale(double pps, double physicalLaneHeight) noexcept
    {
        if (pps != pixelsPerSecond || physicalLaneHeight != laneHeight)
        {
            x = y = 0.0;
            pixelsPerSecond = pps;
            laneHeight = physicalLaneHeight;
        }
    }
};

// Fractional trackpad deltas must accumulate on phones: rounding every tiny
// wheel event independently loses motion and makes slow pans feel stuck.
// Keep a separate remainder for each axis in the owning viewport.
struct TimelinePhoneWheelPixelMotion
{
    int pixels;
    double remainder;
};
constexpr TimelinePhoneWheelPixelMotion timelineWheelPixelMotion(
    double pixelsPerWheelUnit, float delta, double remainder) noexcept
{
    if (!(pixelsPerWheelUnit > 0.0 && pixelsPerWheelUnit <= std::numeric_limits<int>::max() - 1.0))
        return { 0, 0.0 };
    const double requested = -pixelsPerWheelUnit
        * static_cast<double>(timelinePhoneBoundWheelDelta(delta));
    // Carry is always a fractional pixel. A malformed/restored NaN, infinity
    // or out-of-range carry must never reach the double-to-int conversion.
    // This also prevents a stale carry from jumping the phone Arrangement.
    const double safeRemainder = remainder > -1.0 && remainder < 1.0
        ? remainder : 0.0;
    // Do not make a reversed fine gesture first cancel fractional motion
    // left over from the previous direction. Zero-delta events preserve it.
    const bool reversed = (requested > 0.0 && safeRemainder < 0.0)
                       || (requested < 0.0 && safeRemainder > 0.0);
    const double movement = requested + (reversed ? 0.0 : safeRemainder);
    const int wholePixels = static_cast<int>(movement); // truncate only after accumulation
    return { wholePixels, movement - static_cast<double>(wholePixels) };
}

constexpr TimelinePhoneWheelPixelMotion timelinePhoneWheelPixelMotion(
    int viewSpan, float delta, double remainder) noexcept
{
    return timelineWheelPixelMotion(0.65 * static_cast<double>(viewSpan), delta, remainder);
}

// Subpixel ticks at the start/end of a song must not accumulate a stale
// remainder while the viewport cannot move in that direction. Otherwise
// reversing a slow swipe can feel stuck until the old motion is consumed.
constexpr bool timelinePhoneWheelBlockedAtEdge(
    int current, int contentSpan, int viewSpan, float delta) noexcept
{
    if (contentSpan <= 0 || viewSpan <= 0 || contentSpan <= viewSpan)
        return true;
    const int limit = contentSpan - viewSpan;
    const float bounded = timelinePhoneBoundWheelDelta(delta);
    return (current <= 0 && bounded > 0.0f)
        || (current >= limit && bounded < 0.0f);
}

// Phone wheel navigation uses 64-bit addition so an out-of-range restored
// scroll position or extreme step cannot overflow before clamping.
constexpr int timelineWheelClampedPosition(int current, int contentSpan,
                                           int viewSpan, int step) noexcept
{
    if (contentSpan <= 0 || viewSpan <= 0 || contentSpan <= viewSpan)
        return 0;
    const int limit = contentSpan - viewSpan;
    const long long target = static_cast<long long>(current) + step;
    return target < 0 ? 0 : target > limit ? limit : static_cast<int>(target);
}

// The arranger is a virtual time surface, not a series of 30-second pages.
// The old 30s initial extent stopped finger scrolling around bar 15 at
// 120 BPM during a long take; only after Stop did the saved clip enlarge it.
// JUCE paints the *visible* viewport, so reserving a 10-minute timeline does
// not allocate ten minutes of waveform bitmaps. Grow in ten-minute increments
// with two minutes' warning rather than resizing the content at each bar.
// The caller supplies clip/loop extent, NOT a playhead-adjusted extent.
inline constexpr double kTimelinePhoneRunwaySeconds = 600.0;
inline constexpr double kTimelinePhoneGrowthWarningSeconds = 120.0;
constexpr double timelinePhonePlaybackExtentSeconds(
    double projectExtentSeconds, double playheadSeconds) noexcept
{
    // Preserve long clips and restored loop regions. Invalid times must
    // never propagate NaN/Inf into the JUCE viewport's integer bounds.
    const double safeExtent = projectExtentSeconds >= 0.0
        && projectExtentSeconds <= std::numeric_limits<double>::max()
        ? projectExtentSeconds : 0.0;
    const double minimumExtent = safeExtent > kTimelinePhoneRunwaySeconds
        ? safeExtent : kTimelinePhoneRunwaySeconds;
    if (!(playheadSeconds >= 0.0) || playheadSeconds > 86400.0)
        return minimumExtent;
    if (playheadSeconds + kTimelinePhoneGrowthWarningSeconds <= minimumExtent)
        return minimumExtent;
    // Add a full new runway BEFORE the playhead reaches the scroll edge.
    // One structural resize per ~8 minutes, not one every 30 seconds.
    const double extended = playheadSeconds + kTimelinePhoneRunwaySeconds;
    return extended > minimumExtent ? extended : minimumExtent;
}

// Portable C++17 safety gates for empty projects and invalid restored state.
static_assert(timelinePhonePlaybackExtentSeconds(30.0, 0.0) == 600.0);
static_assert(timelinePhonePlaybackExtentSeconds(30.0, 28.0) == 600.0);
static_assert(timelinePhonePlaybackExtentSeconds(30.0, 480.0) == 600.0);
static_assert(timelinePhonePlaybackExtentSeconds(30.0, 480.1) > 1080.0);
static_assert(timelinePhonePlaybackExtentSeconds(1200.0, 20.0) == 1200.0);
static_assert(timelinePhonePlaybackExtentSeconds(
    std::numeric_limits<double>::quiet_NaN(), 0.0) == 600.0);
static_assert(timelinePhonePlaybackExtentSeconds(
    std::numeric_limits<double>::infinity(), -1.0) == 600.0);
static_assert(timelinePhonePlaybackExtentSeconds(-50.0, 20.0) == 600.0);

// The bottom phone Transport owns Mixer/Sends launch actions. Desktop-only
// restore bubbles must stay hidden after closing a floating phone panel.
constexpr bool desktopRestoreBubbleVisible(bool phonePresentation) noexcept
{
    return !phonePresentation;
}

constexpr int minInt(int a, int b) noexcept { return a < b ? a : b; }
constexpr int maxInt(int a, int b) noexcept { return a > b ? a : b; }
constexpr int clampInt(int value, int lower, int upper) noexcept
{
    return minInt(maxInt(value, lower), upper);
}
// Anchors may originate from drag gestures, restored windows or external
// display coordinates. Do not subtract panel sizes in signed 32-bit space.
constexpr int clampAnchorOffset(long long offset, int lower, int upper) noexcept
{
    return offset < lower ? lower : offset > upper ? upper : static_cast<int>(offset);
}
// Expand the 30-unit painted close orb to a 44-unit phone touch target.
// Clamp within the panel for tiny split-screen viewports; desktop keeps
// its original painted hit bounds.
constexpr PanelBounds phoneCloseTouchBounds(int panelW, int panelH) noexcept
{
    if (panelW <= 0 || panelH <= 0)
        return { 0, 0, 0, 0 };
    const int w = minInt(44, panelW);
    const int h = minInt(44, panelH);
    return { clampInt(panelW - 25 - w / 2, 0, panelW - w),
             clampInt(25 - h / 2, 0, panelH - h), w, h };
}

// MixerWindow hides its close light, leaving minimize/maximize at the two
// left-side JUCE chrome centres. On phones, extend the adjacent touch zones
// into unused title-bar space without moving the original 12x12 artwork.
// With the 12/8/14 chrome geometry these are two non-overlapping 30x32
// targets (formerly 20x32). The midpoint is the exclusive boundary: a
// release cannot activate a different orb by landing in an overlap.
// Return 1/2 for minimize/maximize; zero allows title dragging.
// The caller supplies FloatingWindowBase's constants to avoid drift.
constexpr int phoneMixerLeftChromeButtonAt(float x, float y,
                                           int padLeft, int buttonSize,
                                           int buttonGap, int titleHeight) noexcept
{
    if (buttonSize <= 0 || buttonGap < 0 || titleHeight <= 0
        || !(y >= 0.0f && y < static_cast<float>(titleHeight)))
        return 0;
    const float firstCentre = static_cast<float>(padLeft)
                            + static_cast<float>(buttonSize) * 0.5f;
    const float separation = static_cast<float>(buttonSize + buttonGap);
    const float boundary = firstCentre + separation * 0.5f;
    const float touchWidth = separation * 1.5f;
    const float firstLeft = boundary > touchWidth ? boundary - touchWidth : 0.0f;
    if (x >= firstLeft && x < boundary)
        return 1;
    return x >= boundary && x < boundary + touchWidth ? 2 : 0;
}

// Keep the phone mixer's original left traffic lights and right toolbar
// unobscured by the cyan/violet header energy overlay. The overlay is a
// decoration, never an input surface; preserve the full original hit zones.
// Desktop/iPad deliberately retain the existing full-width energy treatment.
constexpr PanelBounds phoneMixerHeaderEnergyRegion(int windowWidth,
                                                   int leftChromeEnd,
                                                   int toolbarStart,
                                                   int titleHeight) noexcept
{
    const int width = maxInt(0, windowWidth);
    const int left = clampInt(leftChromeEnd, 0, width);
    const int right = clampInt(toolbarStart, left, width);
    return { left, 0, right - left, maxInt(0, titleHeight) };
}

// Clip the phone toolbar's painted hover/active glows to its own title-bar
// zone. The 32-high touch targets may paint a 2-unit glow; without a clip,
// the glow bleeds into the Mixer content and can cover the title artwork.
// Desktop/iPad do not use this clipping policy.
constexpr PanelBounds phoneMixerToolbarPaintClip(int windowWidth,
                                                 int titleHeight,
                                                 int toolbarStart) noexcept
{
    const int width = maxInt(0, windowWidth);
    const int left = clampInt(toolbarStart, 0, width);
    return { left, 0, width - left, maxInt(0, titleHeight) };
}

// Phone Mixer title bar is 32 units tall. Use the full available height for
// 44-wide, full 32-high touch targets; a true 44-high target needs a
// separate chrome redesign. Only wired phone actions are exposed: Browser, FX Chain and Reset.
// Bubblegum Sends is launched from the phone Transport, never the Send Matrix.
enum PhoneMixerToolbarAction
{
    phoneMixerBrowser = 0, phoneMixerFXChain, phoneMixerReset, phoneMixerOverflow, phoneMixerCables
};
struct PhoneMixerToolbarButton
{
    PanelBounds bounds{};
    PhoneMixerToolbarAction action = phoneMixerOverflow;
};
struct PhoneMixerToolbarLayout
{
    PhoneMixerToolbarButton buttons[4]{};
    int count = 0;
};
constexpr PhoneMixerToolbarLayout phoneMixerToolbarLayout(int zoneW, int zoneH) noexcept
{
    PhoneMixerToolbarLayout out{};
    // A 1-unit edge inset preserves all three 44-wide actions in a 142-unit
    // phone toolbar zone (common ~390-wide portrait Mixer), without shrinking
    // touch targets or reducing the 4-unit separation between actions.
    constexpr int pad = 1, gap = 4, targetW = 44, targetH = 32;
    if (zoneW < targetW + 2 * pad || zoneH < targetH)
        return out;
    const int available = zoneW - 2 * pad;
    int visible = 3;
    if (3 * targetW + 2 * gap > available)
    {
        visible = 0;
        for (int n = 1; n <= 3; ++n)
            if ((n + 1) * targetW + n * gap <= available)
                visible = n;
    }
    const int y = (zoneH - targetH) / 2;
    int x = pad;
    for (int i = 0; i < visible; ++i)
    {
        const auto action = i == 0 ? phoneMixerBrowser
                          : i == 1 ? phoneMixerFXChain : phoneMixerReset;
        out.buttons[out.count++] = { { x, y, targetW, targetH }, action };
        x += targetW + gap;
    }
    if (visible < 3)
        out.buttons[out.count++] = { { x, y, targetW, targetH }, phoneMixerOverflow };
    return out;
}

// Keep the established compact toolbar geometry available to its existing callers.
// The advanced routing toolbar prioritises the optional cable switch and FX.
constexpr PhoneMixerToolbarLayout phoneMixerRoutingToolbarLayout(int zoneW, int zoneH) noexcept
{
    PhoneMixerToolbarLayout out{};
    constexpr int pad = 1, gap = 4, w = 44, h = 32;
    if (zoneW < w + 2 * pad || zoneH < h) return out;
    const int count = zoneW >= 190 ? 4 : zoneW >= 142 ? 3 : zoneW >= 94 ? 2 : 1;
    constexpr PhoneMixerToolbarAction actions[] = {
        phoneMixerCables, phoneMixerFXChain, phoneMixerBrowser, phoneMixerReset
    };
    for (int i = 0; i < count; ++i)
        out.buttons[out.count++] = {
            { pad + i * (w + gap), (zoneH - h) / 2, w, h },
            count < 4 && i == count - 1 ? phoneMixerOverflow : actions[i]
        };
    return out;
}

// Reserve a routing-only lane, not the scrollbar or fader hit targets.
// Extremely short windows keep the existing mixer usable.
inline constexpr int routingChannelMinimum = 116;
inline constexpr int routingLaneMinimum = 38;
constexpr int phoneMixerRoutingLaneHeight(int contentHeight) noexcept
{
    const int available = contentHeight > routingChannelMinimum ? contentHeight - routingChannelMinimum : 0;
    return available < routingLaneMinimum ? 0 : available > 72 ? 72 : available;
}

constexpr PanelBounds fitBubblegumSends(int viewportW, int viewportH,
                                       int anchorX, int anchorY, bool phone,
                                       int reservedTop = 0, int reservedBottom = 0,
                                       int desktopWidth = 260) noexcept
{
    if (viewportW <= 0 || viewportH <= 0)
        return { 0, 0, 0, 0 };

    // The phone's APEX header and persistent bottom Transport are not
    // available to the Sends panel. Desktop callers keep zero reservations.
    const int top = phone ? clampInt(reservedTop, 0, viewportH) : 0;
    const int bottom = phone ? clampInt(reservedBottom, 0, viewportH - top) : 0;
    const int margin = minInt(8, minInt(viewportW, viewportH) / 4);
    const int availableW = maxInt(0, viewportW - 2 * margin);
    const int availableH = maxInt(0, viewportH - top - bottom - 2 * margin);
    const int w = minInt(phone ? 306 : desktopWidth, availableW);
    const int h = minInt(phone ? 420 : 380, availableH);
    if (w <= 0 || h <= 0)
        return { 0, 0, 0, 0 };

    return { clampAnchorOffset(static_cast<long long>(anchorX) - w - 16,
                               margin, viewportW - margin - w),
             clampAnchorOffset(static_cast<long long>(anchorY) - h + 20,
                               top + margin, viewportH - bottom - margin - h),
             w, h };
}

/** A phone's floating mixer must stay above its bottom Transport and below
 *  the header. Keep the safe rectangle separate from the preferred window:
 *  rotation can preserve a manually sized window while it still fits.
 *  All coordinates are logical component units, independent of JUCE/DSP.
 */
struct FloatingMixerFit
{
    PanelBounds safe{}, window{};
    int minimumWidth = 0, minimumHeight = 0;
};

constexpr FloatingMixerFit fitFloatingMixer(int viewportW, int viewportH,
                                            int reservedTop, int reservedBottom) noexcept
{
    if (viewportW <= 0 || viewportH <= 0)
        return {};

    const int insetX = minInt(8, viewportW / 4);
    const int insetY = minInt(6, viewportH / 4);
    const int top = clampInt(reservedTop, 0, viewportH);
    const int bottom = clampInt(reservedBottom, 0, viewportH - top);
    const int safeW = viewportW - 2 * insetX;
    const int safeH = viewportH - top - bottom - 2 * insetY;
    if (safeW <= 0 || safeH <= 0)
        return {};

    // Use 64-bit intermediate arithmetic for extreme restored display sizes.
    const int wantedW = static_cast<int>((static_cast<long long>(safeW) * 88 + 50) / 100);
    const int wantedH = static_cast<int>((static_cast<long long>(safeH) * 86 + 50) / 100);
    const int width = minInt(safeW, maxInt(200, wantedW));
    const int height = minInt(safeH, maxInt(180, wantedH));
    const PanelBounds safe{ insetX, top + insetY, safeW, safeH };
    const PanelBounds window{ safe.x + (safeW - width) / 2,
                              safe.y + (safeH - height) / 2, width, height };
    return { safe, window, minInt(200, safeW), minInt(180, safeH) };
}

/** Clip Properties hosts clip FX on phones. Keep its title/close chrome
 *  between the APEX header and the persistent bottom Transport on rotation.
 *  Desktop and iPad retain the existing 420x360 opening behavior.
 */
struct PhoneClipPropertiesFit
{
    PanelBounds safe{}, window{};
    int minimumWidth = 0, minimumHeight = 0;
};

constexpr PhoneClipPropertiesFit fitPhoneClipProperties(
    int viewportW, int viewportH, int reservedTop, int reservedBottom) noexcept
{
    if (viewportW <= 0 || viewportH <= 0)
        return {};
    const int top = clampInt(reservedTop, 0, viewportH);
    const int bottom = clampInt(reservedBottom, 0, viewportH - top);
    const int margin = minInt(8, minInt(viewportW, viewportH) / 4);
    const int safeW = viewportW - 2 * margin;
    const int safeH = viewportH - top - bottom - 2 * margin;
    if (safeW <= 0 || safeH <= 0)
        return {};

    const int width = minInt(420, safeW);
    const int height = minInt(360, safeH);
    const PanelBounds safe{ margin, top + margin, safeW, safeH };
    const PanelBounds window{ safe.x + (safeW - width) / 2,
                              safe.y + (safeH - height) / 2, width, height };
    return { safe, window, minInt(180, safeW), minInt(120, safeH) };
}

constexpr bool phoneClipPropertiesFits(const PhoneClipPropertiesFit& fit,
                                       PanelBounds current) noexcept
{
    if (fit.safe.width <= 0 || fit.safe.height <= 0
        || current.width < fit.minimumWidth || current.height < fit.minimumHeight
        || current.width <= 0 || current.height <= 0)
        return false;
    return current.x >= fit.safe.x && current.y >= fit.safe.y
        && static_cast<long long>(current.x) + current.width
            <= static_cast<long long>(fit.safe.x) + fit.safe.width
        && static_cast<long long>(current.y) + current.height
            <= static_cast<long long>(fit.safe.y) + fit.safe.height;
}

// Phone FX Browser rows/search must be finger-sized; the decorative desktop
// manufacturer summary header can be removed to preserve one list row in
// short landscape viewports. Desktop/iPad retain their exact original sizes.
constexpr int pluginBrowserHeaderHeight(bool phone) noexcept { return phone ? 0 : 28; }
constexpr int pluginBrowserSearchSlotHeight(bool phone) noexcept { return phone ? 48 : 26; }
constexpr int pluginBrowserRowHeight(bool phone) noexcept { return phone ? 44 : 22; }
constexpr int pluginBrowserChromeHeight(bool phone) noexcept { return phone ? 44 : 28; }
// Calculate the FX list width from *current* content overflow, rather than
// the scrollbar visibility from the previous layout pass. A stale scrollbar
// state can cover the right edge of phone plugin rows after rotation/filtering.
constexpr int pluginBrowserListWidth(int viewportW, int viewportH,
                                     int rowCount, int rowHeight,
                                     int scrollbarThickness) noexcept
{
    if (viewportW <= 0 || viewportH <= 0)
        return 0;
    const bool needsScrollbar = rowCount > 0 && rowHeight > 0
        && rowCount > viewportH / rowHeight;
    const int reserved = needsScrollbar
        ? clampInt(scrollbarThickness, 0, viewportW) : 0;
    return viewportW - reserved;
}

// A phone swipe that scrolls the FX list must never load a plugin on
// mouseUp. JUCE delivers mouseUp to the row that received mouseDown even
// when the finger has moved; desktop mouse selection stays unchanged.
// Limit each axis before squaring to avoid overflow for malformed events.
constexpr bool pluginBrowserRowTapActivates(bool phone, int dragX, int dragY,
                                            bool releasedInside) noexcept
{
    if (!phone)
        return true;
    if (!releasedInside || dragX < -8 || dragX > 8 || dragY < -8 || dragY > 8)
        return false;
    return dragX * dragX + dragY * dragY <= 64;
}

// Remember the full phone gesture, not just its final displacement. A finger
// can travel far and return to the pressed row/button before mouseUp.
// Once outside the 8-unit tap radius, the gesture can never activate.
constexpr bool phoneTapGestureRemainsEligible(bool eligible, int dragX, int dragY) noexcept
{
    return eligible && pluginBrowserRowTapActivates(true, dragX, dragY, true);
}

// A phone window control must not close/minimize/maximize during a swipe,
// or when the finger is released over a different title-bar button. This
// shares the FX row's bounded 8-unit tap threshold (no overflow on extremes).
constexpr bool phoneChromeButtonTapActivates(int pressedButton, int releasedButton,
                                             int dragX, int dragY) noexcept
{
    return pressedButton != 0 && pressedButton == releasedButton
        && pluginBrowserRowTapActivates(true, dragX, dragY, true);
}

// Preserve a phone chrome press across movement, but cancel it on rotation
// or any parent resize before the release can hit newly positioned controls.
struct PhoneChromeTapState
{
    int pressed = 0;
    bool eligible = false;
    constexpr void begin(int button) noexcept
    {
        pressed = button;
        eligible = button != 0;
    }
    constexpr void move(int dx, int dy) noexcept
    {
        eligible = phoneTapGestureRemainsEligible(eligible, dx, dy);
    }
    constexpr void invalidate() noexcept
    {
        pressed = 0;
        eligible = false;
    }
    constexpr bool release(int released, int dx, int dy) noexcept
    {
        const bool activate = eligible
            && phoneChromeButtonTapActivates(pressed, released, dx, dy);
        invalidate();
        return activate;
    }
};

// Keep very short taps visible for a frame, then fade without moving the
// icon. Elapsed time uses unsigned subtraction so a clock wrap is harmless.
constexpr float launcherReleaseStrength(std::uint32_t elapsedMs) noexcept
{
    if (elapsedMs <= 40) return 1.f;
    if (elapsedMs >= 180) return 0.f;
    return static_cast<float>(180 - elapsedMs) / 140.f;
}

// Four phone Transport launchers (Mixer, Sends, FX, Browser) must
// activate only after a stationary release on the same launcher. A gesture
// cancelled during mouseDrag stays cancelled even if it returns to origin.
constexpr bool phoneTransportLauncherTapActivates(int pressed, int released,
                                                  int dragX, int dragY) noexcept
{
    return phoneChromeButtonTapActivates(pressed, released, dragX, dragY);
}

// A second touch cannot replace a pending floating-panel launcher tap.
// Bind the entire gesture to the initiating JUCE MouseInputSource index.
struct PhoneTransportTapState
{
    int pressed = 0;
    int sourceIndex = -1;
    bool eligible = false;
    // Keep tracking fingers after cancellation: a second touch must not
    // re-arm a launcher while either finger remains on the Transport.
    // Android may deliver ten simultaneous contacts; reserve additional
    // slots so a ninth finger cannot be forgotten while the others lift.
    static constexpr int maxTrackedSources = 16;
    int activeSources[maxTrackedSources]{};
    int activeCount = 0;
    // Contacts beyond the fixed ID array still hold the gesture blocked.
    static constexpr int maxOverflowSources = 32;
    int overflowSources[maxOverflowSources]{};
    int overflowCount = 0;
    // If even the overflow ID array fills, require explicit gesture reset.
    bool untrackedOverflow = false;
    bool blocked = false;

    constexpr void invalidate() noexcept
    {
        pressed = 0;
        sourceIndex = -1;
        eligible = false;
        activeCount = 0;
        overflowCount = 0;
        untrackedOverflow = false;
        blocked = false;
    }
    constexpr void begin(int button, int source) noexcept
    {
        for (int i = 0; i < activeCount; ++i)
            if (activeSources[i] == source)
            {
                blocked = true;
                eligible = false;
                return;
            }
        for (int i = 0; i < overflowCount; ++i)
            if (overflowSources[i] == source)
            {
                blocked = true;
                eligible = false;
                return;
            }
        if (activeCount == maxTrackedSources)
        {
            if (overflowCount < maxOverflowSources)
                overflowSources[overflowCount++] = source;
            else
                untrackedOverflow = true;
            blocked = true;
            eligible = false;
            return;
        }
        activeSources[activeCount++] = source;
        if (activeCount != 1 || blocked)
        {
            blocked = true;
            eligible = false;
            return;
        }
        pressed = button;
        sourceIndex = source;
        eligible = button != 0;
    }
    constexpr void move(int source, int dx, int dy) noexcept
    {
        if (activeCount != 1 || source != sourceIndex)
        {
            if (activeCount > 0)
            {
                blocked = true;
                eligible = false;
            }
            return;
        }
        eligible = phoneTapGestureRemainsEligible(eligible, dx, dy);
    }
    constexpr bool release(int source, int button, int dx, int dy) noexcept
    {
        const bool activate = activeCount == 1 && !blocked && eligible
            && source == sourceIndex
            && phoneTransportLauncherTapActivates(pressed, button, dx, dy);
        bool matched = false;
        for (int i = 0; i < activeCount; ++i)
            if (activeSources[i] == source)
            {
                activeSources[i] = activeSources[--activeCount];
                matched = true;
                break;
            }
        // A foreign mouseUp must cancel, not leave the original finger
        // eligible to open a panel on its subsequent release.
        if (!matched)
            for (int i = 0; i < overflowCount; ++i)
                if (overflowSources[i] == source)
                {
                    overflowSources[i] = overflowSources[--overflowCount];
                    matched = true;
                    break;
                }
        if (!matched && (activeCount > 0 || overflowCount > 0 || untrackedOverflow))
        {
            blocked = true;
            eligible = false;
        }
        if (activeCount == 0 && overflowCount == 0 && !untrackedOverflow)
            invalidate();
        else
        {
            blocked = true;
            eligible = false;
            pressed = 0;
            sourceIndex = -1;
        }
        return activate;
    }
};
// Phones already expose a 44-unit maximize button. A second finger tap on
// the title must not toggle maximize while JUCE is still processing the
// second mouseDown/drag; desktop double-click-to-maximize remains available.
constexpr bool chromeTitleDoubleClickMaximizes(bool phonePresentation,
                                                bool hitWindowButton) noexcept
{
    return !phonePresentation && !hitWindowButton;
}

// In impossibly narrow split views three controls share the available width.
constexpr int phoneChromeControlSize(int panelWidth) noexcept
{
    return panelWidth > 0 ? minInt(44, panelWidth / 3) : 0;
}

/** Keep the floating FX browser's title, close control and scrollable list
 *  between the phone header and persistent bottom Transport. Desktop/iPad
 *  keep their existing 340x560 browser placement.
 */
constexpr PanelBounds fitPhonePluginBrowser(int viewportW, int viewportH,
                                            int reservedTop, int reservedBottom,
                                            bool maximized = false) noexcept
{
    if (viewportW <= 0 || viewportH <= 0)
        return { 0, 0, 0, 0 };
    const int top = clampInt(reservedTop, 0, viewportH);
    const int bottom = clampInt(reservedBottom, 0, viewportH - top);
    const int margin = minInt(8, minInt(viewportW, viewportH) / 4);
    const int safeW = viewportW - 2 * margin;
    const int safeH = viewportH - top - bottom - 2 * margin;
    if (safeW <= 0 || safeH <= 0)
        return { 0, 0, 0, 0 };
    return { margin, top + margin,
             maximized ? safeW : minInt(340, safeW),
             maximized ? safeH : minInt(560, safeH) };
}

/** Preserve a manually dragged phone FX Browser position while keeping its
 *  title and list within the header/Transport safe workspace. Rotation may
 *  shrink the browser; maximized windows always fill the safe rectangle.
 */
constexpr PanelBounds fitPhonePluginBrowserPlacement(
    int viewportW, int viewportH, int reservedTop, int reservedBottom,
    PanelBounds current, bool maximized = false) noexcept
{
    const auto fitted = fitPhonePluginBrowser(
        viewportW, viewportH, reservedTop, reservedBottom, maximized);
    if (maximized || fitted.width <= 0 || fitted.height <= 0
        || current.width <= 0 || current.height <= 0)
        return fitted;

    const int top = clampInt(reservedTop, 0, viewportH);
    const int bottom = clampInt(reservedBottom, 0, viewportH - top);
    const int margin = fitted.x;
    return { clampInt(current.x, margin, viewportW - margin - fitted.width),
             clampInt(current.y, top + margin,
                      viewportH - bottom - margin - fitted.height),
             fitted.width, fitted.height };
}

/** Keep a phone's Track List reachable without stealing the Arrangement.
 *  iPhone and Android use this; iPad/desktop keep their stored track width.
 *  Reserve at least one logical unit for the timeline in tiny split views.
 */
constexpr int phoneTrackListWidth(int requestedWidth, int workspaceWidth, bool folded=false) noexcept
{
    if (requestedWidth <= 0 || workspaceWidth <= 1)
        return 0;
    const int preferred = folded ? 44 : maxInt(108, workspaceWidth / 4);
    return minInt(requestedWidth, minInt(preferred, workspaceWidth - 1));
}

/** Check a restored or dragged Mixer window against the safe phone area.
 *  Long-long edges avoid signed overflow from corrupt/restored coordinates.
 *  Reject collapsed windows even if their origin lies inside the viewport.
 */
constexpr bool floatingMixerFits(const FloatingMixerFit& fit, PanelBounds current) noexcept
{
    if (fit.safe.width <= 0 || fit.safe.height <= 0
        || current.width < fit.minimumWidth || current.height < fit.minimumHeight
        || current.width <= 0 || current.height <= 0)
        return false;
    return current.x >= fit.safe.x && current.y >= fit.safe.y
        && static_cast<long long>(current.x) + current.width
            <= static_cast<long long>(fit.safe.x) + fit.safe.width
        && static_cast<long long>(current.y) + current.height
            <= static_cast<long long>(fit.safe.y) + fit.safe.height;
}

// Preserve a manually sized floating phone Mixer when only its position
// escaped the safe workspace (drag release, rotation or changed insets).
// A size that cannot fit falls back to the responsive default. All edges
// remain inside the fit's safe area, including extreme restored coordinates.
constexpr PanelBounds constrainFloatingMixerPlacement(
    const FloatingMixerFit& fit, PanelBounds current) noexcept
{
    if (fit.safe.width <= 0 || fit.safe.height <= 0
        || current.width < fit.minimumWidth || current.height < fit.minimumHeight
        || current.width > fit.safe.width || current.height > fit.safe.height)
        return fit.window;

    return { clampInt(current.x, fit.safe.x,
                      fit.safe.x + fit.safe.width - current.width),
             clampInt(current.y, fit.safe.y,
                      fit.safe.y + fit.safe.height - current.height),
             current.width, current.height };
}

// Desktop Quick Send historically expands a collapsed Mixer to 800x260.
// A phone in landscape can have less than 260 units above its Transport;
// applying that desktop recovery would push the floating Mixer off-screen.
constexpr bool quickSendNeedsDesktopMixerMinimum(bool phonePresentation,
                                                  int currentHeight,
                                                  int desktopMinimumHeight) noexcept
{
    return !phonePresentation && currentHeight < desktopMinimumHeight;
}

}
