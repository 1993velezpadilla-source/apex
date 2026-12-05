"""Stage 139: lazy frequency branch with bounded wake-up, experimental only."""
from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1])
tmp=out.with_name("stage137-generated.h")
subprocess.run([sys.executable,str(Path(__file__).with_name("opto-stage137-generate.py")),str(tmp)],check=True)
s=tmp.read_text()
def replace(a,b):
    global s
    if s.count(a)!=1: raise RuntimeError("Anchor changed: "+a)
    s=s.replace(a,b)
replace("class Stage137OptoCandidate final","class Stage139OptoCandidate final")
replace("        frequencyL_.prepare(sampleRate_); frequencyR_.prepare(sampleRate_);","""        frequencyL_.prepare(sampleRate_); frequencyR_.prepare(sampleRate_);
        frequencySleeping_=false; frequencyWake_=1.;
        residualNormalisation_=1./dbToGain(14.5);""")
replace("""            // Warm independent channel states even when weight is zero.
            const double residualL=frequencyL_.process(dryL);
            const double residualR=frequencyR_.process(dryR);
            const double residualGain=frequencyWeight_*currentColorBlend_*currentGain_/dbToGain(14.5);
            wetL+=residualL*residualGain;
            wetR+=(stereo?residualR:residualL)*residualGain;""","""            // Only sleep after the existing smoothed branch contribution
            // reaches its numerical zero. Reset once, never per sample.
            const bool inactive=(frequencyTarget==0. || !parameters_.colorEnabled)
                && frequencyWeight_*currentColorBlend_<1e-12;
            if(inactive){
                if(!frequencySleeping_){
                    frequencyL_.prepare(sampleRate_);frequencyR_.prepare(sampleRate_);
                    frequencySleeping_=true;frequencyWake_=0.;
                }
            }else{
                frequencySleeping_=false;
                frequencyWake_=controlCoeff_*frequencyWake_+(1.-controlCoeff_);
                if(1.-frequencyWake_<1e-12)frequencyWake_=1.;
                const double residualL=frequencyL_.process(dryL);
                const double residualR=stereo?frequencyR_.process(dryR):residualL;
                const double residualGain=frequencyWeight_*currentColorBlend_*currentGain_*residualNormalisation_*frequencyWake_;
                wetL+=residualL*residualGain;
                wetR+=residualR*residualGain;
            }""")
replace("    double frequencyWeight_=0.;","""    double frequencyWeight_=0.,frequencyWake_=1.,residualNormalisation_=1.;
    bool frequencySleeping_=false;""")
# Reset the experimental state on mono/stereo topology changes by retaining
# both warm states whenever active; a separate optimisation can address mono.
s=s.replace("const double residualR=stereo?frequencyR_.process(dryR):residualL;","const double residualR=frequencyR_.process(dryR);")
s=s.replace("wetR+=residualR*residualGain;","wetR+=(stereo?residualR:residualL)*residualGain;")
out.write_text(s)
