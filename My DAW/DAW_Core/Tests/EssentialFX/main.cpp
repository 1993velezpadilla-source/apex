#include "../../Source/EssentialFX/ApexEssentialProcessors.h"
#include <iostream>
#include <stdexcept>

using namespace APEX::EssentialFX;
static int checks=0;
int testEssentialNativeCatalog(const juce::File&);
void testAutoKeyAndSpace(const juce::File&);
static void require(bool good,const char* message) {++checks;if(!good)throw std::runtime_error(message);}
template<Kind K> void run(const juce::File& folder) {
    Processor<K> p;juce::PluginDescription description;p.fillInPluginDescription(description);
    require(isDescription(description,K),"native identity mismatch");
    require(create(description)!=nullptr,"native factory failed");
    auto bad=description;bad.uniqueId=0;require(create(bad)==nullptr,"factory accepted wrong identity");
    require(p.getNumPrograms()==10,"preset catalog missing");
    for(int i=0;i<p.getNumPrograms();++i) {
        require(p.getProgramName(i).isNotEmpty(),"unnamed program");
        p.setCurrentProgram(i);require(!p.modified(),"preset values do not match");
        juce::MemoryBlock state;p.getStateInformation(state);Processor<K> restored;
        restored.setStateInformation(state.getData(),int(state.getSize()));
        require(restored.getCurrentProgram()==i,"program not recalled");
        for(const auto* original:p.getParameters())require(std::abs(original->getValue()-restored.getParameters()[original->getParameterIndex()]->getValue())<1e-6f,"parameter not recalled");
    }
    p.setCurrentProgram(0);
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add(juce::AudioChannelSet::mono());layout.outputBuses.add(juce::AudioChannelSet::stereo());
    require(p.isBusesLayoutSupported(layout),"mono-to-stereo not supported");
    layout.outputBuses.set(0,juce::AudioChannelSet::mono());require(p.isBusesLayoutSupported(layout),"mono layout missing");
    layout.inputBuses.set(0,juce::AudioChannelSet::discreteChannels(6));require(!p.isBusesLayoutSupported(layout),"unsupported layout accepted");
    p.setRateAndBufferSizeDetails(48000,128);p.prepareToPlay(48000,128);
    require(p.getLatencySamples()==(K==Kind::DeClick?52:0),"incorrect latency contract");
    juce::AudioBuffer<float> buffer(2,128);juce::MidiBuffer midi;
    for(int block=0;block<100;++block) {
        for(int i=0;i<128;++i) {const float sample=.2f*std::sin(float(2*pi*440*(block*128+i)/48000));buffer.setSample(0,i,sample);buffer.setSample(1,i,sample);}
        if(block==30)buffer.setSample(0,50,.95f);
        p.processBlock(buffer,midi);
        for(int c=0;c<2;++c)for(int i=0;i<128;++i)require(std::isfinite(buffer.getSample(c,i)),"nonfinite processor output");
    }
    const auto meter=p.meter();require(meter.sequence==100&&meter.input>0&&meter.output>0,"live metering inactive");
    if constexpr(K==Kind::DeClick)require(meter.repairs>0,"hosted de-click did not repair impulse");
    // Host bypass has exactly the same delay as normal processing.
    Processor<K> bypass;bypass.setRateAndBufferSizeDetails(48000,128);bypass.prepareToPlay(48000,128);
    bypass.parameters().getParameter("bypass")->setValueNotifyingHost(1);
    for(int block=0;block<20;++block) {
        buffer.clear();if(block==10)buffer.setSample(0,17,.5f);
        bypass.processBlockBypassed(buffer,midi);
        if(block==10)require(std::abs(buffer.getSample(0,17+bypass.getLatencySamples())-.5f)<1e-6f,"bypass is not aligned");
    }
    if constexpr(K==Kind::DeClick)require(bypass.meter().repairs==0,"bypassed detector reports repairs");
    Editor<K> editor(p);
    // Feed two seconds of actual audio through the production processor and
    // presentation updates so screenshots show measured activity, not a mock.
    juce::AudioBuffer<float> preview(2,800);
    for(int frame=0;frame<120;++frame) {
        for(int n=0;n<800;++n) {
            const double time=(frame*800+n)/48000.;
            const float envelope=.12f+.07f*float(std::sin(2*pi*2.3*time));
            const float sample=envelope*(float(std::sin(2*pi*220*time))+.3f*float(std::sin(2*pi*440*time)));
            preview.setSample(0,n,sample);preview.setSample(1,n,sample);
        }
        if constexpr(K==Kind::DeClick)if(frame%23==0)preview.addSample(0,300,.8f);
        p.processBlock(preview,midi);editor.advance(1./60);
    }
    const std::array<juce::Point<int>,7> sizes{{{360,680},{740,340},{1080,650},{320,580},{600,300},{320,300},{360,400}}};
    for(const auto size:sizes) {
        editor.setSize(size.x,size.y);
        require(editor.getLocalBounds().contains(editor.plotBounds()),"plot outside editor");
        for(int i=0;i<profile(K).controls;++i) {
            const auto rect=editor.control(i)->getBounds();
            require(editor.getLocalBounds().contains(rect),"dial outside editor");
            require(rect.getWidth()>=44&&rect.getHeight()>=44,"dial touch target too small");
            require(!rect.intersects(editor.plotBounds()),"dial overlaps plot");
            require(!rect.intersects(editor.presetBounds()),"dial overlaps presets");
            require(!rect.intersects(editor.bypassBounds()),"dial overlaps bypass");
            for(int j=i+1;j<profile(K).controls;++j)require(!rect.intersects(editor.control(j)->getBounds()),"controls overlap");
        }
        require(editor.bypassBounds().getHeight()>=44,"bypass touch target too small");
        editor.advance(.016);
        auto image=editor.createComponentSnapshot(editor.getLocalBounds(),true,1);
        const auto name=juce::String(profile(K).title).removeCharacters("- ")+"-"+juce::String(size.x)+"x"+juce::String(size.y)+".png";
        juce::MemoryOutputStream png;
        require(juce::PNGImageFormat().writeImageToStream(image,png)
            && folder.getChildFile(name).replaceWithData(png.getData(),png.getDataSize()),"could not replace real GUI frame");
    }
   #if !JUCE_ANDROID && !JUCE_IOS
    // Drag a desktop host across the layout breakpoint in both directions.
    for (auto width : {839,840,980,839}) {
        editor.setSize(width,480);
        const auto first=editor.control(0)->getBounds();
        if (width>=840) {
            require(editor.plotBounds().getRight()<=first.getX(),"desktop controls overlap analyzer");
            require(editor.presetBounds().getBottom()<=editor.plotBounds().getY(),"preset covers analyzer");
        } else {
            require(editor.plotBounds().getBottom()<=first.getY(),"compact control layout did not return");
        }
        for(int i=0;i<editor.getNumChildComponents();++i) {
            const auto bounds=editor.getChildComponent(i)->getBounds();
            require(editor.getLocalBounds().contains(bounds),"control outside resized host");
            require(bounds.getHeight()>=44 && bounds.getWidth()>=44,"resized touch target too small");
            for(int j=i+1;j<editor.getNumChildComponents();++j)
                require(!bounds.intersects(editor.getChildComponent(j)->getBounds()),"resized controls overlap");
        }
    }
   #endif
    // Changing host block size must not reset lookahead or delay histories.
    for(int size:{0,1,17,64,127,512,2048}) {
        juce::AudioBuffer<float> variable(2,size);
        for(int c=0;c<2;++c)for(int n=0;n<size;++n)variable.setSample(c,n,.1f);
        p.processBlock(variable,midi);
        for(int c=0;c<2;++c)for(int n=0;n<size;++n)require(std::isfinite(variable.getSample(c,n)),"variable block processing failed");
    }
    // Mono buses have one signal owner; the spare output is never read as input.
    juce::AudioProcessor::BusesLayout mono;
    mono.inputBuses.add(juce::AudioChannelSet::mono());mono.outputBuses.add(juce::AudioChannelSet::mono());
    require(p.setBusesLayout(mono),"mono bus change failed");
    p.prepareToPlay(44100,64);juce::AudioBuffer<float> monoBuffer(1,64);monoBuffer.clear();
    monoBuffer.setSample(0,0,.2f);p.processBlock(monoBuffer,midi);
    for(int n=0;n<64;++n)require(std::isfinite(monoBuffer.getSample(0,n)),"mono processing failed");
    p.releaseResources();
    std::cout<<profile(K).name<<": native factory, presets, state, DSP, bypass, seven touch layouts PASS\n";
}
void testGenesis(const juce::File&);
void testRestoration(const juce::File&);
int main(int argc,char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    try {
        const auto folder=argc>1?juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]):juce::File::getCurrentWorkingDirectory().getChildFile("essential-fx-frames");
        require(folder.createDirectory().wasOk(),"cannot create frame folder");
        checks += testEssentialNativeCatalog(folder);
        testAutoKeyAndSpace(folder);
        run<Kind::Chorus>(folder);run<Kind::Flanger>(folder);
        run<Kind::Wide>(folder);run<Kind::DeClick>(folder);
        testGenesis(folder);
        testRestoration(folder);
        std::cout<<"PASS "<<checks<<" JUCE processor/editor assertions; frames="<<folder.getFullPathName()<<'\n';
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
