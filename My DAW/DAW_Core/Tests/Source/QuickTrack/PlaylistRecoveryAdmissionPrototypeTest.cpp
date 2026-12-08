#include "PlaylistRecoveryAdmissionPrototype.h"
#include <cstdlib>
#include <array>
#include <cstdint>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cstdio>
#include <vector>
using namespace playlist_recovery_prototype;
static void require(bool ok) { if(!ok) std::abort(); }
int main()
{
    Admission a;
    Identity id{1,2,3,4,5,6};
    require(!a.acquire(id));
    require(a.begin());
    require(!a.begin());
    require(!a.acquire(id));
    a.publish(id);
    require(a.acquire(id));
    require(!a.acquire(id));
    require(!a.begin());
    a.release();
    require(!a.acquire(id));
    for(int i=0;i<6;++i)
    {
        auto stale=id;
        switch(i) {
            case 0: ++stale.clip; break;
            case 1: ++stale.position; break;
            case 2: ++stale.revision; break;
            case 3: ++stale.epoch; break;
            case 4: ++stale.parameters; break;
            case 5: ++stale.generation; break;
        }
        require(a.begin()); a.publish(stale);
        require(!a.acquire(id)); require(!a.acquire(stale));
    }
    std::array<std::uint64_t,512> payload{};
    constexpr unsigned count=100000;
    std::thread producer([&] {
        for(unsigned i=0;i<count;++i) {
            while(!a.begin()) std::this_thread::yield();
            for (unsigned j=0;j<payload.size();++j) payload[j]=std::uint64_t(i)*512+j;
            auto next=id; next.generation=i; a.publish(next);
        }
    });
    for(unsigned i=0;i<count;++i) {
        auto next=id; next.generation=i;
        while(!a.acquire(next)) std::this_thread::yield();
        require(!a.begin());
        for (unsigned j=0;j<payload.size();++j) require(payload[j]==std::uint64_t(i)*512+j);
        a.release();
    }
    producer.join();
    using Clock=std::chrono::steady_clock;
    constexpr unsigned samples=100000;
    std::vector<double> hit(samples),busy(samples),swapCost(samples);
    std::array<unsigned,2> slots{};
    unsigned* live=&slots[0]; unsigned* standby=&slots[1];
    for(unsigned i=0;i<samples;++i)
    {
        require(a.begin());
        auto t=Clock::now();
        const bool rejected=!a.acquire(id);
        auto e=Clock::now();
        require(rejected);
        busy[i]=std::chrono::duration<double,std::nano>(e-t).count();
        a.publish(id);
        t=Clock::now();
        const bool admitted=a.acquire(id);
        e=Clock::now();
        require(admitted);
        hit[i]=std::chrono::duration<double,std::nano>(e-t).count();
        t=Clock::now();
        std::swap(live,standby);
        e=Clock::now();
        swapCost[i]=std::chrono::duration<double,std::nano>(e-t).count();
        require(live==&slots[(i+1)%2]);
        a.release();
    }
    auto report=[](const char* name,std::vector<double>& values) {
        std::sort(values.begin(),values.end());
        std::printf("[RECOVERY-MICROBENCH] %s n=%zu p50_ns=%.1f p95_ns=%.1f p99_ns=%.1f max_ns=%.1f\n",
            name,values.size(),values[values.size()/2],values[values.size()*95/100],
            values[values.size()*99/100],values.back());
    };
    report("admission",hit);report("busy_rejection",busy);report("pointer_swap",swapCost);

    // Multi-track admission stress: synthetic payload, not production DSP.
    for (unsigned tracks : {8u,32u,64u})
    for (unsigned frames : {64u,128u,256u})
    {
        std::array<Admission,64> lanes{};
        std::array<std::array<std::uint64_t,512>,64> blocks{};
        constexpr unsigned rounds=1000;
        std::vector<double> costs(rounds);
        std::atomic<unsigned> publishedRounds{0};
        std::thread worker([&] {
            for(unsigned round=0;round<rounds;++round) {
                for(unsigned lane=0;lane<tracks;++lane) {
                    while(!lanes[lane].begin()) std::this_thread::yield();
                    for(unsigned j=0;j<frames*2;++j)
                        blocks[lane][j]=(std::uint64_t(round)*64+lane)*512+j;
                    auto key=id; key.generation=round; key.clip=lane+1;
                    lanes[lane].publish(key);
                }
                publishedRounds.store(round+1,std::memory_order_release);
            }
        });
        unsigned misses=0;
        for(unsigned round=0;round<rounds;++round) {
            // Synchronize preparation outside the measured callback.
            while(publishedRounds.load(std::memory_order_acquire)<round+1) std::this_thread::yield();
            auto start=Clock::now();
            for(unsigned lane=0;lane<tracks;++lane) {
                auto key=id; key.generation=round; key.clip=lane+1;
                require(lanes[lane].acquire(key));
            }
            for(unsigned lane=0;lane<tracks;++lane) {
                for(unsigned j=0;j<frames*2;++j)
                    require(blocks[lane][j]==(std::uint64_t(round)*64+lane)*512+j);
                lanes[lane].release();
            }
            costs[round]=std::chrono::duration<double,std::nano>(Clock::now()-start).count();
            if(costs[round]>frames*1e9/48000.0) ++misses;
        }
        worker.join();
        std::printf("[RECOVERY-STRESS] tracks=%u frames=%u rate=48000 misses=%u synthetic_payload=1 admission_excluded=0\n",tracks,frames,misses);
        report("admission_validation_release",costs);
    }

    // Mixed ready/writing lanes: bounded single-attempt admission, no waiting.
    for(unsigned tracks : {8u,32u,64u})
    for(unsigned readyPercent : {0u,25u,50u,75u,100u}) {
        std::array<Admission,64> lanes{};
        std::vector<double> timing(1000);
        const unsigned readyCount=tracks*readyPercent/100;
        for(unsigned round=0;round<timing.size();++round) {
            auto key=id; key.generation=round;
            for(unsigned lane=0;lane<tracks;++lane) {
                require(lanes[lane].begin());
                if(lane<readyCount) lanes[lane].publish(key);
            }
            unsigned hits=0, misses=0;
            auto start=Clock::now();
            for(unsigned lane=0;lane<tracks;++lane) {
                if(lanes[lane].acquire(key)) { ++hits; lanes[lane].release(); }
                else ++misses;
            }
            timing[round]=std::chrono::duration<double,std::nano>(Clock::now()-start).count();
            require(hits==readyCount && misses==tracks-readyCount);
            for(unsigned lane=readyCount;lane<tracks;++lane) {
                lanes[lane].publish(key);
                require(lanes[lane].acquire(key));
                lanes[lane].release();
            }
        }
        std::printf("[RECOVERY-MIXED] tracks=%u ready_percent=%u ready_count=%u rounds=1000\n",tracks,readyPercent,readyCount);
        report("mixed_admission_release",timing);
    }

    // Mixed valid, stale and busy candidates with rotating lane assignment.
    for(unsigned tracks : {8u,32u,64u}) {
        std::array<Admission,64> lanes{};
        std::vector<double> timing(1000);
        for(unsigned round=0;round<timing.size();++round) {
            auto key=id; key.generation=round;
            unsigned expectedHits=0;
            for(unsigned lane=0;lane<tracks;++lane) {
                require(lanes[lane].begin());
                const unsigned kind=(lane+round)%3;
                if(kind==2) continue;
                auto candidate=key; candidate.clip=lane+1;
                if(kind==1) {
                    switch((round+lane/3)%6) {
                        case 0: ++candidate.clip; break;
                        case 1: ++candidate.position; break;
                        case 2: ++candidate.revision; break;
                        case 3: ++candidate.epoch; break;
                        case 4: ++candidate.parameters; break;
                        case 5: ++candidate.generation; break;
                    }
                } else ++expectedHits;
                lanes[lane].publish(candidate);
            }
            std::array<bool,64> admitted{};
            auto start=Clock::now();
            for(unsigned lane=0;lane<tracks;++lane) {
                auto expected=key; expected.clip=lane+1;
                admitted[lane]=lanes[lane].acquire(expected);
                if(admitted[lane]) lanes[lane].release();
            }
            timing[round]=std::chrono::duration<double,std::nano>(Clock::now()-start).count();
            unsigned hits=0;
            for(unsigned lane=0;lane<tracks;++lane) {
                const unsigned kind=(lane+round)%3;
                require(admitted[lane]==(kind==0));
                if(admitted[lane]) ++hits;
                auto expected=key; expected.clip=lane+1;
                if(kind!=2) require(lanes[lane].begin());
                lanes[lane].publish(expected);
                require(lanes[lane].acquire(expected));
                lanes[lane].release();
            }
            require(hits==expectedHits);
        }
        std::printf("[RECOVERY-STALE-MIXED] tracks=%u rounds=1000 identity_fields=6\n",tracks);
        report("mixed_stale_admission_release",timing);
    }

    // Synthetic stateful PCM oracle: cached and fallback paths must advance
    // the same per-lane state exactly once, including stale/busy rejection.
    for(unsigned tracks : {8u,32u,64u})
    for(unsigned frames : {64u,128u,256u}) {
        std::array<Admission,64> lanes{};
        std::array<std::uint32_t,64> live{}, reference{};
        std::array<std::array<std::uint32_t,512>,64> cached{};
        std::array<std::uint32_t,64> endState{};
        std::vector<double> timing(1000);
        unsigned deadlineMisses=0;
        std::uint64_t comparisons=0, hits=0, fallbacks=0;
        auto step=[](std::uint32_t& state) noexcept {
            state=state*1664525u+1013904223u;
            return state;
        };
        for(unsigned lane=0;lane<tracks;++lane) live[lane]=reference[lane]=lane+1;
        for(unsigned round=0;round<timing.size();++round) {
            auto key=id; key.generation=round;
            for(unsigned lane=0;lane<tracks;++lane) {
                require(lanes[lane].begin());
                auto candidate=key; candidate.clip=lane+1;
                auto state=live[lane];
                for(unsigned j=0;j<frames*2;++j) cached[lane][j]=step(state);
                endState[lane]=state;
                const unsigned kind=(lane+round)%3;
                if(kind==1) ++candidate.revision;
                if(kind!=2) lanes[lane].publish(candidate);
            }
            std::array<std::array<std::uint32_t,512>,64> output{};
            auto start=Clock::now();
            for(unsigned lane=0;lane<tracks;++lane) {
                auto expected=key; expected.clip=lane+1;
                if(lanes[lane].acquire(expected)) {
                    std::copy_n(cached[lane].begin(),frames*2,output[lane].begin());
                    live[lane]=endState[lane];
                    lanes[lane].release(); ++hits;
                } else {
                    for(unsigned j=0;j<frames*2;++j) output[lane][j]=step(live[lane]);
                    ++fallbacks;
                }
            }
            timing[round]=std::chrono::duration<double,std::nano>(Clock::now()-start).count();
            if(timing[round]>frames*1e9/48000.0) ++deadlineMisses;
            for(unsigned lane=0;lane<tracks;++lane) {
                for(unsigned j=0;j<frames*2;++j) {
                    require(output[lane][j]==step(reference[lane])); ++comparisons;
                }
                require(live[lane]==reference[lane]);
                if((lane+round)%3==2) {
                    auto expected=key; expected.clip=lane+1;
                    lanes[lane].publish(expected);
                    require(lanes[lane].acquire(expected)); lanes[lane].release();
                }
            }
        }
        require(hits+fallbacks==std::uint64_t(tracks)*timing.size());
        std::printf("[RECOVERY-FALLBACK-PCM] tracks=%u frames=%u comparisons=%llu hits=%llu fallbacks=%llu deadline_misses=%u synthetic=1\n",tracks,frames,(unsigned long long)comparisons,(unsigned long long)hits,(unsigned long long)fallbacks,deadlineMisses);
        report("synthetic_fallback_boundary",timing);
    }

    // Deterministic scheduling model, not a wall-clock DSP benchmark.
    // Equal-cost jobs with staggered deadlines: compare FIFO and EDF.
    for(unsigned tracks : {8u,32u,64u})
    for(unsigned workers : {1u,2u,4u,8u}) {
        unsigned fifoLate=0,edfLate=0;
        for(unsigned round=0;round<256;++round) {
            std::array<unsigned,64> order{},deadline{};
            for(unsigned lane=0;lane<tracks;++lane) {
                order[lane]=lane;
                deadline[lane]=1+(lane*7+round)%tracks;
            }
            auto countLate=[&](){
                unsigned late=0;
                for(unsigned i=0;i<tracks;++i)
                    if(i/workers+1>deadline[order[i]]) ++late;
                return late;
            };
            const auto fifo=countLate();
            std::sort(order.begin(),order.begin()+tracks,[&](unsigned a,unsigned b){
                return deadline[a]<deadline[b] || (deadline[a]==deadline[b] && a<b);
            });
            const auto edf=countLate();
            require(edf<=fifo);
            fifoLate+=fifo; edfLate+=edf;
        }
        std::printf("[RECOVERY-PREDICTIVE-MODEL] tracks=%u workers=%u fifo_late=%u edf_late=%u synthetic=1\n",tracks,workers,fifoLate,edfLate);
    }

    // Heterogeneous estimated costs: compare FIFO, EDF and least slack.
    // No universal dominance assumption; report misses and tardiness separately.
    for(unsigned tracks : {8u,32u,64u})
    for(unsigned workers : {1u,2u,4u,8u}) {
        std::array<unsigned long long,3> late{},tardiness{};
        for(unsigned round=0;round<256;++round) {
            std::array<unsigned,64> order{},deadline{},cost{};
            for(unsigned lane=0;lane<tracks;++lane) {
                deadline[lane]=4+((lane*7+round)%tracks)*3;
                cost[lane]=1+(lane*13+round*3)%8;
            }
            for(unsigned mode=0;mode<3;++mode) {
                std::array<unsigned,8> available{};
                for(unsigned lane=0;lane<tracks;++lane) order[lane]=lane;
                if(mode!=0) std::sort(order.begin(),order.begin()+tracks,[&](unsigned a,unsigned b){
                    const int ka=int(deadline[a])-(mode==2?int(cost[a]):0);
                    const int kb=int(deadline[b])-(mode==2?int(cost[b]):0);
                    return ka<kb || (ka==kb && a<b);
                });
                unsigned completed=0;
                for(unsigned i=0;i<tracks;++i) {
                    auto worker=std::min_element(available.begin(),available.begin()+workers);
                    const auto lane=order[i];
                    *worker+=cost[lane]; ++completed;
                    if(*worker>deadline[lane]) {
                        ++late[mode]; tardiness[mode]+=*worker-deadline[lane];
                    }
                }
                require(completed==tracks);
                unsigned work=0,assigned=0;
                for(unsigned lane=0;lane<tracks;++lane) work+=cost[lane];
                for(unsigned w=0;w<workers;++w) assigned+=available[w];
                require(work==assigned);
            }
        }
        std::printf("[RECOVERY-COST-MODEL] tracks=%u workers=%u fifo_late=%llu edf_late=%llu slack_late=%llu fifo_tardy=%llu edf_tardy=%llu slack_tardy=%llu synthetic=1\n",tracks,workers,late[0],late[1],late[2],tardiness[0],tardiness[1],tardiness[2]);
    }

    // Adaptive admission model: reserve callback headroom, reduce immediately,
    // increase only after eight quiet blocks. Synthetic costs, no CPU claims.
    for(unsigned capacity : {1u,2u,4u,8u}) {
        unsigned limit=capacity, quiet=0, reductions=0, increases=0;
        for(unsigned block=0;block<1024;++block) {
            const unsigned load=(block%64<16)?95u:35u;
            const unsigned before=limit;
            if(load>=80) {
                quiet=0;
                if(limit>0) { --limit; ++reductions; }
            } else if(load<=50) {
                if(++quiet>=8) {
                    quiet=0;
                    if(limit<capacity) { ++limit; ++increases; }
                }
            } else quiet=0;
            require(limit<=capacity);
            if(load>=80) require(limit==(before?before-1:0));
            if(block%64==15) require(limit==0);
            if(block%64==63) require(limit==(capacity<6?capacity:6));
        }
        require(reductions>0 && increases>0);
        std::printf("[RECOVERY-ADAPTIVE-MODEL] capacity=%u blocks=1024 reductions=%u increases=%u final_limit=%u synthetic=1\n",capacity,reductions,increases,limit);
    }
}
