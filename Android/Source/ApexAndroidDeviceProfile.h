#pragma once

namespace juce::apexAndroidProfile
{
constexpr int tileEdge = 384;

constexpr bool controlTile(int x, int y) noexcept
{
    return x < tileEdge || y < tileEdge;
}

constexpr int tileHeight(bool compact, int x, int y) noexcept
{
    return compact && controlTile(x, y) ? tileEdge / 2 : tileEdge;
}

// A splash or fallback can cover the screen before the first timeline
// frame. Wait for actual exposed edges before reserving their pixel copies.
// Once created, keep each copy in sync through overlays and layout changes.
constexpr bool compareExposedTile(bool compact, bool direct, bool allocated, int x, int y) noexcept
{
    return !compact || direct || allocated || controlTile(x, y);
}

// Use installed RAM, never the free memory left by the current project.
// An unavailable RAM reading is not itself evidence of a low-end device.
constexpr bool lowMemoryClass(int totalMiB, bool lowRamDevice) noexcept
{
    return lowRamDevice || (totalMiB > 0 && totalMiB <= 2048);
}

// Use the smaller control tiles on 4 GiB phones too. Keep transport and
// selection timing at full speed unless Android reports a low-memory device.
struct GraphicsPolicy
{
    bool compactTiles;
    bool reducedAnimation;
};

constexpr GraphicsPolicy graphicsPolicy(int totalMiB, bool lowRamDevice) noexcept
{
    const bool low = lowMemoryClass(totalMiB, lowRamDevice);
    return { low || (totalMiB > 0 && totalMiB <= 4096), low };
}

#if defined(JUCE_ANDROID) && JUCE_ANDROID
// Included by the Android GUI module after JUCE's JNI bindings.
#define JNI_CLASS_MEMBERS(METHOD, STATICMETHOD, FIELD, STATICFIELD, CALLBACK) \
    METHOD (isLowRamDevice, "isLowRamDevice", "()Z")
DECLARE_JNI_CLASS (ProfileActivityManager, "android/app/ActivityManager")
#undef JNI_CLASS_MEMBERS

#if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
// Compare both graphics policies on the same disposable x86 emulator.
#define JNI_CLASS_MEMBERS(METHOD, STATICMETHOD, FIELD, STATICFIELD, CALLBACK) \
    METHOD (getIntent, "getIntent", "()Landroid/content/Intent;")
DECLARE_JNI_CLASS (ProfileActivity, "android/app/Activity")
#undef JNI_CLASS_MEMBERS
#define JNI_CLASS_MEMBERS(METHOD, STATICMETHOD, FIELD, STATICFIELD, CALLBACK) \
    METHOD (getBooleanExtra, "getBooleanExtra", "(Ljava/lang/String;Z)Z")
DECLARE_JNI_CLASS (ProfileIntent, "android/content/Intent")
#undef JNI_CLASS_MEMBERS

static bool referenceGraphics(JNIEnv* env) noexcept
{
    const auto activity = getMainActivity();
    if (activity == nullptr)
        return false;
    const LocalRef<jobject> intent(env->CallObjectMethod(activity.get(), ProfileActivity.getIntent));
    if (intent == nullptr)
        return false;
    return env->CallBooleanMethod(intent.get(), ProfileIntent.getBooleanExtra,
        javaString("apex_reference_graphics").get(), JNI_FALSE) == JNI_TRUE;
}
#endif

// First call from the UI peer after attachment. No activity, service or
// thread-local JNIEnv is retained across frames or configuration changes.
static GraphicsPolicy deviceGraphics(JNIEnv* env) noexcept
{
    if (env == nullptr)
        return {};

    static const auto policy = [env]() -> GraphicsPolicy
    {
       #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
        if (referenceGraphics(env))
            return {};
       #endif
        const int totalMiB = SystemStats::getMemorySizeInMegabytes();
        const auto byRam = graphicsPolicy(totalMiB, false);
        if (byRam.reducedAnimation || env->ExceptionCheck())
            return byRam;

        const auto failed = [env]
        {
            if (!env->ExceptionCheck())
                return false;
            env->ExceptionClear();
            return true;
        };
        const auto context = getAppContext();
        if (failed() || context == nullptr)
            return byRam;
        const auto service = javaString("activity");
        if (failed() || service == nullptr)
            return byRam;
        const LocalRef<jobject> manager(env->CallObjectMethod(
            context.get(), AndroidContext.getSystemService, service.get()));
        if (failed() || manager == nullptr)
            return byRam;
        const auto markedLow = env->CallBooleanMethod(manager.get(), ProfileActivityManager.isLowRamDevice);
        return graphicsPolicy(totalMiB, !failed() && markedLow != 0);
    }();
    return policy;
}
#endif
}

#if defined(JUCE_ANDROID) && JUCE_ANDROID
namespace juce
{
bool apexAndroidLowMemoryGraphicsEnabled() noexcept
{
    return apexAndroidProfile::deviceGraphics(getEnv()).reducedAnimation;
}
}
#endif
