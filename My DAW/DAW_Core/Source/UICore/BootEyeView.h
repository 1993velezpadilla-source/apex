#pragma once
#include <JuceHeader.h>
#if defined(APEX_LITE) && APEX_LITE
#include "ApexBrand.h"

// No movie decode, playback device or timer while the first Lite window mounts.
namespace DAW {
class BootEyeView final : public juce::Component
{
public:
    BootEyeView() { setOpaque(true); }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(lite::canvas);
        const auto b = getLocalBounds().toFloat();
        const auto w = juce::jmin(228.f, b.getWidth()*.62f, b.getHeight()*1.2f);
        lite::eye(g, b.withSizeKeepingCentre(w*.68f,w*.30f).translated(0,-w*.12f));
        ApexBrand::get().wordmark(g, b.withSizeKeepingCentre(w,w*.2f).translated(0,w*.20f), false);
    }
};
}
#else
#include "ApexBrand.h"
#include "BootMedia.h"
#include "BootAudioHandoff.h"

namespace DAW {
// Startup-only owner. It releases its device before MainComponent opens DAW audio.
class BootEyeView final : public juce::Component, private juce::Timer
{
public:
    BootEyeView()
    {
        setOpaque(true);
        if (lightweight) { released = true; return; }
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
                    BootAudioHandoff::begin([this] { releaseAudio(); });
                }
                else juce::Logger::writeToLog("[APEX BOOT] Output unavailable: " + error);
            }
        }
        started = juce::Time::getMillisecondCounterHiRes();
        startTimerHz(BootMedia::framesPerSecond);
    }
    ~BootEyeView() override
    {
        BootAudioHandoff::finish(false);
        releaseAudio();
    }
    bool isLightweight() const noexcept { return lightweight; }
    int remainingMs(int deadline) const
    {
        return juce::jmax(1, int(std::ceil(deadline - (juce::Time::getMillisecondCounterHiRes() - started))));
    }
    void releaseAudio()
    {
        stopTimer();
        if (released) return;
        released = true;
        transport.stop();
        device.removeAudioCallback(&player);
        player.setSource(nullptr);
        transport.setSource(nullptr);
        device.closeAudioDevice();
        source.reset();
    }
    void resized() override
    {
        const bool vertical = getWidth() < getHeight();
        if (portrait != vertical && media)
        {
            portrait = vertical;
            image = media->frame(current, portrait);
        }
    }
    void paint(juce::Graphics& g) override
    {
        if (lightweight)
        {
            g.fillAll(lite::canvas);
            auto b = getLocalBounds().toFloat();
            const auto w = juce::jmin(228.f, b.getWidth()*.62f, b.getHeight()*1.2f);
            lite::eye(g, b.withSizeKeepingCentre(w*.68f,w*.30f).translated(0,-w*.12f));
            ApexBrand::get().wordmark(g, b.withSizeKeepingCentre(w,w*.2f).translated(0,w*.20f), false);
            return;
        }
        g.fillAll(juce::Colours::black);
        if (image.isValid())
            g.drawImageWithin(image, 0, 0, getWidth(), getHeight(),
                              juce::RectanglePlacement::centred);
    }
private:
    const bool lightweight = graphics::isLite();
    void timerCallback() override
    {
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - started;
        const int frame = media->frameAt(elapsed / 1000.0);
        if (frame != current)
        {
            image = media->frame(frame, portrait);
            current = frame;
            repaint();
        }
        if (elapsed >= BootMedia::durationMs) stopTimer();
    }
    std::unique_ptr<BootMedia> media;
    juce::Image image;
    int current = 0;
    bool portrait = false, released = false;
    double started = 0;
    std::unique_ptr<juce::AudioFormatReader> reader;
    std::unique_ptr<juce::AudioFormatReaderSource> source;
    juce::AudioTransportSource transport;
    juce::AudioSourcePlayer player;
    juce::AudioDeviceManager device;
};
}
#endif
