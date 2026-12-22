// A real, out-of-process effect for the simulator's APEX hosting test.
// No shared code or process-local component registration with the host.
#import <AudioToolbox/AudioToolbox.h>
#import <AudioToolbox/AUAudioUnitImplementation.h>
#import <AVFAudio/AVFAudio.h>
#if AX_FIXTURE_UI
#import <CoreAudioKit/CoreAudioKit.h>
#import <UIKit/UIKit.h>
#endif

enum { AXMaxFrames = 8192 };
typedef struct {
    float input[2][AXMaxFrames];
    float output[2][AXMaxFrames];
} AXRenderStorage;

@interface AXHalfGainUnit : AUAudioUnit
@end

@implementation AXHalfGainUnit {
    AUAudioUnitBusArray *_inputs;
    AUAudioUnitBusArray *_outputs;
    AXRenderStorage _storage;
}

- (instancetype)initWithComponentDescription:(AudioComponentDescription)desc
                                    options:(AudioComponentInstantiationOptions)options
                                      error:(NSError **)error {
    self = [super initWithComponentDescription:desc options:options error:error];
    if (!self) return nil;

    AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100 channels:2];
    AUAudioUnitBus *input = [[AUAudioUnitBus alloc] initWithFormat:format error:error];
    if (!input) return nil;
    AUAudioUnitBus *output = [[AUAudioUnitBus alloc] initWithFormat:format error:error];
    if (!output) return nil;
    input.supportedChannelCounts = @[@2];
    output.supportedChannelCounts = @[@2];
    _inputs = [[AUAudioUnitBusArray alloc] initWithAudioUnit:self
        busType:AUAudioUnitBusTypeInput busses:@[input]];
    _outputs = [[AUAudioUnitBusArray alloc] initWithAudioUnit:self
        busType:AUAudioUnitBusTypeOutput busses:@[output]];
    self.maximumFramesToRender = AXMaxFrames;
    return self;
}

- (AUAudioUnitBusArray *)inputBusses { return _inputs; }
- (AUAudioUnitBusArray *)outputBusses { return _outputs; }
- (NSArray<NSNumber *> *)channelCapabilities { return @[@2, @2]; }

- (BOOL)shouldChangeToFormat:(AVAudioFormat *)format forBus:(AUAudioUnitBus *)bus {
    return format.commonFormat == AVAudioPCMFormatFloat32 && !format.isInterleaved
        && format.channelCount == 2 && [super shouldChangeToFormat:format forBus:bus];
}

- (AUInternalRenderBlock)internalRenderBlock {
    // The AU owns these buffers for its entire lifetime. Never allocate or
    // message an Objective-C object in the render block.
    AXRenderStorage *storage = &_storage;
    return ^AUAudioUnitStatus(AudioUnitRenderActionFlags *flags, const AudioTimeStamp *time,
                             AUAudioFrameCount frames, NSInteger bus, AudioBufferList *output,
                             const AURenderEvent *events, __unsafe_unretained AURenderPullInputBlock pull) {
        if (bus != 0) return kAudioUnitErr_InvalidElement;
        if (frames > AXMaxFrames) return kAudioUnitErr_TooManyFramesToProcess;
        if (!pull) return kAudioUnitErr_NoConnection;
        if (!output || output->mNumberBuffers != 2) return kAudioUnitErr_FormatNotSupported;
        if (frames == 0) return noErr;

        UInt32 bytes = frames * sizeof(float);
        struct { UInt32 count; AudioBuffer channels[2]; } input = {
            2, { { 1, bytes, storage->input[0] }, { 1, bytes, storage->input[1] } }
        };
        AUAudioUnitStatus result = pull(flags, time, frames, 0, (AudioBufferList *)&input);
        if (result != noErr) return result;
        if (input.count != 2) return kAudioUnitErr_FormatNotSupported;
        for (int c = 0; c < 2; ++c) {
            AudioBuffer *src = &input.channels[c], *dst = &output->mBuffers[c];
            if (!src->mData || src->mDataByteSize < bytes || src->mNumberChannels != 1
                || (dst->mData && dst->mDataByteSize < bytes))
                return kAudioUnitErr_FormatNotSupported;
            if (!dst->mData) dst->mData = storage->output[c];
            dst->mNumberChannels = 1;
            dst->mDataByteSize = bytes;
            const float *in = src->mData;
            float *out = dst->mData;
            for (UInt32 i = 0; i < frames; ++i) out[i] = 0.5f * in[i];
        }
        return noErr;
    };
}
@end

#if AX_FIXTURE_UI
@interface AXHalfGainFactory : AUViewController <AUAudioUnitFactory>
#else
@interface AXHalfGainFactory : NSObject <AUAudioUnitFactory>
#endif
@end

@implementation AXHalfGainFactory
#if AX_FIXTURE_UI
- (void)loadView {
    UILabel *meter = [[UILabel alloc] initWithFrame:CGRectMake(0, 0, 360, 200)];
    meter.backgroundColor = UIColor.systemIndigoColor;
    meter.textColor = UIColor.whiteColor;
    meter.textAlignment = NSTextAlignmentCenter;
    meter.text = @"Xziel Half Gain  50%";
    meter.accessibilityIdentifier = @"AXHalfGainEditor";
    self.view = meter;
}
#else
- (void)beginRequestWithExtensionContext:(NSExtensionContext *)context {
    // Non-UI extension. The factory handles all setup on instantiation.
}
#endif

- (AUAudioUnit *)createAudioUnitWithComponentDescription:(AudioComponentDescription)desc
                                                  error:(NSError **)error {
    return [[AXHalfGainUnit alloc] initWithComponentDescription:desc options:0 error:error];
}
@end
