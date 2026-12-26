#include "../../Builds/VisualStudio2026/ArrangementEditor/AutomationPanelGeometry.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <limits>
using namespace ArrangementEditor::AutomationPanel;

int main()
{
    int cases=0;
    for (int width : {216,320,360,430,768,1024,1366,1920,3840})
        for (int height : {120,180,232,375,512,768,1080,2160})
            for (int count : {1,2,4,5,16,128})
                for (bool full : {false,true})
                    for (bool mini : {false,true})
                        for (auto request : {Frame{},Frame{-100,-40,441,300},Frame{555,850,5,5},Frame{50,110,4096,2180}})
                        {
                            auto p=fit(request,width,height,count,full,mini);
                            assert(p.width>0 && p.height>0 && p.x>=0 && p.y>=0);
                            assert(p.width+p.x<=width && p.height+p.y<=height);
                            assert(!mini || p.height==header);
                            assert(!full || (p.width==width && p.x==0 && p.y==0));
                            ++cases;
                        }
    static_assert(ghostOpacity(true)==.25f && ghostOpacity(false)==.08f);
    const float hi[]={0,.1f,.2f,.3f,.4f,.5f,.6f,.7f};
    const float lo[]={0,-.1f,-.2f,-.3f,-.4f,-.5f,-.6f,-.7f};
    for (bool rev : {false,true})
    {
        const auto w=sourceWindow(.25,.5,48000,0,48000,48000,6000,8,rev);
        assert(w.first==(rev?4.:2.) && w.end==(rev?8.:6.));
        for (int width : {1,2,4,8,32,4096})
            for (int left=-width;left<25;++left)
            {
                int n=0;
                project(w,lo,hi,8,left,width,24,[&](int x,float a,float b)
                {
                    const int p=rev ? width-1-(x-left) : x-left;
                    const int last=(p*4+3)/width + (rev?4:2);
                    assert(x==std::max(0,left)+n && x<24);
                    assert(a==lo[last] && b==hi[last]);
                    ++n;
                });
                assert(n==std::max(0,std::min(left+width,24)-std::max(0,left)));
                ++cases;
            }
    }
    auto cut=sourceWindow(0,1,48000,12000,30000,48000,6000,8,true);
    assert(cut.first==2 && cut.end==5);
    auto bad=sourceWindow(0,std::numeric_limits<double>::quiet_NaN(),48000,0,0,12,.5,24,false);
    assert(bad.end==0);
    project(bad,nullptr,nullptr,0,0,50,50,[](int,float,float){assert(false);});
    std::printf("PASS %d panel layout, zoom, scrolling and waveform cases\n",cases);
}
