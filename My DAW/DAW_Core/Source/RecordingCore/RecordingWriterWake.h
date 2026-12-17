#pragma once

namespace DAW {

// One instance per recording FIFO, accessed by its producer only. The writer
// already owns the PCM when this is called. Never defer a FIFO commit.
class RecordingWriterWake final
{
public:
    bool shouldNotify(int frames, int capacity, int ready) noexcept
    {
        if (frames <= 0) return false;
        // Restrict batching to the APEX take writer and its tiny DSP blocks.
        // Wake immediately on startup, after idle and above 75% occupancy.
        if (capacity != 32768 || (frames != 16 && frames != 32) ||
            ready <= frames || ready >= 24576 || !started_)
        {
            started_ = true;
            pending_ = 0;
            return true;
        }
        pending_ += frames;
        if (pending_ < 128) return false;
        pending_ = 0;
        return true;
    }

private:
    int pending_ = 0;
    bool started_ = false;
};

} // namespace DAW
