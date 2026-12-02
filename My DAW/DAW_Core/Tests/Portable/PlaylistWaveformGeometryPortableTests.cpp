#include "../../Source/UICore/PlaylistWaveformGeometryCore.h"
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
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
    std::cout<<"Playlist source-window/reverse/fade geometry: "<<checks<<" checks passed\n";
}
