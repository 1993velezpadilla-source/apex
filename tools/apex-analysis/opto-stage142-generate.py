"""Stage 142: combine frozen transition residuals into test-only core."""
from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1])
tmp=out.with_name("stage139-generated.h")
subprocess.run([sys.executable,str(Path(__file__).with_name("opto-stage139-generate.py")),str(tmp)],check=True)
s=tmp.read_text()
def replace(a,b):
    global s
    if s.count(a)!=1: raise RuntimeError("Anchor changed: "+a)
    s=s.replace(a,b)
replace("class Stage139OptoCandidate final","class Stage142OptoCandidate final")
replace('#include "opto-stage137-color.h"','#include "opto-stage137-color.h"\n#include "opto-stage142-color.h"')
replace("        frequencySleeping_=false; frequencyWake_=1.;","""        frequencySleeping_=false; frequencyWake_=1.;
        transitionL_.prepare(sampleRate_);transitionR_.prepare(sampleRate_);
        transitionWeight_=std::max(0.,1.-parameters_.peakReduction/25.);""")
replace("            const double effectiveMix = currentMix_ * activeMix_;","""            const double transitionTarget=std::max(0.,1.-pr*4.);
            transitionWeight_=controlCoeff_*transitionWeight_+(1.-controlCoeff_)*transitionTarget;
            if(std::abs(transitionWeight_-transitionTarget)<1e-12)transitionWeight_=transitionTarget;
            const double tl=transitionL_.process(dryL),tr=transitionR_.process(dryR);
            const double tg=transitionWeight_*currentColorBlend_*currentGain_*residualNormalisation_;
            wetL+=tl*tg;wetR+=(stereo?tr:tl)*tg;
            const double effectiveMix = currentMix_ * activeMix_;""")
replace("    bool frequencySleeping_=false;","""    bool frequencySleeping_=false;
    apex::research::stage142::TransitionColor transitionL_,transitionR_;
    double transitionWeight_=0.;""")
out.write_text(s)
