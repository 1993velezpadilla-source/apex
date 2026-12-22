#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreAudioKit/CoreAudioKit.h>
#import <UIKit/UIKit.h>
#import <dispatch/dispatch.h>
#include "AudioUnitRegistry.h"

namespace DAW::ios
{
std::vector<AudioUnitRegistration> registeredAudioUnits()
{
    std::vector<AudioUnitRegistration> components;
    @autoreleasepool
    {
        AVAudioUnitComponentManager* manager = [AVAudioUnitComponentManager sharedAudioUnitComponentManager];
        for (OSType type : { kAudioUnitType_Effect, kAudioUnitType_MusicEffect, kAudioUnitType_Panner,
                              kAudioUnitType_MusicDevice, kAudioUnitType_Generator, kAudioUnitType_MIDIProcessor })
        {
            AudioComponentDescription query {};
            query.componentType = type;
            for (AVAudioUnitComponent* unit in [manager componentsMatchingDescription:query])
                components.push_back({unit.audioComponentDescription,
                                      juce::String::fromUTF8(unit.name.UTF8String).trim(),
                                      juce::String::fromUTF8(unit.manufacturerName.UTF8String).trim(),
                                      juce::String::fromUTF8(unit.versionString.UTF8String).trim()});
        }
    }
    return components;
}

// AVFAudio may post on a background queue or while enumerating the registry.
// Defer work to the UI queue, coalesce notification bursts, and never retain
// the scanner through either an observer block or an outstanding dispatch.
class AudioUnitRegistrationWatch final
{
public:
    explicit AudioUnitRegistrationWatch(std::function<void()> refresh)
        : callback(std::make_shared<Callback>(std::move(refresh)))
    {
        const std::weak_ptr<Callback> weak = callback;
        auto notify = ^(NSNotification*)
        {
            const auto current = weak.lock();
            if (current == nullptr || current->queued.exchange(true)) return;
            dispatch_async(dispatch_get_main_queue(), ^{
                if (const auto live = weak.lock())
                {
                    live->queued.store(false);
                    live->refresh();
                }
            });
        };
        auto* center = [NSNotificationCenter defaultCenter];
        changed = [center addObserverForName:AVAudioUnitComponentManagerRegistrationsChangedNotification
                                      object:nil queue:nil usingBlock:notify];
        active = [center addObserverForName:UIApplicationDidBecomeActiveNotification
                                     object:nil queue:nil usingBlock:notify];
    }

    ~AudioUnitRegistrationWatch()
    {
        callback->refresh = [] {};
        auto* center = [NSNotificationCenter defaultCenter];
        [center removeObserver:changed];
        [center removeObserver:active];
    }

private:
    struct Callback
    {
        explicit Callback(std::function<void()> fn) : refresh(std::move(fn)) {}
        std::function<void()> refresh;
        std::atomic<bool> queued {false};
    };
    std::shared_ptr<Callback> callback;
    id changed = nil, active = nil;
};

std::shared_ptr<AudioUnitRegistrationWatch> observeAudioUnitRegistrations(std::function<void()> refresh)
{
    return std::make_shared<AudioUnitRegistrationWatch>(std::move(refresh));
}

namespace
{
// Keep the existing APEX editor window, including its slot mix and bypass.
// The system may reply after that window (or the entire track) was deleted.
class AudioUnitEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    AudioUnitEditor(juce::AudioPluginInstance& plugin, AudioUnit unit)
        : AudioProcessorEditor(plugin)
    {
        setResizable(true, false);
        addAndMakeVisible(nativeView);
        setSize(720, 440);
        startTimer(5000);
        if (!requestView(unit))
            finish(nil);
    }

    ~AudioUnitEditor() override
    {
        stopTimer();
        nativeView.setView(nullptr);
        [controller release];
    }

    void resized() override
    {
        nativeView.setBounds(getLocalBounds());
        if (parameters)
            parameters->setBounds(getLocalBounds());
    }

    void paint(juce::Graphics& g) override
    {
        if (controller != nil || parameters)
            return;
        g.setColour(juce::Colours::white);
        g.drawFittedText(isTimerRunning() ? "Opening Audio Unit..."
                                         : "This Audio Unit exposes no parameters.",
                         getLocalBounds().reduced(8), juce::Justification::centred, 2);
    }

private:
    juce::UIViewComponent nativeView;
    UIViewController* controller = nil;
    std::unique_ptr<juce::GenericAudioProcessorEditor> parameters;

    bool requestView(AudioUnit unit)
    {
        UInt32 size = 0;
        Boolean writable = false;
        constexpr auto property = kAudioUnitProperty_RequestViewController;
        using Callback = void (^)(UIViewController*);
        if (!unit || AudioUnitGetPropertyInfo(unit, property, kAudioUnitScope_Global, 0,
                                               &size, &writable) != noErr
            || size != sizeof(Callback) || !writable)
            return false;

        // Copy only the shared handle on a possible background queue. Both
        // UIKit and the component lifetime check belong on the main queue.
        const auto target = std::make_shared<juce::Component::SafePointer<AudioUnitEditor>>(this);
        Callback callback = ^(UIViewController* result)
        {
            dispatch_async(dispatch_get_main_queue(), ^{
                if (auto* editor = target->getComponent())
                    editor->finish(result);
            });
        };
        return AudioUnitSetProperty(unit, property, kAudioUnitScope_Global, 0,
                                    &callback, size) == noErr;
    }

    void timerCallback() override { finish(nil); }

    void finish(UIViewController* result)
    {
        // Resolve once. A stalled extension must not replace the controls
        // underneath the user if it eventually replies after the timeout.
        if (!isTimerRunning())
            return;
        stopTimer();
        if (auto* view = [result view])
        {
            controller = [result retain];
            view.clipsToBounds = YES;
            nativeView.setView(view);
        }
        else if (!processor.getParameters().isEmpty())
        {
            parameters = std::make_unique<juce::GenericAudioProcessorEditor>(processor);
            addAndMakeVisible(*parameters);
        }
        resized();
        repaint();
    }
};
}

juce::AudioProcessorEditor* tryCreateAudioUnitEditor(juce::AudioPluginInstance& plugin)
{
    struct Visitor final : juce::ExtensionsVisitor
    {
        void visitAudioUnitClient(const AudioUnitClient& client) override
        {
            unit = client.getAudioUnitHandle();
        }
        AudioUnit unit = nullptr;
    } visitor;

    plugin.getExtensions(visitor);
    return visitor.unit != nullptr ? new AudioUnitEditor(plugin, visitor.unit) : nullptr;
}
}
