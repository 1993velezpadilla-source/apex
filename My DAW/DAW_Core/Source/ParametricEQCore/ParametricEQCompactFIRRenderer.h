#pragma once
#include "ParametricEQCompactFIRMailbox.h"

namespace APEX::ParametricEQ
{
// Experimental native renderer. One worker calls publish(), one audio thread
// calls process(). Construction/destruction require quiescence. No JUCE
// dependency; the existing Processor remains unchanged until qualification.
template<int P> class CompactFirRenderer final
{
    using Mailbox = CompactFirMailbox<P>;
    using Lease = typename Mailbox::Lease;
    using Matrix = typename Mailbox::Matrix;
    static constexpr int chunkSize = 128;
    struct Bank
    {
        CompactFirState<P> ll, lr, rl, rr;
        bool crossfeed = false;
        void bind(const Matrix& m) noexcept
        {
            ll.bind(m.ll); lr.bind(m.lr); rl.bind(m.rl); rr.bind(m.rr);
            crossfeed = m.crossfeed;
        }
        void render(const float* l, const float* r, float* outL, float* outR,
                    float* tmpL, float* tmpR, int n) noexcept
        {
            std::copy_n(l,n,outL);
            ll.process(outL,n);
            if (!r) return;
            std::copy_n(r,n,outR);
            rr.process(outR,n);
            if (!crossfeed) return;
            std::copy_n(r,n,tmpL); std::copy_n(l,n,tmpR);
            lr.process(tmpL,n); rl.process(tmpR,n);
            for (int i=0;i<n;++i) { outL[i]+=tmpL[i]; outR[i]+=tmpR[i]; }
        }
    };
public:
    explicit CompactFirRenderer(int fadeSamples) noexcept
        : fadeSamples_(std::max(1,fadeSamples)) {}
    bool publish(const LinearPhaseKernels& k, std::uint64_t generation)
    {
        // Producer-only exact comparison. Never inspect a consumer-owned slot.
        // Retain the last successfully published matrix, including queued plans.
        if (lastPublished_ && lastPublished_->hasCrossfeed == k.hasCrossfeed
            && lastPublished_->ll == k.ll && lastPublished_->lr == k.lr
            && lastPublished_->rl == k.rl && lastPublished_->rr == k.rr)
            return true;
        auto snapshot = std::make_unique<LinearPhaseKernels>(k);
        if (!mailbox_.publish(k,generation)) return false;
        lastPublished_ = std::move(snapshot);
        lastQueuedGeneration_.store(generation,std::memory_order_release);
        return true;
    }
    // A false return means no initial plan was ready; input is unchanged.
    // Channel layout must remain fixed for the lifetime of this renderer.
    bool process(float* left,float* right,int samples) noexcept
    {
        if (!left || samples<=0 || right==left) return false;
        if (!current_)
        {
            current_=mailbox_.acquire();
            if (!current_) return false;
            banks_[active_].bind(*current_.matrix);
        }
        else if (!next_)
        {
            next_=mailbox_.acquire();
            if (next_) { banks_[1-active_].bind(*next_.matrix); fadePosition_=0; }
        }
        for (int pos=0;pos<samples;)
        {
            int n=std::min(chunkSize,samples-pos);
            if (next_) n=std::min(n,fadeSamples_-fadePosition_);
            const auto* l=left+pos;
            const auto* r=right?right+pos:nullptr;
            banks_[active_].render(l,r,oldL_.data(),oldR_.data(),tmpL_.data(),tmpR_.data(),n);
            if (next_)
            {
                banks_[1-active_].render(l,r,newL_.data(),newR_.data(),tmpL_.data(),tmpR_.data(),n);
                for (int i=0;i<n;++i)
                {
                    const float mix=static_cast<float>(fadePosition_+i)/static_cast<float>(fadeSamples_);
                    oldL_[i]+=mix*(newL_[i]-oldL_[i]);
                    if (r) oldR_[i]+=mix*(newR_[i]-oldR_[i]);
                }
                fadePosition_+=n;
                if (fadePosition_==fadeSamples_)
                {
                    mailbox_.release(current_);
                    current_=next_; next_={};
                    active_=1-active_; fadePosition_=0; ++transitions_;
                }
            }
            std::copy_n(oldL_.data(),n,left+pos);
            if (right) std::copy_n(oldR_.data(),n,right+pos);
            pos+=n;
        }
        return true;
    }
    // Audio only: discard the in-progress fade, adopt the newest available
    // matrix and clear its history. Keep ownership until the final read.
    void reset() noexcept
    {
        if (next_)
        {
            mailbox_.release(current_);
            current_=next_; next_={}; active_=1-active_;
        }
        for (int i=0;i<3;++i)
        {
            auto ready=mailbox_.acquire();
            if (!ready) break;
            mailbox_.release(current_);
            current_=ready;
        }
        fadePosition_=0;
        if (current_) banks_[active_].bind(*current_.matrix);
    }
    // Audio-thread diagnostics; read only from that thread or at quiescence.
    std::uint64_t generation() const noexcept { return current_.generation; }
    // Duplicate publications intentionally retain the physical plan generation.
    // Only the last actually queued plan must be adopted by the consumer.
    bool allQueuedPlansAdopted() const noexcept
    {
        return current_ && !next_ && current_.generation == lastQueuedGeneration_.load(std::memory_order_acquire);
    }
    bool transitioning() const noexcept { return bool(next_); }
    unsigned transitions() const noexcept { return transitions_; }
    static constexpr int latencySamples() noexcept { return kLinearPhaseLatencySamples; }
    CompactFirRenderer(const CompactFirRenderer&)=delete;
    CompactFirRenderer& operator=(const CompactFirRenderer&)=delete;
private:
    Mailbox mailbox_;
    std::atomic<std::uint64_t> lastQueuedGeneration_{0};
    std::unique_ptr<LinearPhaseKernels> lastPublished_; // producer only
    std::array<Bank,2> banks_{};
    Lease current_{},next_{};
    int active_=0,fadePosition_=0;
    const int fadeSamples_;
    unsigned transitions_=0;
    std::array<float,chunkSize> oldL_{},oldR_{},newL_{},newR_{},tmpL_{},tmpR_{};
};
} // namespace APEX::ParametricEQ
