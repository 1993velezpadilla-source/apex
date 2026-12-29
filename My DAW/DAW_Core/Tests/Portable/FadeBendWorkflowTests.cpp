#include "../../Source/UICore/MobilePanelGeometry.h"
#include "../../Source/UICore/PlaylistWaveformGeometryCore.h"
#include <cassert>
#include <cstdio>

int main()
{
    using Fade = DAW::SoundEngine::ApexClipGainFadeCore;
    using Image = DAW::PlaylistWaveformGeometryCore;
    assert(Fade::curve(.25f,0)==.25f && Fade::curve(.25f,1)==.0625f);
    assert(Fade::curve(.25f,2)==.4375f && Fade::curve(.25f,3)==.15625f);
    assert(Fade::fromBend(-1.f)==1 && Fade::fromBend(1.f)==2);
    assert(Fade::fromBend(-100.f)==125 && Fade::fromBend(100.f)==3875);
    assert(Fade::curve(.5f,125)==.03125f && Fade::curve(.5f,3875)==.96875f);
    assert(Fade::fromBend(std::numeric_limits<float>::quiet_NaN())==0);
    for (int id=1000; id<=3000; ++id)
        for(int p=0; p<=256; ++p)
        {
            const auto x=float(p)/256;
            assert(Fade::validatedShape(id)==id);
            assert(Fade::curve(x,id)==x+((id-2000)*.001f)*(x*(1.f-x)));
        }
    float lastMid=-1.f;
    for (int i=-1875; i<=1875; ++i)
    {
        const int shape=Fade::fromBend(i/1000.f);
        assert(Fade::validatedShape(shape)==shape);
        assert(std::abs(Fade::bend(shape)-i/1000.f)<1.e-6f);
        assert(Fade::curve(0,shape)==0 && Fade::curve(1,shape)==1);
        const float mid=Fade::curve(.5f,shape);
        assert(mid>lastMid && std::abs(mid-(.5f+i/4000.f))<1.e-6f);
        lastMid=mid;
        float prev=0;
        for(int p=0;p<=256;++p)
        {
            const float y=Fade::curve(float(p)/256,shape);
            assert(y>=prev && y<=1);
            prev=y;
            const int other=Fade::fromBend(-i/1000.f);
            assert(std::abs(y + Fade::curve(1.f-float(p)/256,other)-1.f)<1.e-6f);
            assert(std::abs(Fade::fade(p,256,151,142,shape,other) -
                            Image::fadeGain(p,256,151,142,shape,other))<1.e-6);
        }
    }
    using DAW::mobile::fadeGrip;
    for (float span : {0.f,.05f,1.f,11.99f,12.f,28.f,100.f})
        for (float mid : {.03125f,.25f,.5f,.75f,.96875f})
        {
            assert(!fadeGrip(false,true,span,mid,160,84,16).visible);
            const auto left=fadeGrip(true,true,span,mid,160,84,16);
            const auto right=fadeGrip(true,false,span,mid,160,84,16);
            assert(left.visible==(span>0.f) && right.visible==left.visible);
            if (left.visible)
            {
                assert(left.x>=14.f && right.x<=146.f && left.x<right.x);
                assert(left.x+right.x==160.f && left.y==right.y && left.y==std::clamp(84.f-68.f*mid,span<42.f ? 38.f : 22.f,78.f));
            }
        }
    // A tap at either painted centre must never hit the length control.
    for (int width : {100,128,160,320,1920})
        for (int height : {40,46,52,84,120})
        for (int len=1;len<=width;++len)
        {
            const auto a=fadeGrip(true,true,float(len),.75f,width,height,20);
            const auto b=fadeGrip(true,false,float(len),.75f,width,height,20);
            const int left=std::max(0,len-14), right=std::min(width-len,width-14);
            assert(a.visible && b.visible && b.x-a.x>=6.f);
            assert(a.y>=34 || a.x<left || a.x>=left+14);
            assert(b.y>=34 || b.x<right || b.x>=right+14);
        }
    for (bool phone : {false,true})
        for (int w=1; w<=1024; ++w)
        {
            auto h=DAW::mobile::clipHeaderLayout(w,80,phone,true,true);
            assert(h.buttonCount<=4);
            auto b=h.button(3);
            if(h.buttonCount==4)
                assert(b.x+b.width<h.nameX && b.x+b.width<w && h.button(2).x+h.button(2).width<b.x);
            else assert(b.width==0);
        }
    std::puts("PASS legacy fade shapes, 3751 bends, preview/audio, 13,140 grip placements, 2048 clip header geometries");
}
