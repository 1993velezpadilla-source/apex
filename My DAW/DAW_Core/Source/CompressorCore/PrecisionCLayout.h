#pragma once
#include <algorithm>
#include <array>

namespace APEX::PrecisionC3::UI
{
// Plot and meter coordinates, measured downwards from the top of the scope.
// DSP sends positive attenuation and negative boost. A boost starts at the
// opposite edge so it remains visible without displacing the GR zero line.
struct ScopeScale
{
    static constexpr float rangeDb = 60.0f;
    static constexpr float levelY(float db) noexcept
    { return std::clamp(-db / rangeDb, 0.0f, 1.0f); }
    static constexpr float reductionY(float db) noexcept { return levelY(-db); }
    static constexpr float boostY(float db) noexcept { return 1.0f - levelY(db); }
    static constexpr int ticks(int height) noexcept
    { return height < 32 ? 1 : height < 64 ? 2 : height < 140 ? 4 : height < 240 ? 6 : 10; }
};

struct Box
{
    int x=0,y=0,w=0,h=0;
    int bottom() const { return y+h; }
};

// Fit the usable host area, in logical pixels. Primary controls have bounded
// sizes; neither a short landscape phone nor a large PC grows giant knobs.
struct Layout
{
    bool portrait=false,showScope=true,showPrimary=true;
    int width=0,height=0,columns=8,knobDiameter=48;
    Box brand,preset,scope,plot,meters,voicing,sidechain,eq,footer,secondary;
    std::array<Box,4> toolbar{},mini{},utility{};
    std::array<Box,8> cards{};
    std::array<Box,3> automatic{},settings{};
    Box style,character,routing,scToggle,detailsToggle,bypass,trigger,domain,q;

    static Layout landscape(int width,int height,bool sc,bool details)
    {
        Layout l;l.width=width;l.height=height;l.columns=8;
        const int pad=8,gap=6,w=width-2*pad;
        const int header=36,cardH=height<500?90:104;
        const int visualH=height-header-cardH-2*gap-pad;
        const int rail=std::clamp(width/4,190,232),mainW=w-rail-gap;
        const int x=pad+mainW+gap,y=header;
        l.knobDiameter=height<500?40:56;
        l.brand={pad,4,160,24};
        for(int i=0;i<4;++i)l.toolbar[i]={width-pad-216+i*55,6,50,26};
        l.preset={pad+168,6,std::max(80,w-168-224),26};
        l.scope={pad,y,mainW,visualH};
        l.plot={pad+10,y+24,mainW-76,visualH-42};
        l.meters={pad+mainW-60,y+4,54,visualH-8};
        const int top=y+std::max(0,(visualH-152)/2),cw=(rail-18)/2;
        l.voicing={x,top,rail,60};
        l.style={x+6,top+14,cw,22};l.character={x+12+cw,top+14,cw,22};
        l.routing={x+6,top+38,cw,20};l.automatic[2]={x+12+cw,top+38,cw,20};
        l.footer={x,top+62,rail,60};
        l.settings[0]={x+6,top+74,cw,20};l.settings[1]={x+12+cw,top+74,cw,20};
        l.settings[2]={x+6,top+102,cw,20};l.bypass={x+12+cw,top+102,cw,20};
        l.scToggle={x,top+126,rail/2-3,26};l.detailsToggle={x+rail/2+3,top+126,rail/2-3,26};
        const int cell=(w-7*4)/8,ky=y+visualH+gap;
        for(int i=0;i<8;++i)l.cards[i]={pad+i*(cell+4),ky,cell,cardH};
        for(int i=0;i<2;++i){const auto c=l.cards[i==0?0:3];l.automatic[i]={c.x+4,c.y+2,c.w-8,16};}
        l.showScope=!(sc||details);l.showPrimary=true;
        if(sc)
        {
            l.sidechain=l.scope;
            const int half=(mainW-24)/2;
            l.trigger={pad+8,y+16,half,26};l.domain={pad+16+half,y+16,half,26};
            l.eq={pad+12,y+66,mainW-24,visualH-122};
            const int by=l.eq.bottom()+20,col=(mainW-16)/4;
            for(int i=0;i<3;++i)l.utility[i]={pad+8+i*col,by,col-4,32};
            l.q={pad+8+3*col,by,col-4,32};
        }
        if(details&&!sc)
        {
            l.secondary=l.scope;const int c=(mainW-24)/2;
            const int row=std::max(36,std::min(70,(visualH-32)/2));
            const int ty=y+std::max(12,(visualH-2*row)/2);
            for(int i=0;i<4;++i)l.mini[i]={pad+8+(i%2)*(c+4),ty+(i/2)*row,c,row-8};
        }
        return l;
    }

