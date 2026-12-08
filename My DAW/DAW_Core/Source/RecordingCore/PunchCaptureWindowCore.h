#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

namespace DAW {

// Non-looping timeline only. The device block and punch range are half-open.
// Hardware offset is relative to the original callback; take offset is
// relative to punch-in, never to the device buffer or wrapped project time.
struct PunchCaptureWindowCore final
{
    enum class Status { Invalid, Outside, Capture };
    struct Window
    {
        Status status = Status::Invalid;
        int hardwareOffset = 0;
        int count = 0;
        int64_t timelineStart = 0;
        int64_t takeOffset = 0;
        bool reachesPunchOut = false;
    };

    static Window make(int64_t blockStart, int blockCount,
                       int64_t punchIn, int64_t punchOut) noexcept
    {
        if (blockStart < 0 || blockCount <= 0 || punchIn < 0 ||
            punchOut <= punchIn ||
            blockStart > std::numeric_limits<int64_t>::max()-blockCount)
            return {};
        const int64_t blockEnd = blockStart+blockCount;
        const int64_t start = std::max(blockStart,punchIn);
        const int64_t end = std::min(blockEnd,punchOut);
        if (end <= start) return {Status::Outside};
        return {Status::Capture,static_cast<int>(start-blockStart),
                static_cast<int>(end-start),start,start-punchIn,end==punchOut};
    }
};

} // namespace DAW
