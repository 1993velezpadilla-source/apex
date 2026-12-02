#include "ApexLiveTuneV3ResearchProcessor.h"
#include <iostream>
#include <memory>
#include <vector>
#include <chrono>
#include <algorithm>
#include <limits>
int main(){
    auto fail=[](int code,int line){std::cerr<<"V3 smoke failure code="<<code<<" line="<<line<<std::endl;return code;};
    juce::ScopedJuceInitialiser_GUI initialise;
    auto p=std::make_unique<apex::v3::native::Processor>();
    juce::PluginDescription d;p->fillInPluginDescription(d);
    if(d.uniqueId!=0x41544c33||d.fileOrIdentifier!="APEX::LiveTuneV3"||p->getParameters().size()!=7)return fail(1,__LINE__);
    auto* retune=p->getParameters()[0];
    retune->setValueNotifyingHost(.4f);
    juce::MemoryBlock state;p->getStateInformation(state);
    retune->setValueNotifyingHost(.1f);p->setStateInformation(state.getData(),int(state.getSize()));
    if(std::abs(retune->getValue()-.4f)>1e-5f)return fail(2,__LINE__);
    std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
    if(!editor||dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get())==nullptr)return fail(3,__LINE__);
    for(auto size:{juce::Point<int>{320,460},juce::Point<int>{420,520},juce::Point<int>{1000,760},juce::Point<int>{740,300},juce::Point<int>{320,560},juce::Point<int>{600,240}}){
        editor->setSize(size.x,size.y);
        for(auto* child:editor->getChildren())
            if(child->isVisible()&&!editor->getLocalBounds().contains(child->getBounds()))return fail(12,__LINE__);
    }
    juce::Slider* retuneKnob=nullptr;
    juce::ComboBox* rangeBox=nullptr;
    for(auto* child:editor->getChildren()){
        if(child->getComponentID()=="retune")retuneKnob=dynamic_cast<juce::Slider*>(child);
        if(child->getComponentID()=="range")rangeBox=dynamic_cast<juce::ComboBox*>(child);
    }
    if(!retuneKnob||!rangeBox||rangeBox->getNumItems()!=4)return fail(13,__LINE__);
    retuneKnob->setValue(40.,juce::sendNotificationSync);
    if(std::abs(retune->getValue()-.1f)>1e-5f)return fail(14,__LINE__);
    rangeBox->setSelectedId(4,juce::sendNotificationSync);
    bool rangeMapped=false;
    for(auto* parameter:p->getParameters())
        if(auto* id=dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter))
            if(id->paramID=="range")rangeMapped=std::abs(id->getValue()-1.f)<1e-5f;
    if(!rangeMapped)return fail(15,__LINE__);
    rangeBox->setSelectedId(1,juce::sendNotificationSync);
    auto* ui=dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get());
    juce::Slider* a4Knob=nullptr;
    juce::ComboBox* keyBox=nullptr;
    juce::ComboBox* scaleBox=nullptr;
    juce::TextButton* settingsButton=nullptr;
    juce::Component* calibrationCard=nullptr;
    juce::TextButton* resetButton=nullptr;
    juce::Slider* humanKnob=nullptr;
    juce::Slider* flexKnob=nullptr;
    for(auto* child:editor->getChildren()){
        if(child->getComponentID()=="a4")a4Knob=dynamic_cast<juce::Slider*>(child);
        if(child->getComponentID()=="key")keyBox=dynamic_cast<juce::ComboBox*>(child);
        if(child->getComponentID()=="scale")scaleBox=dynamic_cast<juce::ComboBox*>(child);
        if(child->getComponentID()=="settings")settingsButton=dynamic_cast<juce::TextButton*>(child);
        if(child->getComponentID()=="a4Card")calibrationCard=child;
        if(child->getComponentID()=="resetA4")resetButton=dynamic_cast<juce::TextButton*>(child);
        if(child->getComponentID()=="humanize")humanKnob=dynamic_cast<juce::Slider*>(child);
        if(child->getComponentID()=="flex")flexKnob=dynamic_cast<juce::Slider*>(child);
    }
    if(!a4Knob||!keyBox||!scaleBox||!settingsButton||!calibrationCard||!resetButton||!humanKnob||!flexKnob||calibrationCard->isVisible()||a4Knob->isVisible()||keyBox->getNumItems()!=12||scaleBox->getNumItems()!=3)return fail(23,__LINE__);
    // The current Apex parameter ranges are intentionally preserved here;
    // these assertions are not a certificate of vendor DLL parity.
    for(int i=0;i<3;++i){
        const auto id=juce::String(i==0?"retune":i==1?"humanize":"flex");
        juce::Slider* slider=nullptr;
        for(auto* child:editor->getChildren())
            if(child->getComponentID()==id)slider=dynamic_cast<juce::Slider*>(child);
        if(!slider||slider->getMinimum()!=0.||slider->getMaximum()!=(i==0?400.:1.))return fail(35,__LINE__);
        auto* param=dynamic_cast<juce::AudioParameterFloat*>(p->getParameters()[i]);
        if(!param)return fail(36,__LINE__);
        slider->setValue(-1.,juce::sendNotificationSync);
        if(param->get()!=0.f)return fail(37,__LINE__);
        slider->setValue(i==0?500.:2.,juce::sendNotificationSync);
        if(param->get()!=(i==0?400.f:1.f))return fail(38,__LINE__);
        slider->setValue(i==0?40.:0.,juce::sendNotificationSync);
    }
    // All choice combinations must fit and keep independent hit targets at
    // both narrow portrait and short landscape editor sizes.
    for(auto size:{juce::Point<int>{320,560},juce::Point<int>{420,720},juce::Point<int>{600,240},juce::Point<int>{740,300},juce::Point<int>{1000,760}}){
        editor->setSize(size.x,size.y);
        for(int ri=1;ri<=4;++ri)for(int ki=1;ki<=12;++ki)for(int si=1;si<=3;++si){
            rangeBox->setSelectedId(ri,juce::sendNotificationSync);
            keyBox->setSelectedId(ki,juce::sendNotificationSync);
            scaleBox->setSelectedId(si,juce::sendNotificationSync);
            if(!ui->selectorGeometryValid())return fail(41,__LINE__);
            const auto frame=ui->panelBounds();
            const auto gear=ui->monitorHeaderBounds(frame,true),mute=ui->monitorHeaderBounds(frame,false);
            if(!frame.contains(gear)||!frame.contains(mute)||gear.intersects(mute)||
               gear.getWidth()!=44||mute.getWidth()!=44||
               gear.getBottom()>retuneKnob->getY()||mute.getBottom()>retuneKnob->getY())
                return fail(64,__LINE__);
            const auto hero=retuneKnob->getBounds();
            const auto left=humanKnob->getBounds(),right=flexKnob->getBounds();
            const bool landscape=size.x>size.y*1.15f;
            const bool tall=size.y>=size.x*1.5f&&size.x>=300;
            const int maxSide=hero.getWidth()*(landscape?60:tall?54:48)/100;
            if(tall&&(rangeBox->getY()!=keyBox->getY()||scaleBox->getY()!=settingsButton->getY()||
                      rangeBox->getBottom()>scaleBox->getY()||size.y-frame.getBottom()>size.y/5))return fail(65,__LINE__);
            if(left.getWidth()>maxSide+1||right.getWidth()>maxSide+1||
               hero.intersects(left)||hero.intersects(right)||left.intersects(right))return fail(43,__LINE__);
            if(landscape&&(left.getRight()+8!=hero.getX()||hero.getRight()+8!=right.getX()))return fail(44,__LINE__);
            if(settingsButton->getWidth()<44||settingsButton->getHeight()<44||
               !editor->getLocalBounds().contains(settingsButton->getBounds()))return fail(45,__LINE__);
            for(auto* c:{rangeBox,keyBox,scaleBox})
                if(c->getBounds().intersects(settingsButton->getBounds()))return fail(46,__LINE__);
            const std::array<juce::ComboBox*,3> boxes{rangeBox,keyBox,scaleBox};
            for(size_t i=0;i<boxes.size();++i){
                const auto r=boxes[i]->getBounds();
                if(r.getWidth()<44||r.getHeight()<44||!editor->getLocalBounds().contains(r))return fail(39,__LINE__);
                for(size_t j=i+1;j<boxes.size();++j)if(r.intersects(boxes[j]->getBounds()))return fail(40,__LINE__);
            }
        }
    }
    for(auto size:{juce::Point<int>{320,560},juce::Point<int>{420,720},juce::Point<int>{600,240},juce::Point<int>{740,300},juce::Point<int>{1000,760}}){
        editor->setSize(size.x,size.y);
        for(auto* box:{rangeBox,keyBox,scaleBox}){
            box->showPopup();
            if(!ui->choiceMenuGeometryValid()||ui->visibleChoiceCount()!=box->getNumItems())return fail(66,__LINE__);
            juce::Button* last=nullptr;
            for(auto* child:editor->getChildren())if(child->getComponentID()=="choiceMenu")
                for(auto* row:child->getChildren())if(row->getComponentID()=="choiceMenuItem"+juce::String(box->getNumItems()))
                    last=dynamic_cast<juce::Button*>(row);
            if(!last||!last->onClick)return fail(67,__LINE__);
            last->onClick();
            if(box->getSelectedId()!=box->getItemId(box->getNumItems()-1)||ui->visibleChoiceCount()!=0)return fail(68,__LINE__);
            box->showPopup();
            if(!ui->choiceMenuGeometryValid())return fail(69,__LINE__);
            ui->dismissChoiceMenu();
        }
    }
    {
        apex::v3::native::MonitorHeaderButton power(false);
        power.setVisible(true);
        for(bool live:{false,true,false,true}){
            power.setMonitorPowerState(live);
            if(!power.isVisible()||power.getToggleState()!=live||power.getButtonText()!=(live?"Bypass pitch correction":"Enable pitch correction"))return fail(70,__LINE__);
        }
    }
    std::cout<<"Compact menus: all 4/12/3 items visible at five sizes, selection and reopen verified; persistent power states verified\n";
    rangeBox->setSelectedId(1,juce::sendNotificationSync);
    keyBox->setSelectedId(1,juce::sendNotificationSync);
    scaleBox->setSelectedId(1,juce::sendNotificationSync);
    std::cout<<"GUI selector layout: 720 combinations; measured text, compact knob geometry and A4 hit target verified\n";

    const juce::StringArray expected{"C / B#","C# / Db","D","D# / Eb","E / Fb","F / E#","F# / Gb","G","G# / Ab","A","A# / Bb","B / Cb"};
    for(int i=0;i<12;++i){
        if(keyBox->getItemText(i)!=expected[i])return fail(24,__LINE__);
        keyBox->setSelectedId(i+1,juce::sendNotificationSync);
        if(std::abs(p->getParameters()[5]->getValue()-float(i)/11.f)>1e-5f)return fail(25,__LINE__);
    }
    keyBox->setSelectedId(1,juce::sendNotificationSync);
    for(int i=0;i<3;++i){
        scaleBox->setSelectedId(i+1,juce::sendNotificationSync);
        if(std::abs(p->getParameters()[6]->getValue()-float(i)/2.f)>1e-5f)return fail(26,__LINE__);
    }
    scaleBox->setSelectedId(1,juce::sendNotificationSync);
    settingsButton->onClick();
    if(!ui->isAdvanced()||!calibrationCard->isVisible()||!a4Knob->isVisible()||
       !retuneKnob->isVisible()||!keyBox->isVisible())return fail(27,__LINE__);
    if(calibrationCard->getHeight()>100||calibrationCard->getWidth()>258)return fail(47,__LINE__);
    for(auto size:{juce::Point<int>{320,460},juce::Point<int>{600,240},juce::Point<int>{740,300}}){
        editor->setSize(size.x,size.y);
        const auto card=calibrationCard->getBounds();
        if(!editor->getLocalBounds().contains(card)||!card.contains(a4Knob->getBounds())||
           !card.contains(resetButton->getBounds()))return fail(48,__LINE__);
    }
    a4Knob->setValue(442.,juce::sendNotificationSync);
    auto* calibration=dynamic_cast<juce::AudioParameterFloat*>(p->getParameters()[3]);
    if(!calibration||std::abs(calibration->get()-442.f)>1e-4f)return fail(28,__LINE__);
    if(std::abs(a4Knob->getMinimum()-440.*std::exp2(-1./12.))>1e-3 ||
       std::abs(a4Knob->getMaximum()-440.*std::exp2(1./12.))>1e-3)return fail(32,__LINE__);
    a4Knob->setValue(400.,juce::sendNotificationSync);
    if(std::abs(calibration->get()-float(a4Knob->getMinimum()))>1e-4f)return fail(33,__LINE__);
    a4Knob->setValue(480.,juce::sendNotificationSync);
    if(std::abs(calibration->get()-float(a4Knob->getMaximum()))>1e-4f)return fail(34,__LINE__);
    resetButton->onClick();
    if(std::abs(calibration->get()-440.f)>1e-4f||settingsButton->getButtonText()!="440.00 Hz")return fail(42,__LINE__);
    std::cout<<"A4 calibration: exact 442 and 440 Hz; endpoints and clamps verified"<<std::endl;
    settingsButton->onClick();
    if(ui->isAdvanced()||calibrationCard->isVisible()||a4Knob->isVisible()||!retuneKnob->isVisible())return fail(29,__LINE__);
    auto snapshot=[&](int w,int h,const char* filename){
        editor->setSize(w,h);
        for(auto* child:editor->getChildren())
            if(child->isVisible()&&!editor->getLocalBounds().contains(child->getBounds()))return false;
        const auto image=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.f);
        auto out=juce::File::getCurrentWorkingDirectory().getChildFile(filename).createOutputStream();
        juce::PNGImageFormat png;
        return out&&png.writeImageToStream(image,*out);
    };
    // Screenshot evidence represents realistic settings, not endpoint tests.
    retuneKnob->setValue(20.,juce::sendNotificationSync);
    humanKnob->setValue(.27,juce::sendNotificationSync);
    if(!snapshot(420,720,"APEX_Live_Tune_V3_Actual_JUCE.png"))return fail(16,__LINE__);
    if(!snapshot(740,300,"APEX_Live_Tune_V3_Landscape_JUCE.png"))return fail(30,__LINE__);
    ui->setAdvanced(true);
    if(!snapshot(420,720,"APEX_Live_Tune_V3_Settings_JUCE.png"))return fail(31,__LINE__);
    ui->setAdvanced(false);
    // Capture actual note selection and input-energy glow via a generated
    // test tone, not a hard-coded note or a mock GUI. No device access.
    scaleBox->setSelectedId(2,juce::sendNotificationSync);
    p->prepareToPlay(48000.,127);
    juce::MidiBuffer evidenceMidi;
    ui->refreshEvidenceFrame();
    for(int at=0;at<15360;at+=127){
        juce::AudioBuffer<float> block(1,127);
        for(int i=0;i<127;++i)
            block.setSample(0,i,float(.3*std::sin(6.283185307179586*273.5*(at+i)/48000.)));
        p->processBlock(block,evidenceMidi);
        if((at/127)%8==0)ui->refreshEvidenceFrame();
    }
    ui->refreshEvidenceFrame();
    using VisualSignal=apex::v3::native::VoiceVisualSignal;
    if(VisualSignal::inputNote(ui->displayedNotePair())!=61||
       VisualSignal::targetNote(ui->displayedNotePair())!=60||
       ui->displayedVoiceLevel()<=.1f)return fail(59,__LINE__);
    if(!snapshot(420,720,"APEX_Live_Tune_V3_Active_Portrait_JUCE.png"))return fail(60,__LINE__);
    if(!snapshot(740,300,"APEX_Live_Tune_V3_Active_Landscape_JUCE.png"))return fail(61,__LINE__);
    p->releaseResources();
    for(int i=0;i<40;++i)ui->refreshEvidenceFrame();
    if(ui->displayedNotePair()!=0||ui->displayedVoiceLevel()!=0.f)return fail(62,__LINE__);
    std::cout<<"Native active GUI evidence: actual C#4 input, C4 target, signal halo and silent decay verified\n";
    scaleBox->setSelectedId(1,juce::sendNotificationSync);
    humanKnob->setValue(0.,juce::sendNotificationSync);
    retuneKnob->setValue(40.,juce::sendNotificationSync);
    editor.reset();
    juce::MidiBuffer midi;
    for(double sr:{44100.,48000.,96000.}){
        p->prepareToPlay(sr,127);
        const int delay=int(std::round(sr*.025));
        if(p->getLatencySamples()!=delay)return fail(4,__LINE__);
        for(bool bypass:{false,true}){
            p->reset();
            int at=0;
            while(at<delay+512){
                juce::AudioBuffer<float> b(1,127);b.clear();
                if(at==0)b.setSample(0,0,.5f);
                if(bypass)p->processBlockBypassed(b,midi);else p->processBlock(b,midi);
                for(int i=0;i<b.getNumSamples();++i)
                    if(std::abs(b.getSample(0,i)-(at+i==delay?.5f:0.f))>1e-6f)return fail(5,__LINE__);
                at+=b.getNumSamples();
            }
        }
        p->reset();
        double energy=0;
        for(int at=0;at<int(sr*.4);at+=127){
            juce::AudioBuffer<float>b(1,127);
            for(int i=0;i<127;++i)b.setSample(0,i,float(.3*std::sin(6.283185307179586*222.55*(at+i)/sr)));
            p->processBlock(b,midi);
            for(int i=0;i<127;++i){
                const float v=b.getSample(0,i);
                if(!std::isfinite(v))return fail(6,__LINE__);
                energy+=double(v)*v;
            }
        }
        if(energy<=0)return fail(7,__LINE__);
        p->releaseResources();
    }
    // Compare active native output to the exact underlying prototype,
    // using identical default controls and distinct callback partitions.
    for(double sr:{44100.,48000.,96000.}){
        using namespace apex::v3;
        auto a=std::make_unique<native::Processor>(),b=std::make_unique<native::Processor>();
        auto reference=std::make_unique<VocalCorrectionPrototype>();
        a->prepareToPlay(sr,511);b->prepareToPlay(sr,511);
        if(!reference->prepare(sr,TransportProfile::Standard25ms,AcquisitionProfile::ExperimentalRecent10ms))return fail(8,__LINE__);
        const int n=int(sr*.65),off=int(sr*.23),on=int(sr*.41);
        std::vector<float>x(n),ref(n),y(n),z(n);
        for(int i=0;i<n;++i){
            const double phase=6.283185307179586*222.55*i/sr;
            x[i]=float(.3*std::sin(phase)+.08*std::sin(2*phase+.3));
        }
        reference->process(x.data(),ref.data(),n);
        auto run=[&](native::Processor& processor,std::vector<float>& output,int maxBlock){
            for(int i=0;i<n;){
                const bool bypass=i>=off&&i<on;
                const int end=i<off?off:i<on?on:n;
                const int count=std::min(maxBlock,end-i);
                juce::AudioBuffer<float> block(1,count);
                block.copyFrom(0,0,x.data()+i,count);
                if(bypass)processor.processBlockBypassed(block,midi);else processor.processBlock(block,midi);
                std::copy_n(block.getReadPointer(0),count,output.data()+i);
                i+=count;
            }
        };
        run(*a,y,511);run(*b,z,31);
        const int delay=a->getLatencySamples(),fade=int(std::round(sr*.005))+2;
        double maxStep=0;
        for(int i=0;i<n;++i){
            if(!std::isfinite(y[i])||y[i]!=z[i])return fail(9,__LINE__);
            if(i<off||i>=on+fade)if(y[i]!=ref[i])return fail(10,__LINE__);
            if(i>=off+fade&&i<on)if(y[i]!=x[i-delay])return fail(11,__LINE__);
            if(i>0)maxStep=std::max(maxStep,std::abs(double(y[i])-y[i-1]));
        }
        std::cout<<"Native chunk and bypass parity sr="<<sr<<" max_step="<<maxStep<<"\\n";
    }
    // Lifecycle and nonfinite input safety with identical automation event times.
    // The reference is another instance of our own engine, not vendor audio.
    for(double sr:{44100.,48000.,96000.}){
        using apex::v3::native::Processor;
        auto a=std::make_unique<Processor>(),b=std::make_unique<Processor>();
        const int segment=int(sr*.09), n=4*segment;
        std::vector<float> x(n),y(n),z(n),clean(n);
        for(int i=0;i<n;++i){
            double phase=6.283185307179586*218.7*i/sr;
            x[i]=float(.23*std::sin(phase)+.055*std::sin(2*phase+.2));
        }
        x[segment/2]=std::numeric_limits<float>::quiet_NaN();
        x[segment+17]=std::numeric_limits<float>::infinity();
        x[2*segment+31]=-std::numeric_limits<float>::infinity();
        std::transform(x.begin(),x.end(),clean.begin(),[](float v){return std::isfinite(v)?v:0.f;});
        auto run=[&](Processor& proc,const std::vector<float>& input,std::vector<float>& output,bool irregular){
            proc.prepareToPlay(sr,1024);
            for(int event=0;event<4;++event){
                // Real automation at identical absolute sample offsets, independent of callback size.
                for(int param=0;param<7;++param){
                    float v=0.f;
                    switch(param){
                        case 0: v=event==0?.05f:event==1?0.f:event==2?.25f:.1f;break;
                        case 1: v=event==2?.5f:0.f;break;
                        case 2: v=event==3?.25f:0.f;break;
                        case 3: v=event==1?.55f:.5f;break;
                        case 4: v=event==2?2.f/3.f:0.f;break;
                        case 5: v=event==3?9.f/11.f:0.f;break;
                        case 6: v=event==3?.5f:0.f;break;
                    }
                    proc.getParameters()[param]->setValueNotifyingHost(v);
                }
                const int end=(event+1)*segment;
                int k=0;
                for(int at=event*segment;at<end;){
                    constexpr int sizes[]={1,31,64,127,256,511,1024};
                    const int count=std::min(irregular?sizes[(k++)%7]:256,end-at);
                    juce::AudioBuffer<float> block(1,count);
                    block.copyFrom(0,0,input.data()+at,count);
                    if(event==2)proc.processBlockBypassed(block,midi);
                    else proc.processBlock(block,midi);
                    std::copy_n(block.getReadPointer(0),count,output.data()+at);
                    at+=count;
                }
            }
        };
        run(*a,x,y,true);run(*b,clean,z,false);
        double maxDelta=0,energy=0;
        for(int i=0;i<n;++i){
            if(!std::isfinite(y[i])||!std::isfinite(z[i]))return fail(17,__LINE__);
            maxDelta=std::max(maxDelta,std::abs(double(y[i])-z[i]));
            energy+=double(y[i])*y[i];
        }
        if(maxDelta>1e-6||energy<=0)return fail(18,__LINE__);
        // Reset must discard audio history even after sustained input and automation.
        a->reset();
        for(int at=0;at<a->getLatencySamples()+512;at+=127){
            juce::AudioBuffer<float> block(1,127);block.clear();
            a->processBlock(block,midi);
            for(int i=0;i<127;++i)if(block.getSample(0,i)!=0.f)return fail(19,__LINE__);
        }
        // Released processors must fail silent in both active and bypass callbacks.
        a->releaseResources();
        for(bool bypass:{false,true}){
            juce::AudioBuffer<float> block(1,127);
            std::fill_n(block.getWritePointer(0),127,.25f);
            if(bypass)a->processBlockBypassed(block,midi);else a->processBlock(block,midi);
            for(int i=0;i<127;++i)if(block.getSample(0,i)!=0.f)return fail(20,__LINE__);
        }
        // Re-prepare at a different rate: latency and history must be reinitialized.
        const double nextRate=sr==48000.?44100.:48000.;
        a->prepareToPlay(nextRate,64);
        if(a->getLatencySamples()!=int(std::round(nextRate*.025)))return fail(21,__LINE__);
        juce::AudioBuffer<float> zero(1,64);zero.clear();
        a->processBlock(zero,midi);
        for(int i=0;i<64;++i)if(zero.getSample(0,i)!=0.f)return fail(22,__LINE__);
        std::cout<<"Native automation, nonfinite, reset, release, rate change sr="<<sr<<" max_delta="<<maxDelta<<"\n";
    }
    // Verify the real signal-fed visual path is transparent to the audio.
    // This test explicitly enables telemetry without an open desktop window.
    for(double sr:{44100.,48000.,96000.}){
        using apex::v3::native::Processor;
        auto a=std::make_unique<Processor>(),b=std::make_unique<Processor>();
        a->prepareToPlay(sr,127);b->prepareToPlay(sr,127);
        auto& visual=a->visualSignal();
        visual.enabled.store(true,std::memory_order_relaxed);
        for(int block=0;block<96;++block){
            juce::AudioBuffer<float> x(1,127),y(1,127);
            for(int i=0;i<127;++i){
                const float v=block==0&&i==0?.75f:
                    block<64?float(.22*std::sin(6.283185307179586*222.55*(block*127+i)/sr)):0.f;
                x.setSample(0,i,v);y.setSample(0,i,v);
            }
            const bool bypass=block>=80&&block<88;
            if(bypass){a->processBlockBypassed(x,midi);b->processBlockBypassed(y,midi);}
            else{a->processBlock(x,midi);b->processBlock(y,midi);}
            for(int i=0;i<127;++i)if(x.getSample(0,i)!=y.getSample(0,i))return fail(49,__LINE__);
            if(block==1&&visual.peak.exchange(0.f,std::memory_order_relaxed)!=.75f)return fail(50,__LINE__);
            if(block>=64&&block<80&&visual.peak.exchange(0.f,std::memory_order_relaxed)!=0.f&&block>64)return fail(51,__LINE__);
            if(bypass&&visual.peak.load(std::memory_order_relaxed)!=0.f)return fail(52,__LINE__);
            if(b->visualSignal().peak.load(std::memory_order_relaxed)!=0.f)return fail(53,__LINE__);
        }
        visual.enabled.store(false,std::memory_order_relaxed);
        juce::AudioBuffer<float> tone(1,127);std::fill_n(tone.getWritePointer(0),127,.4f);
        a->processBlock(tone,midi);
        if(visual.peak.load(std::memory_order_relaxed)!=0.f)return fail(54,__LINE__);
        a->releaseResources();
        std::cout<<"Visual telemetry enabled/disabled parity sr="<<sr<<" delta=0; peak hold, silence and bypass verified\n";
    }
    // Notes are a real detector/target observation, not generated by the UI.
    // C major excludes C#; a stable 273.5 Hz input should map C#4 -> C4.
    for(double sr:{44100.,48000.,96000.}){
        using namespace apex::v3::native;
        auto a=std::make_unique<Processor>();
        a->getParameters()[6]->setValueNotifyingHost(.5f);
        a->prepareToPlay(sr,127);
        auto& signal=a->visualSignal();
        signal.enabled.store(true,std::memory_order_relaxed);
        int last=0;
        for(int at=0;at<int(sr*.32);at+=127){
            juce::AudioBuffer<float> b(1,127);
            for(int i=0;i<127;++i)b.setSample(0,i,float(.3*std::sin(6.283185307179586*273.5*(at+i)/sr)));
            a->processBlock(b,midi);
            last=signal.notes.load(std::memory_order_relaxed);
        }
        if(VoiceVisualSignal::inputNote(last)!=61||VoiceVisualSignal::targetNote(last)!=60)return fail(55,__LINE__);
        juce::AudioBuffer<float> b(1,127);b.clear();
        a->processBlock(b,midi);
        if(signal.notes.load(std::memory_order_relaxed)!=0)return fail(56,__LINE__);
        std::fill_n(b.getWritePointer(0),127,.2f);
        a->processBlockBypassed(b,midi);
        if(signal.notes.load(std::memory_order_relaxed)!=0)return fail(57,__LINE__);
        a->reset();
        if(signal.notes.load(std::memory_order_relaxed)!=0)return fail(58,__LINE__);
        std::cout<<"Live note target sr="<<sr<<" detected=C#4 target=C4; silence/bypass/reset verified\n";
    }
    std::cout<<"V3 isolated linked JUCE research smoke PASS\n";
    return 0;
}
