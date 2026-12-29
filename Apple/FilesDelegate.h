// Built as Objective-C++ only in the iPhone/iPad application target.
#import <UIKit/UIKit.h>

// The system may freeze the app after returning from its background callback.
// Keep a finite UIKit execution grant through autosave publication and indexing.
static std::shared_ptr<void> beginAutosaveBackgroundTask()
{
    struct Grant
    {
        UIBackgroundTaskIdentifier id = UIBackgroundTaskInvalid;
        void end()
        {
            if (id != UIBackgroundTaskInvalid)
            {
                const auto completed = id;
                id = UIBackgroundTaskInvalid;
                [[UIApplication sharedApplication] endBackgroundTask:completed];
            }
        }
        ~Grant() { end(); }
    };
    auto grant = std::make_shared<Grant>();
    std::weak_ptr<Grant> weak(grant);
    grant->id = [[UIApplication sharedApplication] beginBackgroundTaskWithName:@"APEX Autosave"
        expirationHandler:^{ if (auto active = weak.lock()) active->end(); }];
    return grant;
}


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
    if (!ext.equalsIgnoreCase("apex") && !ext.equalsIgnoreCase("apexzip") && !ext.equalsIgnoreCase("dawproj")) return NO;
    auto* app = dynamic_cast<DAW_CoreApplication*>(juce::JUCEApplication::getInstance());
    if (app == nullptr) return NO;
    const BOOL scoped = [file startAccessingSecurityScopedResource];
    NSData* bookmark = [file bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nullptr];
    juce::URL url(juce::String::fromUTF8([[file absoluteString] UTF8String]));
    if (bookmark != nil) setURLBookmark(url, [bookmark retain]);
    if (scoped) [file stopAccessingSecurityScopedResource];
    if (scoped && bookmark == nil) return NO;
    app->openLaunchProject(url);
    return YES;
}
@end

// Bookmark data is written only to APEX's private origin catalog. Restoring
// the bookmark does not grant new rights; iOS validates it on access.
namespace DAW::ios
{
juce::String encodeProjectBookmark(juce::URL url)
{
    auto* bookmark = (NSData*) getURLBookmark(url);
    if (!bookmark || bookmark.length > 512 * 1024) return {};
    return juce::MemoryBlock(bookmark.bytes, bookmark.length).toBase64Encoding();
}

bool restoreProjectBookmark(juce::URL& url, const juce::String& base64)
{
    const auto length = base64.upToFirstOccurrenceOf(".", false, false);
    if (length.isEmpty() || length.length() > 6 || !length.containsOnly("0123456789")
        || length.getIntValue() <= 0 || length.getIntValue() > 512 * 1024) return false;
    juce::MemoryBlock bytes;
    if (!bytes.fromBase64Encoding(base64) || bytes.getSize() == 0 || bytes.getSize() > 512 * 1024) return false;
    NSData* bookmark = [[NSData alloc] initWithBytes:bytes.getData() length:bytes.getSize()];
    if (!bookmark) return false;
    setURLBookmark(url, bookmark); // URL owns the retained NSData
    return true;
}
}
