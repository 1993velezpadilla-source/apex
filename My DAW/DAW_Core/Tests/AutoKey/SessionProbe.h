#pragma once
#include "../../Source/TrackCore/Track.h"
#include "../../Source/PluginHostCore/ApexNativePluginFormat.h"
#include "../../Source/AutoKeyCore/AutoKeySession.h"

inline juce::Result runAutoKeySessionProbe()
{
    DAW::TrackManager tracks;
    std::map<DAW::TrackID,std::shared_ptr<DAW::PluginChainCore>> chains;
    DAW::ClipRegionPluginCore clips;
    clips.prepare(48000,128);
    juce::AudioPluginFormatManager manager;
    manager.addFormat(std::make_unique<DAW::ApexNativePluginFormat>([&](int key){
        return DAW::sendAutoKeyToSession(key,tracks,chains,clips);
    }));
    apex::v3::native::Processor prototype;
    juce::PluginDescription desc;
    prototype.fillInPluginDescription(desc);
    juce::String error;
    std::vector<juce::AudioProcessor*> targets;
    for(int i=0;i<7;++i) {
        auto* track=tracks.createTrack("Vocal "+juce::String(i+1));
        auto& chain=chains[track->getID()];
        chain=std::make_shared<DAW::PluginChainCore>(); chain->prepare(48000,128);
        if(chain->appendPlugin(desc,DAW::PluginInsertOptions{},manager,error)!=0)
            return juce::Result::fail("Track insert failed: "+error);
        targets.push_back(chain->getSlot(0)->getProcessor());
        const auto id="clip-"+juce::String(i);
        auto load=clips.loadForClip(id,desc,manager);
        if(!load.success) return juce::Result::fail(load.message);
        targets.push_back(load.instance);
        if(i%2==0) clips.setBypassed(id,clips.getEntriesForClip(id)[0].instanceId,true);
    }
    auto sender=manager.createPluginInstance(APEX::AutoKey::description(),48000,128,error);
    auto* key=dynamic_cast<APEX::AutoKey::Processor*>(sender.get());
    if(!key || !key->send) return juce::Result::fail("Auto Key factory failed: "+error);
    for(auto* target:targets)
        for(auto* param:target->getParameters())
            if(auto* p=dynamic_cast<juce::RangedAudioParameter*>(param); p && p->paramID=="noteMask")
                p->setValueNotifyingHost(1.f);
    if(key->send(18)!=14) return juce::Result::fail("Expected seven track and seven clip receivers");
    for(auto* target:targets) {
        juce::MemoryBlock state;
        target->getStateInformation(state);
        prototype.setStateInformation(state.getData(),int(state.getSize()));
        for(auto* param:prototype.getParameters()) {
            auto* p=dynamic_cast<juce::RangedAudioParameter*>(param);
            if(!p) return juce::Result::fail("Expected named parameter");
            const float actual=p->convertFrom0to1(p->getValue());
            if ((p->paramID=="key" && actual!=6) || (p->paramID=="scale" && actual!=2) ||
                (p->paramID=="noteMask" && actual!=0) || (p->paramID=="a4" && std::abs(actual-440.f)>.001f))
                return juce::Result::fail("Incorrect restored value: "+p->paramID);
        }
    }
    return juce::Result::ok();
}
