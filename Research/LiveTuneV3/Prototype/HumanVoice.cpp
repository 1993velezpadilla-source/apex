#include "FormantEnvelope.h"
#include <fstream>
#include <vector>
#include <memory>
#include <iostream>
#include <iomanip>
#include <string>
#include <array>
using namespace apex::v3;
template<class Engine>
bool render(const std::vector<float>& x,double sr,TransportProfile transport,AcquisitionProfile acquisition,const std::string& path){
    auto engine=std::make_unique<Engine>();
    if(!engine->prepare(sr,transport,acquisition))return false;
    Controls c{}; c.retuneMs=0;
    if(!engine->setControls(c))return false;
    std::vector<float> y(x.size());
    for(size_t i=0;i<x.size();i+=128)engine->process(x.data()+i,y.data()+i,int(std::min<size_t>(128,x.size()-i)));
    for(float v:y)if(!std::isfinite(v))return false;
    std::ofstream out(path,std::ios::binary);
    out.write(reinterpret_cast<const char*>(y.data()),std::streamsize(y.size()*sizeof(float)));
    return bool(out);
}
int main(int argc,char** argv){
    if(argc!=4)return 2;
    const double sr=std::stod(argv[2]);
    std::ifstream in(argv[1],std::ios::binary|std::ios::ate);
    if(!in||in.tellg()<=0||in.tellg()%4!=0)return 2;
    const auto bytes=in.tellg();in.seekg(0);
    std::vector<float>x(static_cast<size_t>(bytes)/4);
    in.read(reinterpret_cast<char*>(x.data()),bytes);
    if(!in)return 2;
    for(float v:x)if(!std::isfinite(v))return 2;
    const std::string prefix=argv[3];
    constexpr std::array<AcquisitionProfile,10> profiles{
        AcquisitionProfile::Standard40ms,AcquisitionProfile::ExperimentalRangeAware,
        AcquisitionProfile::ExperimentalFilteredRangeAware,AcquisitionProfile::ExperimentalOctaveAware,
        AcquisitionProfile::ExperimentalConservativeOctave,AcquisitionProfile::ExperimentalStrictVoicing,
        AcquisitionProfile::ExperimentalFiltered40ms,AcquisitionProfile::ExperimentalRecentVoicing,AcquisitionProfile::ExperimentalRecent10ms,AcquisitionProfile::ExperimentalRaw10ms};
    std::array<std::unique_ptr<CorrectionController>,profiles.size()> controllers;
    Controls c{};c.retuneMs=0;
    for(size_t j=0;j<profiles.size();++j){
        controllers[j]=std::make_unique<CorrectionController>();
        if(!controllers[j]->prepare(sr,profiles[j])||!controllers[j]->setControls(c))return 2;
    }
    std::ofstream csv(prefix+"_pitch.csv");
    csv<<"time,standard,short_raw,short_filtered,experimental,conservative,strict_voicing,long_filtered,recent_voicing,recent_10ms,raw_10ms\n"<<std::setprecision(12);
    const int step=std::max(1,int(std::round(sr*.01)));
    for(size_t i=0;i<x.size();++i){
        std::array<double,profiles.size()> pitches{};
        for(size_t j=0;j<profiles.size();++j){
            double ratio=1;
            controllers[j]->process(&x[i],&ratio,1,&pitches[j]);
            if(!std::isfinite(pitches[j])||!std::isfinite(ratio))return 3;
        }
        if(i%step==0){
            csv<<i/sr;
            for(double f:pitches)csv<<','<<f;
            csv<<'\n';
        }
    }
    if(!csv)return 3;
    return !(render<VocalCorrectionPrototype>(x,sr,TransportProfile::Standard25ms,AcquisitionProfile::Standard40ms,prefix+"_standard.f32")&&
             render<VocalCorrectionPrototype>(x,sr,TransportProfile::Experimental20ms,AcquisitionProfile::ExperimentalOctaveAware,prefix+"_candidate.f32")&&
             render<FormantCorrectionPrototype>(x,sr,TransportProfile::Experimental20ms,AcquisitionProfile::ExperimentalOctaveAware,prefix+"_candidate_formant.f32")&&
             render<VocalCorrectionPrototype>(x,sr,TransportProfile::Standard25ms,AcquisitionProfile::ExperimentalRecent10ms,prefix+"_recent10.f32")&&
             render<FormantCorrectionPrototype>(x,sr,TransportProfile::Standard25ms,AcquisitionProfile::ExperimentalRecent10ms,prefix+"_recent10_formant.f32"));
}
