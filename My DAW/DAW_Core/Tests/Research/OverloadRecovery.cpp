// Standalone C++17 QA model. No production callback or plugin state cloning.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>
namespace {
constexpr unsigned lanes=4, frames=64, samples=frames*2;
using U=std::uint64_t;
using PCM=std::array<float,samples>;
using Memory=std::array<float,2>;
using Inputs=std::array<PCM,lanes>;
using Memories=std::array<Memory,lanes>;
struct Key {U graph,epoch,block,revision;};
bool same(Key a,Key b) noexcept {return a.graph==b.graph&&a.epoch==b.epoch&&a.block==b.block&&a.revision==b.revision;}
struct Result {Key key{};unsigned lane=lanes; PCM pcm{};Memory next{};};
Result render(Key k,unsigned l,const PCM& in,Memory state) noexcept {
    Result r{k,l,{},state};
    for(unsigned i=0;i<samples;++i){auto& s=r.next[i%2];s=s*0.75f+in[i]*0.25f;r.pcm[i]=s;}
    return r;
}
bool finite(const Result& r) noexcept {for(float f:r.pcm)if(!std::isfinite(f))return false;for(float f:r.next)if(!std::isfinite(f))return false;return true;}
enum class Outcome {committed,hold,invalid};
struct Engine {
    Key key{1,1,0,0};Memories state{};
    bool reset(U graph,U epoch) noexcept {
        if(epoch<=key.epoch)return false;
        key={graph,epoch,0,0};state={};return true;
    }
    Outcome recover(const Inputs& in,const std::array<Result,lanes>& results,unsigned mask,
                    U fallbackBudget,U fallbackCost,PCM& out,unsigned& local,unsigned& rejected) noexcept {
        local=0;rejected=0;
        if(mask>=(1u<<lanes)||key.block==std::numeric_limits<U>::max()||key.revision==std::numeric_limits<U>::max())return Outcome::invalid;
        std::array<const Result*,lanes> accepted{};
        unsigned missing=0;
        // Slots are lane-indexed; wrong identity or nonfinite result is never consumed.
        for(unsigned l=0;l<lanes;++l){if(mask&(1u<<l)){
            const auto& r=results[l];if(r.lane==l&&same(r.key,key)&&finite(r))accepted[l]=&r;else ++rejected;
        }if(!accepted[l])++missing;}
        if(missing&&(fallbackCost==0||fallbackCost>fallbackBudget/missing))return Outcome::hold;
        Memories next{};PCM mix{};
        for(unsigned l=0;l<lanes;++l){Result temp{};const Result* r=accepted[l];
            if(!r){temp=render(key,l,in[l],state[l]);r=&temp;++local;}
            if(!finite(*r))return Outcome::invalid;
            next[l]=r->next;for(unsigned i=0;i<samples;++i)mix[i]+=r->pcm[i];
        }
        for(float f:mix)if(!std::isfinite(f))return Outcome::invalid;
        // Single owner publishes state and PCM once; speculative work never mutates it.
        state=next;out=mix;++key.block;++key.revision;return Outcome::committed;
    }
};
U checks=0,compared=0,commits=0,holds=0,fallbacks=0,rejects=0,resets=0;
void check(bool b){++checks;if(!b)throw std::runtime_error("check failed");}
void oracle(const Inputs& input,Memories& state,PCM& output){output={};for(unsigned l=0;l<lanes;++l)for(unsigned i=0;i<samples;++i){const unsigned c=i&1;const float y=0.75f*state[l][c]+0.25f*input[l][i];state[l][c]=y;output[i]+=y;}}
}
int main(){try{
    Engine e;Memories reference{};PCM sentinel{};sentinel.fill(-123.f);
    for(unsigned b=0;b<8192;++b){
        if(b%128==0&&b){check(e.reset(e.key.graph+1,e.key.epoch+1));reference={};++resets;check(!e.reset(e.key.graph,e.key.epoch));}
        Inputs input{};for(unsigned l=0;l<lanes;++l)for(unsigned i=0;i<samples;++i)input[l][i]=float(int((b*13+l*11+i*3)%257)-128)/256.f;
        std::array<Result,lanes> results{};for(unsigned l=0;l<lanes;++l)results[l]=render(e.key,l,input[l],e.state[l]);
        unsigned mask=15,expectedMissing=0,expectedRejected=0;
        switch(b%8){case 0:break;case 1:mask=14;expectedMissing=1;break;case 2:--results[0].key.epoch;expectedMissing=expectedRejected=1;break;
        case 3:--results[1].key.revision;expectedMissing=expectedRejected=1;break;case 4:results[2].lane=1;expectedMissing=expectedRejected=1;break;
        case 5:results[3].pcm[7]=std::numeric_limits<float>::quiet_NaN();expectedMissing=expectedRejected=1;break;
        case 6:mask=0;expectedMissing=4;break;case 7:++results[0].key.block;mask=7;expectedMissing=2;expectedRejected=1;break;}
        unsigned local=99,rejected=99;PCM output=sentinel;const auto before=e.state;const auto key=e.key;
        if(expectedMissing&&b%3==0){
            check(e.recover(input,results,mask,expectedMissing*100-1,100,output,local,rejected)==Outcome::hold);
            check(local==0);check(rejected==expectedRejected);check(output==sentinel);check(e.state==before);check(same(e.key,key));++holds;
        }
        check(e.recover(input,results,mask,expectedMissing*100,100,output,local,rejected)==Outcome::committed);
        check(local==expectedMissing);check(rejected==expectedRejected);fallbacks+=local;rejects+=rejected;++commits;
        PCM want{};oracle(input,reference,want);
        for(unsigned i=0;i<samples;++i){check(output[i]==want[i]);++compared;}
        for(unsigned l=0;l<lanes;++l)for(unsigned c=0;c<2;++c){check(e.state[l][c]==reference[l][c]);++compared;}
        check(e.key.block==key.block+1&&e.key.revision==key.revision+1);
        // Replaying the just-committed results cannot advance state without fresh work.
        const auto committed=e.state;const auto next=e.key;output=sentinel;
        check(e.recover(input,results,15,0,100,output,local,rejected)==Outcome::hold);
        check(rejected==lanes&&local==0);check(output==sentinel&&e.state==committed&&same(e.key,next));
    }
    // Invalid fallback input and overflowed reduction leave state/output untouched.
    Inputs bad{};bad[0][0]=std::numeric_limits<float>::infinity();std::array<Result,lanes> empty{};
    auto before=e.state;auto key=e.key;PCM output=sentinel;unsigned local=0,rejected=0;
    check(e.recover(bad,empty,0,400,100,output,local,rejected)==Outcome::invalid);check(output==sentinel&&e.state==before&&same(e.key,key));
    for(unsigned l=0;l<lanes;++l){empty[l]=render(e.key,l,Inputs{}[l],e.state[l]);empty[l].pcm.fill(std::numeric_limits<float>::max());}
    check(e.recover(Inputs{},empty,15,0,100,output,local,rejected)==Outcome::invalid);check(output==sentinel&&e.state==before&&same(e.key,key));
    check(e.recover(Inputs{},empty,16,0,100,output,local,rejected)==Outcome::invalid);
    std::printf("APEX_OVERLOAD_RECOVERY checks=%llu pcm_state_compared=%llu commits=%llu holds=%llu local_lane_renders=%llu rejected_results=%llu resets=%llu replay_rejections=%llu failures=0\n",(unsigned long long)checks,(unsigned long long)compared,(unsigned long long)commits,(unsigned long long)holds,(unsigned long long)fallbacks,(unsigned long long)rejects,(unsigned long long)resets,(unsigned long long)(commits*lanes));
    return 0;
}catch(const std::exception& ex){std::fprintf(stderr,"FAIL: %s\n",ex.what());return 1;}}
