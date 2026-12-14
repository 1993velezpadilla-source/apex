#pragma once
#include <JuceHeader.h>
#include "BootMediaData.h"

namespace DAW {
class BootMedia final
{
public:
    BootMedia()
    {
        juce::MemoryOutputStream out;
        for (const auto* chunk : DAW::BootAssets::encoded)
            if (!juce::Base64::convertFromBase64(out, chunk)) return;
        data = out.getMemoryBlock();
        juce::MemoryInputStream input(data, false);
        count = input.readInt(); fps = input.readInt();
        const int imageBytes = input.readInt(), audioBytes = input.readInt();
        if (count != 144 || fps != 24 || imageBytes <= 0 || audioBytes <= 0
            || data.getSize() != size_t(16 + count * 4 + imageBytes + audioBytes))
        { count = 0; return; }
        size_t offset = size_t(16 + count * 4);
        for (int i = 0; i < count; ++i)
        {
            const int length = input.readInt();
            if (length <= 0 || offset + size_t(length) > size_t(16 + count * 4 + imageBytes))
            { count = 0; return; }
            offsets.push_back(offset); lengths.push_back(size_t(length));
            offset += size_t(length);
        }
        if (offset != size_t(16 + count * 4 + imageBytes)) { count = 0; return; }
        soundOffset = offset; soundBytes = size_t(audioBytes);
    }
    bool valid() const noexcept { return count == 144; }
    int frameAt(double elapsedSeconds) const noexcept
    {
        return juce::jlimit(0, 143, int(juce::jmax(0.0, elapsedSeconds) * 24.0));
    }
    juce::Image frame(int index) const
    {
        if (!valid() || index < 0 || index >= count) return {};
        return juce::ImageFileFormat::loadFrom(
            static_cast<const char*>(data.getData()) + offsets[size_t(index)],
            lengths[size_t(index)]);
    }
    const void* sound() const noexcept
    { return valid() ? static_cast<const char*>(data.getData()) + soundOffset : nullptr; }
    size_t soundSize() const noexcept { return valid() ? soundBytes : 0; }
    static constexpr int durationMs = 6000;
private:
    juce::MemoryBlock data;
    std::vector<size_t> offsets, lengths;
    int count = 0, fps = 0;
    size_t soundOffset = 0, soundBytes = 0;
};
}
