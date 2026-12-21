#include "DeviceCore/IOSMicrophone.h"
#include <juce_audio_devices/juce_audio_devices.h>
#import <AVFoundation/AVFoundation.h>
#import <dispatch/dispatch.h>

namespace DAW::ios
{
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
