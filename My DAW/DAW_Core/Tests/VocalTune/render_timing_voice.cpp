#include "../../Source/VocalTuneCore/ApexTuneRenderCore.h"
#include "../../Source/VocalTuneCore/ApexPitchDetectionCore.h"
#include "../../Source/VocalTuneCore/ApexNoteSegmentationCore.h"
#include "../../Source/VocalTuneCore/ApexSibilantDetectorCore.h"
#include <fstream>
#include <iostream>
using namespace apex::vocaltune;
int main(int argc,char** argv) {
    if(argc!=4) {std::cerr<<"input native little-endian float32, sample rate, output prefix\n";return 1;}
    std::ifstream input(argv[1],std::ios::binary|std::ios::ate);
    if(!input)return 1;
    const auto bytes=input.tellg();if(bytes<=0 || bytes>40000000 || bytes%4!=0)return 1;
    std::vector<float> source((size_t)bytes/sizeof(float)); input.seekg(0);input.read((char*)source.data(),bytes);
    const double rate=std::stod(argv[2]);const int count=(int)source.size();
    if(!input || !std::isfinite(rate) || rate<8000 || rate>192000)return 1;
    const auto analysis=ApexPitchDetectionCore::analyzeOffline(source.data(),count,rate);
    auto notes=ApexNoteSegmentationCore::segment(analysis);
    const auto consonants=ApexSibilantDetectorCore::detect(analysis);
    const int shift=(int)std::llround(.080*rate);
    ApexTuneRenderCore::Params params;params.processingBlockSize=257;
    params.timeAnchors={{0,0},{count/4,count/4+shift},{3*count/4,3*count/4+shift},{count,count}};
    for(auto& n:notes)n.correctionAmount=0;
    for(bool tuned:{false,true}) {
        if(tuned)for(auto& n:notes){n.correctionAmount=1;n.targetMidi=n.detectedMidi+2.f;}
        auto rendered=ApexTuneRenderCore::renderClipMono(source.data(),count,rate,analysis,notes,consonants,params);
        if(!rendered.success){std::cerr<<rendered.errorMessage<<'\n';return 1;}
        std::ofstream file(std::string(argv[3])+(tuned?"_pitch_and_time.f32":"_time.f32"),std::ios::binary);
        file.write((const char*)rendered.audio.data(),(std::streamsize)rendered.audio.size()*sizeof(float));if(!file)return 1;
    }
    std::ofstream report(std::string(argv[3])+"_map.json");
    report<<"{\"sample_rate\":"<<rate<<",\"samples\":"<<count<<",\"notes\":"<<notes.size()<<",\"consonant_regions\":"<<consonants.size()<<",\"shift_samples\":"<<shift<<",\"anchors\":[";
    bool first=true;for(auto p:params.timeAnchors){if(!first)report<<',';first=false;report<<'['<<p.sourceSample<<','<<p.outputSample<<']';}
    report<<"]}\n";
    std::cout<<"MANUAL_REAL_VOICE_RENDER samples="<<count<<" notes="<<notes.size()<<" shift_samples="<<shift<<'\n';return report?0:1;
}
