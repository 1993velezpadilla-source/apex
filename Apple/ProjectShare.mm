// macOS uses an AppKit sharing picker anchored to APEX's own NSView.
// The retained picker owns the URL while the user chooses a service.
#import <AppKit/AppKit.h>
#include "ProjectCore/ProjectShare.h"

namespace DAW::ProjectShare
{
static NSSharingServicePicker* picker = nil;

void shutdown()
{
    [picker release];
    picker = nil;
}

bool showNative(juce::Component& parent, const juce::File& package)
{
    auto* peer = parent.getPeer();
    if (!peer) return false;
    NSView* view = static_cast<NSView*>(peer->getNativeHandle());
    if (!view || !view.window) return false;
    NSURL* file = [NSURL fileURLWithPath:[NSString stringWithUTF8String:package.getFullPathName().toRawUTF8()]];
    if ([NSSharingService sharingServicesForItems:@[file]].count == 0) return false;
    shutdown();
    picker = [[NSSharingServicePicker alloc] initWithItems:@[file]];
    if (!picker) return false;
    const auto bounds = view.bounds;
    [picker showRelativeToRect:NSMakeRect(NSMidX(bounds), NSMidY(bounds), 1, 1)
                        ofView:view preferredEdge:NSRectEdgeMaxY];
    return true;
}
}
