// Built as Objective-C++ only in the iPhone/iPad application target.
#import <UIKit/UIKit.h>

@interface ApexFilesDelegate : UIResponder <UIApplicationDelegate>
{
    NSObject<UIApplicationDelegate>* juceDelegate;
}
@end

@implementation ApexFilesDelegate
- (id)init
{
    if ((self = [super init]))
        juceDelegate = [[NSClassFromString(@"JuceAppStartupDelegate") alloc] init];
    return self;
}
- (void)dealloc
{
    [juceDelegate release];
    [super dealloc];
}
- (BOOL)respondsToSelector:(SEL)selector
{
    return [super respondsToSelector:selector] || [juceDelegate respondsToSelector:selector];
}
- (id)forwardingTargetForSelector:(SEL)selector
{
    return [juceDelegate respondsToSelector:selector] ? juceDelegate : [super forwardingTargetForSelector:selector];
}
- (BOOL)application:(UIApplication*)application openURL:(NSURL*)file options:(NSDictionary*)options
{
    if (![file isFileURL]) return NO;
    const auto ext = juce::String::fromUTF8([[file pathExtension] UTF8String]);
    if (!ext.equalsIgnoreCase("apexzip") && !ext.equalsIgnoreCase("dawproj")) return NO;
    auto* app = dynamic_cast<DAW_CoreApplication*>(juce::JUCEApplication::getInstance());
    if (app == nullptr) return NO;
    const BOOL scoped = [file startAccessingSecurityScopedResource];
    NSData* bookmark = [file bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nullptr];
    juce::URL url(juce::String::fromUTF8([[file absoluteString] UTF8String]));
    if (bookmark != nil) setURLBookmark(url, [bookmark retain]);
    if (scoped) [file stopAccessingSecurityScopedResource];
    if (scoped && bookmark == nil) return NO;
    app->openAppleProject(url);
    return YES;
}
@end
