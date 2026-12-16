#include "../Prototype/VocalPlaybackCache.h"
#include "../../../My DAW/DAW_Core/Source/PluginHostCore/VocalPlaybackScope.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace apex::v3;
static void test(int rate,int count){
    auto cache=VocalPlaybackCache::create();
    assert(cache);
    auto live=std::make_unique<VocalCorrectionPrototype>();
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    const int frames=std::min(rate*2,110000);
    std::vector<float> voice(frames);
    for(int i=0;i<frames;++i)
        voice[i]=float(.7*std::sin(.027*i+.3*std::sin(i*.00087))+.08*std::cos(.052*i));
    std::array<float,256> a{},b{};
    for(int repeat=0;repeat<6;++repeat){
        for(auto* e:{ref.get(),live.get()}){
            assert(e->prepare(rate,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
            assert(e->setControls({}));
        }
        cache->interrupt();
        const auto prior=cache->reusedBlocks();
        for(int offset=0;offset+count<=frames;offset+=count){
            std::copy_n(voice.data()+offset,count,a.data());
            if(repeat==2 && offset/count==frames/(count*2))a[count-1]*=-.71f;
            if(repeat==3 && offset>frames/2){
                Controls c;c.tracking=23;c.flexTune=.3;c.retuneMs=6;c.humanize=.2;c.root=7;c.mask=0x5ad;
                assert(live->setControls(c)&&ref->setControls(c));
            }
            if(repeat==4 && offset>frames/3 && offset<frames/2){
                cache->interrupt();live->ingestBypassed(a.data(),count);ref->ingestBypassed(a.data(),count);
                continue;
            }
            ref->process(a.data(),b.data(),count);
            cache->render(*live,a.data(),count,repeat==5?-1:offset);
            assert(std::memcmp(a.data(),b.data(),count*sizeof(float))==0);
            assert(live->targetNote()==ref->targetNote()&&live->detectedHz()==ref->detectedHz());
        }
        if(repeat==0||repeat==5)assert(cache->reusedBlocks()==prior);
        if(repeat==1)assert(cache->reusedBlocks()-prior>unsigned(frames/count)*.80);
    }
}
int main(){
    {apex::VocalPlaybackScope outer(401);{apex::VocalPlaybackScope inner(-1);assert(apex::VocalPlaybackScope::position==-1);}
     assert(apex::VocalPlaybackScope::position==401);}
    assert(apex::VocalPlaybackScope::position==-1);
    for(int sr:{44100,48000,96000})for(int n:{64,96,128,192,256})test(sr,n);
    std::printf("Replay: 15 rate/block combinations, changes, bypass and fallback identical. %zu bytes per cache\n",sizeof(VocalPlaybackCache));
}
