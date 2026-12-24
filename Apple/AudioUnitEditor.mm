#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreAudioKit/CoreAudioKit.h>
#import <UIKit/UIKit.h>
#import <dispatch/dispatch.h>
#include "AudioUnitRegistry.h"
#include "AudioUnitHostSigning.h"

namespace DAW::ios
{
HostSigning installedHostSigning()
{
   #if TARGET_OS_SIMULATOR
    return HostSigning::simulator;
   #else
    // One read on the first visit to the AUv3 tab, never in paint or DSP.
    static const auto result = []() -> HostSigning
    {
        @autoreleasepool
        {
            NSURL* url = NSBundle.mainBundle.executableURL;
            if (!url) return HostSigning::unknown;
            NSData* data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedAlways error:nullptr];
            if (!data.length) return HostSigning::unknown;
            const auto permission = [](std::string_view payload, bool fromProfile)
            {
                NSData* xml = [NSData dataWithBytes:payload.data() length:payload.size()];
                id plist = [NSPropertyListSerialization propertyListWithData:xml
                            options:NSPropertyListImmutable format:nullptr error:nullptr];
                if (![plist isKindOfClass:[NSDictionary class]]) return HostSigning::unknown;
                if (fromProfile)
                {
                    plist = [plist objectForKey:@"Entitlements"];
                    if (![plist isKindOfClass:[NSDictionary class]]
                        || ![[plist objectForKey:@"application-identifier"] isKindOfClass:[NSString class]])
                        return HostSigning::unknown;
                }
                id value = [plist objectForKey:@"inter-app-audio"];
                if (!value) return HostSigning::missing;
                if (![value isKindOfClass:[NSNumber class]]
                    || CFGetTypeID((__bridge CFTypeRef) value) != CFBooleanGetTypeID())
                    return HostSigning::unknown;
                return [value boolValue] ? HostSigning::requested : HostSigning::missing;
            };
            const auto request = detail::inspectHostSigning(
                {static_cast<const char*>(data.bytes), data.length},
                [&permission](std::string_view xml) { return permission(xml, false); });
            if (request != HostSigning::missing && request != HostSigning::requested) return request;
            NSURL* profileURL = [NSBundle.mainBundle URLForResource:@"embedded" withExtension:@"mobileprovision"];
            if (!profileURL) return request;
            NSData* profile = [NSData dataWithContentsOfURL:profileURL options:NSDataReadingMappedIfSafe error:nullptr];
            if (!profile.length) return request;
            return detail::diagnoseProfile(request,
                {static_cast<const char*>(profile.bytes), profile.length},
                [&permission](std::string_view xml) { return permission(xml, true); });
        }
    }();
    return result;
   #endif
}

std::vector<AudioUnitRegistration> registeredAudioUnits()
{
    std::vector<AudioUnitRegistration> components;
    @autoreleasepool
    {
        AVAudioUnitComponentManager* manager = [AVAudioUnitComponentManager sharedAudioUnitComponentManager];
        // Enumerate first, then classify by type in IOSAudioUnitCatalog. Zero
        // type, subtype, manufacturer and mask match all registered components.
        AudioComponentDescription query {};
        for (AVAudioUnitComponent* unit in [manager componentsMatchingDescription:query])
            components.push_back({unit.audioComponentDescription,
                                  juce::String::fromUTF8(unit.name.UTF8String).trim(),
                                  juce::String::fromUTF8(unit.manufacturerName.UTF8String).trim(),
                                  juce::String::fromUTF8(unit.versionString.UTF8String).trim()});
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
        // The lower-level registry and AVFAudio need not update together.
        // Coalesce both notifications without assuming either fires first.
        coreChanged = [center addObserverForName:(__bridge NSString*) kAudioComponentRegistrationsChangedNotification
                                          object:nil queue:nil usingBlock:notify];
        active = [center addObserverForName:UIApplicationDidBecomeActiveNotification
                                     object:nil queue:nil usingBlock:notify];
    }

    ~AudioUnitRegistrationWatch()
    {
        callback->refresh = [] {};
        auto* center = [NSNotificationCenter defaultCenter];
        [center removeObserver:changed];
        [center removeObserver:coreChanged];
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
    id changed = nil, coreChanged = nil, active = nil;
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
        [pendingController release];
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
    UIViewController* pendingController = nil;
    std::unique_ptr<juce::GenericAudioProcessorEditor> parameters;

    bool requestView(AudioUnit unit)
    {
        if (!unit) return false;
        constexpr auto property = kAudioUnitProperty_RequestViewController;
        using Callback = void (^)(UIViewController*);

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
                                    &callback, sizeof(callback)) == noErr;
    }

    void timerCallback() override
    {
        if (controller) syncModalVisibility();
        else if (pendingController) attachWhenIdle();
        else finish(nil);
    }

    void syncModalVisibility()
    {
        // UIKit draws above JUCE siblings in the same peer. Yield to a real
        // modal dialog without detaching the vendor view or tracking focus.
        nativeView.setVisible(!isCurrentlyBlockedByAnotherModalComponent());
    }

    void attachWhenIdle()
    {
        // A slow extension may reply after the parameter controls appeared.
        // Leave the current editor in place until any active drag has ended.
        if (parameters && juce::Desktop::getInstance().getNumDraggingMouseSources() != 0)
        {
            startTimer(100);
            return;
        }
        stopTimer();
        controller = std::exchange(pendingController, nullptr);
        parameters.reset();
        UIView* view = controller.view;
        view.clipsToBounds = YES;
        nativeView.setView(view);
        resized();
        syncModalVisibility();
        startTimerHz(15);
        repaint();
    }

    void finish(UIViewController* result)
    {
        if (controller || pendingController) return;
        stopTimer();
        if ([result view])
        {
            pendingController = [result retain];
            attachWhenIdle();
            return;
        }
        // The timeout supplies a fallback, not a deadline for a vendor UI.
        if (!parameters && !processor.getParameters().isEmpty())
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
