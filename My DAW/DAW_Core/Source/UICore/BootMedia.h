#pragma once
#include <JuceHeader.h>
#include <iterator>
#include "BootMediaData.h"

namespace DAW {
class BootMedia final
{
public:
    static constexpr int framesPerSecond = 24;
    static constexpr int durationMs = 4500;
    static constexpr int audioDurationMs = 6000;
    static constexpr int impactFrame = 45;
    static constexpr int frameCount = durationMs * framesPerSecond / 1000;

private:
    // The two original JPEG banks stay intact. Playback holds the settled
    // pose, blinks once with the original eyelids, then plays the same fade.
    static constexpr int bankSize = 72, settled = 59;
    static constexpr int extraFrames = frameCount - bankSize;
    static constexpr int blinkStart = 69;
    static constexpr int eyelids[] = {42, 40, 38, 37, 37, 38, 39, 40, 41, 42};
    static constexpr int blinkEnd = blinkStart + int(std::size(eyelids));
    static_assert(blinkStart > settled && blinkEnd <= settled + extraFrames);

public:
    BootMedia()
    {
        juce::MemoryOutputStream out(data, false);
        for (const auto* chunk : DAW::BootAssets::encoded)
            if (!juce::Base64::convertFromBase64(out, chunk)) return;
        out.flush();
        juce::MemoryInputStream input(data, false);
        count = input.readInt();
        const int fps = input.readInt();
        const int imageBytes = input.readInt(), audioBytes = input.readInt();
        if (count != bankSize || fps != framesPerSecond || imageBytes <= 0 || audioBytes <= 0
            || data.getSize() != size_t(16 + bankSize * 2 * 4 + imageBytes + audioBytes))
        { count = 0; return; }
        size_t offset = size_t(16 + bankSize * 2 * 4);
        for (int i = 0; i < bankSize * 2; ++i)
        {
            const int length = input.readInt();
            if (length <= 0 || offset + size_t(length) > size_t(16 + bankSize * 2 * 4 + imageBytes))
            { count = 0; return; }
            offsets.push_back(offset); lengths.push_back(size_t(length));
            offset += size_t(length);
        }
        if (offset != size_t(16 + bankSize * 2 * 4 + imageBytes)) { count = 0; return; }
        soundOffset = offset; soundBytes = size_t(audioBytes);
    }
    bool valid() const noexcept { return count == bankSize; }
    int frameAt(double elapsedSeconds) const noexcept
    {
        const int tick = juce::jmin(frameCount - 1,
            int(juce::jlimit(0.0, durationMs / 1000.0, elapsedSeconds) * framesPerSecond));
        // Reuse the current decoded image while the gaze is still.
        if (tick > settled && tick <= settled + extraFrames && (tick < blinkStart || tick >= blinkEnd))
            return settled;
        return tick;
    }
    juce::Image frame(int index, bool portrait = false) const
    {
        if (!valid() || index < 0 || index >= frameCount) return {};
        const auto decode = [this, portrait](int key)
        {
            const auto slot = size_t(key + (portrait ? bankSize : 0));
            return juce::ImageFileFormat::loadFrom(
                static_cast<const char*>(data.getData()) + offsets[slot], lengths[slot]);
        };
        if (index <= settled) return decode(index);
        if (index > settled + extraFrames) return decode(index - extraFrames);

        auto pose = decode(settled);
        if (index >= blinkStart && index < blinkEnd && pose.isValid())
        {
            // Align the original opening to the settled brow. Clip above
            // the wordmark so the logo and credit never blink with the eye.
            juce::Graphics g(pose);
            g.reduceClipRegion(0, 0, pose.getWidth(), portrait ? 728 : 452);
            g.drawImageAt(decode(eyelids[index - blinkStart]), 2, -4);
        }
        return pose;
    }
    const void* sound() const noexcept
    { return valid() ? static_cast<const char*>(data.getData()) + soundOffset : nullptr; }
    size_t soundSize() const noexcept { return valid() ? soundBytes : 0; }
private:
    juce::MemoryBlock data;
    std::vector<size_t> offsets, lengths;
    int count = 0;
    size_t soundOffset = 0, soundBytes = 0;
};
}
