#pragma once
#include <cstdint>

namespace apex {
// A hint from the synchronous track insert dispatcher. It never authorizes
// reuse by itself. The insert also validates its input and DSP state.
struct VocalPlaybackScope {
    inline static thread_local std::int64_t position = -1;
    explicit VocalPlaybackScope(std::int64_t sample) noexcept : prior(position) {position=sample;}
    ~VocalPlaybackScope() {position=prior;}
    VocalPlaybackScope(const VocalPlaybackScope&)=delete;
    VocalPlaybackScope& operator=(const VocalPlaybackScope&)=delete;
private:
    const std::int64_t prior;
};
}
