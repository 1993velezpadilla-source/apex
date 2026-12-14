#pragma once
#include "../ReverieCore/ApexReverieProcessor.h"
#include "../DelayCore/ApexBubblegumDelayProcessor.h"

namespace APEX::SpaceUI
{
// Native editor, real parameter callbacks and software-rendered JUCE frames.
// This diagnostic runs only from the existing explicit GUI snapshot command.
inline bool writeSpaceEditorFrames(const juce::File& folder)
{
    juce::PNGImageFormat png;
    int checked=0;
    for(bool reverb:{true,false})
    {
        std::unique_ptr<juce::AudioProcessor> processor;
        if(reverb)processor=std::make_unique<APEX::Reverie::Processor>();
        else processor=std::make_unique<APEX::Delay::Processor>();
        processor->prepareToPlay(48000,128);
        std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditor());
        if(!editor || !editor->isResizable())return false;
        std::vector<juce::Slider*> sliders;
        for(auto* child:editor->getChildren())
            if(auto* slider=dynamic_cast<juce::Slider*>(child))sliders.push_back(slider);
        if(sliders.size()!=(reverb?10u:9u))return false;
        // Actual entry callbacks must target the existing hosted parameter.
        constexpr int delayIds[]{APEX::Delay::Note,APEX::Delay::Feedback,APEX::Delay::ModDepth,
            APEX::Delay::ModRate,APEX::Delay::HiPass,APEX::Delay::LowPass,APEX::Delay::Mix,
            APEX::Delay::OutputDb,APEX::Delay::ManualBpm};
        for(size_t i=0;i<sliders.size();++i)
        {
            auto* slider=sliders[i];
            const auto value=slider->getRange().getStart()+slider->getRange().getLength()*.6;
            slider->setValue(value,juce::sendNotificationSync);
            const int id=reverb?int(i)+2:delayIds[i];
            const auto& param=*processor->getParameters()[id];
            const float expected=param.getValueForText(juce::String(slider->getValue(),6));
            if(std::abs(param.getValue()-expected)>.001f)return false;
        }
        if(!reverb)
            for(auto* child:editor->getChildren())
                if(auto* choice=dynamic_cast<Choice*>(child))
                {
                    int id=choice->getName()=="Timing source"?APEX::Delay::SyncMode
                        :choice->getName()=="Note division"?APEX::Delay::Note:APEX::Delay::Analog;
                    const auto expected=int(std::lround(processor->getParameters()[id]->getValue()
                        *(id==APEX::Delay::SyncMode?2:id==APEX::Delay::Note?12:4)))+1;
                    if(choice->getSelectedId()!=expected)return false;
                }
        juce::MemoryBlock before;
        processor->getStateInformation(before);
        for(const auto size:{juce::Point<int>{320,568},{350,680},{740,300},{740,306},{740,340},{900,450},{1000,600},{1280,720}})
        {
            editor->setSize(size.x,size.y);
            std::vector<juce::Rectangle<int>> targets;
            for(auto* child:editor->getChildren())
            {
                if(!child->isVisible() || (!dynamic_cast<juce::Slider*>(child)
                    && !dynamic_cast<juce::Button*>(child)))continue;
                const auto b=child->getBounds();
                if(!editor->getLocalBounds().contains(b) || b.getWidth()<44 || b.getHeight()<44)return false;
                for(auto previous:targets)if(previous.intersects(b))return false;
                targets.push_back(b);
            }
            juce::MemoryBlock after;
            processor->getStateInformation(after);
            if(before!=after)return false;
            auto stream=folder.getChildFile(juce::String(reverb?"reverie-":"delay-")
                +juce::String(size.x)+"x"+juce::String(size.y)+".png").createOutputStream();
            if(!stream || !png.writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()),*stream))return false;
            ++checked;
        }
        processor->releaseResources();
    }
    return folder.getChildFile("space-report.txt").replaceWithText(
        "APEX_SPACE_GUI_PASS responsive_cases="+juce::String(checked)
        +" parameter_entry=true resize_state_preserved=true controls_inside=true overlap=false\n");
}
}
