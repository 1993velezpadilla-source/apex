#include <JuceHeader.h>
#include "../../Source/UICore/BootEyeView.h"
#include "../../Source/SplashScreen.h"
#include <iostream>
int main()
{
    using Media = DAW::BootMedia;
    static_assert(Media::durationMs == 3000 && Media::framesPerSecond == 24 && Media::frameCount == 46);
    Media media;
    if (!media.valid()) return 1;
    for (int i = 0; i < Media::frameCount; ++i)
    {
        if (media.frameAt((i + 0.5) / Media::framesPerSecond) != i) return 3;
        auto frame = media.frame(i);
        auto vertical = media.frame(i, true);
        if (frame.getWidth() != 1280 || frame.getHeight() != 720
            || vertical.getWidth() != 720 || vertical.getHeight() != 1280) return 2;
    }
    constexpr int rate = 48000;
    constexpr int sampleCount = rate * Media::durationMs / 1000;
    constexpr int landing = (Media::frameCount - 1) * rate / Media::framesPerSecond;
    static_assert(landing == 90000 && sampleCount == 144000);
    if (media.frameAt(-1) != 0 || media.frameAt((landing - 1) / double(rate)) != 44
        || media.frameAt(landing / double(rate)) != 45 || media.frameAt(2.999) != 45
        || media.frameAt(3) != 45 || media.frameAt(100) != 45) return 3;
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> audio(format.createReaderFor(
        new juce::MemoryInputStream(media.sound(), media.soundSize(), false), true));
    if (!audio || audio->sampleRate != rate || audio->lengthInSamples != sampleCount
        || audio->bitsPerSample != 32 || audio->numChannels != 2) return 4;

    juce::AudioBuffer<float> samples(2, sampleCount);
    if (!audio->read(&samples, 0, sampleCount, 0, true, true)) return 5;
    const auto level = [&samples](int start, int length)
    {
        return samples.getRMSLevel(0, start, length);
    };
    // Pressure builds after contact before the final decay.
    const float impact = level(landing, rate / 10);
    const float swell = level(landing + rate / 2, rate / 5);
    const float rumble = level(landing + rate * 8 / 10, rate / 10);
    if (swell <= impact || rumble < impact * 0.75f || rumble >= swell) return 8;
    if (impact < 0.4f || level(landing - rate / 10, rate / 10) >= impact * 0.5f
        || level(sampleCount - rate / 10, rate / 10) >= 0.02f) return 6;
    for (int c = 0; c < 2; ++c)
        if (samples.getMagnitude(c, 0, sampleCount) >= 1.0f
            || samples.getSample(c, 0) != 0.0f || samples.getSample(c, sampleCount - 1) != 0.0f)
            return 7;
    std::cout << "Three-second boot, both orientations, logo and audio landing at 1.875 s PASS\n";
}
