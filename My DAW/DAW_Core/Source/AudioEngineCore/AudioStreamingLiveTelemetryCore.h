#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <cstddef>

namespace DAW {
// Lifetime counters, not a per-device-generation certificate. Multiple
// render owners can publish; snapshots are individually atomic, not coherent
// transactions. No reset while the engine exists, no pointer to a bridge.
class AudioStreamingLiveTelemetryCore final
{
public:
    using U=std::uint64_t;
    static_assert(std::atomic<U>::is_always_lock_free,"stream telemetry requires lock-free words");
    enum class Outcome : unsigned {notTarget,disabled,busy,rejected,unavailable,mismatch,selected,protectedFallback,count};
    static constexpr std::size_t outcomes=static_cast<std::size_t>(Outcome::count);
    struct Event
    {
        Outcome outcome=Outcome::notTarget;
        U frames=0,missing=0,failed=0,padded=0,recoveryChunks=0,ticks=0;
        bool integrityFault=false;
    };
    // Only events published synchronously on this callback thread and by
    // this engine instance are correlated. Worker events are NOT covered.
    struct CallbackSummary
    {
        U events=0, faultEvents=0, selectedEvents=0;
    };
private:
    // Value-owned TLS: no pointer to a stack scope is published. The owner
    // identity is compared only, never dereferenced. Nested scopes restore
    // their parent's complete state; no heap or synchronization.
    struct ScopeState {
        std::uintptr_t owner=0;
        U depth=0;
        CallbackSummary summary{};
    };
    static ScopeState& activeState() noexcept {
        static thread_local ScopeState state{};
        return state;
    }
public:
    class CallbackScope final
    {
    public:
        CallbackScope(const AudioStreamingLiveTelemetryCore* owner,bool enabled) noexcept
            : enabled_(enabled)
        {
            if(enabled_) {
                auto& state=activeState();
                previous_=state;
                depth_=state.depth+1;
                state={reinterpret_cast<std::uintptr_t>(owner),depth_,{}};
            }
        }
        ~CallbackScope() noexcept { if(enabled_) activeState()=previous_; }
        CallbackScope(const CallbackScope&)=delete;
        CallbackScope& operator=(const CallbackScope&)=delete;
        CallbackSummary summary() const noexcept {
            if(!enabled_) return {};
            const auto& state=activeState();
            return state.depth==depth_?state.summary:CallbackSummary{};
        }
    private:
        bool enabled_;
        U depth_=0;
        ScopeState previous_{};
    };
    struct Snapshot
    {
        std::array<U,outcomes> calls{};
        U selectedFrames=0,missing=0,failed=0,padded=0,recoveryChunks=0,integrityFaults=0,totalTicks=0;
    };
    AudioStreamingLiveTelemetryCore()noexcept
    {for(auto& a:calls_)a.store(0,std::memory_order_relaxed);}
    void add(const Event& event)noexcept
    {
        const auto i=static_cast<std::size_t>(event.outcome);
        if(i>=outcomes)return;
        auto& scope=activeState();
        if(scope.depth && scope.owner==reinterpret_cast<std::uintptr_t>(this)) {
            auto& summary=scope.summary;
            ++summary.events;
            if(event.outcome==Outcome::selected) ++summary.selectedEvents;
            if(event.outcome==Outcome::busy || event.outcome==Outcome::rejected ||
               event.outcome==Outcome::unavailable || event.outcome==Outcome::mismatch ||
               event.outcome==Outcome::protectedFallback || event.missing || event.failed ||
               event.padded || event.recoveryChunks || event.integrityFault)
                ++summary.faultEvents;
        }
        calls_[i].fetch_add(1,std::memory_order_relaxed);
        if(event.outcome==Outcome::selected)selectedFrames_.fetch_add(event.frames,std::memory_order_relaxed);
        if(event.missing)missing_.fetch_add(event.missing,std::memory_order_relaxed);
        if(event.failed)failed_.fetch_add(event.failed,std::memory_order_relaxed);
        if(event.padded)padded_.fetch_add(event.padded,std::memory_order_relaxed);
        if(event.recoveryChunks)recoveryChunks_.fetch_add(event.recoveryChunks,std::memory_order_relaxed);
        if(event.integrityFault)integrityFaults_.fetch_add(1,std::memory_order_relaxed);
        if(event.ticks)totalTicks_.fetch_add(event.ticks,std::memory_order_relaxed);
    }
    Snapshot snapshot()const noexcept
    {
        Snapshot s;
        for(std::size_t i=0;i<outcomes;++i)s.calls[i]=calls_[i].load(std::memory_order_relaxed);
        s.selectedFrames=selectedFrames_.load(std::memory_order_relaxed);
        s.missing=missing_.load(std::memory_order_relaxed);
        s.failed=failed_.load(std::memory_order_relaxed);
        s.padded=padded_.load(std::memory_order_relaxed);
        s.recoveryChunks=recoveryChunks_.load(std::memory_order_relaxed);
        s.integrityFaults=integrityFaults_.load(std::memory_order_relaxed);
        s.totalTicks=totalTicks_.load(std::memory_order_relaxed);
        return s;
    }
private:
    std::array<std::atomic<U>,outcomes> calls_{};
    std::atomic<U> selectedFrames_{0},missing_{0},failed_{0},padded_{0},recoveryChunks_{0},integrityFaults_{0},totalTicks_{0};
};
}
