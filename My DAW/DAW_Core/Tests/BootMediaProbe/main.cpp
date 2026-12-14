#include <JuceHeader.h>
#include "../../Source/UICore/BootEyeView.h"
#include "../../Source/SplashScreen.h"
#include <iostream>
int main()
{
    DAW::BootMedia media;
    if (!media.valid()) return 1;
    for (int i = 0; i < 144; ++i)
    {
        auto frame = media.frame(i);
        if (frame.getWidth() != 640 || frame.getHeight() != 366) return 2;
    }
    if (media.frameAt(-1) != 0 || media.frameAt(6) != 143
        || media.frameAt(100) != 143 || media.frameAt(2.5) != 60) return 3;
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> audio(format.createReaderFor(
        new juce::MemoryInputStream(media.sound(), media.soundSize(), false), true));
    if (!audio || audio->sampleRate != 22050 || audio->lengthInSamples != 132300
        || audio->numChannels != 2) return 4;
    std::cout << "144 embedded frames decode; timing and stereo WAV duration PASS\n";
}
