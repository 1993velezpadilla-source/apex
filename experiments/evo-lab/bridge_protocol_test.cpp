#include "bridge_protocol.h"
#include <cstdio>
#include <limits>
using namespace apex::evo;
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); return 1; } } while(false)
int main(){
    Shared m{};
    CHECK(!initialize(m,44100,0));
    CHECK(!initialize(m,44100,1025));
    CHECK(initialize(m,48000,128));
    float a[128]{}, b[128]{}, oa[128]{}, ob[128]{};
    for(int i=0;i<128;++i){a[i]=float(i)/128;b[i]=-a[i];}
    const float* in[]={a,b}; float* out[]={oa,ob};
    CHECK(!submit(m,0,in,2,64));
    CHECK(!submit(m,0,in,3,128));
    CHECK(!collect(m,0,out,2,128));
    for(uint32_t seq=0;seq<slotCount;++seq) CHECK(submit(m,seq,in,2,128));
    CHECK(!submit(m,slotCount,in,2,128));
    CHECK(!claim(m,slotCount));
    for(uint32_t seq=0;seq<slotCount;++seq){
        auto* s=claim(m,seq); CHECK(s);
        CHECK(!claim(m,seq)); CHECK(!collect(m,seq,out,2,128));
        CHECK(s->input[0][127]==a[127] && s->input[1][127]==b[127]);
        for(int c=0;c<2;++c)for(int i=0;i<128;++i)s->output[c][i]=s->input[c][i]*0.5f;
        finish(*s,0);
        CHECK(!collect(m,seq+slotCount,out,2,128));
        CHECK(collect(m,seq,out,2,128));
        CHECK(oa[127]==a[127]*0.5f && ob[127]==b[127]*0.5f);
        CHECK(!collect(m,seq,out,2,128));
    }
    CHECK(submit(m,4,in,2,128));
    auto* s=claim(m,4); CHECK(s); finish(*s,-3);
    oa[0]=42; CHECK(!collect(m,4,out,2,128)); CHECK(oa[0]==42);
    CHECK(submit(m,8,in,2,128)); s=claim(m,8); CHECK(s);
    CHECK(!discard(m,8)); finish(*s,0); CHECK(discard(m,8));
    CHECK(submit(m,12,in,2,128)); s=claim(m,12); CHECK(s); finish(*s,0);
    CHECK(!discard(m,16)); CHECK(discard(m,12));
    // Sequence wraparound has no sentinel value.
    const auto last=std::numeric_limits<uint32_t>::max();
    CHECK(submit(m,last,in,2,128)); s=claim(m,last); CHECK(s); finish(*s,0); CHECK(discard(m,last));
    CHECK(submit(m,0,in,2,128)); s=claim(m,0); CHECK(s); finish(*s,0); CHECK(discard(m,0));
    std::puts("PASS: bounded bridge protocol state transitions (not DSP)");
    return 0;
}
