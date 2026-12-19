#pragma once
#include <algorithm>
#include <cmath>

namespace DAW::NotesNavigation
{
struct Drag
{
    enum class Mode { pending, scroll, select };
    Mode mode = Mode::pending;
    int x = 0, y = 0, initialScroll = 0;

    void begin(int px, int py, int scroll)
    {
        mode = Mode::pending;
        x = px;
        y = py;
        initialScroll = scroll;
    }

    Mode move(int px, int py, int elapsedMs)
    {
        if (mode == Mode::pending)
        {
            if (elapsedMs >= 450) mode = Mode::select;
            else if (std::abs(py-y) >= 6 || std::abs(px-x) >= 6) mode = Mode::scroll;
        }
        return mode;
    }

    int scrollAt(int py) const { return std::max(0, initialScroll + y - py); }
};

struct Timeline
{
    double seconds = 0, length = 30, bpm = 120;
    bool playing = false, recording = false;

    double extent() const { return std::max({1.0, length, seconds}); }
    static double at(int x, int width, double duration)
    {
        return duration * std::clamp((x - 10.0) / std::max(1, width-20), 0.0, 1.0);
    }
    int pixel(double time, int width) const
    {
        return 10 + int(std::lround(std::max(1, width-20) * std::clamp(time/extent(), 0.0, 1.0)));
    }
    int barStep(int width) const
    {
        const double bars = extent() * std::max(1.0,bpm) / 240.0;
        int step = 1;
        while (step < (1<<26) && step * double(std::max(1,width-20)) < bars * 44) step *= 2;
        return step;
    }
};
}
