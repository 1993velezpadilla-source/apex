#include <JuceHeader.h>
#include "../../Source/UICore/BootEyeView.h"
#include "../../Source/SplashScreen.h"
#include <iostream>
int main()
{
    using Media = DAW::BootMedia;
    static_assert(Media::durationMs == 4000 && Media::framesPerSecond == 21 && Media::frameCount == 84);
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
    if (media.frameAt(-1) != 0 || media.frameAt(3) != 63
        || media.frameAt(4) != 83 || media.frameAt(100) != 83) return 3;
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> audio(format.createReaderFor(
        new juce::MemoryInputStream(media.sound(), media.soundSize(), false), true));
    if (!audio || audio->sampleRate != 48000 || audio->lengthInSamples != 192000
        || audio->numChannels != 2) return 4;
    std::cout << "84 frames per orientation at 21 fps, 4 seconds of stereo audio PASS\n";
}
