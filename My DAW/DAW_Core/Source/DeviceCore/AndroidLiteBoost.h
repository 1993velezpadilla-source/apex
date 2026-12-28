#pragma once
#if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
#include "LiteBoostCore.h"
#include <android/log.h>
#include <dlfcn.h>
#include <unistd.h>

struct APerformanceHintManager;
struct APerformanceHintSession;

namespace DAW::lite
{
// Resolve the API 33 NDK functions lazily. Keep the APK loadable on older
// Android releases and devices without performance hint support.
class AndroidHints
{
public:
    ~AndroidHints() { close(); if (lib) dlclose (lib); }
    bool available()
    {
        if (!probed)
        {
            probed = true;
            lib = dlopen ("libandroid.so", RTLD_NOW | RTLD_LOCAL);
            if (lib)
            {
                get = reinterpret_cast<decltype(get)> (dlsym (lib, "APerformanceHint_getManager"));
                create = reinterpret_cast<decltype(create)> (dlsym (lib, "APerformanceHint_createSession"));
                release = reinterpret_cast<decltype(release)> (dlsym (lib, "APerformanceHint_closeSession"));
                set = reinterpret_cast<decltype(set)> (dlsym (lib, "APerformanceHint_updateTargetWorkDuration"));
                submit = reinterpret_cast<decltype(submit)> (dlsym (lib, "APerformanceHint_reportActualWorkDuration"));
            }
        }
        return get && create && release && set && submit;
    }
    bool ready()
    {
        if (!available()) return false;
        if (!checkedManager)
        {
            checkedManager = true;
            manager = get();
            if (!manager)
                __android_log_print (ANDROID_LOG_INFO, "APEX_BOOST", "App optimizations only, no Android hint manager");
        }
        return manager != nullptr;
    }
    bool open (std::int32_t tid, std::int64_t target)
    {
        if (manager == nullptr) return false;
        session = create (manager, &tid, 1, target);
        if (session) __android_log_print (ANDROID_LOG_INFO, "APEX_BOOST", "Android audio hint session opened");
        return session != nullptr;
    }
    bool update (std::int64_t ns) { return set (session, ns) == 0; }
    bool report (std::int64_t ns) { return submit (session, ns) == 0; }
    void close()
    {
        if (session) release (session);
        session = nullptr;
    }
private:
    bool probed = false, checkedManager = false;
    APerformanceHintManager* manager = nullptr;
    void* lib = nullptr;
    APerformanceHintSession* session = nullptr;
    APerformanceHintManager* (*get)() = nullptr;
    APerformanceHintSession* (*create)(APerformanceHintManager*, const std::int32_t*, std::size_t, std::int64_t) = nullptr;
    void (*release)(APerformanceHintSession*) = nullptr;
    int (*set)(APerformanceHintSession*, std::int64_t) = nullptr;
    int (*submit)(APerformanceHintSession*, std::int64_t) = nullptr;
};

class AndroidLiteBoost final : private juce::Timer
{
public:
    ~AndroidLiteBoost() override { setActive (false); }
    void setActive (bool playing)
    {
        if (active == playing) return;
        active = playing;
        gate.stop();
        stopTimer();
        reporter.reset();
        queue.discard();
        if (active && hints.ready())
        {
            gate.arm();
            startTimer (16);
        }
    }
    bool hasSession() const noexcept { return reporter.connected(); }
    void completed (std::int64_t startTicks, int frames, double rate) noexcept
    {
        if (!gate.take() || startTicks <= 0 || frames < 1 || !(rate >= 8000 && rate <= 768000)) return;
        const auto endTicks = juce::Time::getHighResolutionTicks();
        if (endTicks <= startTicks) return;
        const double msPerTick = 1000.0 / juce::Time::getHighResolutionTicksPerSecond();
        const double elapsed = double (endTicks - startTicks) * msPerTick;
        if (!(elapsed > 0.0 && elapsed <= 500.0)) return;
        // Use the complete delivered period, not the final JUCE slice.
        // Reserve 25% for output conversion and scheduling.
        queue.push ({::gettid(), static_cast<std::int64_t> (750000000.0 * frames / rate),
                     static_cast<std::int64_t> (elapsed * 1000000.0), double (endTicks) * msPerTick});
    }
private:
    void timerCallback() override
    {
        const double now = double (juce::Time::getHighResolutionTicks())
                         * (1000.0 / juce::Time::getHighResolutionTicksPerSecond());
        if (!reporter.drain (queue, now))
        {
            gate.stop();
            stopTimer();
            __android_log_print (ANDROID_LOG_INFO, "APEX_BOOST", "App optimizations only, audio hints unavailable");
        }
        else
            gate.arm();
    }
    AndroidHints hints;
    CycleReporter<AndroidHints> reporter {hints};
    CycleQueue queue;
    SampleGate gate;
    bool active = false;
};
}
#endif
