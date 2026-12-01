#include "FormantEnvelope.h"
#include <fstream>
#include <vector>
#include <memory>
#include <iostream>
#include <iomanip>
#include <string>
using namespace apex::v3;
template<class Engine>
bool render(const std::vector<float>& x,double sr,bool experimental,const std::string& path){
    auto engine=std::make_unique<Engine>();
    if(!engine->prepare(sr,experimental?TransportProfile::Experimental20ms:TransportProfile::Standard25ms,
        experimental?AcquisitionProfile::ExperimentalOctaveAware:AcquisitionProfile::Standard40ms))return false;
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
    auto a=std::make_unique<CorrectionController>(),b=std::make_unique<CorrectionController>();
    if(!a->prepare(sr)||!b->prepare(sr,AcquisitionProfile::ExperimentalOctaveAware))return 2;
    Controls c{};c.retuneMs=0;
    if(!a->setControls(c)||!b->setControls(c))return 2;
    std::ofstream csv(prefix+"_pitch.csv");
    csv<<"time,standard,experimental\n"<<std::setprecision(12);
    const int step=std::max(1,int(std::round(sr*.01)));
    for(size_t i=0;i<x.size();++i){
        double ra=1,rb=1,fa=0,fb=0;
        a->process(&x[i],&ra,1,&fa);b->process(&x[i],&rb,1,&fb);
        if(!std::isfinite(fa)||!std::isfinite(fb))return 3;
        if(i%step==0)csv<<i/sr<<','<<fa<<','<<fb<<'\n';
    }
    if(!csv)return 3;
    return !(render<VocalCorrectionPrototype>(x,sr,false,prefix+"_standard.f32")&&
             render<VocalCorrectionPrototype>(x,sr,true,prefix+"_candidate.f32")&&
             render<FormantCorrectionPrototype>(x,sr,true,prefix+"_candidate_formant.f32"));
}
