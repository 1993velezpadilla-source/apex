#include "../../Source/PluginHostCore/ApexNativePluginFormat.h"
#include "../../Source/PluginHostCore/NativeFactoryPresets.h"
#include "../../Source/ParametricEQUI/ApexQ4Editor.h"
#include <iostream>
#include <stdexcept>

int testEssentialNativeCatalog(const juce::File& folder)
{
    using namespace APEX::EssentialFX;
    int checks=0;
    auto require=[&](bool good,const char* message){++checks;if(!good)throw std::runtime_error(message);};
    juce::AudioPluginFormatManager manager;
    manager.addFormat(std::make_unique<DAW::ApexNativePluginFormat>());
    auto* format=manager.getFormat(0);
    require(format!=nullptr,"unified native format missing");
    require(manager.getNumFormats()==1&&format->getName()=="APEX Native","native format registered more than once");
    juce::OwnedArray<juce::PluginDescription> catalog;
    format->findAllTypesForFile(catalog,{});
    require(catalog.size()==21,"native catalog must expose twenty-one effects");
    const char* legacy[]={"APEX::G10","APEX::ParametricEQ","APEX::Opto2A","APEX::PrecisionC3",
        "APEX::BubblegumLimiter","APEX::PrecisionG","APEX::BubblegumDelay","APEX::ReverieReverb",
        "APEX::LiveTuneV3","APEX::Preamp","APEX::DeEsser"};
    for(int i=0;i<11;++i)require(catalog[i]->fileOrIdentifier==legacy[i],"existing native catalog order changed");
    for(int i=0;i<catalog.size();++i)for(int j=i+1;j<catalog.size();++j)
    {
        require(catalog[i]->fileOrIdentifier!=catalog[j]->fileOrIdentifier,"duplicate native identifier");
        require(catalog[i]->uniqueId!=catalog[j]->uniqueId,"duplicate native UID");
    }
    // Exercise the production editor through the same host factory as a project.
    {
        namespace eq = APEX::ParametricEQ;
        juce::String error;
        auto instance=manager.createPluginInstance(*catalog[1],48000,128,error);
        auto* prism=dynamic_cast<eq::Processor*>(instance.get());
        require(prism!=nullptr,"Prism processor unavailable");
        prism->prepareToPlay(48000,128);
        auto* gain=prism->getParametricEQParameter(eq::kOutputGainParameter);
        std::unique_ptr<juce::AudioProcessorEditor> base(prism->createEditor());
        auto* editor=dynamic_cast<eq::ApexQ4Editor*>(base.get());
        require(editor && gain,"Prism production editor or output parameter unavailable");
        auto* dial=dynamic_cast<juce::Slider*>(editor->findChildWithID("peq.output.gain"));
        require(dial && dial->isVisible() && dial->isEnabled(),"Prism Output dial missing");
        require(dial->getMinimum()==-36.0 && dial->getMaximum()==36.0 && dial->getValue()==0.0,
                "Prism Output must use the hosted dB range and unity default");
        require(dial->isDoubleClickReturnEnabled() && dial->getDoubleClickReturnValue()==0.0,
                "Prism Output must reset to unity on double-click");

        // The processor accepts continuous automation. Verify fractional
        // decibels, not just the rounded one-decimal readout.
        dial->setValue(-2.375,juce::sendNotificationSync);
        require(std::abs(gain->getUnitsValue()+2.375f)<.001f,"Prism Output quantized the hosted gain");
        dial->setValue(-6.0,juce::sendNotificationSync);
        require(std::abs(gain->getUnitsValue()+6.f)<.01f,"Prism Output edit missed the hosted gain");
        juce::MemoryBlock state;
        prism->getStateInformation(state);
        const auto now=juce::Time::getCurrentTime();
        const auto centre=dial->getLocalBounds().toFloat().getCentre();
        dial->mouseDoubleClick({juce::Desktop::getInstance().getMainMouseSource(),centre,{},1.f,
                                0.f,0.f,0.f,0.f,dial,dial,now,centre,now,2,false});
        require(dial->getValue()==0.0 && std::abs(gain->getUnitsValue())<.01f,
                "Prism Output double-click did not restore unity");
        prism->setStateInformation(state.getData(),static_cast<int>(state.getSize()));
        editor->refreshForTesting();
        require(std::abs(dial->getValue()+6.0)<.01,"Prism Output did not reflect restored state");
        gain->setValueNotifyingHost(gain->toNormalised(-2.f));
        editor->refreshForTesting();
        require(std::abs(dial->getValue()+2.0)<.01,"Prism Output did not follow host automation");

        const std::array<juce::Point<int>,5> sizes{{{320,620},{350,680},{460,320},{740,340},{1080,700}}};
        for (const auto size:sizes)
        {
            editor->setSize(size.x,size.y);
            const auto bounds=dial->getBounds();
            require(dial->isVisible() && bounds.getWidth()>=44 && bounds.getHeight()>=40
                    && editor->getLocalBounds().contains(bounds)
                    && bounds.getY()>=editor->graphBoundsForTesting().getBottom(),
                    "Prism Output needs an accessible target inside the footer");
            for (auto* child:editor->getChildren())
                if (child->isVisible() && dynamic_cast<juce::Button*>(child))
                    require(!bounds.intersects(child->getBounds()),"Prism Output overlaps a button");
            if (size.x==320 || size.x==460) continue;
            auto image=editor->createComponentSnapshot(editor->getLocalBounds());
            const auto name="PrismOutput-"+juce::String(size.x)+"x"+juce::String(size.y)+".png";
            juce::MemoryOutputStream png;
            require(juce::PNGImageFormat().writeImageToStream(image,png)
                    && folder.getChildFile(name).replaceWithData(png.getData(),png.getDataSize()),
                    "Prism Output GUI frame failed");
        }
        base.reset();
        prism->releaseResources();
    }
    int banks=0;
    for (const auto* description : catalog) {
        const auto bank=DAW::NativeFactoryPresets::find(*description);
        if (!bank.count) continue;
        ++banks;
        require(bank.count>=10,"incomplete factory bank");
        auto foreign=*description;
        foreign.pluginFormatName="VST3";
        require(!DAW::NativeFactoryPresets::find(foreign).count,"foreign effect received native presets");
        juce::String error;
        auto instance=manager.createPluginInstance(*description,48000,128,error);
        auto saved=manager.createPluginInstance(*description,48000,128,error);
        require(instance && saved,"preset processor unavailable");
        for (int i=0;i<bank.count;++i) {
            require(DAW::NativeFactoryPresets::recall(*instance,bank,i),"factory recipe failed");
            juce::MemoryBlock data;
            instance->getStateInformation(data);
            saved->setStateInformation(data.getData(),(int)data.getSize());
            require(DAW::NativeFactoryPresets::recall(*saved,bank,i,true),"recipe state not restored");
        }
    }
    require(banks==9,"missing host preset button");
    int index=11;
    for(auto kind:{Kind::Wide,Kind::Flanger,Kind::DeClick,Kind::Chorus})
    {
        const auto& d=*catalog[index++];const auto& expected=profile(kind);
        require(isDescription(d,kind),"appended native identity mismatch");
        require(format->fileMightContainThisPluginType(d.fileOrIdentifier),"native identifier rejected");
        require(format->doesPluginStillExist(d),"native identity not restorable");
        require(format->getNameOfPluginFromIdentifier(d.fileOrIdentifier)==expected.name,"native name mismatch");
        juce::String error;
        auto instance=manager.createPluginInstance(d,48000,128,error);
        require(instance!=nullptr,"real host manager cannot instantiate essential effect");
        require(instance->getName()==expected.name,"host manager created wrong effect");
        instance->prepareToPlay(48000,128);
        require(instance->getLatencySamples()==(kind==Kind::DeClick?52:0),"host latency contract mismatch");
        juce::AudioBuffer<float> buffer(2,128);juce::MidiBuffer events;
        for(int block=0;block<8;++block)
        {
            for(int n=0;n<128;++n){const float v=.15f*float(std::sin(2*pi*440*(block*128+n)/48000));buffer.setSample(0,n,v);buffer.setSample(1,n,v);}
            instance->processBlock(buffer,events);
            for(int c=0;c<2;++c)for(int n=0;n<128;++n)require(std::isfinite(buffer.getSample(c,n)),"real host produced nonfinite output");
        }
        require(buffer.getMagnitude(0,128)>.01f,"real host effect muted valid audio");
        std::unique_ptr<juce::AudioProcessorEditor> editor(instance->createEditor());
        require(editor!=nullptr,"real host effect editor missing");
        editor.reset();
        juce::MemoryBlock state;instance->getStateInformation(state);
        auto restored=manager.createPluginInstance(d,48000,128,error);
        require(restored!=nullptr,"saved native identity did not reopen");
        restored->setStateInformation(state.getData(),int(state.getSize()));
        require(restored->getParameters().size()==instance->getParameters().size(),"host state parameter count changed");
        for(int i=0;i<instance->getParameters().size();++i)
            require(std::abs(restored->getParameters()[i]->getValue()-instance->getParameters()[i]->getValue())<1e-6f,"host state parameter changed");
        auto bad=d;bad.uniqueId=0;
        require(!format->doesPluginStillExist(bad),"foreign UID accepted as native effect");
        require(manager.createPluginInstance(bad,48000,128,error)==nullptr,"factory accepted mismatched UID");
        instance->releaseResources();
    }
    juce::String error;
    for(const auto& design:APEX::Restoration::designs) {
        const auto& d=*catalog[++index];
        require(APEX::Restoration::match(d)==&design,"restoration catalog entry mismatch");
        require(format->fileMightContainThisPluginType(d.fileOrIdentifier) && format->doesPluginStillExist(d),"restoration recall failed");
        auto effect=manager.createPluginInstance(d,48000,128,error);
        require(effect && effect->getName()==d.name,"native restoration instance missing");
    }
    const auto& genesis=*catalog[++index];
    require(index==19 && APEX::Genesis::matches(genesis),"Genesis must be the twentieth native effect");
    require(format->fileMightContainThisPluginType(genesis.fileOrIdentifier) && format->doesPluginStillExist(genesis),"Genesis missing from scanner");
    require(format->getNameOfPluginFromIdentifier(genesis.fileOrIdentifier)==genesis.name,"Genesis display name mismatch");
    auto wrong=genesis;wrong.uniqueId=0;
    require(!format->doesPluginStillExist(wrong) && !manager.createPluginInstance(wrong,48000,128,error),"incorrect Genesis UID accepted");
    const auto& vocal=*catalog[++index];
    require(index==20 && apex::vocaltune::ApexTuneProcessor::matches(vocal), "Vocal Tune must append after Genesis");
    require(format->fileMightContainThisPluginType(vocal.fileOrIdentifier) && format->doesPluginStillExist(vocal), "Vocal Tune missing from scanner");
    auto tuner=manager.createPluginInstance(vocal,48000,128,error);
    require(tuner && tuner->getName()==vocal.name, "Vocal Tune failed native creation");
    tuner->prepareToPlay(48000,128);
    juce::AudioBuffer<float> vocalSignal(2,128);
    juce::MidiBuffer midi;
    vocalSignal.clear();
    vocalSignal.setSample(0,17,.4f);
    tuner->processBlock(vocalSignal,midi);
    require(vocalSignal.getSample(0,17)==.4f && vocalSignal.getMagnitude(1,0,128)==0.f, "Transfer must begin dry");
    tuner->releaseResources();
    auto hidden=manager.createPluginInstance(APEX::C4::C4NativePluginFormat::createC4Description(),48000,128,error);
    require(hidden!=nullptr,"hidden legacy C4 no longer restorable");
    std::cout<<"Unified native catalog: twenty-one effects with Vocal Tune last, real host DSP/state/editor PASS\n";
    return checks;
}
