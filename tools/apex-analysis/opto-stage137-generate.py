"""Stage 137: combine previously qualified experimental stages, test only."""
from pathlib import Path
import subprocess, sys
out=Path(sys.argv[1])
tmp=out.with_name("stage133-generated.h")
subprocess.run([sys.executable,str(Path(__file__).with_name("opto-stage133-generate.py")),str(tmp)],check=True)
s=tmp.read_text()
def replace(a,b):
    global s
    if s.count(a)!=1: raise RuntimeError("Missing anchor: "+a)
    s=s.replace(a,b)
replace('#include "opto-quiet-color-stage.h"', '#include "opto-quiet-color-stage.h"\n#include "opto-stage137-color.h"')
replace("class Stage133OptoCandidate final","class Stage137OptoCandidate final")
replace("        quietL_.prepare(sampleRate_); quietR_.prepare(sampleRate_);", """        quietL_.prepare(sampleRate_); quietR_.prepare(sampleRate_);
        frequencyL_.prepare(sampleRate_); frequencyR_.prepare(sampleRate_);
        frequencyWeight_=std::max(0.,1-std::abs(parameters_.peakReduction-50.)/25.);""")
replace("            const double effectiveMix = currentMix_ * activeMix_;", """            const double frequencyTarget=std::max(0.,1-std::abs(pr*100.-50.)/25.);
            frequencyWeight_=controlCoeff_*frequencyWeight_+(1.-controlCoeff_)*frequencyTarget;
            if(std::abs(frequencyWeight_-frequencyTarget)<1e-12) frequencyWeight_=frequencyTarget;
            // Warm independent channel states even when weight is zero.
            const double residualL=frequencyL_.process(dryL);
            const double residualR=frequencyR_.process(dryR);
            const double residualGain=frequencyWeight_*currentColorBlend_*currentGain_/dbToGain(14.5);
            wetL+=residualL*residualGain;
            wetR+=(stereo?residualR:residualL)*residualGain;
            const double effectiveMix = currentMix_ * activeMix_;""")
replace("    apex::research::QuietColorStage quietL_,quietR_;", """    apex::research::QuietColorStage quietL_,quietR_;
    apex::research::stage137::FrequencyColor frequencyL_,frequencyR_;
    double frequencyWeight_=0.;""")
out.write_text(s)
