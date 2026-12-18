#pragma once
#include "PluginInstanceCore.h"

namespace DAW
{
// Runs the production host with deterministic JUCE editors, including one that
// refuses host scaling. Actual third-party behavior is audited separately.
inline bool writePluginHostDiagnosticFrames(const juce::File& folder)
{
    struct Probe final : juce::AudioProcessorEditor
    {
        Probe(juce::AudioProcessor& processor,bool resize,bool reject)
            :juce::AudioProcessorEditor(processor),rejectScale(reject)
        {setSize(960,540);setResizable(resize,false);if(resize)setResizeLimits(240,180,2400,1400);}
        void setScaleFactor(float scale) override
        {if(!rejectScale)juce::AudioProcessorEditor::setScaleFactor(scale);}
        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colour(0xff111421));g.setColour(juce::Colour(0xffeeca64));
            g.drawRect(getLocalBounds().reduced(2),3);g.setFont(20.0f);
            g.drawText("REAL HOST / TEST EDITOR",getLocalBounds(),juce::Justification::centred);
            for(auto p:std::array<juce::Point<int>,4>{{{4,4},{getWidth()-64,4},{4,getHeight()-34},{getWidth()-64,getHeight()-34}}})
            {g.fillRect(p.x,p.y,60,30);}
        }
        bool rejectScale;
    };
    juce::AudioProcessorGraph processor;
    int cases=0;
    for(int mode=0;mode<3;++mode)
        for(auto size:std::array<juce::Point<int>,3>{{{350,680},{740,340},{1080,700}}})
        {
            auto window=std::make_unique<PluginInstanceCore::PluginEditorWindow>("HOST FIT / FIXTURE");
            auto* probe=new Probe(processor,mode==0,mode==2);
            window->storeNativeEditorSize(960,540);
            window->setEditorIsResizable(mode==0);
            window->setEditorContent(probe);
            window->setSize(size.x,size.y);
            auto* host=window->getContentComponent();
            if(host==nullptr)return false;
            const int editorHeight = host->getHeight() - editorfit::HeaderLayout::height;
            for (int x : {1, editorfit::HeaderLayout::minGrip - 1})
                for (int y : {1, editorfit::HeaderLayout::height - 1})
                    if (host->getComponentAt(x,y) != host) return false;
            const auto visual=probe->getBoundsInParent();
            if(visual.getX()<0||visual.getY()<0)return false;
            if(mode<2&&(visual.getWidth()>host->getWidth()||visual.getHeight()>editorHeight))return false;
            if(mode<2&&(std::abs(visual.getCentreX()-host->getWidth()/2)>2
                        ||std::abs(visual.getCentreY()-(editorHeight)/2)>2))return false;
            if(mode==2)
            {
                auto* surface=probe->getParentComponent();
                auto* viewport=surface?dynamic_cast<juce::Viewport*>(surface->getParentComponent()):nullptr;
                // Viewport has an internal holder, so locate by ancestry.
                for(auto* p=surface;p&&viewport==nullptr;p=p->getParentComponent())viewport=dynamic_cast<juce::Viewport*>(p);
                if(viewport==nullptr)return false;
                viewport->setViewPosition(100000,100000);
                if(viewport->getViewPositionX()+viewport->getViewWidth()<visual.getRight()
                   ||viewport->getViewPositionY()+viewport->getViewHeight()<visual.getBottom())return false;
                viewport->setViewPosition(0,0);
            }
            auto image=host->createComponentSnapshot(host->getLocalBounds());
            juce::FileOutputStream stream(folder.getChildFile("host-"+juce::String(mode)+"-"+juce::String(size.x)+"x"+juce::String(size.y)+".png"));
            if(!stream.openedOk()||!juce::PNGImageFormat().writeImageToStream(image,stream))return false;
            auto editor=window->takeNativeEditor();
            window.reset(); // HWND first, editor second; same production contract.
            editor.reset();++cases;
        }
    return cases==9&&folder.getChildFile("host-report.txt").replaceWithText(
        "APEX_HOST_FIT_PASS cases=9 responsive=true fixed_scaled=true rejected_scale_reachable=true two_phase_close=true\n");
}
}
