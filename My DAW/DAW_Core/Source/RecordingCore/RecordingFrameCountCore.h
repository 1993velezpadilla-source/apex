#pragma once
#include <cstdint>
#include <limits>

namespace DAW {
// Compatibility boundary only: the recording writer counts accepted frames
// in 64 bits, but the current in-memory clip loader still accepts int lengths.
struct RecordingFrameCountCore final
{
    static constexpr int legacyCount(std::int64_t frames) noexcept
    {
        return frames<=0 ? 0 :
            frames>std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() :
            static_cast<int>(frames);
    }

    static constexpr bool fitsLegacyClip(std::int64_t frames) noexcept
    {
        return frames>0 && frames<=std::numeric_limits<int>::max();
    }

    // Conservative planning limit for conventional 32-bit RIFF size fields.
    // Caller supplies a header/chunk reserve. Not a statement of JUCE RF64
    // support and not an active writer limit. Zero means invalid parameters.
    static constexpr std::uint64_t conservativeRiffFrames(
        unsigned channels,unsigned bitsPerSample,std::uint64_t reserveBytes) noexcept
    {
        constexpr auto maxBytes=std::uint64_t(std::numeric_limits<std::uint32_t>::max());
        if(!channels || !bitsPerSample || bitsPerSample%8 || reserveBytes<44 || reserveBytes>=maxBytes)
            return 0;
        const auto frameBytes=std::uint64_t(channels)*(bitsPerSample/8u);
        return (maxBytes-reserveBytes)/frameBytes;
    }
};
} // namespace DAW
