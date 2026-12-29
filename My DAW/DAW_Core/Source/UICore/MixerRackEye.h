#pragma once
#include "GraphicsQuality.h"

namespace DAW::hardware
{
    // Message-thread presentation state shared by portrait and landscape.
    // The rack owns the state of bypass. Blinks never write back to it.
    class MixerRackEye
    {
    public:
        void resetMotion(unsigned trackHash) noexcept
        {
            hash_ = trackHash;
            wait_ = 32 + int(hash_ % 97u);
            frame_ = 0;
        }

        bool step(bool bypassed, graphics::Quality quality) noexcept
        {
            if (bypassed != closed_)
            {
                closed_ = bypassed;
                frame_ = 0;
                return true;
            }
            if (closed_ || ::DAW::graphics::reduced(quality))
            {
                const bool restore = frame_ != 0;
                frame_ = 0;
                return restore;
            }
            if (--wait_ > 0) return false;
            frame_ += quality == graphics::Quality::Medium ? 2 : 1;
            if (frame_ > 4)
            {
                frame_ = 0;
                wait_ = 84 + int(hash_ % 71u);
            }
            return true;
        }

        float openness(graphics::Quality quality) const noexcept
        {
            constexpr float frames[] = { 1.f, .56f, .09f, .46f, .88f };
            if (closed_) return 0.f;
            return ::DAW::graphics::reduced(quality) ? 1.f : frames[frame_];
        }

    private:
        unsigned hash_ = 0;
        int wait_ = 32, frame_ = 0;
        bool closed_ = false;
    };
}
