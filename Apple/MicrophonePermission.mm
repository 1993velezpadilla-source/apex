#include "DeviceCore/IOSMicrophone.h"
#include <juce_audio_devices/juce_audio_devices.h>
#import <AVFoundation/AVFoundation.h>
#import <dispatch/dispatch.h>

namespace DAW::ios
{
static std::string routeText(NSString* text)
{
    return text && text.UTF8String ? text.UTF8String : "";
}

AudioRoute audioRoute()
{
    AVAudioSession* session=[AVAudioSession sharedInstance];
    AVAudioSessionRouteDescription* route=session.currentRoute;
    AVAudioSessionPortDescription* active=route.inputs.firstObject;
    AudioRoute result;
    for (AVAudioSessionPortDescription* output in route.outputs)
    {
        if (!result.output.empty()) result.output+=", ";
        result.output+=routeText(output.portName);
    }
    for (AVAudioSessionPortDescription* port in session.availableInputs)
    {
        const bool selected=[port.UID isEqualToString:active.UID];
        const auto uid=routeText(port.UID);
        const auto name=routeText(port.portName);
        if (port.dataSources.count==0)
        {
            if (selected) result.current=(int)result.inputs.size();
            result.inputs.push_back({uid,{},name});
            continue;
        }
        for (AVAudioSessionDataSourceDescription* source in port.dataSources)
        {
            const auto sourceID=routeText(source.dataSourceID.stringValue);
            if (selected && ([source.dataSourceID isEqualToNumber:active.selectedDataSource.dataSourceID]
                             || (!active.selectedDataSource && port.dataSources.count==1)))
                result.current=(int)result.inputs.size();
            result.inputs.push_back({uid,sourceID,name+" / "+routeText(source.dataSourceName)});
        }
    }
    return result;
}

std::string selectInput(const InputRoute& choice)
{
    AVAudioSession* session=[AVAudioSession sharedInstance];
    NSError* error=nil;
    // Re-resolve on each request. An unplugged USB device must not cause
    // the next port in the list to receive an old selection.
    for (AVAudioSessionPortDescription* port in session.availableInputs)
    {
        if (choice.port!=routeText(port.UID)) continue;
        AVAudioSessionDataSourceDescription* source=nil;
        if (!choice.source.empty())
        {
            for (AVAudioSessionDataSourceDescription* candidate in port.dataSources)
                if (choice.source==routeText(candidate.dataSourceID.stringValue)) { source=candidate; break; }
            if (!source) break;
        }
        if (source && ![port setPreferredDataSource:source error:&error])
            return routeText(error.localizedDescription ?: @"Microphone source unavailable");
        if (![session setPreferredInput:port error:&error])
            return routeText(error.localizedDescription ?: @"Microphone input unavailable");
        return {};
    }
    return "Input disconnected. Choose an available microphone.";
}

std::string restoreSystemOutput()
{
    NSError* error=nil;
    if (![[AVAudioSession sharedInstance] overrideOutputAudioPort:AVAudioSessionPortOverrideNone error:&error])
        return routeText(error.localizedDescription ?: @"System output unavailable");
    return {};
}

static OutputPath outputPath(AVAudioSessionRouteDescription* route)
{
    if (route.outputs.count == 0) return OutputPath::unavailable;
    for (AVAudioSessionPortDescription* port in route.outputs)
        if ([port.portType isEqualToString:AVAudioSessionPortBuiltInSpeaker]
            || [port.portType isEqualToString:AVAudioSessionPortBuiltInReceiver]) return OutputPath::builtIn;
    return OutputPath::external;
}

void watchHeadphoneRemoval(std::function<void()> callback)
{
    // The app owns one MainComponent. Remove the observer on shutdown
    // before tearing down the track manager. Never touch tracks on the audio thread.
    static id token=nil;
    NSNotificationCenter* center=[NSNotificationCenter defaultCenter];
    if (token) { [center removeObserver:token]; token=nil; }
    if (!callback) return;
    token=[center addObserverForName:AVAudioSessionRouteChangeNotification object:nil
        queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* note)
    {
        AVAudioSessionRouteDescription* old=note.userInfo[AVAudioSessionRouteChangePreviousRouteKey];
        const auto reason=[note.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue];
        if (shouldStopMonitoring(outputPath(old), outputPath([AVAudioSession sharedInstance].currentRoute),
                                 reason == AVAudioSessionRouteChangeReasonOldDeviceUnavailable))
            callback();
    }];
}

bool microphoneGranted()
{
    return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]
        == AVAuthorizationStatusAuthorized;
}

int activeInputChannels(const juce::AudioDeviceManager& manager)
{
    // The manager is read-only here. JUCE returns a mutable device and
    // AudioIODevice::isOpen() is a non-const virtual method.
    auto* device = manager.getCurrentAudioDevice();
    return device && device->isOpen() && microphoneGranted()
        ? device->getActiveInputChannels().countNumberOfSetBits() : 0;
}

void resolveMicrophoneAccess(std::function<void(bool)> completion)
{
    const auto status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
    if (status != AVAuthorizationStatusNotDetermined)
    {
        completion(status == AVAuthorizationStatusAuthorized);
        return;
    }

    // AVFoundation may reply off the main thread. Keep all GUI and device
    // access on the main queue, including the SafePointer lifetime check.
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL granted)
    {
        dispatch_async(dispatch_get_main_queue(), ^{ completion(granted != NO); });
    }];
}
}
