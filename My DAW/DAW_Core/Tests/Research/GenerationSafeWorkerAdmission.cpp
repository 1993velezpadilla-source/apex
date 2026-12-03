// Standalone C++17 QA model. Not wired into AudioEngine or a production mixer.
// Build: c++ -std=c++17 -O2 -Wall -Wextra -pedantic GenerationSafeWorkerAdmission.cpp -o admission
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

namespace {
constexpr std::size_t lanes=4, frames=64;
using PCM=std::array<float,frames>;
struct Key { std::uint64_t graph, epoch, block; std::size_t count; };
bool same(Key a,Key b) noexcept {
    return a.graph==b.graph && a.epoch==b.epoch && a.block==b.block && a.count==b.count;
}
struct Result { Key key; std::size_t lane; PCM pcm; };
enum class Admission { accepted, wrongKey, invalidLane, duplicate, invalidPCM };
struct Batch {
    Key key{};
    std::array<PCM,lanes> slots{};
    unsigned mask=0;
    void begin(Key k) noexcept {key=k; mask=0;}
    Admission admit(const Result& r) noexcept {
        if(!same(key,r.key)||key.count!=frames) return Admission::wrongKey;
        if(r.lane>=lanes) return Admission::invalidLane;
        const unsigned bit=1u<<r.lane;
        if(mask&bit) return Admission::duplicate;
        for(float v:r.pcm) if(!std::isfinite(v)) return Admission::invalidPCM;
        slots[r.lane]=r.pcm; mask|=bit; return Admission::accepted;
    }
    bool commit(PCM& output) const noexcept {
        if(mask!=(1u<<lanes)-1u) return false;
        PCM candidate{};
        for(const auto& lane:slots) for(std::size_t i=0;i<frames;++i) candidate[i]+=lane[i];
        for(float v:candidate) if(!std::isfinite(v)) return false;
        output=candidate; return true;
    }
};
Result make(Key k,std::size_t lane) {
    Result r{k,lane,{}};
    for(std::size_t i=0;i<frames;++i) r.pcm[i]=float((lane+1)*(i+1))/1024.f;
    return r;
}
std::uint64_t checks=0;
bool check(bool p) {++checks;return p;}
}
int main() {
    Batch b; PCM output{}, sentinel{}; sentinel.fill(-9.f);
    for(std::uint64_t epoch=1;epoch<=128;++epoch) {
        Key key{epoch+1,epoch,17,frames};
        std::array<unsigned,lanes> order{0,1,2,3};
        do {
            b.begin(key); output=sentinel;
            if(!check(!b.commit(output))||!check(output==sentinel)) return 1;
            auto bad=make(key,0); --bad.key.graph;
            if(!check(b.admit(bad)==Admission::wrongKey)) return 2;
            bad=make(key,0); --bad.key.epoch;
            if(!check(b.admit(bad)==Admission::wrongKey)) return 3;
            bad=make(key,0); --bad.key.block;
            if(!check(b.admit(bad)==Admission::wrongKey)) return 4;
            bad=make(key,0); ++bad.key.block;
            if(!check(b.admit(bad)==Admission::wrongKey)) return 5;
            bad=make(key,0); --bad.key.count;
            if(!check(b.admit(bad)==Admission::wrongKey)) return 6;
            if(!check(b.admit(make(key,lanes))==Admission::invalidLane)) return 7;
            bad=make(key,0); bad.pcm[0]=std::numeric_limits<float>::quiet_NaN();
            if(!check(b.admit(bad)==Admission::invalidPCM)) return 8;
            for(std::size_t i=0;i<lanes;++i) {
                const auto r=make(key,order[i]);
                if(!check(b.admit(r)==Admission::accepted)||!check(b.admit(r)==Admission::duplicate)) return 9;
                if(i+1<lanes && (!check(!b.commit(output))||!check(output==sentinel))) return 10;
            }
            if(!check(b.commit(output))) return 11;
            for(std::size_t i=0;i<frames;++i) if(!check(output[i]==float(10*(i+1))/1024.f)) return 12;
            auto next=key; ++next.epoch; b.begin(next); output=sentinel;
            if(!check(b.admit(make(key,0))==Admission::wrongKey)||!check(!b.commit(output))||!check(output==sentinel)) return 13;
        } while(std::next_permutation(order.begin(),order.end()));
    }
    Key k{999,999,0,frames}; b.begin(k); output=sentinel;
    for(std::size_t l=0;l<lanes;++l){auto r=make(k,l);r.pcm.fill(std::numeric_limits<float>::max());if(!check(b.admit(r)==Admission::accepted)) return 14;}
    if(!check(!b.commit(output))||!check(output==sentinel)) return 15;
    std::printf("APEX_GENERATION_ADMISSION checks=%llu permutations=3072 failures=0\n",static_cast<unsigned long long>(checks));
}
