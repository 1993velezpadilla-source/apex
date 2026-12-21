#pragma once

// Included by Main.cpp only for the simulator. The test starts on the JUCE
// message thread after the real DAW has replaced the opening movie.
#import <UIKit/UIKit.h>

struct ApexMobileDisplayTest : std::enable_shared_from_this<ApexMobileDisplayTest>
{
    explicit ApexMobileDisplayTest(MainComponent* component) : daw(component) {}

    juce::Component::SafePointer<MainComponent> daw;
    int step = -1;
    int ticks = 0;
    bool requested = false;
    int stable = 0;

    static NSString* output(NSString* name)
    {
        return [NSTemporaryDirectory() stringByAppendingPathComponent:name];
    }

    static void fail(NSString* reason)
    {
        [reason writeToFile:output(@"apex-display-error") atomically:YES
                   encoding:NSUTF8StringEncoding error:nullptr];
    }

    static UIWindow* keyWindow()
    {
        for (UIScene* scene in [UIApplication sharedApplication].connectedScenes)
        {
            if (scene.activationState != UISceneActivationStateForegroundActive
                || ![scene isKindOfClass:[UIWindowScene class]]) continue;
            for (UIWindow* window in ((UIWindowScene*) scene).windows)
                if (window.isKeyWindow) return window;
        }
        return nil;
    }

    void schedule(int delayMs = 250)
    {
        juce::Timer::callAfterDelay(delayMs, [self = shared_from_this()] { self->tick(); });
    }

    static NSArray* box(const juce::Component* view)
    {
        if (view == nullptr || !view->isShowing()) return @[];
        const auto rect = view->getScreenBounds();
        return @[@(rect.getX()), @(rect.getY()), @(rect.getWidth()), @(rect.getHeight())];
    }

    void tick()
    {
        @autoreleasepool
        {
            if (++ticks > 120 || daw == nullptr)
                return fail([NSString stringWithFormat:@"Timed out or lost the main view at stage %d", step]);
            UIWindow* window = keyWindow();
            if (window == nil || !daw->isShowing()) return schedule();

            if (step < 0)
            {
                if (!daw->startupSurfaceReady()) return schedule();
                daw->startupPanel_->dismiss();
                ++step;
                return schedule(750);
            }

            // Rotate with the mixer open. APEX must move the live mixer between
            // the portrait track headers and the floating landscape window.
            const bool portrait = step < 2 || step >= 7;
            const bool mixer = step == 1 || step == 2;
            const bool audio = step == 6 || step == 7;
            const bool panelVisible = daw->stagedAudioDevicePanel_ != nullptr
                && daw->stagedAudioDevicePanel_->isShowing();
            const CGSize size = window.bounds.size;
            if ((size.height >= size.width) != portrait)
            {
                stable = 0;
                if (!requested)
                {
                    if (@available(iOS 16.0, *))
                    {
                        requested = true;
                        const auto mask = portrait ? UIInterfaceOrientationMaskPortrait
                                                   : UIInterfaceOrientationMaskLandscapeRight;
                        auto* preferences = [[UIWindowSceneGeometryPreferencesIOS alloc]
                            initWithInterfaceOrientations:mask];
                        [window.windowScene requestGeometryUpdateWithPreferences:preferences
                            errorHandler:^(NSError* error) { ApexMobileDisplayTest::fail(error.description); }];
                        [preferences release];
                    }
                    else return fail(@"The display probe requires an iOS 16+ simulator");
                }
                return schedule();
            }

            if (daw->startupPanel_->isVisible() || daw->portraitMixerLayout() != portrait
                || daw->isMixerOpen() != mixer || panelVisible != audio || ++stable < 3)
                return schedule();

            auto* core = daw->arrangement_ ? daw->arrangement_->getCore() : nullptr;
            if (!core || !daw->trackList_) return fail(@"Missing arranger or Tracks");
            const auto& toolbar = core->getToolbar();
            const auto safe = window.safeAreaInsets;
            NSDictionary* data = @{
                @"window": @[@0, @0, @(size.width), @(size.height)],
                @"statusHidden": @(window.windowScene.statusBarManager.statusBarHidden),
                @"safe": @[@(safe.left), @(safe.top), @(safe.right), @(safe.bottom)],
                @"content": box(daw.getComponent()), @"menu": box(daw->menuBar_.get()),
                @"tracks": box(daw->trackListWindow_.get()), @"timeline": box(daw->timelineWindow_.get()),
                @"toolbar": box(&toolbar),
                @"toolbarAdd": @(!toolbar.getAddTrackButtonBounds().isEmpty()),
                @"trackAdd": @(!daw->trackList_->getQuickAddButtonScreenBounds().isEmpty()),
                @"folded": @(daw->phoneTrackHeadersFolded_),
                @"transport": box(daw->transportBar_.get()), @"mixer": box(daw->mixerWindow_.get()),
                @"audio": box(daw->stagedAudioDevicePanel_.get()),
                @"inline": @(daw->inlineMixOpen_), @"stage": @(step)
            };
            NSString* base = [NSString stringWithFormat:@"apex-display-%d", step];
            // Draw the mounted UIKit hierarchy at its real scale. Raw simulator
            // framebuffer captures can remain portrait even after an app rotates.
            UIGraphicsImageRenderer* renderer = [[UIGraphicsImageRenderer alloc] initWithSize:size];
            __block BOOL complete = NO;
            NSData* png = [renderer PNGDataWithActions:^(UIGraphicsImageRendererContext* context)
            {
                (void) context;
                complete = [window drawViewHierarchyInRect:window.bounds afterScreenUpdates:YES];
            }];
            [renderer release];
            if (!complete) return schedule();
            if (![png writeToFile:output([base stringByAppendingString:@".png"]) atomically:YES])
                return fail(@"Could not write screenshot");
            NSData* json = [NSJSONSerialization dataWithJSONObject:data options:0 error:nullptr];
            if (![json writeToFile:output([base stringByAppendingString:@".json"]) atomically:YES])
                return fail(@"Could not write layout");

            if (step == 0 || step == 2)
                DAW::ActionManager::getInstance().dispatch(DAW::ActionID::ViewToggleMixer);
            // Capture the same mounted arranger before, during and after
            // folding Tracks. Exercise the actual header button's callback.
            if (step == 3 || step == 4)
            {
                if (!daw->trackList_->onToggleHeaderWidth) return fail(@"Tracks toggle not wired");
                daw->trackList_->onToggleHeaderWidth();
            }
            // Rotate the live Core Audio settings panel and close without Apply.
            if (step == 5 || step == 7) daw->showAudioDevicePanel();
            if (++step == 9) return;
            stable = ticks = 0;
            requested = false;
            schedule();
        }
    }
};

static void startApexMobileDisplayTest(MainComponent* daw)
{
    if (juce::SystemStats::getEnvironmentVariable("APEX_DISPLAY_TEST", {}) == "1")
        std::make_shared<ApexMobileDisplayTest>(daw)->schedule(1000);
}
