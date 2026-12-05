#pragma once
#include <chrono>
#include <thread>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Test-only software callback clock. No global timer resolution changes,
// process/thread priority changes, spin waiting or audio-device assumptions.
class AudioStreamingTestPacer final
{
public:
    using Clock=std::chrono::steady_clock;
    enum class Mode {standard,highResolution};
    explicit AudioStreamingTestPacer(Mode mode) noexcept:mode_(mode)
    {
#if defined(_WIN32)
        if(mode_==Mode::highResolution)
        {
            // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (Windows 10 1803+).
            // Use the numeric flag for compatibility with older SDK headers.
            timer_=CreateWaitableTimerExW(nullptr,nullptr,0x00000002,
                TIMER_MODIFY_STATE|SYNCHRONIZE);
        }
#endif
    }
    ~AudioStreamingTestPacer()
    {
#if defined(_WIN32)
        if(timer_)CloseHandle(timer_);
#endif
    }
    AudioStreamingTestPacer(const AudioStreamingTestPacer&)=delete;
    AudioStreamingTestPacer& operator=(const AudioStreamingTestPacer&)=delete;
    bool available()const noexcept
    {
        if(mode_==Mode::standard)return true;
#if defined(_WIN32)
        return timer_!=nullptr;
#else
        return false;
#endif
    }
    bool waitUntil(Clock::time_point target) noexcept
    {
        if(!available())return false;
        if(mode_==Mode::standard){std::this_thread::sleep_until(target);return true;}
#if defined(_WIN32)
        // Relative waitable timer avoids wall-clock changes. Recompute from
        // the original steady-clock target if the timer wakes early.
        for(unsigned attempt=0;attempt<8;++attempt)
        {
            const auto left=target-Clock::now();
            if(left<=Clock::duration::zero())return true;
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(left).count();
            // This harness only waits for subsecond callback deadlines.
            if(ns>1000000000ll)return false;
            LARGE_INTEGER due;
            due.QuadPart=-((ns+99)/100+1);
            if(!SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE))return false;
            if(WaitForSingleObject(timer_,1000)!=WAIT_OBJECT_0)return false;
        }
        return Clock::now()>=target;
#else
        return false;
#endif
    }
private:
    Mode mode_;
#if defined(_WIN32)
    HANDLE timer_=nullptr;
#endif
};
