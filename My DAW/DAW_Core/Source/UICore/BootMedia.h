#pragma once
#include <JuceHeader.h>
#include "BootMediaData.h"

namespace DAW {
class BootMedia final
{
public:
    static constexpr int framesPerSecond = 24;
    static constexpr int durationMs = 3000;
    // The last stored image is the complete logo. frameAt holds it through
    // the decay so the splash never decodes identical copies of that frame.
    static constexpr int frameCount = 46;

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
        if (count != frameCount || fps != framesPerSecond || imageBytes <= 0 || audioBytes <= 0
            || data.getSize() != size_t(16 + frameCount * 2 * 4 + imageBytes + audioBytes))
        { count = 0; return; }
        size_t offset = size_t(16 + frameCount * 2 * 4);
        for (int i = 0; i < frameCount * 2; ++i)
        {
            const int length = input.readInt();
            if (length <= 0 || offset + size_t(length) > size_t(16 + frameCount * 2 * 4 + imageBytes))
            { count = 0; return; }
            offsets.push_back(offset); lengths.push_back(size_t(length));
            offset += size_t(length);
        }
        if (offset != size_t(16 + frameCount * 2 * 4 + imageBytes)) { count = 0; return; }
        soundOffset = offset; soundBytes = size_t(audioBytes);
    }
    bool valid() const noexcept { return count == frameCount; }
    int frameAt(double elapsedSeconds) const noexcept
    {
        return juce::jlimit(0, frameCount - 1, int(juce::jlimit(0.0, durationMs / 1000.0, elapsedSeconds) * framesPerSecond));
    }
    juce::Image frame(int index, bool portrait = false) const
    {
        if (!valid() || index < 0 || index >= count) return {};
        if (portrait) index += frameCount;
        return juce::ImageFileFormat::loadFrom(
            static_cast<const char*>(data.getData()) + offsets[size_t(index)],
            lengths[size_t(index)]);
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
