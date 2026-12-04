#include "../../Source/VocalTuneCore/ApexTuneNoteEditCore.h"
#include <iostream>
#include <set>

using namespace apex::vocaltune;
int main()
{
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
        if (!ok) ++failures;
    };
    std::vector<ApexTuneNote> source(4);
    for (size_t i=0;i<source.size();++i) {
        auto& n=source[i];
        n.noteId="original-"+juce::String(static_cast<int>(i));
        n.startSample=static_cast<int64_t>(i*100); n.endSample=n.startSample+99;
        n.detectedMidi=60; n.targetMidi=62; n.formantShift=1.5f;
        n.gainDb=-3; n.modulationAmount=0.4f; n.driftAmount=0.2f; n.correctionAmount=0.8f;
    }
    auto plan=planNoteSplit(source,{2,0,2,-1,1000});
    check(plan.changed && plan.notes.size()==6,"two selected notes split once despite duplicate/invalid indices");
    check(plan.selectedIndices==std::vector<int>({0,1,3,4}),"selection follows inserted notes rather than stale input indices");
    check(source.size()==4 && source[0].endSample==99,"planning leaves original state intact for undo snapshot");
    check(plan.notes[0].noteId==source[0].noteId && plan.notes[3].noteId==source[2].noteId,
          "left halves keep persistent identity");
    check(plan.notes[0].endSample==49 && plan.notes[1].startSample==49 && plan.notes[1].endSample==99,
          "odd-length split has exact boundaries and no lost samples");
    const auto& right=plan.notes[1];
    check(right.targetMidi==62 && right.detectedMidi==60 && right.formantShift==1.5f
          && right.gainDb==-3 && right.modulationAmount==0.4f && right.driftAmount==0.2f
          && right.correctionAmount==0.8f,"new right note keeps every pitch/formant/gain decision");
    auto twice=planNoteSplit(plan.notes,{0});
    std::set<juce::String> ids;
    for(const auto& n:twice.notes) ids.insert(n.noteId);
    check(twice.changed && ids.size()==twice.notes.size(),"repeated split creates unique persistent IDs");
    check(twice.notes[2].noteId==plan.notes[1].noteId,"existing right-note identity survives further cuts");
    source[0].endSample=7;
    auto tiny=planNoteSplit(source,{0});
    check(!tiny.changed && tiny.notes.size()==source.size(),"short-note split is a no-op");
    auto mixed=planNoteSplit(source,{0,2});
    check(mixed.changed && mixed.selectedIndices==std::vector<int>({0,2,3}),
          "short selected note stays selected when another selected note splits");
    check(!planNoteSplit(source,{}).changed,"empty selection starts no edit transaction");
    std::cout << "failures=" << failures << '\n';
    return failures ? 1 : 0;
}
