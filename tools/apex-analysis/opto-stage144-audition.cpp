// Offline listening utility: production baseline versus frozen experimental candidate.
// No proprietary plug-in or reference audio is bundled.
#include "stage143-generated.h"
#include "stage139-generated.h"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
using namespace APEX::Compressor;
namespace fs=std::filesystem;
constexpr double pi=3.14159265358979323846;
struct Audio {int rate=48000,channels=1;std::vector<float> pcm;};
void require(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
uint32_t readLE(std::istream& in,int n){
    uint32_t v=0;for(int i=0;i<n;++i){int c=in.get();require(c!=EOF,"truncated WAV");v|=uint32_t(c)<<(8*i);}return v;
}
void writeLE(std::ostream& out,uint32_t v,int n){for(int i=0;i<n;++i)out.put(char((v>>(8*i))&255));}
Audio readWav(const fs::path& path){
    std::ifstream f(path,std::ios::binary);require(bool(f),"cannot open WAV");
    auto tag=[&](){char b[4];f.read(b,4);require(bool(f),"truncated chunk");return std::string(b,4);};
    require(tag()=="RIFF","RIFF WAV required");readLE(f,4);require(tag()=="WAVE","WAVE required");
    int format=0,ch=0,sr=0,bits=0,align=0;std::streampos data=-1;uint32_t bytes=0;
    while(f.peek()!=EOF){
        auto id=tag();auto len=readLE(f,4);auto start=f.tellg();
        if(id=="fmt "){require(len>=16,"invalid fmt");format=int(readLE(f,2));ch=int(readLE(f,2));sr=int(readLE(f,4));readLE(f,4);align=int(readLE(f,2));bits=int(readLE(f,2));}
        if(id=="data"){data=start;bytes=len;}
        f.seekg(start+std::streamoff(len)+std::streamoff(len&1));require(bool(f),"invalid chunk");
        if(data!=std::streampos(-1)&&format)break;
    }
    require(ch==1||ch==2,"mono or stereo only");require(sr==44100||sr==48000||sr==96000,"supported rates: 44100, 48000, 96000");
    require((format==1&&(bits==16||bits==24||bits==32))||(format==3&&bits==32),"PCM16/24/32 or IEEE float32 WAV required (non-extensible)");
    int width=bits/8;require(align==ch*width&&data!=std::streampos(-1)&&bytes%align==0,"invalid data");
    require(bytes>0&&bytes/align<=uint32_t(sr)*300u,"maximum 5 minutes");
    f.clear();f.seekg(data);Audio a{sr,ch,{}};a.pcm.resize(bytes/width);
    for(auto& x:a.pcm){
        uint32_t v=readLE(f,width);
        if(format==3){std::memcpy(&x,&v,4);}
        else {int64_t s=v;if(v&(uint32_t(1)<<(bits-1)))s-=int64_t(1)<<bits;x=float(double(s)/std::ldexp(1.,bits-1));}
        require(std::isfinite(x),"nonfinite input");
    }
    return a;
}
void writeWav(const fs::path& path,const Audio& a){
    std::ofstream f(path,std::ios::binary);require(bool(f),"cannot create output");
    uint32_t bytes=uint32_t(a.pcm.size()*4);
    f.write("RIFF",4);writeLE(f,48+bytes,4);f.write("WAVEfmt ",8);writeLE(f,16,4);
    writeLE(f,3,2);writeLE(f,a.channels,2);writeLE(f,a.rate,4);writeLE(f,a.rate*a.channels*4,4);
    writeLE(f,a.channels*4,2);writeLE(f,32,2);f.write("fact",4);writeLE(f,4,4);writeLE(f,uint32_t(a.pcm.size()/a.channels),4);
    f.write("data",4);writeLE(f,bytes,4);
    for(float x:a.pcm){require(std::isfinite(x),"nonfinite output");uint32_t v;std::memcpy(&v,&x,4);writeLE(f,v,4);}
    require(bool(f),"write failed");
}
template<class Core> Audio render(const Audio& input,double pr,double gain,bool color=true){
    Core c;OptoParameters p;p.peakReduction=pr;p.gainDb=gain;p.colorEnabled=color;c.setParameters(p);c.prepare(input.rate);
    int latency=c.latencySamples();size_t frames=input.pcm.size()/input.channels;
    Audio out{input.rate,input.channels,std::vector<float>(input.pcm.size())};
    constexpr int block=128;std::array<float,block> l{},r{};
    for(size_t i=0;i<frames+size_t(latency);i+=block){
        int n=int(std::min(size_t(block),frames+size_t(latency)-i));
        for(int j=0;j<n;++j){size_t k=i+j;l[j]=k<frames?input.pcm[k*input.channels]:0;r[j]=k<frames&&input.channels==2?input.pcm[k*2+1]:0;}
        c.process(l.data(),input.channels==2?r.data():nullptr,n);
        for(int j=0;j<n;++j){size_t k=i+j;if(k<size_t(latency))continue;k-=latency;out.pcm[k*input.channels]=l[j];if(input.channels==2)out.pcm[k*2+1]=r[j];}
    }
    return out;
}
double rms(const Audio& a){double s=0;for(float x:a.pcm)s+=double(x)*x;return std::sqrt(s/a.pcm.size());}
double peak(const Audio& a){double m=0;for(float x:a.pcm)m=std::max(m,std::abs(double(x)));return m;}
double db(double x){return 20*std::log10(std::max(x,1e-15));}
Audio demo(){
    Audio a;const int n=a.rate*6;a.pcm.resize(n);double phase=0;
    for(int i=0;i<n;++i){
        double t=double(i)/a.rate;int syll=int(t*2.);double u=t*2.-syll;
        double env=std::pow(std::sin(pi*u),2.);double f0=122+17*std::sin(2*pi*.72*t)+5*std::sin(2*pi*5.1*t);
        phase+=2*pi*f0/a.rate;double s=0;
        for(int h=1;h<=32;++h){double f=h*f0;
            double f1=400+130*(syll%3),f2=1250+350*(syll%4);
            double form=.3+2*std::exp(-std::pow((f-f1)/180,2))+1.2*std::exp(-std::pow((f-f2)/270,2));
            s+=std::sin(h*phase)*form/h;
        }
        constexpr std::array<double,6> levels{.035,.126,.178,.251,.355,.501};
        a.pcm[i]=float(env*levels[syll%6]*s/2.6);
    }
    return a;
}
void audition(const Audio& a,const fs::path& out,double pr,double gain){
    fs::create_directories(out);auto old=render<ApexOptoLevelerCore>(a,pr,gain),now=render<Stage143OptoCandidate>(a,pr,gain);
    auto stage139=render<Stage139OptoCandidate>(a,pr,gain);
    writeWav(out/"01-dry.wav",a);writeWav(out/"02-production-baseline.wav",old);writeWav(out/"03-stage139.wav",stage139);writeWav(out/"04-stage143.wav",now);
    // Add level-matched A/B copies without overwriting native renders.
    double target=std::min(rms(old),rms(now));
    double common=std::min({1.,.95/std::max(peak(old)*target/std::max(rms(old),1e-15),1e-15),.95/std::max(peak(now)*target/std::max(rms(now),1e-15),1e-15)});
    auto matched=[&](Audio x){double scale=common*target/std::max(rms(x),1e-15);for(auto& v:x.pcm)v=float(v*scale);return x;};
    const Audio matchOld=matched(old),matchNew=matched(now);
    require(peak(matchOld)<=.950001&&peak(matchNew)<=.950001,"matched peak bound");
    if(target>1e-12)require(std::abs(db(rms(matchOld)/rms(matchNew)))<.00001,"matched RMS equality");
    writeWav(out/"05-baseline-level-matched.wav",matchOld);writeWav(out/"06-stage143-level-matched.wav",matchNew);
    std::ofstream report(out/"report.txt");report<<std::setprecision(10)<<"PR="<<pr<<" GainDb="<<gain<<" SampleRate="<<a.rate<<" Channels="<<a.channels<<"\n";
    report<<"Raw renders, aligned by reported core latency. No clipping or limiter. Float32 may exceed 0 dBFS. Use level-matched files for safe comparison.\n";
    const auto describe=[&](const char* name,const Audio& audio){
        report<<name<<" RMS dBFS="<<db(rms(audio))<<" Peak dBFS="<<db(peak(audio))<<"\n";
    };
    describe("Dry",a);describe("Baseline",old);describe("Stage139",stage139);describe("Stage143",now);
    report<<"No Silver render included; this is an APEX-to-APEX listening experiment, not proof of matching Silver.\n";
    require(bool(report),"report write failed");
}
volatile double sink=0;
template<class T> double bench(int rate,double pr){
    T c;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;c.setParameters(p);c.prepare(rate);
    std::array<float,64> src{},l{},r{};for(int i=0;i<64;++i)src[i]=float(.19*std::sin(2*pi*271*i/rate));
    std::vector<double> times;times.reserve(2000);
    for(int i=0;i<2500;++i){l=src;r=src;auto s=std::chrono::steady_clock::now();c.process(l.data(),r.data(),64);auto e=std::chrono::steady_clock::now();if(i>=500)times.push_back(std::chrono::duration<double,std::nano>(e-s).count()/64);sink=sink+l[0];}
    std::sort(times.begin(),times.end());return times[times.size()/2];
}
int main(int argc,char** argv){
    try{
        if(argc==3&&std::string(argv[1])=="--demo"){
            auto a=demo();for(double pr:{0.,25.,50.})audition(a,fs::path(argv[2])/("PR"+std::to_string(int(pr))),pr,14.5);
            auto round=readWav(fs::path(argv[2])/"PR25"/"01-dry.wav");require(round.pcm==a.pcm,"float WAV roundtrip");
            auto old=render<ApexOptoLevelerCore>(a,25,14.5,false),now=render<Stage143OptoCandidate>(a,25,14.5,false);require(old.pcm==now.pcm,"Color-off exact");
            for(int rate:{44100,48000,96000})for(double pr:{0.,25.,50.}){
                double base=bench<ApexOptoLevelerCore>(rate,pr),prev=bench<Stage139OptoCandidate>(rate,pr),next=bench<Stage143OptoCandidate>(rate,pr);
                std::cout<<"CPU fs="<<rate<<" pr="<<pr<<" baseline="<<base<<" stage139="<<prev<<" stage143="<<next<<" ns/stereo-frame\n";
            }
            std::cout<<"PASS demo WAV roundtrip, Color-off equality, nine timing cases\n";return 0;
        }
        if(argc<3||argc>5){std::cerr<<"Usage: opto-audition input.wav output-folder [PR=25] [GainDb=14.5]\n";return 2;}
        double pr=argc>3?std::stod(argv[3]):25.,gain=argc>4?std::stod(argv[4]):14.5;
        require(std::isfinite(pr)&&pr>=0&&pr<=100&&std::isfinite(gain)&&gain>=0&&gain<=29,"PR 0..100, Gain 0..29 dB");
        audition(readWav(argv[1]),argv[2],pr,gain);std::cout<<"PASS render\n";return 0;
    }catch(const std::exception& e){std::cerr<<"ERROR "<<e.what()<<"\n";return 1;}
}
