#pragma once
#include <cstdint>

namespace apex {
// A hint from the synchronous track insert dispatcher. It never authorizes
// reuse by itself. The insert also validates its input and DSP state.
struct VocalPlaybackScope {
    inline static thread_local std::int64_t position = -1;
    inline static thread_local std::uint64_t loopFrames = 0;
    explicit VocalPlaybackScope(std::int64_t sample,std::uint64_t loop=0) noexcept
        : prior(position),priorLoop(loopFrames) {position=sample;loopFrames=loop;}
    ~VocalPlaybackScope() {position=prior;loopFrames=priorLoop;}
    VocalPlaybackScope(const VocalPlaybackScope&)=delete;
    VocalPlaybackScope& operator=(const VocalPlaybackScope&)=delete;
private:
    const std::int64_t prior;
    const std::uint64_t priorLoop;
};
}
