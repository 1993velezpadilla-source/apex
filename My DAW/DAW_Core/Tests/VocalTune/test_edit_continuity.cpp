#include "../../Source/VocalTuneCore/ApexFormantCore.h"
#include "../../Source/VocalTuneCore/ApexTuneNoteEditCore.h"
#include <algorithm>
#include <cmath>
#include <iostream>
using namespace apex::vocaltune;
static float difference(const std::vector<float>& a,const std::vector<float>& b) {
    if(a.size()!=b.size())return 1000;
    float result=0;
    for(size_t i=0;i<a.size();++i)result=std::max(result,std::abs(a[i]-b[i]));
    return result;
}
int main() {
    int failures=0;
    for(double rate:{44100.0,48000.0,96000.0}) {
        ApexTuneAnalysis analysis;
        analysis.sampleRate=rate; analysis.numSourceSamples=int(rate);
        ApexTuneNote note;
        note.noteId="voice"; note.startSample=0; note.endSample=int(rate);
        note.gainDb=6; note.formantShift=2;
        const auto split=planNoteSplit({note},{0});
        const auto twice=planNoteSplit(split.notes,{0,1});
        const auto gain=ApexFormantCore::buildGainCurve(analysis,{note});
        const auto formant=ApexFormantCore::buildFormantCurve(analysis,{note});
        for(auto notes:{split.notes,twice.notes}) {
            for(int order=0;order<2;++order) {
                if(order)std::reverse(notes.begin(),notes.end());
                const float gainError=difference(gain,ApexFormantCore::buildGainCurve(analysis,notes));
                const float formantError=difference(formant,ApexFormantCore::buildFormantCurve(analysis,notes));
                const bool pass=gainError==0 && formantError==0;
                std::cout<<"EDIT_CONTINUITY rate="<<rate<<" notes="<<notes.size()<<" order="<<order
                    <<" gain_error="<<gainError<<" formant_error="<<formantError<<" pass="<<pass<<'\n';
                failures += !pass;
            }
        }
        auto before=note,after=note;
        before.startSample=-10000; before.endSample=-1;
        after.startSample=analysis.numSourceSamples+1; after.endSample=after.startSample+10000;
        const auto outsideGain=ApexFormantCore::buildGainCurve(analysis,{before,after});
        const auto outsideFormant=ApexFormantCore::buildFormantCurve(analysis,{before,after});
        const bool outside=std::all_of(outsideGain.begin(),outsideGain.end(),[](float x){return x==1;})
            && std::all_of(outsideFormant.begin(),outsideFormant.end(),[](float x){return x==0;});
        std::cout<<(outside?"PASS ":"FAIL ")<<"out-of-source note controls remain neutral\n";
        failures+=!outside;
    }
    std::cout<<"failures="<<failures<<'\n';
    return failures?1:0;
}
