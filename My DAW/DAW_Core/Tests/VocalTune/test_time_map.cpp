#include "../../Source/VocalTuneCore/ApexTuneTimeMapCore.h"
#include "../../Source/VocalTuneCore/ApexTuneProjectStateCore.h"
#include "../../Source/VocalTuneCore/ApexTuneRenderCore.h"
#include "../../Source/VocalTuneCore/ApexTuneNoteEditCore.h"
#include <iostream>
#include <limits>
using namespace apex::vocaltune;
static int failed=0, checks=0;
static void check(bool ok,const char* name) { ++checks; if(!ok) ++failed; std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n'; }
static int peak(const std::vector<float>& a,int start,int end) {
    int p=start; for(int i=start+1;i<end;++i) if(std::abs(a[i])>std::abs(a[p])) p=i; return p;
}
static double frequency(const std::vector<float>& a,int start,int end,double rate) {
    double first=0,last=0; int count=0;
    for(int i=start+1;i<end;++i) if(a[i-1]<0 && a[i]>=0) {
        double at=i-1+double(-a[i-1])/(a[i]-a[i-1]); if(!count) first=at; last=at; ++count;
    }
    return count>1 ? rate*(count-1)/(last-first):0;
}
int main() {
    std::vector<ApexTuneNote> notes(3);
    for(int i=0;i<3;++i) { notes[i].startSample=100+i*200; notes[i].endSample=300+i*200; notes[i].noteId=juce::String(i); }
    auto move=ApexTuneTimeMapCore::moveBoundaries({},notes,1000,{300,500},60);
    check(ApexTuneTimeMapCore::valid(move,1000),"move builds a valid bounded monotone map");
    check(ApexTuneTimeMapCore::toOutput(move,300)==360 && ApexTuneTimeMapCore::toOutput(move,500)==560,"note moves while retaining duration");
    check(ApexTuneTimeMapCore::toOutput(move,100)==100 && ApexTuneTimeMapCore::toOutput(move,700)==700,"outer neighbors stay fixed");
    bool inverse=true; for(int i=0;i<=1000;++i) inverse &= std::abs(ApexTuneTimeMapCore::toSource(move,ApexTuneTimeMapCore::toOutput(move,i))-i)<1.e-8;
    check(inverse,"forward/inverse map includes exact endpoints");
    auto edge=ApexTuneTimeMapCore::moveBoundaries({},notes,1000,{300},70);
    check(ApexTuneTimeMapCore::toOutput(edge,300)==370 && ApexTuneTimeMapCore::toOutput(edge,500)==500,"shared edge stretches adjacent notes without moving the far edge");
    auto group=ApexTuneTimeMapCore::moveBoundaries({},notes,1000,{100,300,300,500},9000);
    check(ApexTuneTimeMapCore::valid(group,1000) && ApexTuneTimeMapCore::toOutput(group,500)-ApexTuneTimeMapCore::toOutput(group,100)==400,"group clamp preserves relative positions");
    check(ApexTuneTimeMapCore::moveBoundaries(move,notes,1000,{0,300},100)==move,"fixed source endpoints cannot be displaced");
    auto repeated=ApexTuneTimeMapCore::moveBoundaries(move,notes,1000,{300,500},-20);
    check(ApexTuneTimeMapCore::toOutput(repeated,300)==340,"second gesture uses previously edited map");
    check(ApexTuneTimeMapCore::moveBoundaries(move,notes,1000,{300},0)==move,"zero delta preserves snapshot exactly");
    auto joined=notes.front();joined.endSample=700;
    auto movedMerged=ApexTuneTimeMapCore::moveBoundaries(move,{joined},1000,{100,700},10);
    check(ApexTuneTimeMapCore::toOutput(movedMerged,300)==370 && ApexTuneTimeMapCore::toOutput(movedMerged,500)==570,
          "whole-note movement preserves timing anchors inside previously merged notes");
    auto split=planNoteSplit(notes,{1});
    check(split.changed && ApexTuneTimeMapCore::toOutput(move,split.notes[1].endSample)==460,"note split retains source-to-output timing");
    ApexTuneClipState state; state.clipId="timing"; state.notes=notes; state.timeAnchors=move;
    ApexTuneClipState restored;
    check(ApexTuneProjectStateCore::fromXmlString(ApexTuneProjectStateCore::toXmlString(state),restored)
        && restored.timeAnchors==move && restored.notes[1].startSample==300,"schema2 XML roundtrip retains timing and source decisions");
    auto legacy=ApexTuneProjectStateCore::toValueTree(state); legacy.setProperty("schemaVersion",1,nullptr); legacy.removeChild(legacy.getChildWithName("TimeMap"),nullptr);
    check(ApexTuneProjectStateCore::fromValueTree(legacy,restored) && restored.timeAnchors.empty(),"schema1 projects migrate to identity");
    // Snapshot/restore is the same value-semantic storage used by editor undo.
    auto snapshot=state; state.timeAnchors=edge; state=snapshot;
    check(state.timeAnchors==move,"state snapshot restores original timing");
    for(double rate : {44100.,48000.,96000.}) {
        const int n=int(rate*2), a=n/4, b=3*n/4, shift=n/10;
        std::vector<float> source(n,0.f); source[a]=.7f; source[b]=-.6f; source[n-37]=.5f;
        ApexTuneRenderCore::Params p; p.timeAnchors={{0,0},{a,a+shift},{b,b+shift},{n,n}};
        ApexTuneAnalysis analysis; analysis.sampleRate=rate; analysis.numSourceSamples=n;
        for(int block : {32,257,512}) {
            p.processingBlockSize=block;
            auto r=ApexTuneRenderCore::renderClipMono(source.data(),n,rate,analysis,{}, {},p);
            check(r.success && (int)r.audio.size()==n,"timing without pitch analysis retains exact frame count");
            if(!r.success || (int)r.audio.size()!=n) continue;
            bool aligned=true;
            for(int input : {a,b,n-37}) {
                const int expected=int(std::llround(ApexTuneTimeMapCore::toOutput(p.timeAnchors,input)));
                const int actual=peak(r.audio,std::max(0,expected-int(rate*.03)),std::min(n,expected+int(rate*.03)+1));
                std::cout<<"timing rate="<<rate<<" block="<<block<<" source="<<input<<" expected="<<expected<<" actual="<<actual<<" peak="<<r.audio[actual]<<'\n';
                aligned &= std::abs(actual-expected)<=int(rate*.002) && std::abs(r.audio[actual])>.04f;
            }
            check(aligned,"moved transients and drained tail follow map within 2ms");
            check(std::all_of(r.audio.begin(),r.audio.end(),[](float x){return std::isfinite(x);}),"time-stretched PCM is finite");
        }
        p.timeAnchors={{0,0},{n,n}};
        auto identity=ApexTuneRenderCore::renderClipMono(source.data(),n,rate,analysis,{}, {},p);
        check(identity.success && identity.audio==source,"explicit identity timing preserves exact PCM");
        // A real pitched waveform; time stretching must not resample pitch.
        for(int i=0;i<n;++i) source[i]=.2f*std::sin(2.*juce::MathConstants<double>::pi*220.*i/rate);
        analysis.hopSamples=256; analysis.frames.resize((n+255)/256);
        for(auto& f:analysis.frames) {f.f0Hz=220.f; f.voiced=true; f.confidence=1.f;}
        ApexTuneNote note; note.startSample=0; note.endSample=n; note.detectedMidi=57; note.targetMidi=59;
        p.timeAnchors={{0,0},{n/2,3*n/5},{n,n}}; p.processingBlockSize=257;
        for(bool correction : {false,true}) {
            note.targetMidi=correction?59.f:57.f;
            const auto r=ApexTuneRenderCore::renderClipMono(source.data(),n,rate,analysis,{note},{},p);
            check(r.success,"time map composes with note pitch/formant render");
            if(!r.success) continue;
            for(auto interval : {std::pair<int,int>{n/8,n/3},{3*n/4,7*n/8}}) {
                const double hz=frequency(r.audio,interval.first,interval.second,rate), target=correction?midiToHz(59):220.;
                const double cents=1200.*std::log2(hz/target);
                std::cout<<"pitch rate="<<rate<<" correction="<<correction<<" hz="<<hz<<" cents="<<cents<<'\n';
                check(std::isfinite(cents)&&std::abs(cents)<20.,"independent F0 remains within 20 cents in stretched/compressed spans");
            }
        }
        for(auto bad : {std::vector<ApexTuneTimeAnchor>{{0,0},{a,b},{b,a},{n,n}},
                        std::vector<ApexTuneTimeAnchor>{{0,0},{a,0},{n,n}},
                        std::vector<ApexTuneTimeAnchor>{{0,0},{a,a},{a,b},{n,n}},
                        std::vector<ApexTuneTimeAnchor>{{0,0},{n,n-1}},
                        std::vector<ApexTuneTimeAnchor>{{0,0},{a,1},{n,n}}}) {
            p.timeAnchors=bad;
            auto r=ApexTuneRenderCore::renderClipMono(source.data(),n,rate,analysis,{note},{},p);
            check(!r.success && r.audio.empty(),"invalid reversed/duplicate/out-of-range/extreme map cannot publish PCM");
        }
    }
    for(int n : {8,31,129,511}) {
        std::vector<float> tiny((size_t)n,0.f); tiny[(size_t)n/2]=.5f;
        ApexTuneRenderCore::Params p;p.timeAnchors={{0,0},{n/2,3*n/4},{n,n}};
        ApexTuneAnalysis empty;
        const auto r=ApexTuneRenderCore::renderClipMono(tiny.data(),n,48000.,empty,{}, {},p);
        double energy=0.;for(float sample:r.audio)energy+=sample*sample;
        check(r.success && r.audio.size()==tiny.size() && std::isfinite(energy) && energy>1.e-9,"sub-window timed clips retain nonzero finite output and exact length");
    }
    std::cout<<"TIME_MAP_CHECKS "<<checks<<" failures="<<failed<<'\n'; return failed?1:0;
}
