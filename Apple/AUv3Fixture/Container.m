// Standalone simulator-only application containing the AUv3 test extension.
#import <UIKit/UIKit.h>
#import <AudioToolbox/AudioToolbox.h>

@interface AXFixtureDelegate : UIResponder <UIApplicationDelegate>
@property (nonatomic, strong) UIWindow *window;
@end

@implementation AXFixtureDelegate
- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)options {
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [UIViewController new];
    [self.window makeKeyAndVisible];
    [self checkRegistration:40];
    return YES;
}

// Poll for the real component registration before the separate APEX process
// starts. APEX itself must still discover, load and process the effect.
- (void)checkRegistration:(int)remaining {
    AudioComponentDescription wanted = { kAudioUnitType_Effect, 'AxHf', 'Xzil', 0, 0 };
    AudioComponent component = AudioComponentFindNext(NULL, &wanted);
    AudioComponentDescription found = {0};
    if (component && AudioComponentGetDescription(component, &found) == noErr
        && (found.componentFlags & kAudioComponentFlag_IsV3AudioUnit) != 0) {
        NSString *marker = [NSTemporaryDirectory() stringByAppendingPathComponent:@"ax-fixture-ready"];
        [@"aufx/AxHf/Xzil" writeToFile:marker atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    } else if (remaining > 0) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 4), dispatch_get_main_queue(), ^{
            [self checkRegistration:remaining - 1];
        });
    }
}
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([AXFixtureDelegate class]));
    }
}