    static Layout make(int width,int height,bool sc,bool details=false)
    {
        if(width>=height&&width>=600)return landscape(width,height,sc,details);
        Layout l;
        l.width=std::max(300,width);
        l.portrait=height>width;
        l.columns=l.portrait?2:8;
        const int pad=8,gap=4,w=l.width-2*pad;
        const int header=l.portrait?64:40;
        const int cardH=l.portrait?52:(height<500?90:104);
        const int primary=l.portrait?4*cardH+3*gap:cardH;
        const int voice=l.portrait?42:36;
        const int footer=l.portrait?44:40;
        const int disclosure=l.portrait?28:0;
        const int fixed=header+primary+voice+footer+disclosure+4*gap+pad;
        const int minVisual=l.portrait?120:62;
        const bool advanced=sc||details;
        int visualH=std::max(minVisual,height-fixed);
        // On short hosts an advanced page uses the visual/control workspace.
        // Its disclosure buttons and quality settings remain in place.
        l.showPrimary=!(advanced && visualH<208);
        if(!l.showPrimary) visualH+=primary+gap;
        l.showScope=!advanced;
        l.knobDiameter=l.portrait?40:(height<500?40:56);
        l.brand={pad,4,l.portrait?w-116:160,24};
        const int toolsW=l.portrait?112:216;
        for(int i=0;i<4;++i)
            l.toolbar[i]={l.width-pad-toolsW+(l.portrait?(i%2)*58:i*55),
                          l.portrait?(i<2?4:34):6,l.portrait?54:50,26};
        l.preset=l.portrait?Box{pad,34,w-120,26}
                          :Box{pad+168,6,std::max(80,w-168-toolsW-8),26};
        int y=header;
        const Box visual{pad,y,w,visualH};
        l.scope=visual;
        const int meterW=l.portrait?54:62;
        l.plot={pad+10,y+24,w-meterW-24,visualH-42};
        l.meters={l.width-pad-meterW,y+4,meterW-4,visualH-8};
        if(sc)
        {
            l.sidechain=visual;
            const int half=(w-24)/2;
            l.trigger={pad+8,y+16,half,26};
            l.domain={pad+16+half,y+16,half,26};
            const int filterH=l.portrait?72:36;
            l.eq={pad+12,y+66,w-24,std::max(32,visualH-66-filterH-20)};
            const int by=l.eq.bottom()+20;
            const int col=(w-16)/4;
            if(l.portrait)
            {
                const int c=(w-20)/2;
                l.utility[0]={pad+8,by,c,32};l.utility[1]={pad+12+c,by,c,32};
                l.utility[2]={pad+8,by+36,c,32};l.q={pad+12+c,by+36,c,32};
            }
            else
            {
                for(int i=0;i<3;++i)l.utility[i]={pad+8+i*col,by,col-4,32};
                l.q={pad+8+3*col,by,col-4,32};
            }
        }
        if(details&&!sc)
        {
            l.secondary=visual;
            const int cols=l.portrait?2:4;
            const int cw=(w-24)/cols;
            const int rowH=std::min(64,(visualH-48)/(l.portrait?2:1));
            for(int i=0;i<4;++i)
                l.mini[i]={pad+8+(i%cols)*cw,y+18+(i/cols)*rowH,cw-4,rowH-4};
            const int by=y+visualH-32;
            const int cw4=(w-24)/4;
            l.routing={pad+8,by,2*cw4-4,26};
            l.automatic[2]={pad+8+2*cw4,by,2*cw4-4,26};
        }
        y+=visualH+gap;
        const int cell=(w-(l.columns-1)*gap)/l.columns;
        for(int i=0;i<8;++i)
            l.cards[i]={pad+(i%l.columns)*(cell+gap),y+(i/l.columns)*(cardH+gap),cell,cardH};
        if(l.showPrimary)y+=primary+gap;
        l.voicing={pad,y,w,voice};
        if(l.portrait)
        {
            l.style={pad+6,y+14,w/2-10,24};
            l.character={pad+w/2+4,y+14,w/2-10,24};
            y+=voice+gap;
            l.scToggle={pad,y,w/2-2,26};l.detailsToggle={pad+w/2+2,y,w/2-2,26};
            y+=disclosure+gap;
        }
        else
        {
            const int col=(w-20)/6;
            l.style={pad+4,y+12,col-4,22};l.character={pad+4+col,y+12,col-4,22};
            if(!details) {l.routing={pad+4+2*col,y+12,col-4,22};l.automatic[2]={pad+4+3*col,y+12,col-4,22};}
            l.scToggle={pad+4+4*col,y+6,col-4,28};l.detailsToggle={pad+4+5*col,y+6,col-4,28};
            y+=voice+gap;
        }
        l.footer={pad,y,w,footer};
        const int settingsW=w-52;
        for(int i=0;i<3;++i)
            l.settings[i]={pad+4+i*(settingsW/3),y+14,settingsW/3-4,24};
        l.bypass={l.width-pad-44,y+14,40,24};
        l.height=std::max(height,y+footer+pad);
        for(int i=0;i<2;++i)
        {
            const auto c=l.cards[i==0?0:3];
            l.automatic[i]=l.portrait?Box{c.x+c.w-38,c.y+31,34,18}
                                       :Box{c.x+4,c.y+2,c.w-8,16};
        }
        return l;
    }
};
}
