#pragma once
#include <algorithm>
#include <array>

namespace APEX::PrecisionC3::UI
{
struct Box
{
    int x=0,y=0,w=0,h=0;
    int bottom() const { return y+h; }
};

// Logical pixels, shared by mouse/touch, Windows/Android. Never scale a
// landscape bitmap into a portrait window; retain control sizes and reflow.
struct Layout
{
    bool portrait=false;
    int width=0,height=0,columns=8;
    Box brand,preset,scope,plot,meters,voicing,sidechain,eq,footer,secondary;
    std::array<Box,4> toolbar{},mini{},utility{};
    std::array<Box,8> cards{};
    std::array<Box,3> automatic{},settings{};
    Box style,character,routing,scToggle,detailsToggle,bypass,trigger,domain,q;

    static Layout make(int width,int height,bool sc,bool details=false)
    {
        Layout l;
        l.width=std::max(300,width);
        l.portrait=width<700 || height>width*1.15f;
        l.columns=l.portrait ? 2 : (width<960 ? 4 : 8);
        const int pad=l.portrait?10:16, gap=8;
        const int w=l.width-2*pad;
        const int header=l.portrait?96:82;
        const int cardH=l.portrait?68:164;
        const int rows=8/l.columns;
        const int primary=rows*cardH+(rows-1)*gap;
        const int voice=l.portrait?64:74;
        const int extra=details?(l.portrait?136:58):0;
        const int scH=sc ? (l.portrait?328:244):0;
        const int footer=l.portrait?104:66;
        const int fixed=header+primary+voice+extra+scH+footer+76;
        const int graphH=std::max(l.portrait?206:230,height-fixed);
        l.brand={pad,8,w,30};
        l.preset={pad,46,l.portrait?w-140:w/2,36};
        for(int i=0;i<4;++i)
            l.toolbar[i]={l.portrait ? l.width-pad-132+(i%2)*68
                                    : l.width-pad-280+i*70,
                          l.portrait ? (i<2?8:46):46,64,32};
        int y=header;
        l.scope={pad,y,w,graphH};
        const int meterW=l.portrait?54:78;
        l.plot={pad+12,y+30,w-meterW-28,graphH-54};
        l.meters={l.width-pad-meterW,y+8,meterW-6,graphH-16};
        y+=graphH+gap;
        const int cell=(w-(l.columns-1)*gap)/l.columns;
        for(int i=0;i<8;++i)
            l.cards[i]={pad+(i%l.columns)*(cell+gap),y+(i/l.columns)*(cardH+gap),cell,cardH};
        y+=primary+gap;
        l.secondary={pad,y,w,extra};
        const int miniCols=l.portrait?2:4;
        for(int i=0;i<4;++i)
            l.mini[i]={pad+8+(i%miniCols)*(w/miniCols),y+(i/miniCols)*46,
                       w/miniCols-16,44};
        y+=extra+gap;
        l.voicing={pad,y,w,voice};
        if(l.portrait)
        {
            l.style={pad+8,y+22,w/2-12,34};
            l.character={pad+w/2+4,y+22,w/2-12,34};
            l.routing={pad+8,l.secondary.y+96,w/2-12,32};
            l.automatic[2]={pad+w/2+4,l.secondary.y+96,w/2-12,32};
        }
        else
        {
            const int col=(w-32)/4;
            l.style={pad+8,y+28,col,34};
            l.character={pad+16+col,y+28,col,34};
            l.routing={pad+24+2*col,y+28,col,34};
            l.automatic[2]={pad+32+3*col,y+28,col,34};
        }
        y+=voice+gap;
        l.scToggle={pad,y,w/2-4,36};
        l.detailsToggle={pad+w/2+4,y,w/2-4,36};
        y+=44;
        if(sc)
        {
            l.sidechain={pad,y,w,scH-gap};
            l.trigger={pad+10,y+24,w/2-16,34};
            l.domain={pad+w/2+6,y+24,w/2-16,34};
            l.eq={pad+16,y+84,w-32,l.portrait?114:76};
            const int by=l.eq.bottom()+24;
            for(int i=0;i<3;++i)
                l.utility[i]={pad+8+i*(w/3),by,w/3-16,48};
            l.q={pad+10,by+54,w-20,40};
            // Desktop has room for Q next to the three detector filters.
            if(!l.portrait)
            {
                for(int i=0;i<3;++i) l.utility[i]={pad+8+i*(w/4),by,w/4-16,48};
                l.q={pad+8+3*(w/4),by,w/4-16,48};
            }
            y+=scH;
        }
        l.footer={pad,y,w,footer-8};
        const int settingsWidth=l.portrait?w-16:w-80;
        for(int i=0;i<3;++i)
            l.settings[i]={pad+8+i*(settingsWidth/3),y+24,settingsWidth/3-8,34};
        l.bypass={l.width-pad-64,y+(l.portrait?64:24),56,34};
        l.height=std::max(height,y+footer);
        // AUTO buttons live inside their associated parameter card.
        for(int i=0;i<2;++i)
        {
            const auto c=l.cards[i==0?0:3];
            l.automatic[i]=l.portrait ? Box{c.x+c.w-50,c.y+46,44,18}
                                          : Box{c.x+8,c.y+4,c.w-16,22};
        }
        return l;
    }
};
}
