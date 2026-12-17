#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DAW {
// Owned by the sequential graph renderer, one entry per routing slot.
// Only for the isolated playback plane prior to summing live input or sends.
// Never obtains or retains a Clip*, never reconstructs missing source data.
struct ClipReadEdge {
    std::uint64_t graph{}, block{}, end{};
    float tail[2]{};
    bool valid{}, recovering{};

    template<class Buffer>
    bool process(Buffer& audio, int n, bool ok, std::uint64_t version,
                 std::uint64_t tick, std::int64_t pos) noexcept {
        if (pos < 0 || n < 2 || n > audio.getNumSamples() || audio.getNumChannels()!=2) {
            valid=false;
            return false;
        }
        const bool contiguous=valid && graph==version && block+1==tick
            && end==static_cast<std::uint64_t>(pos);
        const bool open=contiguous && recovering;
        // Never suppress a legitimate onset after silence. A failed read with
        // a silent preceding clip plane leaves this state disarmed.
        const bool close=contiguous && !ok && !open
            && std::isfinite(tail[0]) && std::isfinite(tail[1])
            && (std::abs(tail[0])>1.e-6f || std::abs(tail[1])>1.e-6f);
        if (close || (ok && open)) {
            const int count=std::min(n,32);
            const float inv=1.f/static_cast<float>(count-1);
            float* left=audio.getWritePointer(0);
            float* right=audio.getWritePointer(1);
            for (int i=0;i<count;++i) {
                const float x=static_cast<float>(i)*inv;
                const float gain=x*x*(3.f-2.f*x);
                if (ok) {left[i]*=gain;right[i]*=gain;}
                else {left[i]=tail[0]*(1.f-gain);right[i]=tail[1]*(1.f-gain);}
            }
        }
        graph=version;
        block=tick;
        end=static_cast<std::uint64_t>(pos)+static_cast<std::uint64_t>(n);
        valid=true;
        recovering=!ok && (open || close);
        if (ok) {
            tail[0]=audio.getReadPointer(0)[n-1];
            tail[1]=audio.getReadPointer(1)[n-1];
        } else tail[0]=tail[1]=0;
        return close;  // One event per affected clip plane, not per missed slice.
    }
};
} // namespace DAW
