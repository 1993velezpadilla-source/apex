#include "../../Source/AutoKeyCore/ApexAutoKeyProcessor.h"
#include "../../Source/DelayCore/ApexBubblegumDelayProcessor.h"
#include "../../Source/ReverieCore/ApexReverieProcessor.h"
#include "../../Source/UICore/GraphicsQuality.h"
#include <stdexcept>
#include <iostream>

namespace {
void saveFrame(juce::Component& editor,const juce::File& folder,const juce::String& name) {
    juce::MemoryOutputStream png;
    auto image=editor.createComponentSnapshot(editor.getLocalBounds());
    if(!juce::PNGImageFormat().writeImageToStream(image,png) ||
       !folder.getChildFile(name+".png").replaceWithData(png.getData(),png.getDataSize()))
        throw std::runtime_error("Could not save GUI frame");
}
}

void testAutoKeyAndSpace(const juce::File& folder) {
    using namespace APEX;
    int sent=-1, projectKey=-1;
    auto key=std::make_unique<AutoKey::Processor>([&](int result){sent=result;return 14;},
        [](double){},[&](int result){projectKey=result;});
    key->prepareToPlay(48000,1024);
    std::unique_ptr<juce::AudioProcessorEditor> editor(key->createEditor());
    // The presence of Presets and Tune tracks changes child order.
    auto findButton=[&](const juce::String& label) -> juce::Button* {
        for(auto* child:editor->getChildren())
            if(auto* button=dynamic_cast<juce::Button*>(child))
                if(button->getButtonText()==label) return button;
        throw std::runtime_error("Missing Auto Key control");
    };
    auto* apply=findButton("Send to Live Tune");
    auto* profiles=findButton("Presets");
    if(key->getNumPrograms()!=10 || !profiles->isEnabled()) throw std::runtime_error("Missing Auto Key profiles");
    if (!apply || apply->isEnabled()) throw std::runtime_error("Unconfirmed key can be sent");
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> audio(2,1024);
    // F# minor, B minor, C# minor, F# minor. Opposite stereo polarity
    // makes an accidental mono sum silent.
    constexpr int chords[][4]={{54,66,69,73},{59,71,74,78},{61,73,76,80},{54,66,69,73}};
    for(int block=0;block<550 && key->key.load()<0;++block) {
        const auto& chord=chords[(block/25)%4];
        for(int n=0;n<1024;++n) {
            const double t=(block*1024+n)/48000.;
            float x=0;
            for(int note:chord)
                x+=.16f*float(std::sin(juce::MathConstants<double>::twoPi*t*440*std::exp2((note-69)/12.)));
            audio.setSample(0,n,x); audio.setSample(1,n,-x);
        }
        juce::AudioBuffer<float> original(audio);
        key->processBlock(audio,midi);
        for(int ch=0;ch<2;++ch)
            if(std::memcmp(original.getReadPointer(ch),audio.getReadPointer(ch),1024*sizeof(float))!=0)
                throw std::runtime_error("Auto Key changed the audio");
        juce::MessageManager::getInstance()->runDispatchLoopUntil(22);
    }
    if(key->key.load()!=18 || sent!=-1 || !apply->isEnabled())
        throw std::runtime_error("Live stereo F-sharp minor detection failed");
    apply->triggerClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    if(sent!=18) throw std::runtime_error("Explicit button did not send detected key");
    auto* project=findButton("Apply project key");
    if (!project || !project->isEnabled() || projectKey!=-1)
        throw std::runtime_error("Project key was applied before confirmation or is unavailable");
    project->triggerClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    if (projectKey!=18) throw std::runtime_error("Apply project key lost the minor scale");
    saveFrame(*editor,folder,"AutoKey");
    for (const auto size : {juce::Point<int>{360,480}, {300,255}, {740,310}}) {
        editor->setSize(size.x,size.y);
        const auto listen=findButton("Listen again")->getBounds();
        if (!editor->getLocalBounds().contains(profiles->getBounds()) || profiles->getBounds().intersects(listen))
            throw std::runtime_error("Analysis presets clipped or overlapping");
        if(listen.intersects(apply->getBounds()) || listen.getHeight()<44 || apply->getHeight()<44
           || !editor->getLocalBounds().contains(apply->getBounds()))
            throw std::runtime_error("Auto Key touch actions overlap or clip");
        saveFrame(*editor,folder,"AutoKey-"+juce::String(size.x)+"x"+juce::String(size.y));
    }
    juce::MemoryBlock state;
    key->getStateInformation(state);
    auto recalled=std::make_unique<AutoKey::Processor>();
    recalled->setStateInformation(state.getData(),int(state.getSize()));
    if(recalled->key.load()!=18) throw std::runtime_error("Auto Key result did not recall");

    Delay::Processor delay;
    Reverie::Processor reverb;
    std::unique_ptr<juce::AudioProcessorEditor> echoes(delay.createEditor()), tail(reverb.createEditor());
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1700);
    const auto sampleGraph=[](juce::Component& c,juce::Rectangle<int> rect) {
        return c.createComponentSnapshot(rect,true);
    };
    auto echoBounds=juce::Rectangle<int>(220,64,320,28);
    auto tailBounds=juce::Rectangle<int>(18,145,450,36);
    auto initialEcho=sampleGraph(*echoes,echoBounds), initialTail=sampleGraph(*tail,tailBounds);
    delay.getParameterAt(Delay::Mix).setValueNotifyingHost(0);
    reverb.floatAt(10).setValueNotifyingHost(0);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1700);
    const auto changed=[](const juce::Image& a,const juce::Image& b) {
        for(int y=0;y<a.getHeight();++y)for(int x=0;x<a.getWidth();++x)
            if(a.getPixelAt(x,y)!=b.getPixelAt(x,y))return true;
        return false;
    };
    if(!changed(initialEcho,sampleGraph(*echoes,echoBounds)) || !changed(initialTail,sampleGraph(*tail,tailBounds)))
        throw std::runtime_error("Automated Mix did not change an effect response plot");
    // Detached host snapshots must continue to track automation in Low.
    const auto previousQuality=DAW::graphics::quality();
    DAW::graphics::setQuality(DAW::graphics::Quality::Low);
    const auto dryEcho=sampleGraph(*echoes,echoBounds), dryTail=sampleGraph(*tail,tailBounds);
    delay.getParameterAt(Delay::Mix).setValueNotifyingHost(.5f);
    reverb.floatAt(10).setValueNotifyingHost(.5f);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(1500);
    if(!changed(dryEcho,sampleGraph(*echoes,echoBounds)) || !changed(dryTail,sampleGraph(*tail,tailBounds)))
        throw std::runtime_error("Low quality stalled an automated Mix response preview");
    DAW::graphics::setQuality(previousQuality);
    saveFrame(*echoes,folder,"BubblegumDelay");saveFrame(*tail,folder,"Reverie");
    for(const auto size:{juce::Point<int>{360,680},{740,340}}) {
        for(auto* effect:{echoes.get(),tail.get()}) {
            effect->setSize(size.x,size.y);
            saveFrame(*effect,folder,juce::String(effect==echoes.get()?"BubblegumDelay-":"Reverie-")+juce::String(size.x));
        }
    }
    std::cout<<"Auto Key stereo detection, explicit send, recall and automated stereo response plots PASS\n";
}
