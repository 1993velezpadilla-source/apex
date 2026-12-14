#pragma once
#include <JuceHeader.h>
#include "BootMedia.h"

namespace DAW {
// Startup-only owner. It releases its device before MainComponent opens DAW audio.
class BootEyeView final : public juce::Component, private juce::Timer
{
public:
    BootEyeView()
    {
        setOpaque(true);
        media = std::make_unique<BootMedia>();
        image = media->frame(0);
        if (media->valid())
        {
            juce::WavAudioFormat format;
            reader.reset(format.createReaderFor(new juce::MemoryInputStream(
                media->sound(), media->soundSize(), false), true));
            if (reader)
            {
                source = std::make_unique<juce::AudioFormatReaderSource>(reader.release(), true);
                transport.setSource(source.get(), 0, nullptr,
                                    source->getAudioFormatReader()->sampleRate);
                player.setSource(&transport);
                const auto error = device.initialise(0, 2, nullptr, true);
                if (error.isEmpty())
                {
                    device.addAudioCallback(&player);
                    transport.start();
                }
                else juce::Logger::writeToLog("[APEX BOOT] Output unavailable: " + error);
            }
        }
        started = juce::Time::getMillisecondCounterHiRes();
        startTimerHz(24);
    }
    ~BootEyeView() override { releaseAudio(); }
    void releaseAudio()
    {
        stopTimer();
        transport.stop();
        device.removeAudioCallback(&player);
        player.setSource(nullptr);
        transport.setSource(nullptr);
        device.closeAudioDevice();
        source.reset();
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black);
        if (image.isValid())
        {
            // Match the approved portrait and widescreen framing.
            const float scale = juce::jmin(getWidth() / (getWidth() < getHeight() ? 548.6f : 975.2f),
                                           getHeight() / 548.6f);
            const auto box = juce::Rectangle<float>(640 * scale, 366 * scale)
                                 .withCentre(getLocalBounds().getCentre().toFloat());
            g.drawImage(image, box);
        }
    }
private:
    void timerCallback() override
    {
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - started;
        const int frame = media->frameAt(elapsed / 1000.0);
        if (frame != current)
        {
            image = media->frame(frame);
            current = frame;
            repaint();
        }
        if (elapsed >= BootMedia::durationMs) releaseAudio();
    }
    std::unique_ptr<BootMedia> media;
    juce::Image image;
    int current = 0;
    double started = 0;
    std::unique_ptr<juce::AudioFormatReader> reader;
    std::unique_ptr<juce::AudioFormatReaderSource> source;
    juce::AudioTransportSource transport;
    juce::AudioSourcePlayer player;
    juce::AudioDeviceManager device;
};
}
