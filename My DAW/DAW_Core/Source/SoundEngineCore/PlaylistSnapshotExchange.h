#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace DAW::SoundEngine
{
// Staged publication primitive, not yet wired into AudioEngine.
// One message-thread publisher; multiple audio/parallel-worker readers.
// The owner must outlive all read leases. No allocation, lock, or object
// destruction occurs on the read path. Saturation is explicit: the caller
// retains its last lease or defers publication rather than waiting.
template<class Snapshot, std::size_t SlotCount=3>
class PlaylistSnapshotExchange final
{
    static_assert(SlotCount>=3 && SlotCount<=16);
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    static constexpr uint32_t writerBit=uint32_t{1}<<31;
    static constexpr uint32_t noSlot=static_cast<uint32_t>(SlotCount);
    struct Slot
    {
        std::atomic<uint32_t> pins{0};
        std::unique_ptr<const Snapshot> data;
    };
public:
    class Lease final
    {
        friend class PlaylistSnapshotExchange;
        Slot* slot_=nullptr;
        explicit Lease(Slot* slot) noexcept:slot_(slot){}
    public:
        Lease() noexcept=default;
        Lease(const Lease&)=delete;
        Lease& operator=(const Lease&)=delete;
        Lease(Lease&& other) noexcept:slot_(std::exchange(other.slot_,nullptr)){}
        Lease& operator=(Lease&& other) noexcept
        {
            if(this!=&other){reset();slot_=std::exchange(other.slot_,nullptr);}
            return *this;
        }
        ~Lease(){reset();}
        void reset() noexcept
        {
            if(auto* s=std::exchange(slot_,nullptr))s->pins.fetch_sub(1);
        }
        const Snapshot* get() const noexcept{return slot_?slot_->data.get():nullptr;}
        explicit operator bool() const noexcept{return get()!=nullptr;}
        const Snapshot& operator*() const noexcept{return *get();}
        const Snapshot* operator->() const noexcept{return get();}
    };

    PlaylistSnapshotExchange()=default;
    PlaylistSnapshotExchange(const PlaylistSnapshotExchange&)=delete;
    PlaylistSnapshotExchange& operator=(const PlaylistSnapshotExchange&)=delete;

    // Single writer only. A failed publish leaves next owned by the caller.
    bool tryPublish(std::unique_ptr<const Snapshot>& next) noexcept
    {
        if(!next)return false;
        const auto current=published_.load();
        for(uint32_t i=0;i<SlotCount;++i)
        {
            if(i==current)continue;
            auto& slot=slots_[i];
            uint32_t expected=0;
            if(!slot.pins.compare_exchange_strong(expected,writerBit))continue;
            // The exclusive reservation excludes even readers of an older
            // publication. Reclamation happens on the publisher only.
            slot.data=std::move(next);
            slot.pins.store(0);
            published_.store(i);
            return true;
        }
        return false;
    }

    Lease tryAcquire() noexcept
    {
        // Bounded attempts: caller may keep its preceding block lease on
        // failure. Never spin indefinitely on the real-time thread.
        for(unsigned attempt=0;attempt<4;++attempt)
        {
            const auto i=published_.load();
            if(i==noSlot)return {};
            auto& slot=slots_[i];
            auto count=slot.pins.load();
            if(count>=writerBit-1)continue;
            if(!slot.pins.compare_exchange_strong(count,count+1))continue;
            if(published_.load()==i)return Lease(&slot);
            slot.pins.fetch_sub(1);
        }
        return {};
    }
private:
    std::array<Slot,SlotCount> slots_{};
    std::atomic<uint32_t> published_{noSlot};
};

// The coordinator advances once before dispatching a complete audio block.
// Workers receive the same immutable pointer and must finish before the
// next beginBlock/reset. A failed acquisition retains the prior generation.
// The exchange owner must outlive this reader and its workers.
template<class Snapshot, std::size_t SlotCount=3>
class PlaylistBlockSnapshotReader final
{
public:
    using Exchange=PlaylistSnapshotExchange<Snapshot,SlotCount>;
    const Snapshot* beginBlock(Exchange& exchange) noexcept
    {
        // Never fall back to a lease from an unrelated project/exchange.
        if(owner_!=&exchange)
        {
            held_.reset();
            owner_=&exchange;
        }
        auto next=exchange.tryAcquire();
        if(next)held_=std::move(next);
        return held_.get();
    }
    const Snapshot* current() const noexcept{return held_.get();}
    void reset() noexcept {held_.reset();owner_=nullptr;}
private:
    Exchange* owner_=nullptr;
    typename Exchange::Lease held_;
};
}
