#pragma once
#define NOMINMAX
#include <windows.h>
#include <fstream>

namespace vocal_capture
{
constexpr int rate = 48000, block = 256, length = rate * 3;
constexpr double hz = 196.;
struct Clock final : juce::AudioPlayHead
{
    int sample = 0;
    bool running = false;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setTimeInSamples(sample); p.setTimeInSeconds((double)sample/rate);
        p.setBpm(120.); p.setPpqPosition(2. * sample/rate);
        p.setPpqPositionOfLastBarStart(std::floor(sample / (2. * rate)) * 4.);
        p.setTimeSignature(TimeSignature{4,4}); p.setIsPlaying(running);
        return p;
    }
};

void poll(int ms)
{
    const auto end = GetTickCount64() + ms;
    do
    {
        MSG m;
        while (PeekMessage(&m,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        Sleep(1);
    } while (GetTickCount64() < end);
}
juce::Image screenshot(HWND h, int width, int height, const char* path)
{
    auto dc=GetDC(h), mem=CreateCompatibleDC(dc);
    auto bitmap=CreateCompatibleBitmap(dc,width,height);
    auto old=SelectObject(mem,bitmap);
    PrintWindow(h,mem,2);
    SelectObject(mem,old);
    BITMAPINFO bi{}; bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth=width; bi.bmiHeader.biHeight=-height;
    bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32;
    std::vector<unsigned char> buf((size_t)width*height*4);
    GetDIBits(dc,bitmap,0,height,buf.data(),&bi,DIB_RGB_COLORS);
    DeleteObject(bitmap); DeleteDC(mem); ReleaseDC(h,dc);
    juce::Image image(juce::Image::RGB,width,height,true);
    for(int y=0;y<height;++y) for(int x=0;x<width;++x)
    {
        auto* p=buf.data()+(y*width+x)*4; image.setPixelAt(x,y,juce::Colour(p[2],p[1],p[0]));
    }
    juce::FileOutputStream out(juce::File::getCurrentWorkingDirectory().getChildFile(path));
    juce::PNGImageFormat().writeImageToStream(image,out);
    return image;
}
void drag(HWND root,int x,int y,int delta)
{
    POINT p{x,y}; HWND target=root;
    while (auto child = ChildWindowFromPointEx(target,p,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED))
    {
        if(child==target) break;
        MapWindowPoints(target,child,&p,1); target=child;
    }
    SetFocus(target);
    auto msg=[&](UINT type,int off,WPARAM keys) { SendMessage(target,type,keys,MAKELPARAM(p.x,p.y+off)); poll(12); };
    msg(WM_MOUSEMOVE,0,0); msg(WM_LBUTTONDOWN,0,MK_LBUTTON);
    for(int i=1;i<=12 && delta;i++) msg(WM_MOUSEMOVE,delta*i/12,MK_LBUTTON);
    msg(WM_LBUTTONUP,delta,0); poll(250);
}

int capture(juce::AudioPluginInstance& plugin)
{
    Clock clock;
    plugin.setPlayHead(&clock);
    plugin.setRateAndBufferSizeDetails(rate,block); plugin.prepareToPlay(rate,block);
    std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorIfNeeded());
    if(!editor) return 2;
    editor->addToDesktop(0); editor->setVisible(true); poll(3000);
    const auto hwnd=(HWND)editor->getWindowHandle();
    const int w=editor->getWidth(), h=editor->getHeight();
    if (w!=1000 || h!=600 || !hwnd) return 3;
    screenshot(hwnd,w,h,"evidence/start.png");
    drag(hwnd,498,407,0); poll(500);
    auto empty=screenshot(hwnd,w,h,"evidence/empty.png");
    juce::AudioBuffer<float> audio(2,block); juce::MidiBuffer midi;
    std::vector<float> phrase;
    if (const auto* input=std::getenv("APEX_VOCAL_FIXTURE"))
    {
        std::ifstream file(input,std::ios::binary);
        phrase.resize(length);
        file.read((char*)phrase.data(),length*sizeof(float));
        if (!file) return 6;
    }
    auto render=[&](bool transfer, const char* path) {
        std::ofstream out(path,std::ios::binary);
        clock.running=true;
        for(int pos=0;pos<length;pos+=block) {
            clock.sample=pos;
            for(int i=0;i<block;++i) {
                double t=(pos+i)/(double)rate, phase=juce::MathConstants<double>::twoPi*hz*t;
                float s=(t>=.25 && t<=2.6) ? (float)(.3*sin(phase)+.12*sin(2*phase)+.04*sin(3*phase)) : 0.f;
                if (!phrase.empty() && pos+i<length) s=phrase[(size_t)(pos+i)];
                for(int ch=0;ch<2;++ch) audio.setSample(ch,i,s);
            }
            plugin.processBlock(audio,midi);
            out.write((const char*)audio.getReadPointer(0),sizeof(float)*std::min(block,length-pos));
            poll(transfer ? 5 : 1);
        }
        clock.running=false;
        for(int i=0;i<8;++i) { audio.clear(); plugin.processBlock(audio,midi); poll(12); }
        clock.sample=0; poll(900);
    };
    drag(hwnd,223,26,0); screenshot(hwnd,w,h,"evidence/armed.png");
    render(true,"evidence/transfer.f32"); poll(9000);
    auto notes=screenshot(hwnd,w,h,"evidence/notes.png");
    render(false,"evidence/neutral.f32");
    int bestX=0,bestY=0; double score=0;
    for(int x=95;x<310;x+=8) for(int y=112;y<475;++y) {
        double diff=0;
        for(int dx=-20;dx<=20;dx+=2) {
            auto a=empty.getPixelAt(x+dx,y), b=notes.getPixelAt(x+dx,y);
            diff+=std::abs((int)a.getRed()-b.getRed())+std::abs((int)a.getGreen()-b.getGreen())+std::abs((int)a.getBlue()-b.getBlue());
        }
        if(diff>score) { score=diff; bestX=x; bestY=y; }
    }
    std::cout<<"Detected note candidate x="<<bestX<<" y="<<bestY<<" score="<<score<<std::endl;
    if(score>500) {
        drag(hwnd,bestX,bestY,-180);
        const auto up = screenshot(hwnd,w,h,"evidence/up.png");
        render(false,"evidence/up.f32");
        // Locate the selected note again because the editor scales drag distance.
        const int x = bestX + 40;
        int first = -1, last = -1;
        for (int y = 85; y < h - 28; ++y)
        {
            const auto pixel = up.getPixelAt(x,y);
            if ((int)pixel.getRed() - pixel.getGreen() > 100)
            {
                if (first < 0) first = y;
                last = y;
            }
        }
        if (first < 0) return 5;
        const int centre = (first+last)/2;
        std::cout << "Selected note y=" << centre << std::endl;
        drag(hwnd,x,centre,std::min(355,565-centre));
        screenshot(hwnd,w,h,"evidence/down.png");
        render(false,"evidence/down.f32");
    }
    editor.reset(); plugin.releaseResources(); plugin.setPlayHead(nullptr);
    return score>500 ? 0 : 4;
}
}
