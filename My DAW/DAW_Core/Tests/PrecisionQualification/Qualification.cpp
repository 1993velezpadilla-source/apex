#include <JuceHeader.h>
#include "../../Source/CompressorCore/ApexPrecisionCompressorProcessor.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using APEX::PrecisionC3::Processor;
using namespace APEX::PrecisionC3;
using Clock = std::chrono::steady_clock;
constexpr double pi = 3.14159265358979323846;
using Audio = std::array<std::vector<float>, 2>;

static void require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}
// Precision C's responsive controls are on a canvas inside a viewport.
// Resolve each control against the current editor, including after reopen.
static juce::Component* editorControl(juce::Component& editor, const juce::String& name)
{
    const auto visit = [&](auto&& self, juce::Component& parent) -> juce::Component*
    {
        for (auto* child : parent.getChildren())
        {
            if (child->getName() == name) return child;
            if (auto* found = self(self, *child)) return found;
        }
        return nullptr;
    };
    if (auto* found = visit(visit, editor)) return found;
    throw std::runtime_error("Missing editor control "+name.toStdString());
}

static double db(double rms) { return 20.0 * std::log10(std::max(1e-12, rms)); }
static double rms(const std::vector<float>& x, size_t begin, size_t end)
{
    require(end <= x.size() && end > begin, "Invalid RMS window");
    double sum = 0;
    for (size_t i = begin; i < end; ++i) sum += double(x[i]) * x[i];
    return std::sqrt(sum / double(end - begin));
}
static Audio stimulus(int rate, int kind)
{
    Audio a;
    const size_t count = size_t(rate) * 3;
    for (auto& ch : a) ch.resize(count);
    std::mt19937 rng(0xC32026);
    std::uniform_real_distribution<double> random(-1.0, 1.0);
    double pink = 0.0;
    for (size_t i = 0; i < count; ++i)
    {
        const double t = double(i) / rate;
        const double sine = std::sin(2*pi*1000*t);
        const double step = t < 1 ? 0.025 : (t < 2 ? 0.75 : 0.025);
        double v = step*sine;
        if (kind == 1) v = i == size_t(rate) ? 0.9 : 0.0;
        if (kind == 2) v = (t >= 1 && t < 1.075 ? 0.75 : 0.025)*sine;
        if (kind == 3) v = 0.24*(std::sin(2*pi*97*t)+sine+std::sin(2*pi*7993*t));
        if (kind == 4) v = 0.55*random(rng);
        if (kind == 5) {
            pink = 0.98*pink + 0.02*random(rng);
            v = std::clamp(2.0*pink, -0.95, 0.95); // low-pass noise, NOT certified pink
        }
        if (kind == 6) {
            const double k = std::log(18000.0/20.0)/3.0;
            v = 0.55*std::sin(2*pi*20.0*std::expm1(k*t)/k);
        }
        a[0][i] = float(v); a[1][i] = float(v*0.6);
    }
    return a;
}
static void wav(const fs::path& path, const Audio& a, int rate)
{
    // IEEE float WAV; Windows x64 little-endian. No clipping or quantization.
    std::ofstream f(path, std::ios::binary);
    require(bool(f), "WAV open failed");
    auto tag=[&](const char* s){f.write(s,4);};
    auto u16=[&](uint16_t v){f.write(reinterpret_cast<const char*>(&v),2);};
    auto u32=[&](uint32_t v){f.write(reinterpret_cast<const char*>(&v),4);};
    const uint32_t bytes=uint32_t(a[0].size()*8);
    tag("RIFF"); u32(48+bytes); tag("WAVE"); tag("fmt "); u32(16);
    u16(3); u16(2); u32(uint32_t(rate)); u32(uint32_t(rate*8)); u16(8); u16(32);
    tag("fact"); u32(4); u32(uint32_t(a[0].size()));
    tag("data"); u32(bytes);
    for(size_t i=0;i<a[0].size();++i)
        for(const auto& ch:a) f.write(reinterpret_cast<const char*>(&ch[i]),4);
    require(bool(f), "WAV write failed");
}
struct Capture { Audio audio; int latency=0; double p99us=0, maxus=0; };
static Capture render(juce::AudioProcessor& p, const Audio& dry, int rate, int block)
{
    p.setPlayConfigDetails(2,2,rate,block);
    require(p.getTotalNumInputChannels()==2 && p.getTotalNumOutputChannels()==2,
            "Unsupported bus layout in stereo qualification");
    p.setNonRealtime(true);
    p.prepareToPlay(rate,block);
    Capture result;
    result.latency=p.getLatencySamples();
    require(result.latency>=0 && result.latency<rate, "Invalid reported latency");
    result.audio=dry;
    for(auto& ch:result.audio) ch.resize(ch.size()+size_t(result.latency),0);
    std::vector<double> times;
    times.reserve(result.audio[0].size()/size_t(block)+1);
    juce::MidiBuffer midi;
    for(size_t pos=0;pos<result.audio[0].size();pos+=size_t(block))
    {
        const int n=int(std::min(size_t(block),result.audio[0].size()-pos));
        float* pointers[]={result.audio[0].data()+pos,result.audio[1].data()+pos};
        juce::AudioBuffer<float> b(pointers,2,n);
        midi.clear();
        const auto start=Clock::now();
        p.processBlock(b,midi);
        const auto end=Clock::now();
        times.push_back(std::chrono::duration<double,std::micro>(end-start).count());
        require(p.getLatencySamples()==result.latency,"Latency changed during fixed configuration");
        for(auto& ch:result.audio)
            for(int i=0;i<n;++i) require(std::isfinite(ch[pos+size_t(i)]),"Non-finite sample");
    }
    p.releaseResources();
    std::sort(times.begin(),times.end());
    result.p99us=times[size_t(0.99*double(times.size()-1))];
    result.maxus=times.back();
    return result;
}
static void nativeSet(Processor& p, int index, const juce::String& value)
{
    auto* param=p.getParameters()[index];
    param->setValueNotifyingHost(param->getValueForText(value));
}
static void nativeConfig(Processor& p, int style, bool unity=false)
{
    nativeSet(p,Style,kStyleNames[size_t(style)]);
    nativeSet(p,Threshold,"-24"); nativeSet(p,Ratio,unity?"1":"4");
    nativeSet(p,Knee,"0"); nativeSet(p,Range,"60");
    nativeSet(p,Attack,"10"); nativeSet(p,Release,"120"); nativeSet(p,Hold,"0");
}
static double windowDelta(const Audio& dry, const Capture& wet, int rate, double begin, double end)
{
    const auto lo=size_t(begin*rate), hi=size_t(end*rate), delay=size_t(wet.latency);
    return db(rms(wet.audio[0],lo+delay,hi+delay))-db(rms(dry[0],lo,hi));
}
static void manifest(juce::AudioProcessor& p,const fs::path& file)
{
    std::ofstream out(file);
    require(bool(out),"Cannot write parameter manifest");
    for(auto* q:p.getParameters())
        out<<q->getName(128).toStdString()<<'\t'<<q->getValue()<<'\t'
           <<q->getText(q->getValue(),128).toStdString()<<'\n';
}
static void referenceSet(juce::AudioProcessor& p,const juce::String& name,
                         const juce::String& value, bool numeric)
{
    juce::AudioProcessorParameter* match=nullptr;
    for(auto* q:p.getParameters()) if(q->getName(128).trim().equalsIgnoreCase(name))
    { require(match==nullptr,"Ambiguous reference parameter"); match=q; }
    if(!match) throw std::runtime_error("Missing reference parameter: "+name.toStdString());
    const float v=match->getValueForText(value);
    require(std::isfinite(v) && v>=0 && v<=1,"Invalid normalized reference parameter");
    match->setValueNotifyingHost(v);
    const auto shown=match->getText(match->getValue(),128).trim();
    const bool ok=numeric ? (shown.containsAnyOf("0123456789") &&
          std::abs(shown.getDoubleValue()-value.getDoubleValue())<=0.06)
        : shown.equalsIgnoreCase(value);
    if(!ok) throw std::runtime_error("Reference readback mismatch: "+name.toStdString()+" -> "+shown.toStdString());
}
int main(int argc,char** argv)
{
    try {
        std::cerr<<"QUALIFICATION_START processor_bytes="<<sizeof(Processor)<<" core_bytes="<<sizeof(Core)<<std::endl;
        juce::ScopedJuceInitialiser_GUI init;
        require(argc==2 || argc==4,"Usage: PrecisionQualification output [--authorized-reference VST3-path]");
        const fs::path dir=fs::u8path(argv[1]); fs::create_directories(dir);
        std::cerr<<"QUALIFICATION_HOST_READY"<<std::endl;
        if(argc==2)
        // Final multi-instance serial callback qualification; no DSP changes.
        {
            std::ofstream stress(dir/"native-final-stress.csv");
            stress<<"instances,rate,block,callbacks,p99_us,max_us,deadline_us,overruns,checksum\n";
            for(int count:{32,64,128}) for(int block:{64,256,1024})
            {
                constexpr int rate=48000, callbacks=512;
                std::vector<std::unique_ptr<Processor>> processors;
                for(int i=0;i<count;++i) {
                    auto p=std::make_unique<Processor>();
                    nativeConfig(*p,i%14);
                    if(i%14==0) nativeSet(*p,CleanTimingRefined,"On");
                    if(i%14==10) nativeSet(*p,VocalCurveRefined,"On");
                    p->setPlayConfigDetails(2,2,rate,block);
                    p->setNonRealtime(false);
                    p->prepareToPlay(rate,block);
                    require(p->getLatencySamples()==0,"Stress latency");
                    processors.push_back(std::move(p));
                }
                juce::AudioBuffer<float> dry(2,block), wet(2,block);
                juce::MidiBuffer midi;
                std::vector<double> times; times.reserve(callbacks);
                double checksum=0; int overruns=0;
                const double deadline=1e6*block/rate;
                for(int k=0;k<callbacks;++k) {
                    for(int j=0;j<block;++j) {
                        float v=float((k%128<64?.65:.025)*std::sin(2*pi*523*(k*block+j)/rate));
                        dry.setSample(0,j,v); dry.setSample(1,j,v*.8f);
                    }
                    double elapsed=0;
                    for(auto& p:processors) {
                        wet.copyFrom(0,0,dry,0,0,block); wet.copyFrom(1,0,dry,1,0,block);
                        midi.clear();
                        const auto start=Clock::now();
                        p->processBlock(wet,midi);
                        elapsed+=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                        require(p->getLatencySamples()==0,"Stress latency changed");
                        for(int ch=0;ch<2;++ch) for(int j=0;j<block;++j) {
                            const float v=wet.getSample(ch,j);
                            require(std::isfinite(v),"Stress nonfinite");
                            checksum+=std::abs(double(v));
                        }
                    }
                    if(k>=32) { times.push_back(elapsed); if(elapsed>deadline) ++overruns; }
                }
                for(auto& p:processors) p->releaseResources();
                std::sort(times.begin(),times.end());
                require(checksum>0 && std::isfinite(checksum),"Stress invalid output");
                stress<<count<<','<<rate<<','<<block<<','<<times.size()<<','<<times[size_t(.99*(times.size()-1))]<<','<<times.back()<<','<<deadline<<','<<overruns<<','<<checksum<<'\n';
            }
            stress.flush(); require(bool(stress),"Stress report failed");
            std::cout<<"NATIVE_FINAL_STRESS_COMPLETE cases=9"<<std::endl;
        }
        if(argc==4 && std::string(argv[2])=="--vocal-curve")
        {
            std::ofstream csv(dir/"native-vocal-curve.csv");
            csv<<std::setprecision(10)<<"candidate,ratio,level_db,frequency_hz,window_start_s,window_end_s,gain_db\n";
            int count=0;
            for(int candidate:{0,1,2}) for(int ratio:{3,4,6}) for(int db:{-36,-30,-24,-21,-18,-15,-12,-6,-3}) for(int hz:{100,1000,4000})
            {
                Audio dry;
                for(auto& ch:dry) { ch.resize(48000*5); for(size_t i=0;i<ch.size();++i) ch[i]=float(std::pow(10.,(i<48000||i>=192000?-42:db)/20.)*std::sin(2.*3.141592653589793*hz*i/48000.)); }
                auto p=std::make_unique<Processor>(); nativeConfig(*p,10); p->setResearchVocalProfile(candidate);
                nativeSet(*p,Threshold,"-18"); nativeSet(*p,Ratio,juce::String(ratio)); nativeSet(*p,Attack,"7"); nativeSet(*p,Release,"200");
                const auto cap=render(*p,dry,48000,256);
                require(cap.latency==0,"Vocal curve latency");
                for(auto w:std::array<std::array<double,2>,6>{{{{.7,.9}},{{1.,1.02}},{{1.02,1.1}},{{3.5,3.9}},{{4.05,4.15}},{{4.7,4.9}}}})
                    csv<<candidate<<','<<ratio<<','<<db<<','<<hz<<','<<w[0]<<','<<w[1]<<','<<windowDelta(dry,cap,48000,w[0],w[1])<<'\n';
                ++count;
            }
            require(bool(csv)&&count==243,"Vocal curve incomplete");
            std::cout<<"NATIVE_VOCAL_CURVE_COMPLETE cases="<<count<<std::endl;
            return 0;
        }
        if(argc==4 && std::string(argv[2])=="--vocal-audio")
        {
            const auto inputs=fs::u8path(argv[3]);
            juce::WavAudioFormat format;
            int count=0;
            for(int i=1;i<=8;++i)
            {
                const auto name=std::string("voice0")+std::to_string(i);
                const auto file=juce::File(juce::String::fromUTF8((inputs/(name+".wav")).u8string().c_str()));
                std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(file),true));
                require(reader && reader->numChannels==2 && reader->sampleRate==48000 && reader->lengthInSamples>96000 && reader->lengthInSamples<=672000,"Invalid vocal fixture");
                juce::AudioBuffer<float> buffer(2,int(reader->lengthInSamples));
                require(reader->read(&buffer,0,buffer.getNumSamples(),0,true,true),"Vocal read failed");
                Audio dry;
                for(int ch=0;ch<2;++ch) dry[ch].assign(buffer.getReadPointer(ch),buffer.getReadPointer(ch)+buffer.getNumSamples());
                wav(dir/(name+"-dry.wav"),dry,48000);
                for(int candidate:{0,1,2}) for(int profile=0;profile<3;++profile)
                {
                    auto p=std::make_unique<Processor>();
                    nativeConfig(*p,10);
                    p->setResearchVocalProfile(candidate);
                    nativeSet(*p,Threshold,profile==0?"-18":profile==1?"-24":"-12");
                    nativeSet(*p,Ratio,profile==0?"4":profile==1?"3":"6");
                    nativeSet(*p,Attack,profile==0?"7":profile==1?"15":"2");
                    nativeSet(*p,Release,profile==0?"200":profile==1?"120":"60");
                    const auto cap=render(*p,dry,48000,256);
                    require(cap.latency==0,"Unexpected vocal latency");
                    for(const auto& ch:cap.audio) for(float v:ch) require(std::isfinite(v),"Nonfinite vocal output");
                    wav(dir/(name+"-p"+std::to_string(profile)+(candidate==0?"-native.wav":"-candidate"+std::to_string(candidate)+".wav")),cap.audio,48000);
                    ++count;
                }
            }
            require(count==72,"Vocal matrix incomplete");
            std::cout<<"NATIVE_VOCAL_COMPLETE cases="<<count<<"\\n";
            return 0;
        }
        if(argc==4 && std::string(argv[2])=="--vocal-heldout")
        {
            const auto inputs=fs::u8path(argv[3]);
            juce::WavAudioFormat format;
            int count=0;
            for(int i=1;i<=8;++i)
            {
                const auto name=std::string("voice0")+std::to_string(i);
                const auto file=juce::File(juce::String::fromUTF8((inputs/(name+".wav")).u8string().c_str()));
                std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(file),true));
                require(reader && reader->numChannels==2 && reader->sampleRate==48000 && reader->lengthInSamples>96000 && reader->lengthInSamples<=672000,"Invalid vocal fixture");
                juce::AudioBuffer<float> buffer(2,int(reader->lengthInSamples));
                require(reader->read(&buffer,0,buffer.getNumSamples(),0,true,true),"Vocal read failed");
                Audio dry;
                for(int ch=0;ch<2;++ch) dry[ch].assign(buffer.getReadPointer(ch),buffer.getReadPointer(ch)+buffer.getNumSamples());
                wav(dir/(name+"-dry.wav"),dry,48000);
                for(int candidate:{0,1}) for(int profile=0;profile<3;++profile)
                {
                    auto p=std::make_unique<Processor>();
                    nativeConfig(*p,10);
                    if(candidate==1) nativeSet(*p,VocalCurveRefined,"On");
                    nativeSet(*p,Threshold,profile==0?"-21":profile==1?"-15":"-27");
                    nativeSet(*p,Ratio,profile==0?"2":profile==1?"8":"4");
                    nativeSet(*p,Attack,profile==0?"5":profile==1?"25":"1");
                    nativeSet(*p,Release,profile==0?"160":profile==1?"350":"80");
                    const auto cap=render(*p,dry,48000,256);
                    require(cap.latency==0,"Unexpected vocal latency");
                    if(candidate==1)
                    {
                        juce::MemoryBlock state;
                        p->getStateInformation(state);
                        auto recalled=std::make_unique<Processor>();
                        recalled->setStateInformation(state.getData(),int(state.getSize()));
                        require(recalled->getC3Parameter(VocalCurveRefined).getValue()==1.f,"Vocal recall missing Refined");
                        const auto again=render(*recalled,dry,48000,256);
                        require(again.latency==0 && again.audio==cap.audio,"Vocal recall PCM mismatch");
                        nativeSet(*recalled,VocalCurveRefined,"Off");
                        recalled->setResearchVocalProfile(1);
                        const auto lab=render(*recalled,dry,48000,256);
                        require(lab.latency==0 && lab.audio==cap.audio,"Vocal production/lab PCM mismatch");
                    }
                    for(const auto& ch:cap.audio) for(float v:ch) require(std::isfinite(v),"Nonfinite vocal output");
                    wav(dir/(name+"-p"+std::to_string(profile)+(candidate==0?"-native.wav":"-candidate"+std::to_string(candidate)+".wav")),cap.audio,48000);
                    ++count;
                }
            }
            require(count==48,"Vocal matrix incomplete");
            std::cout<<"NATIVE_VOCAL_HELDOUT_COMPLETE cases="<<count<<std::endl;
            return 0;
        }
        if(argc==4 && std::string(argv[2])=="--real-audio")
        {
            const auto inputs=fs::u8path(argv[3]);
            juce::WavAudioFormat format;
            int count=0, optInComparisons=0;
            std::ofstream optInReal(dir/"native-real-optin-equivalence.csv");
            require(bool(optInReal),"Cannot open real opt-in report");
            optInReal<<std::setprecision(10)<<"source,comparison,frames,compared_samples,max_pcm_delta,latency_samples\n";
            for(const char* name: {"vocal","djembe","bongo"})
            {
                const auto file=juce::File(juce::String::fromUTF8((inputs/(std::string(name)+".wav")).u8string().c_str()));
                std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(file),true));
                require(reader && reader->numChannels==2 && reader->sampleRate==48000
                        && reader->lengthInSamples>96000 && reader->lengthInSamples<=672000,
                        "Invalid real audio fixture");
                juce::AudioBuffer<float> buffer(2,int(reader->lengthInSamples));
                require(reader->read(&buffer,0,buffer.getNumSamples(),0,true,true),"Fixture read failed");
                Audio dry;
                for(int ch=0;ch<2;++ch)
                    dry[ch].assign(buffer.getReadPointer(ch),buffer.getReadPointer(ch)+buffer.getNumSamples());
                wav(dir/(std::string(name)+"-dry.wav"),dry,48000);
                for(int profile: {0,1,2})
                {
                    auto procOwner=std::make_unique<Processor>();
                    auto& proc=*procOwner; nativeConfig(proc,0);
                    nativeSet(proc,Threshold,"-18"); nativeSet(proc,Attack,"7"); nativeSet(proc,Release,"200");
                    if(profile==1) nativeSet(proc,CleanTimingRefined,"On");
                    if(profile==2) proc.setResearchCleanCalibration(true,true);
                    const auto cap=render(proc,dry,48000,256);
                    if(profile==1)
                    {
                        // Measure the actual shipped control, not a lab-only substitute.
                        auto research=std::make_unique<Processor>();
                        nativeConfig(*research,0);
                        nativeSet(*research,Threshold,"-18");
                        nativeSet(*research,Attack,"7");
                        nativeSet(*research,Release,"200");
                        research->setResearchCleanCalibration(true,false);
                        const auto expected=render(*research,dry,48000,256);
                        juce::MemoryBlock state;
                        proc.getStateInformation(state);
                        auto recalled=std::make_unique<Processor>();
                        recalled->setStateInformation(state.getData(),int(state.getSize()));
                        require(recalled->getC3Parameter(CleanTimingRefined).getValue()==1.f,"Real audio recall missing Refined");
                        const auto restored=render(*recalled,dry,48000,256);
                        auto compare=[&](const Capture& other,const char* label)
                        {
                            require(other.latency==cap.latency && cap.latency==0,"Real opt-in latency mismatch");
                            double maxDelta=0;
                            size_t samples=0;
                            for(int ch=0;ch<2;++ch)
                            {
                                require(other.audio[ch].size()==cap.audio[ch].size(),"Real opt-in length mismatch");
                                for(size_t i=0;i<cap.audio[ch].size();++i)
                                {
                                    require(std::isfinite(other.audio[ch][i])&&std::isfinite(cap.audio[ch][i]),"Real opt-in nonfinite");
                                    maxDelta=std::max(maxDelta,std::abs(double(other.audio[ch][i])-cap.audio[ch][i]));
                                    ++samples;
                                }
                            }
                            optInReal<<name<<','<<label<<','<<dry[0].size()<<','<<samples<<','<<maxDelta<<','<<other.latency<<'\n';
                            optInReal.flush();
                            require(bool(optInReal)&&maxDelta==0.0,"Real audio opt-in PCM mismatch");
                            ++optInComparisons;
                        };
                        compare(expected,"research_equivalence");
                        compare(restored,"saved_state_recall");
                    }
                    require(cap.latency==0,"Unexpected real audio latency");
                    const char* label=profile==0?"baseline":profile==1?"timing":"offset";
                    wav(dir/(std::string(name)+"-"+label+".wav"),cap.audio,48000);
                    ++count;
                }
            }
            require(count==9 && optInComparisons==6,"Real audio matrix incomplete");
            std::cout<<"NATIVE_REAL_AUDIO_COMPLETE cases="<<count<<"\n";
            std::cout<<"NATIVE_REAL_OPTIN_COMPLETE comparisons="<<optInComparisons<<"\n";
            return 0;
        }
        std::ofstream csv(dir/"native.csv");
        require(bool(csv),"Cannot open native.csv");
        csv<<std::setprecision(10)<<"rate,block,style,signal,latency_samples,quiet_delta_db,loud_delta_db,recovery_delta_db,p99_callback_us,max_callback_us\n";
        const std::array<int,5> rates{44100,48000,88200,96000,192000};
        const std::array<int,3> blocks{64,256,1024};
        const std::array<const char*,7> kinds{"sine_step","impulse","sine_burst","multitone","white_noise","lowpass_noise","log_sweep"};
        // Positive control: active compression, and independent unity-ratio control.
        const auto probe=stimulus(48000,0);
        auto cleanOwner=std::make_unique<Processor>();
        auto& clean=*cleanOwner;
        auto unityOwner=std::make_unique<Processor>();
        auto& unity=*unityOwner;
        nativeConfig(clean,0); nativeConfig(unity,0,true);
        const auto c=render(clean,probe,48000,256), u=render(unity,probe,48000,256);
        require(windowDelta(probe,c,48000,1.7,1.9)<-3.0,"Native compression canary failed");
        require(std::abs(windowDelta(probe,u,48000,1.7,1.9))<0.01,"Native unity canary failed");
        manifest(clean,dir/"native-clean-parameters.tsv");
        for(int rate:rates) for(int block:blocks) for(int style=0;style<14;++style)
            for(int kind=0;kind<int(kinds.size());++kind)
            {
                const auto dry=stimulus(rate,kind);
                auto procOwner=std::make_unique<Processor>();
                auto& proc=*procOwner; nativeConfig(proc,style);
                const auto cap=render(proc,dry,rate,block);
                csv<<rate<<','<<block<<','<<kStyleNames[size_t(style)]<<','<<kinds[size_t(kind)]<<','
                   <<cap.latency<<','<<windowDelta(dry,cap,rate,.7,.9)<<','
                   <<windowDelta(dry,cap,rate,1.7,1.9)<<','<<windowDelta(dry,cap,rate,2.7,2.9)<<','
                   <<cap.p99us<<','<<cap.maxus<<'\n';
                if(rate==48000 && block==256 && kind==0)
                {
                    if(style==0) wav(dir/"dry-sine-step.wav",dry,rate);
                    wav(dir/("native-"+std::to_string(style)+"-sine-step.wav"),cap.audio,rate);
                }
            }
        csv.flush(); require(bool(csv),"Native CSV write failed");
        std::cout<<"NATIVE_MATRIX_COMPLETE cases=1470 (5 rates x 3 blocks x 14 styles x 7 stimuli)\n";
        // Matched Clean envelope isolation, same stimulus and windows as private reference.
        std::ofstream sweep(dir/"native-envelope-sweep.csv");
        require(bool(sweep),"Cannot open native envelope sweep");
        sweep<<std::setprecision(10)<<"right_factor,attack_ms,release_ms,channel,window_start_s,window_end_s,gain_db\n";
        const std::array<std::array<double,2>,12> windows{{{{.7,.9}},{{1,1.005}},{{1.005,1.01}},{{1.01,1.02}},{{1.02,1.05}},{{1.05,1.1}},{{1.7,1.9}},{{2,2.01}},{{2.01,2.05}},{{2.05,2.1}},{{2.1,2.2}},{{2.7,2.9}}}};
        int sweepCases=0;
        for(double factor: {1.0,0.6,-0.6})
        {
            auto dry=stimulus(48000,0);
            // Generate the right channel in double precision, then round once to float.
            for(size_t i=0;i<dry[1].size();++i)
            {
                const double t=double(i)/48000;
                const double amp=t<1?.025:(t<2?.75:.025);
                dry[1][i]=float(factor*amp*std::sin(2*pi*1000*t));
            }
            for(int attack: {1,10,50}) for(int release: {40,120,400})
            {
                auto procOwner=std::make_unique<Processor>();
                auto& proc=*procOwner; nativeConfig(proc,0);
                nativeSet(proc,Attack,juce::String(attack));
                nativeSet(proc,Release,juce::String(release));
                const auto cap=render(proc,dry,48000,256);
                require(cap.latency==0,"Unexpected Clean sweep latency");
                for(int ch=0;ch<2;++ch) for(const auto& w:windows)
                {
                    const auto lo=size_t(std::llround(w[0]*48000)),hi=size_t(std::llround(w[1]*48000));
                    const auto gain=db(rms(cap.audio[size_t(ch)],lo,hi))-db(rms(dry[size_t(ch)],lo,hi));
                    sweep<<factor<<','<<attack<<','<<release<<','<<ch<<','<<w[0]<<','<<w[1]<<','<<gain<<'\n';
                }
                ++sweepCases;
            }
        }
        sweep.flush(); require(bool(sweep) && sweepCases==27,"Native envelope sweep incomplete");
        std::cout<<"NATIVE_ENVELOPE_SWEEP_COMPLETE cases="<<sweepCases<<" windows="<<sweepCases*24<<"\n";
        // Longer fixed-amplitude tones isolate carrier dependence and slow convergence.
        std::ofstream longSweep(dir/"native-long-hold.csv");
        require(bool(longSweep),"Cannot open long hold sweep");
        longSweep<<std::setprecision(10)<<"frequency_hz,attack_ms,release_ms,channel,window_start_s,window_end_s,gain_db\n";
        const std::array<std::array<double,2>,8> longWindows{{{{.7,.9}},{{1,1.02}},{{1.7,1.9}},{{2.7,2.9}},{{5.7,5.9}},{{9.7,9.9}},{{10.05,10.1}},{{11.7,11.9}}}};
        int longCases=0;
        for(int hz: {100,1000,8000})
        {
            Audio dry;
            for(auto& ch:dry) ch.resize(48000*12);
            for(size_t i=0;i<dry[0].size();++i)
            {
                const double t=double(i)/48000, amp=t<1?.025:(t<10?.75:.025);
                const double value=amp*std::sin(2*pi*hz*t);
                dry[0][i]=float(value); dry[1][i]=float(value*.6);
            }
            for(int attack: {1,10,50})
            {
                auto procOwner=std::make_unique<Processor>();
                auto& proc=*procOwner; nativeConfig(proc,0);
                nativeSet(proc,Attack,juce::String(attack));
                nativeSet(proc,Release,"120");
                const auto cap=render(proc,dry,48000,256);
                require(cap.latency==0,"Unexpected long hold latency");
                for(int ch=0;ch<2;++ch) for(const auto& w:longWindows)
                {
                    const auto lo=size_t(std::llround(w[0]*48000)), hi=size_t(std::llround(w[1]*48000));
                    longSweep<<hz<<','<<attack<<",120,"<<ch<<','<<w[0]<<','<<w[1]<<','<<db(rms(cap.audio[size_t(ch)],lo,hi))-db(rms(dry[size_t(ch)],lo,hi))<<'\n';
                }
                ++longCases;
            }
        }
        longSweep.flush(); require(bool(longSweep)&&longCases==9,"Incomplete long hold sweep");
        std::cout<<"NATIVE_LONG_HOLD_COMPLETE cases="<<longCases<<" windows="<<longCases*16<<"\n";
        // Research-only parameter remapping: production core and saved presets unchanged.
        // Compare candidate RMS windows externally; no fitted reference data is embedded.
        std::ofstream candidates(dir/"native-calibration-candidates.csv");
        require(bool(candidates),"Cannot open candidate sweep");
        candidates<<std::setprecision(10)<<"attack_scale,release_scale,threshold_offset_db,frequency_hz,attack_ms,release_ms,channel,window_start_s,window_end_s,gain_db\n";
        int candidateCases=0;
        for(double attackScale: {0.5,0.75,1.0}) for(double releaseScale: {0.5,0.75})
        for(double offset: {0.0,0.75}) for(int hz: {100,1000,8000})
        {
            Audio dry;
            for(auto& ch:dry) ch.resize(48000*12);
            for(size_t i=0;i<dry[0].size();++i)
            {
                const double t=double(i)/48000, amp=t<1?.025:(t<10?.75:.025);
                const double value=amp*std::sin(2*pi*hz*t);
                dry[0][i]=float(value); dry[1][i]=float(value*.6);
            }
            for(int attack: {1,10,50})
            {
                auto procOwner=std::make_unique<Processor>();
                auto& proc=*procOwner; nativeConfig(proc,0);
                nativeSet(proc,Attack,juce::String(attack*attackScale,6));
                nativeSet(proc,Release,juce::String(120.0*releaseScale,6));
                nativeSet(proc,Threshold,juce::String(-24.0+offset,6));
                const auto cap=render(proc,dry,48000,256);
                require(cap.latency==0,"Unexpected candidate latency");
                for(int ch=0;ch<2;++ch) for(const auto& w:longWindows)
                {
                    const auto lo=size_t(std::llround(w[0]*48000)),hi=size_t(std::llround(w[1]*48000));
                    candidates<<attackScale<<','<<releaseScale<<','<<offset<<','<<hz<<','<<attack<<",120,"<<ch<<','<<w[0]<<','<<w[1]<<','<<db(rms(cap.audio[size_t(ch)],lo,hi))-db(rms(dry[size_t(ch)],lo,hi))<<'\n';
                }
                ++candidateCases;
            }
        }
        candidates.flush(); require(bool(candidates)&&candidateCases==108,"Incomplete calibration candidate sweep");
        std::cout<<"NATIVE_CALIBRATION_CANDIDATES_COMPLETE cases="<<candidateCases<<" windows="<<candidateCases*16<<"\n";
        // Independent validation: unseen carriers, levels, ratio, timing and sample rate.
        // Freeze the selected research profile before inspecting these measurements.
        std::ofstream independent(dir/"native-independent-calibration.csv");
        require(bool(independent),"Cannot open independent validation");
        independent<<std::setprecision(10)<<"profile,rate,frequency_hz,ratio,peak,channel,window_start_s,window_end_s,gain_db\n";
        const std::array<std::array<double,2>,8> independentWindows{{{{.7,.9}},{{1,1.01}},{{1.01,1.03}},{{1.03,1.08}},{{1.7,1.9}},{{2.7,2.9}},{{3.05,3.15}},{{3.7,3.9}}}};
        std::ofstream timingOnly(dir/"native-timing-only-independent.csv");
        require(bool(timingOnly),"Cannot open timing-only validation");
        timingOnly<<std::setprecision(10)<<"profile,rate,frequency_hz,ratio,peak,channel,window_start_s,window_end_s,gain_db\n";
        int independentCases=0,timingCases=0;
        for(int rate: {44100,48000}) for(int hz: {317,2701})
        for(int ratio: {2,8}) for(double peak: {.45,.85})
        {
            Audio dry;
            for(auto& ch:dry) ch.resize(size_t(rate)*4);
            for(size_t i=0;i<dry[0].size();++i)
            {
                const double t=double(i)/rate, amp=t<1?.035:(t<3?peak:.035);
                const double v=amp*std::sin(2*pi*hz*t+0.37);
                dry[0][i]=float(v); dry[1][i]=float(v*.8);
            }
            for(int profile: {0,1,2})
            {
                auto procOwner=std::make_unique<Processor>();
                auto& proc=*procOwner; nativeConfig(proc,0);
                nativeSet(proc,Ratio,juce::String(ratio));
                nativeSet(proc,Threshold,profile==1?"-17.25":"-18");
                nativeSet(proc,Attack,profile?"3.5":"7");
                nativeSet(proc,Release,profile?"100":"200");
                const auto cap=render(proc,dry,rate,256);
                require(cap.latency==0,"Unexpected independent validation latency");
                for(int ch=0;ch<2;++ch) for(const auto& w:independentWindows)
                {
                    const auto lo=size_t(std::llround(w[0]*rate)),hi=size_t(std::llround(w[1]*rate));
                    const auto gain=db(rms(cap.audio[size_t(ch)],lo,hi))-db(rms(dry[size_t(ch)],lo,hi));
                    auto row=[&](std::ostream& out)
                    {
                        out<<(profile?"candidate":"baseline")<<','<<rate<<','<<hz<<','<<ratio<<','<<peak<<','<<ch<<','<<w[0]<<','<<w[1]<<','<<gain<<'\n';
                    };
                    if(profile!=2) row(independent);
                    if(profile!=1) row(timingOnly);
                }
                if(profile!=2) ++independentCases;
                if(profile!=1) ++timingCases;
            }
        }
        timingOnly.flush(); require(bool(timingOnly)&&timingCases==32,"Timing-only validation incomplete");
        std::cout<<"NATIVE_TIMING_ONLY_COMPLETE cases="<<timingCases<<" windows="<<timingCases*16<<"\n";
        independent.flush(); require(bool(independent)&&independentCases==32,"Independent calibration incomplete");
        std::cout<<"NATIVE_INDEPENDENT_CALIBRATION_COMPLETE cases="<<independentCases<<" windows="<<independentCases*16<<"\n";
        // Freeze the adaptive candidate before new reference measurements.
        require(Processor::researchAdaptiveAttackMs(1)==1 &&
                Processor::researchAdaptiveAttackMs(10)==5 &&
                Processor::researchAdaptiveAttackMs(50)==37.5,"Adaptive anchors");
        double previous=0;
        for(int i=0;i<=4096;++i)
        {
            const double nominal=.005*std::pow(250./.005,i/4096.);
            const double effective=Processor::researchAdaptiveAttackMs(nominal);
            require(std::isfinite(effective)&&effective>previous&&effective<=nominal+1e-9&&
                    effective>=nominal*.5-1e-9,"Adaptive monotonicity/bounds");
            previous=effective;
        }
        std::ofstream adaptive(dir/"native-adaptive-timing.csv");
        require(bool(adaptive),"Cannot open adaptive evidence");
        adaptive<<std::setprecision(10)<<"profile,rate,frequency_hz,attack_ms,channel,window_start_s,window_end_s,gain_db\n";
        int adaptiveCases=0;
        for(int hz: {523,1801}) for(double attack: {.1,3.,7.,20.,100.})
        {
            constexpr int rate=48000;
            Audio dry;
            for(auto& ch:dry) ch.resize(size_t(rate)*4);
            for(size_t i=0;i<dry[0].size();++i)
            {
                const double time=double(i)/rate, amp=time<1?.035:(time<3?.65:.035);
                const double v=amp*std::sin(2*pi*hz*time+.37);
                dry[0][i]=float(v); dry[1][i]=float(v*.8);
            }
            for(int profile: {0,1,2})
            {
                auto proc=std::make_unique<Processor>();
                nativeConfig(*proc,0);
                nativeSet(*proc,Threshold,"-18");
                nativeSet(*proc,Attack,juce::String(attack,6));
                nativeSet(*proc,Release,"200");
                if(profile==1) nativeSet(*proc,CleanTimingRefined,"On");
                if(profile==2) proc->setResearchAdaptiveTiming(true);
                const auto cap=render(*proc,dry,rate,256);
                require(cap.latency==0,"Unexpected adaptive latency");
                for(int ch=0;ch<2;++ch) for(const auto& w:independentWindows)
                {
                    const auto lo=size_t(std::llround(w[0]*rate)),hi=size_t(std::llround(w[1]*rate));
                    const auto gain=db(rms(cap.audio[size_t(ch)],lo,hi))-db(rms(dry[size_t(ch)],lo,hi));
                    adaptive<<(profile==0?"legacy":profile==1?"refined":"adaptive")<<','<<rate<<','<<hz<<','<<attack<<','<<ch<<','<<w[0]<<','<<w[1]<<','<<gain<<'\n';
                }
                ++adaptiveCases;
            }
        }
        adaptive.flush();
        require(bool(adaptive)&&adaptiveCases==30,"Adaptive matrix incomplete");
        std::cout<<"NATIVE_ADAPTIVE_TIMING_COMPLETE cases="<<adaptiveCases<<" windows="<<adaptiveCases*16<<" mapping_checks=4097\n";
        // Exercise the actual lab-only processor integration, not another
        // manual remapping. Compare against the previous research path.
        std::ofstream integration(dir/"native-integrated-calibration.csv");
        require(bool(integration),"Cannot open integration report");
        integration<<std::setprecision(10)<<"case,max_pcm_delta,latency_samples\n";
        const auto pcmDelta=[](const Capture& a,const Capture& b)
        {
            require(a.latency==b.latency,"Integration latency mismatch");
            double worst=0;
            for(int ch=0;ch<2;++ch)
            {
                require(a.audio[ch].size()==b.audio[ch].size(),"Integration length mismatch");
                for(size_t i=0;i<a.audio[ch].size();++i)
                    worst=std::max(worst,std::abs(double(a.audio[ch][i])-b.audio[ch][i]));
            }
            return worst;
        };
        int integratedCases=0;
        for(int rate: {44100,48000,96000}) for(int block: {64,256,1024})
        {
            const auto dry=stimulus(rate,0);
            auto mappedOwner=std::make_unique<Processor>();
            auto& mapped=*mappedOwner;
            auto integratedOwner=std::make_unique<Processor>();
            auto& integrated=*integratedOwner;
            nativeConfig(mapped,0); nativeConfig(integrated,0);
            nativeSet(mapped,Attack,"5"); nativeSet(mapped,Release,"60");
            nativeSet(mapped,Threshold,"-23.25");
            juce::MemoryBlock before,after;
            integrated.getStateInformation(before);
            integrated.setResearchCleanCalibration(true);
            const auto a=render(mapped,dry,rate,block),b=render(integrated,dry,rate,block);
            integrated.getStateInformation(after);
            require(before==after,"Research mode changed serialized state");
            const auto delta=pcmDelta(a,b);
            require(delta<=2e-5,"Integrated candidate differs from manual calibration");
            integration<<"candidate_"<<rate<<'_'<<block<<','<<delta<<','<<b.latency<<'\n';
            auto restoredOwner=std::make_unique<Processor>();
            auto& restored=*restoredOwner;
            restored.setStateInformation(before.getData(),int(before.getSize()));
            auto legacyOwner=std::make_unique<Processor>();
            auto& legacy=*legacyOwner; nativeConfig(legacy,0);
            require(pcmDelta(render(restored,dry,rate,block),render(legacy,dry,rate,block))==0,
                    "Legacy state recall changed");
            auto unityOwner=std::make_unique<Processor>();
            auto& unity=*unityOwner; nativeConfig(unity,0,true); unity.setResearchCleanCalibration(true);
            const auto u=render(unity,dry,rate,block);
            require(std::abs(windowDelta(dry,u,rate,1.7,1.9))<0.01,"Integrated unity canary failed");
            ++integratedCases;
        }
        for(int style=1;style<14;++style)
        {
            auto aOwner=std::make_unique<Processor>();
            auto& a=*aOwner;
            auto bOwner=std::make_unique<Processor>();
            auto& b=*bOwner; nativeConfig(a,style); nativeConfig(b,style);
            b.setResearchCleanCalibration(true);
            const auto ca=render(a,probe,48000,256),cb=render(b,probe,48000,256);
            const auto delta=pcmDelta(ca,cb);
            require(delta==0,"Research Clean profile affected another style");
            integration<<"legacy_style_"<<style<<','<<delta<<','<<cb.latency<<'\n';
            ++integratedCases;
        }
        for(int parameter: {AutoThreshold,AutoRelease,AutoGain,Character})
        {
            auto aOwner=std::make_unique<Processor>();
            auto& a=*aOwner;
            auto bOwner=std::make_unique<Processor>();
            auto& b=*bOwner; nativeConfig(a,0); nativeConfig(b,0);
            const auto setting=parameter==Character?"Tube":"On";
            nativeSet(a,parameter,setting); nativeSet(b,parameter,setting);
            b.setResearchCleanCalibration(true);
            const auto ca=render(a,probe,48000,256),cb=render(b,probe,48000,256);
            const auto delta=pcmDelta(ca,cb);
            require(delta==0,"Research profile affected unsupported Clean mode");
            integration<<"guard_"<<parameter<<','<<delta<<','<<cb.latency<<'\n';
            ++integratedCases;
        }
        // Measure absolute threshold semantics explicitly. A positive shift is
        // expected from this candidate; it is not a production acceptance.
        std::ofstream transfer(dir/"native-integrated-static-transfer.csv");
        require(bool(transfer),"Cannot open static transfer report");
        transfer<<std::setprecision(10)<<"level_db,legacy_gain_db,candidate_gain_db,nominal_theory_db\n";
        for(double level: {-25.,-24.,-23.75,-23.25,-23.,-18.,-6.})
        {
            Audio dry;
            for(auto& ch:dry) ch.resize(48000*3,float(std::pow(10.,level/20.)));
            auto aOwner=std::make_unique<Processor>();
            auto& a=*aOwner;
            auto bOwner=std::make_unique<Processor>();
            auto& b=*bOwner; nativeConfig(a,0); nativeConfig(b,0); b.setResearchCleanCalibration(true);
            const auto ca=render(a,dry,48000,256),cb=render(b,dry,48000,256);
            const auto ga=windowDelta(dry,ca,48000,2.7,2.9),gb=windowDelta(dry,cb,48000,2.7,2.9);
            const auto theory=-.75*std::max(0.,level+24.);
            require(std::abs(ga-theory)<.01,"Legacy absolute threshold transfer changed");
            transfer<<level<<','<<ga<<','<<gb<<','<<theory<<'\n';
        }
        integration.flush(); transfer.flush();
        require(bool(integration)&&bool(transfer)&&integratedCases==26,"Integration matrix incomplete");
        std::cout<<"NATIVE_RESEARCH_INTEGRATION_COMPLETE cases="<<integratedCases<<" static_levels=7\n";
        // Timing-only variant: retain nominal static threshold and compare
        // automated hosted parameters to explicit remapping at each block.
        std::ofstream timingIntegration(dir/"native-timing-integration.csv");
        require(bool(timingIntegration),"Cannot open timing integration evidence");
        timingIntegration<<std::setprecision(10)<<"case,max_pcm_delta,latency_samples\n";
        int timingIntegrated=0;
        for(int rate: {44100,48000,96000}) for(int block: {64,256,1024})
        {
            const auto dry=stimulus(rate,0);
            auto mappedOwner=std::make_unique<Processor>();
            auto& mapped=*mappedOwner;
            auto integratedOwner=std::make_unique<Processor>();
            auto& integrated=*integratedOwner;
            nativeConfig(mapped,0); nativeConfig(integrated,0);
            nativeSet(mapped,Attack,"5"); nativeSet(mapped,Release,"60");
            integrated.setResearchCleanCalibration(true,false);
            const auto a=render(mapped,dry,rate,block),b=render(integrated,dry,rate,block);
            const auto delta=pcmDelta(a,b);
            require(delta<=2e-5,"Timing-only integration mismatch");
            timingIntegration<<"fixed_"<<rate<<'_'<<block<<','<<delta<<','<<b.latency<<'\n';
            ++timingIntegrated;
        }
        const auto automatedRender=[&](bool integrated,int rate,int block)
        {
            auto procOwner=std::make_unique<Processor>();
            auto& proc=*procOwner; nativeConfig(proc,0);
            if(integrated) proc.setResearchCleanCalibration(true,false);
            auto settings=[&](int segment)
            {
                const double thresholds[]={-24.,-15.,-30.,-18.};
                const double attacks[]={10.,3.,70.,1.};
                const double releases[]={120.,40.,500.,200.};
                const auto scale=integrated?1.:.5;
                nativeSet(proc,Threshold,juce::String(thresholds[segment],6));
                nativeSet(proc,Attack,juce::String(attacks[segment]*scale,6));
                nativeSet(proc,Release,juce::String(releases[segment]*scale,6));
            };
            settings(0);
            proc.setPlayConfigDetails(2,2,rate,block);
            proc.setNonRealtime(true); proc.prepareToPlay(rate,block);
            Capture cap; cap.audio=stimulus(rate,0); cap.latency=proc.getLatencySamples();
            require(cap.latency==0,"Unexpected automation latency");
            juce::MidiBuffer midi;
            int previous=0;
            for(size_t pos=0;pos<cap.audio[0].size();pos+=size_t(block))
            {
                const int segment=std::min(3,int(pos*4/cap.audio[0].size()));
                if(segment!=previous) { settings(segment); previous=segment; }
                const int n=int(std::min(size_t(block),cap.audio[0].size()-pos));
                float* pointers[]={cap.audio[0].data()+pos,cap.audio[1].data()+pos};
                juce::AudioBuffer<float> b(pointers,2,n);
                proc.processBlock(b,midi); midi.clear();
                require(proc.getLatencySamples()==0,"Automation changed latency");
                for(const auto& ch:cap.audio)
                    for(int i=0;i<n;++i) require(std::isfinite(ch[pos+size_t(i)]),"Nonfinite automation output");
            }
            proc.releaseResources();
            return cap;
        };
        for(int rate: {44100,48000,96000}) for(int block: {64,256,1024})
        {
            const auto a=automatedRender(false,rate,block),b=automatedRender(true,rate,block);
            const auto delta=pcmDelta(a,b);
            require(delta<=2e-5,"Timing-only automation mismatch");
            timingIntegration<<"automation_"<<rate<<'_'<<block<<','<<delta<<','<<b.latency<<'\n';
            ++timingIntegrated;
        }
        for(double level: {-25.,-24.,-23.75,-23.25,-23.,-18.,-6.})
        {
            Audio dry;
            for(auto& ch:dry) ch.resize(48000*3,float(std::pow(10.,level/20.)));
            auto aOwner=std::make_unique<Processor>();
            auto& a=*aOwner;
            auto bOwner=std::make_unique<Processor>();
            auto& b=*bOwner; nativeConfig(a,0); nativeConfig(b,0);
            b.setResearchCleanCalibration(true,false);
            const auto ca=render(a,dry,48000,256),cb=render(b,dry,48000,256);
            const auto ga=windowDelta(dry,ca,48000,2.7,2.9),gb=windowDelta(dry,cb,48000,2.7,2.9);
            require(std::abs(ga-gb)<.01,"Timing-only static threshold changed");
            timingIntegration<<"static_"<<level<<','<<pcmDelta(ca,cb)<<','<<cb.latency<<'\n';
            ++timingIntegrated;
        }
        timingIntegration.flush();
        require(bool(timingIntegration)&&timingIntegrated==25,"Timing-only integration incomplete");
        std::cout<<"NATIVE_TIMING_INTEGRATION_COMPLETE cases="<<timingIntegrated<<"\n";
        // Production-visible opt-in: exact equivalence to frozen timing lab,
        // state recall, legacy missing property reset, and other styles.
        std::ofstream optIn(dir/"native-clean-timing-optin.csv");
        require(bool(optIn),"Cannot open opt-in evidence");
        optIn<<"case,max_pcm_delta,latency_samples\n";
        int optInCases=0;
        for(int rate: {44100,48000,96000}) for(int block: {64,256,1024})
        {
            auto a=std::make_unique<Processor>(), b=std::make_unique<Processor>();
            nativeConfig(*a,0); nativeConfig(*b,0);
            a->setResearchCleanCalibration(true,false);
            nativeSet(*b,CleanTimingRefined,"On");
            const auto dry=stimulus(rate,0);
            const auto ca=render(*a,dry,rate,block),cb=render(*b,dry,rate,block);
            require(pcmDelta(ca,cb)==0.0 && cb.latency==0,"Opt-in not exact");
            optIn<<"equivalence_"<<rate<<'_'<<block<<','<<pcmDelta(ca,cb)<<','<<cb.latency<<'\n';
            ++optInCases;
        }
        for(int style=0;style<14;++style)
        {
            auto a=std::make_unique<Processor>(), b=std::make_unique<Processor>();
            nativeConfig(*a,style); nativeConfig(*b,style);
            require(b->getC3Parameter(CleanTimingRefined).getValue()==0.f,"Default must be legacy");
            if(style==0) nativeSet(*b,AutoRelease,"On"),nativeSet(*a,AutoRelease,"On");
            nativeSet(*b,CleanTimingRefined,"On");
            const auto dry=stimulus(48000,0);
            const auto ca=render(*a,dry,48000,256),cb=render(*b,dry,48000,256);
            require(pcmDelta(ca,cb)==0.0 && cb.latency==ca.latency,"Inactive opt-in altered other path");
            optIn<<"guard_"<<style<<','<<pcmDelta(ca,cb)<<','<<cb.latency<<'\n';
            ++optInCases;
        }
        {
            auto a=std::make_unique<Processor>(), b=std::make_unique<Processor>();
            nativeConfig(*a,0); nativeSet(*a,CleanTimingRefined,"On");
            juce::MemoryBlock state;
            a->getStateInformation(state);
            b->setStateInformation(state.getData(),int(state.getSize()));
            require(b->getC3Parameter(CleanTimingRefined).getValue()==1.f,"Refined recall failed");
            const auto dry=stimulus(48000,0);
            const auto ca=render(*a,dry,48000,256),cb=render(*b,dry,48000,256);
            require(pcmDelta(ca,cb)==0.0,"Refined recall PCM mismatch");
            optIn<<"state_recall,0,"<<cb.latency<<'\n';
            ++optInCases;
            auto legacy=juce::ValueTree::readFromData(state.getData(),state.getSize());
            legacy.removeProperty("c3.clean.timing",nullptr);
            juce::MemoryBlock oldState;
            juce::MemoryOutputStream stream(oldState,false);
            legacy.writeToStream(stream); stream.flush();
            b->setStateInformation(oldState.getData(),int(oldState.getSize()));
            require(b->getC3Parameter(CleanTimingRefined).getValue()==0.f,"Legacy recall failed to reset opt-in");
            nativeSet(*a,CleanTimingRefined,"Off");
            const auto la=render(*a,dry,48000,256),lb=render(*b,dry,48000,256);
            require(pcmDelta(la,lb)==0.0,"Legacy recall PCM mismatch");
            optIn<<"legacy_recall,0,"<<lb.latency<<'\n';
            ++optInCases;
        }
        optIn.flush();
        require(bool(optIn)&&optInCases==25,"Opt-in qualification incomplete");
        std::cout<<"NATIVE_CLEAN_TIMING_OPTIN_COMPLETE cases="<<optInCases<<"\n";
        // Exercise actual JUCE editor callbacks, not a duplicated UI model.
        // No native window or manual click is required; this verifies state
        // wiring only, not physical display, touch hit-testing or painting.
        std::ofstream ui(dir/"native-clean-timing-editor.csv");
        require(bool(ui),"Cannot open editor evidence");
        ui<<"case,pass\n";
        int uiCases=0;
        {
            auto processor=std::make_unique<Processor>();
            nativeConfig(*processor,0);
            std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditor());
            require(bool(editor),"Editor unavailable");
            auto child=[&](const juce::String& name)->juce::Component*
            {
                return editorControl(*editor, name);
            };
            auto* timing=dynamic_cast<juce::ComboBox*>(child("CLEAN TIMING"));
            auto* preset=dynamic_cast<juce::ComboBox*>(child("C3 PRESET"));
            auto* ab=dynamic_cast<juce::TextButton*>(child("C3 A/B"));
            auto* copy=dynamic_cast<juce::TextButton*>(child("C3 COPY"));
            auto* undo=dynamic_cast<juce::TextButton*>(child("C3 UNDO"));
            auto* redo=dynamic_cast<juce::TextButton*>(child("C3 REDO"));
            require(timing&&preset&&ab&&copy&&undo&&redo,"Unexpected editor control type");
            auto expect=[&](const char* label,bool refined)
            {
                require(processor->getC3Parameter(CleanTimingRefined).getValue()==(refined?1.f:0.f),"Editor timing parameter mismatch");
                require(timing->getSelectedId()==(refined?2:1),"Editor timing display mismatch");
                ui<<label<<",1\n";
                ++uiCases;
            };
            expect("default_legacy",false);
            timing->setSelectedId(2,juce::sendNotificationSync);
            expect("select_refined",true);
            require(bool(undo->onClick)&&bool(redo->onClick)&&bool(ab->onClick)&&bool(copy->onClick),"Editor callback absent");
            undo->onClick(); expect("undo",false);
            redo->onClick(); expect("redo",true);
            ab->onClick(); expect("swap_to_legacy",false);
            ab->onClick(); expect("swap_back_refined",true);
            copy->onClick();
            ab->onClick(); expect("copy_refined",true);
            preset->setSelectedId(2,juce::sendNotificationSync);
            expect("preset_preserves_choice",true);
            preset->setSelectedId(1,juce::sendNotificationSync);
            expect("default_preset_preserves_choice",true);
            editor.reset();
            editor.reset(processor->createEditor());
            timing=dynamic_cast<juce::ComboBox*>(child("CLEAN TIMING"));
            require(timing!=nullptr,"Reopened timing control missing");
            expect("editor_reopen",true);
        }
        ui.flush();
        require(bool(ui)&&uiCases==10,"Editor qualification incomplete");
        std::cout<<"NATIVE_CLEAN_TIMING_EDITOR_COMPLETE cases="<<uiCases<<"\n";
        std::ofstream vocalUi(dir/"native-vocal-curve-editor.csv");
        require(bool(vocalUi),"Cannot open editor evidence");
        vocalUi<<"case,pass\n";
        int vocalUiCases=0;
        {
            auto processor=std::make_unique<Processor>();
            nativeConfig(*processor,10);
            std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditor());
            require(bool(editor),"Editor unavailable");
            auto child=[&](const juce::String& name)->juce::Component*
            {
                return editorControl(*editor, name);
            };
            auto* timing=dynamic_cast<juce::ComboBox*>(child("VOCAL CURVE"));
            auto* preset=dynamic_cast<juce::ComboBox*>(child("C3 PRESET"));
            auto* ab=dynamic_cast<juce::TextButton*>(child("C3 A/B"));
            auto* copy=dynamic_cast<juce::TextButton*>(child("C3 COPY"));
            auto* undo=dynamic_cast<juce::TextButton*>(child("C3 UNDO"));
            auto* redo=dynamic_cast<juce::TextButton*>(child("C3 REDO"));
            require(timing&&preset&&ab&&copy&&undo&&redo,"Unexpected editor control type");
            auto expect=[&](const char* label,bool refined)
            {
                require(processor->getC3Parameter(VocalCurveRefined).getValue()==(refined?1.f:0.f),"Editor timing parameter mismatch");
                require(timing->getSelectedId()==(refined?2:1),"Editor timing display mismatch");
                vocalUi<<label<<",1\n";
                ++vocalUiCases;
            };
            expect("default_legacy",false);
            timing->setSelectedId(2,juce::sendNotificationSync);
            expect("select_refined",true);
            require(bool(undo->onClick)&&bool(redo->onClick)&&bool(ab->onClick)&&bool(copy->onClick),"Editor callback absent");
            undo->onClick(); expect("undo",false);
            redo->onClick(); expect("redo",true);
            ab->onClick(); expect("swap_to_legacy",false);
            ab->onClick(); expect("swap_back_refined",true);
            copy->onClick();
            ab->onClick(); expect("copy_refined",true);
            preset->setSelectedId(2,juce::sendNotificationSync);
            expect("preset_preserves_choice",true);
            preset->setSelectedId(1,juce::sendNotificationSync);
            expect("default_preset_preserves_choice",true);
            editor.reset();
            editor.reset(processor->createEditor());
            timing=dynamic_cast<juce::ComboBox*>(child("VOCAL CURVE"));
            require(timing!=nullptr,"Reopened timing control missing");
            expect("editor_reopen",true);
        }
        vocalUi.flush();
        require(bool(vocalUi)&&vocalUiCases==10,"Editor qualification incomplete");
        std::cout<<"NATIVE_VOCAL_CURVE_EDITOR_COMPLETE cases="<<vocalUiCases<<"\n";

        int vocalGuardCases=0;
        for(int style=0;style<14;++style)
        {
            if(style==10) continue;
            auto a=std::make_unique<Processor>(),b=std::make_unique<Processor>();
            nativeConfig(*a,style); nativeConfig(*b,style);
            nativeSet(*b,VocalCurveRefined,"On");
            const auto dry=stimulus(48000,0);
            const auto ca=render(*a,dry,48000,256),cb=render(*b,dry,48000,256);
            require(ca.audio==cb.audio && ca.latency==cb.latency,"Vocal opt-in leaked into another style");
            ++vocalGuardCases;
        }
        {
            auto a=std::make_unique<Processor>(),b=std::make_unique<Processor>();
            nativeConfig(*a,10); nativeConfig(*b,10);
            nativeSet(*b,VocalCurveRefined,"On");
            juce::MemoryBlock state;
            a->getStateInformation(state);
            auto legacy=juce::ValueTree::readFromData(state.getData(),state.getSize());
            legacy.removeProperty("c3.vocal.curve",nullptr);
            juce::MemoryBlock oldState;
            juce::MemoryOutputStream stream(oldState,false);
            legacy.writeToStream(stream); stream.flush();
            b->setStateInformation(oldState.getData(),int(oldState.getSize()));
            require(b->getC3Parameter(VocalCurveRefined).getValue()==0.f,"Vocal legacy recall did not reset opt-in");
            const auto dry=stimulus(48000,0);
            require(render(*a,dry,48000,256).audio==render(*b,dry,48000,256).audio,"Vocal legacy recall PCM mismatch");
            ++vocalGuardCases;
        }
        std::cout<<"NATIVE_VOCAL_GUARDS_COMPLETE cases="<<vocalGuardCases<<std::endl;
        int vocalUnsupportedCases=0;
        for(int parameter:{AutoThreshold,AutoRelease,AutoGain,Character})
        {
            auto a=std::make_unique<Processor>(),b=std::make_unique<Processor>();
            nativeConfig(*a,10); nativeConfig(*b,10);
            const auto setting=parameter==Character?"Tube":"On";
            nativeSet(*a,parameter,setting); nativeSet(*b,parameter,setting);
            nativeSet(*b,VocalCurveRefined,"On");
            const auto dry=stimulus(48000,0);
            const auto ca=render(*a,dry,48000,256),cb=render(*b,dry,48000,256);
            require(ca.audio==cb.audio && ca.latency==cb.latency,"Vocal unsupported mode isolation failed");
            ++vocalUnsupportedCases;
        }
        require(vocalUnsupportedCases==4,"Vocal unsupported matrix incomplete");
        std::cout<<"NATIVE_VOCAL_UNSUPPORTED_COMPLETE cases="<<vocalUnsupportedCases<<std::endl;

        std::ofstream runtime(dir/"native-vocal-runtime.csv");
        require(bool(runtime),"Cannot open Vocal runtime evidence");
        runtime<<"rate,block,legacy_p99_us,refined_p99_us,legacy_max_us,refined_max_us,deadline_us,automation_pcm_delta,peak_step\n";
        int vocalRuntimeCases=0;
        for(int rate:{44100,48000,96000,192000}) for(int block:{64,256,1024})
        {
            const auto dry=stimulus(rate,0);
            auto a=std::make_unique<Processor>(),b=std::make_unique<Processor>();
            nativeConfig(*a,10); nativeConfig(*b,10);
            nativeSet(*b,VocalCurveRefined,"On");
            const auto ca=render(*a,dry,rate,block),cb=render(*b,dry,rate,block);
            require(ca.latency==0 && cb.latency==0,"Vocal runtime latency");
            auto automate=[&](bool lab)
            {
                auto p=std::make_unique<Processor>();
                nativeConfig(*p,10);
                if(lab) p->setResearchVocalProfile(1);
                else nativeSet(*p,VocalCurveRefined,"On");
                p->setPlayConfigDetails(2,2,rate,block);
                p->setNonRealtime(false);
                p->prepareToPlay(rate,block);
                Audio result=dry;
                juce::MidiBuffer midi;
                int last=-1;
                for(size_t pos=0;pos<result[0].size();pos+=size_t(block))
                {
                    const int segment=int((pos/size_t(block))/17)%4;
                    if(segment!=last)
                    {
                        const char* thresholds[]={"-24","-15","-30","-18"};
                        const char* attacks[]={"10","3","70","1"};
                        const char* releases[]={"120","40","500","200"};
                        const char* ratios[]={"2","8","4","6"};
                        nativeSet(*p,Threshold,thresholds[segment]);
                        nativeSet(*p,Attack,attacks[segment]);
                        nativeSet(*p,Release,releases[segment]);
                        nativeSet(*p,Ratio,ratios[segment]);
                        last=segment;
                    }
                    const int n=int(std::min(size_t(block),result[0].size()-pos));
                    float* ptr[]={result[0].data()+pos,result[1].data()+pos};
                    juce::AudioBuffer<float> buf(ptr,2,n);
                    midi.clear(); p->processBlock(buf,midi);
                    require(p->getLatencySamples()==0,"Vocal automation latency");
                    for(int ch=0;ch<2;++ch) for(int j=0;j<n;++j)
                        require(std::isfinite(result[ch][pos+size_t(j)]),"Vocal automation nonfinite");
                }
                p->releaseResources();
                return result;
            };
            const auto integrated=automate(false),lab=automate(true);
            require(integrated==lab,"Vocal automation production/lab mismatch");
            double step=0;
            for(const auto& ch:integrated) for(size_t j=1;j<ch.size();++j)
                step=std::max(step,std::abs(double(ch[j])-double(ch[j-1])));
            runtime<<rate<<','<<block<<','<<ca.p99us<<','<<cb.p99us<<','<<ca.maxus<<','<<cb.maxus<<','<<1e6*block/rate<<",0,"<<step<<'\n';
            ++vocalRuntimeCases;
        }
        runtime.flush();
        require(bool(runtime)&&vocalRuntimeCases==12,"Vocal runtime matrix incomplete");
        std::cout<<"NATIVE_VOCAL_RUNTIME_COMPLETE cases="<<vocalRuntimeCases<<std::endl;

        if(argc==4)
        {
            require(std::string(argv[2])=="--authorized-reference","Explicit authorization flag required");
            juce::VST3PluginFormat format;
            juce::OwnedArray<juce::PluginDescription> types;
            format.findAllTypesForFile(types,juce::String::fromUTF8(argv[3]));
            juce::PluginDescription* desc=nullptr;
            for(auto* d:types) if(d->name.containsIgnoreCase("Pro-C 2")) {desc=d; break;}
            require(desc!=nullptr,"Pro-C 2 VST3 not found");
            juce::String error;
            auto ref=format.createInstanceFromDescription(*desc,48000,256,error);
            if(!ref) throw std::runtime_error("Reference instantiation: "+error.toStdString());
            manifest(*ref,dir/"reference-initial-parameters.tsv");
            // Do not guess undocumented normalized mappings; fail on missing or mismatched readback.
            referenceSet(*ref,"Style","Clean",false);
            referenceSet(*ref,"Threshold","-24",true);
            referenceSet(*ref,"Ratio","4",true);
            referenceSet(*ref,"Knee","0",true);
            referenceSet(*ref,"Attack","10",true);
            referenceSet(*ref,"Release","120",true);
            referenceSet(*ref,"Auto Release","Off",false);
            referenceSet(*ref,"Auto Gain","Off",false);
            manifest(*ref,dir/"reference-matched-subset-parameters.tsv");
            const auto wet=render(*ref,probe,48000,256);
            const double gr=windowDelta(probe,wet,48000,1.7,1.9);
            require(gr<-3.0 && gr>-65.0,"Reference active compression canary failed (check authorization / settings)");
            wav(dir/"reference-sine-step.wav",wet.audio,48000);
            std::ofstream report(dir/"reference-provisional.csv");
            report<<"processor,latency_samples,steady_output_minus_input_db,p99_callback_us\n"
                  <<"native,"<<c.latency<<','<<windowDelta(probe,c,48000,1.7,1.9)<<','<<c.p99us<<"\n"
                  <<"reference,"<<wet.latency<<','<<gr<<','<<wet.p99us<<"\n";
            require(bool(report),"Reference evidence write failed");
            std::cout<<"REFERENCE_ACTIVE_CANARY_COMPLETE; matched subset only, full parameter equivalence not certified\n";
        }
        else std::cout<<"REFERENCE_NOT_RUN: no authorized VST3 path supplied\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<"QUALIFICATION_FAILED: "<<e.what()<<'\n'; return 1; }
}
