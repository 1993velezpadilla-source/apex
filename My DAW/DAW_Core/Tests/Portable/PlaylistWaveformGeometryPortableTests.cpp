#include "../../Source/UICore/PlaylistWaveformGeometryCore.h"
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <vector>
int main()
{
    using G=DAW::PlaylistWaveformGeometryCore;
    int checks=0;
    for (int start : {0,17,48000}) for (int length : {1,200,44100,48000})
        for (int column=0;column<1024;++column)
        {
            const double a=column/1024.0,b=(column+1)/1024.0;
            const auto forward=G::sourceWindow(a,b,start,start+length,false);
            const auto reverse=G::sourceWindow(a,b,start,start+length,true);
            assert(forward.valid && reverse.valid); ++checks;
            assert(forward.first>=start && forward.last<=start+length); ++checks;
            assert(reverse.first>=start && reverse.last<=start+length); ++checks;
            assert(std::abs(forward.first+reverse.last-(2.0*start+length))<1e-8); ++checks;
            assert(std::abs(forward.last-forward.first-(reverse.last-reverse.first))<1e-8); ++checks;
        }
    assert(!G::sourceWindow(0,1,-1,100,false).valid); ++checks;
    assert(!G::sourceWindow(0,0,0,100,false).valid); ++checks;
    assert(!G::sourceWindow(0,1,100,100,false).valid); ++checks;
    assert(!G::sourceWindow(std::numeric_limits<double>::quiet_NaN(),1,0,100,false).valid); ++checks;
    assert(!G::sourceWindow(0,std::numeric_limits<double>::infinity(),0,100,false).valid); ++checks;
    const auto cropped=G::sourceWindow(0.25,0.5,100,300,false);
    assert(cropped.first==150 && cropped.last==200); ++checks;
    const auto reversed=G::sourceWindow(0.25,0.5,100,300,true);
    assert(reversed.first==200 && reversed.last==250); ++checks;
    assert(G::fadeGain(0,100,20,20)==0); ++checks;
    assert(G::fadeGain(10,100,20,20)==0.5f); ++checks;
    assert(G::fadeGain(50,100,20,20)==1); ++checks;
    assert(G::fadeGain(90,100,20,20)==0.5f); ++checks;
    assert(G::fadeGain(100,100,20,20)==0); ++checks;
    for (int in=0;in<4;++in) for(int out=0;out<4;++out) for(int t=0;t<=100;++t)
    {
        const auto expected=DAW::SoundEngine::ApexClipGainFadeCore::fade(t,100,30,40,in,out);
        assert(std::abs(G::fadeGain(t,100,30,40,in,out)-expected)<1e-6f); ++checks;
    }
    const auto fractional=G::sourceWindow(0,1,17.25,200.75,false);
    assert(fractional.valid && fractional.first==17.25 && fractional.last==200.75); ++checks;
    // At 48 kHz and 16000 px/s a 20.48 s take has only one overview
    // bucket per 20 columns. A single-sample impulse must occupy one column.
    using Detail=G::Detail;
    std::vector<float> left(983040,0), right(983040,0);
    const float* channels[]={left.data(),right.data()};
    const int base=491520;
    left[base-1]=1.0f;
    left[base+99]=0.97f;
    right[base+109]=-0.88f;
    left[base+2880]=-1.0f;
    for (int width : {960,1200,1440,1680,1920,2160,2520,2640,2880,5760}) for (bool reverse : {false,true})
    {
        const auto d=Detail::borrow(channels,2,int(left.size()),base,base+2880,2880./width,60.);
        assert(d); ++checks;
        for (int x=0;x<width;++x)
        {
            auto w=G::sourceWindow(double(x)/width,double(x+1)/width,base,base+2880,reverse);
            float lo,hi;
            d.read(w.first,w.last,lo,hi);
            assert(lo>=-0.88f && hi<=0.97f && lo<=hi); ++checks;
            const auto pixel=reverse?width-1-x:x;
            if (width<=2880)
            {
                assert(hi==(pixel==int(99.5*width/2880)?0.97f:0.0f)); ++checks;
                assert(lo==(pixel==int(109.5*width/2880)?-0.88f:0.0f)); ++checks;
            }
        }
    }
    const auto dry=Detail::borrow(channels,1,int(left.size()),base,base+2880,3.,60.);
    float lo,hi;
    left[base]=0.15f; left[base+1]=0.2f; left[base+2]=0.3f;
    dry.read(base,base+3,lo,hi);
    assert(lo==0.15f && hi==0.3f); ++checks;
    dry.read(base+0.5,base+1.0,lo,hi);
    assert(lo==0.15f && std::abs(hi-0.175f)<1.e-6f); ++checks;
    assert(!Detail::borrow(nullptr,1,5,0,5,1,1)); ++checks;
    assert(!Detail::borrow(channels,0,5,0,5,1,1)); ++checks;
    assert(!Detail::borrow(channels,1,5,5,6,1,1)); ++checks;
    assert(!Detail::borrow(channels,1,5,0,5,1024,8000)); ++checks;
    assert(Detail::borrow(channels,1,5,0,5,3,0.01)); ++checks;
    // The final partial column still owns the very last sample.
    right.back()=-0.42f;
    const auto tail=Detail::borrow(channels,2,int(left.size()),983037,983040,1.5,60.);
    tail.read(983038.5,983040.,lo,hi);
    assert(lo==-0.42f && hi==0.0f); ++checks;
    std::cout<<"Playlist source-window/reverse/fade geometry: "<<checks<<" checks passed\n";
}
