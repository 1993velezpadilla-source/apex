#pragma once
#include <cmath>
#include <cstdint>
#include <limits>

namespace DAW {

// Message thread only. A ruler seek can precede device negotiation at startup.
// Keep the time requested by the user until another transport command owns it.
class TimelineSeekCore
{
public:
    template<class Transport>
    void seek(Transport& transport, double seconds, double rate)
    {
        const double frames = seconds * rate;
        if (!std::isfinite(frames) || rate < 1.0
            || frames >= static_cast<double>(std::numeric_limits<std::int64_t>::max())
            || frames < static_cast<double>(std::numeric_limits<std::int64_t>::min()))
            return;

        const auto position = std::llround(frames);
        const auto nextEpoch = transport.playlistTransportEpoch() + 1u;
        seconds_ = seconds;
        position_ = position;
        epoch_ = nextEpoch;
        pending_ = !transport.isPlaying() && !transport.isRecording() && !transport.isPaused();
        transport.setPosition(position);
    }

    template<class Transport>
    void rateChanged(Transport& transport, double rate)
    {
        if (!pending_)
            return;
        pending_ = false;
        if (epoch_ != transport.playlistTransportEpoch() || position_ != transport.getPosition()
            || transport.isPlaying() || transport.isRecording() || transport.isPaused())
            return;
        seek(transport, seconds_, rate);
    }

private:
    double seconds_ = 0.0;
    std::int64_t position_ = 0;
    std::uint32_t epoch_ = 0;
    bool pending_ = false;
};

} // namespace DAW
