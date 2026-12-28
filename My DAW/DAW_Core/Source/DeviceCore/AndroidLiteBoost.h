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
    bool open (std::int32_t tid, std::int64_t target)
    {
        auto* manager = get();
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
    bool probed = false;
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
        collect.store (false, std::memory_order_release);
        stopTimer();
        reporter.reset();
        queue.discard();
        if (active && hints.available())
        {
            collect.store (true, std::memory_order_release);
            startTimer (16);
        }
    }
    bool hasSession() const noexcept { return reporter.connected(); }
    double begin() const noexcept
    {
        return collect.load (std::memory_order_acquire) ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    }
    void end (double startMs, int frames, double rate) noexcept
    {
        if (startMs <= 0.0 || frames < 1 || !(rate >= 8000 && rate <= 768000)) return;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now <= startMs || now - startMs > 500.0) return;
        // Use the delivered quantum, not graph capacity or queue length.
        // Allow 25% of the period for backend conversion and scheduling.
        queue.push ({::gettid(), static_cast<std::int64_t> (750000000.0 * frames / rate),
                     static_cast<std::int64_t> ((now - startMs) * 1000000.0), now});
    }
private:
    void timerCallback() override
    {
        if (!reporter.drain (queue, juce::Time::getMillisecondCounterHiRes()))
        {
            collect.store (false, std::memory_order_release);
            stopTimer();
            __android_log_print (ANDROID_LOG_INFO, "APEX_BOOST", "App optimizations only, audio hints unavailable");
        }
    }
    AndroidHints hints;
    CycleReporter<AndroidHints> reporter {hints};
    CycleQueue queue;
    std::atomic<bool> collect {false};
    bool active = false;
};
}
#endif
