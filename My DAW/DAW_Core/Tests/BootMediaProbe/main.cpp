#include <JuceHeader.h>
#include "../../Source/UICore/BootEyeView.h"
#include "../../Source/SplashScreen.h"
#include <iostream>
int main()
{
    using Media = DAW::BootMedia;
    Media media;
    if (!media.valid()) return 1;
    for (int i = 0; i < Media::frameCount; ++i)
    {
        auto frame = media.frame(i);
        auto vertical = media.frame(i, true);
        if (frame.getWidth() != 1280 || frame.getHeight() != 720
            || vertical.getWidth() != 720 || vertical.getHeight() != 1280) return 2;
    }
    for (bool portrait : {false, true})
    {
        const auto light = [&](int frame)
        {
            auto image = media.frame(frame, portrait);
            int sum = 0;
            for (int y = 0; y < image.getHeight(); y += 5)
                for (int x = 0; x < image.getWidth(); x += 5)
                    sum += image.getPixelAt(x, y).getRed();
            return sum;
        };
        if (light(95) <= light(102) || light(102) <= light(106) || light(107) != 0) return 9;
        const auto open = media.frame(59, portrait);
        const auto shut = media.frame(media.frameAt(3.0), portrait);
        if (light(72) >= light(59) || light(59) != light(83)) return 14;
        const int logoTop = portrait ? 745 : 465;
        for (int y = logoTop; y < open.getHeight(); y += 2)
            for (int x = 0; x < open.getWidth(); x += 2)
                if (open.getPixelAt(x,y) != shut.getPixelAt(x,y)) return 15;
    }
    // The device cannot be claimed twice, even if the panel is used early.
    int order = 0;
    DAW::BootAudioHandoff::begin([&] { order = order * 10 + 1; });
    DAW::BootAudioHandoff::whenFree([&] { order = order * 10 + 2; });
    if (order != 0) return 10;
    DAW::BootAudioHandoff::finish();
    DAW::BootAudioHandoff::finish();
    if (order != 12) return 11;
    DAW::BootAudioHandoff::begin([&] { order = 3; });
    DAW::BootAudioHandoff::whenFree([&] { order = -1; });
    DAW::BootAudioHandoff::finish(false);
    if (order != 3) return 12;
    constexpr int rate = 48000;
    constexpr int sampleCount = rate * Media::audioDurationMs / 1000;
    constexpr int landing = Media::impactFrame * rate / Media::framesPerSecond;
    static_assert(landing == 90000 && sampleCount == 288000);
    if (media.frameAt(-1) != 0 || media.frameAt((landing - 1) / double(rate)) != 44
        || media.frameAt(landing / double(rate)) != 45 || media.frameAt(2.8) != 59
        || media.frameAt(3.0) != 72 || media.frameAt(3.5) != 59
        || media.frameAt(4.0) != 96 || media.frameAt(4.499) != 107
        || media.frameAt(4.5) != 107 || media.frameAt(100) != 107) return 3;
    static_assert(Media::durationMs == 4500 && Media::frameCount == 108);
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> audio(format.createReaderFor(
        new juce::MemoryInputStream(media.sound(), media.soundSize(), false), true));
    if (!audio || audio->sampleRate != rate || audio->lengthInSamples != sampleCount
        || audio->numChannels != 2) return 4;
    juce::AudioBuffer<float> samples(2, sampleCount);
    if (!audio->read(&samples, 0, sampleCount, 0, true, true)) return 5;
    const auto level = [&](int start, int length)
    {
        return samples.getRMSLevel(0, start, length);
    };
    // Peak at contact, then decay beyond visual handoff.
    const float impact = level(landing, rate / 10);
    const float swell = level(landing + rate / 2, rate / 5);
    const float rumble = level(landing + rate * 8 / 10, rate / 10);
    if (swell >= impact || rumble >= swell || rumble < impact * 0.4f) return 8;
    float previous = rumble;
    for (int n = 3 * rate; n < sampleCount; n += rate / 4)
    {
        const float value = level(n, rate / 4);
        if (value >= previous || (n == 3 * rate && value < .10f)) return 13;
        previous = value;
    }
    if (impact < 0.4f || level(landing - rate / 10, rate / 10) >= impact * 0.5f
        || level(sampleCount - rate / 10, rate / 10) >= 0.02f) return 6;
    for (int c = 0; c < 2; ++c)
        if (samples.getMagnitude(c, 0, sampleCount) >= 1.0f
            || samples.getSample(c, 0) != 0.0f || samples.getSample(c, sampleCount - 1) != 0.0f)
            return 7;
    std::cout << "Both orientations, fixed gaze, extra blink, black at 4.5 s, audio until 6 s and handoff PASS\n";
}
