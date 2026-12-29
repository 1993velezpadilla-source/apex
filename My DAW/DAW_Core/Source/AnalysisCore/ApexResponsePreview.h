#pragma once
#include <JuceHeader.h>
#include <array>
#include <functional>
#include <mutex>
#include <atomic>
#include "../UICore/GraphicsQuality.h"

// Editor-owned probe. Only a private DSP instance processes the test burst.
// Keep the latest pending settings while an active response finishes.
namespace APEX::Analysis {
class ResponsePreview final : private juce::Thread {
public:
    static constexpr int points=240, block=256, rate=44100;
    struct Frame {
        std::array<float,points> left{}, right{};
        double seconds=0;
    };
    using Render = std::function<void(Frame&,const std::function<bool()>&)>;
    ResponsePreview() : Thread("APEX effect response") {}
    ~ResponsePreview() override { signalThreadShouldExit(); notify(); stopThread(-1); }
    void request(Render render) {
        { std::lock_guard<std::mutex> lock(mutex); pending=std::move(render); ++revision; }
        if (!isThreadRunning()) startThread(juce::Thread::Priority::low);
        notify();
    }
    bool take(Frame& out) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!ready) return false;
        out=completed; ready=false; return true;
    }
    template<class Process>
    static void measure(Frame& f,double seconds,Process process,const std::function<bool()>& cancelled) {
        f.seconds=seconds;
        const int samples=int(seconds*rate);
        uint32_t seed=1;
        std::array<float,block> l{},r{};
        for (int n=0;n<samples;n+=block) {
            if (cancelled()) return;
            const int count=std::min(block,samples-n);
            for (int i=0;i<count;++i) {
                const int t=n+i;
                float signal=0;
                if (t < 1323) {
                    seed=1664525u*seed+1013904223u;
                    const float noise=float(seed>>8)/8388608.f-1.f;
                    signal=(.5f*std::cos(t*.032f)+.38f*noise)*std::exp(-t/420.f);
                }
                l[i]=r[i]=signal;
            }
            process(l.data(),r.data(),count);
            for (int i=0;i<count;++i) {
                const auto bin=size_t(int64_t(n+i)*points/samples);
                f.left[bin]=std::max(f.left[bin],std::abs(l[i]));
                f.right[bin]=std::max(f.right[bin],std::abs(r[i]));
            }
        }
    }
    static void draw(juce::Graphics& g,juce::Rectangle<float> a,const Frame& f,
                     juce::Colour leftInk,juce::Colour rightInk) {
        if(a.getWidth()<8 || a.getHeight()<5) return;
        if (::DAW::graphics::isLite() && !g.clipRegionIntersects(a.expanded(1.f).getSmallestIntegerContainer())) return;
        const float middle=a.getCentreY();
        g.setColour(rightInk.withAlpha(.15f));
        g.drawHorizontalLine(int(middle),a.getX(),a.getRight());
        for(int i=1;i<4;++i)
            g.drawVerticalLine(int(a.getX()+i*a.getWidth()/4),a.getY(),a.getBottom());
        for(int ch=0;ch<2;++ch) {
            const auto colour=ch==0?leftInk:rightInk;
            const auto& peaks=ch==0?f.left:f.right;
            juce::Path path;
            for(int i=0;i<points;++i) {
                const float level=juce::jlimit(0.f,1.f,(juce::Decibels::gainToDecibels(peaks[size_t(i)],-64.f)+64.f)/70.f);
                const float x=a.getX()+a.getWidth()*i/(points-1);
                const float y=middle+(ch==0?-1:1)*level*a.getHeight()*.49f;
                if(i==0) path.startNewSubPath(x,y); else path.lineTo(x,y);
            }
            g.setColour(colour); g.strokePath(path,juce::PathStrokeType(1.4f));
            if (!::DAW::graphics::isLite())
            {
                path.lineTo(a.getRight(),middle);path.lineTo(a.getX(),middle);path.closeSubPath();
                g.setColour(colour.withAlpha(.22f));g.fillPath(path);
            }
        }
    }
private:
    void run() override {
        while (!threadShouldExit()) {
            Render job;
            unsigned current;
            { std::lock_guard<std::mutex> lock(mutex); job=std::move(pending); current=revision.load(); }
            if (!job) { wait(-1); continue; }
            Frame result;
            // In Lite, stop obsolete preview probes between blocks. Never
            // publish a partial frame, even when the profile changes during a job.
            bool cancelled=false;
            job(result,[&]{
                if (threadShouldExit() || (DAW::graphics::isLite() && revision.load()!=current))
                    cancelled=true;
                return cancelled;
            });
            std::lock_guard<std::mutex> lock(mutex);
            if (!cancelled && !threadShouldExit()) {completed=result;ready=true;}
        }
    }
    std::mutex mutex;
    std::atomic<unsigned> revision {0};
    Render pending;
    Frame completed;
    bool ready=false;
};
}
