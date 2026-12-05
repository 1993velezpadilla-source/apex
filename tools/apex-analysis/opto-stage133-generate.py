"""Stage 133: generate an isolated test-only copy from the actual core."""
from pathlib import Path
import sys
root = Path(__file__).resolve().parents[2]
source = root / "My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h"
s = source.read_text(encoding="utf-8-sig")
def replace(a,b):
    global s
    if s.count(a) != 1:
        raise RuntimeError("Changed core anchor: "+a[:70])
    s = s.replace(a,b)
start=s.index("struct OptoParameters")
end=s.index("class ApexOptoLevelerCore",start)
s=s[:start]+s[end:]
replace("#pragma once", '#pragma once\n#include "ApexOptoLevelerCore.h"\n#include "opto-quiet-color-stage.h"')
replace("class ApexOptoLevelerCore final","class Stage133OptoCandidate final")
replace("        outputEnv_ = 0.0;", """        outputEnv_ = 0.0;
        quietL_.prepare(sampleRate_); quietR_.prepare(sampleRate_);
        quietEnvelope_=0.0; quietWeight_=0.0;
        quietRelease_=timeCoefficient(0.020);
        quietSmooth_=timeCoefficient(0.005);""")
replace("            const double appliedGain = dbToGain(-gainReductionDb_);", """            // Linked peak envelope is independent of the optical detector.
            const double quietPeak=std::max(std::abs(dryL),std::abs(dryR));
            quietEnvelope_=std::max(quietPeak,quietEnvelope_*quietRelease_);
            const double fade=std::clamp((quietEnvelope_-0.13)/0.09,0.0,1.0);
            const double prFade=std::clamp((pr-0.25)/0.25,0.0,1.0);
            const double desired=(1.0-fade*fade*(3.0-2.0*fade))*(1.0-prFade);
            quietWeight_=quietSmooth_*quietWeight_+(1.0-quietSmooth_)*desired;
            if(std::abs(quietWeight_-desired)<1e-12) quietWeight_=desired;
            const double appliedGain = dbToGain(-gainReductionDb_);""")
replace("""                const double coloredL = color(wetL, drive, colorBiasBase_);
                const double coloredR = stereo ? color(wetR, drive, colorBiasBase_) : coloredL;""","""                const double baseL=color(wetL,drive,colorBiasBase_);
                const double baseR=stereo?color(wetR,drive,colorBiasBase_):baseL;
                const double candidateL=quietL_.process(wetL);
                const double candidateR=stereo?quietR_.process(wetR):candidateL;
                const double coloredL=baseL+(candidateL-baseL)*quietWeight_;
                const double coloredR=baseR+(candidateR-baseR)*quietWeight_;""")
replace("    OptoParameters parameters_ {};","""    apex::research::QuietColorStage quietL_,quietR_;
    double quietEnvelope_=0.0,quietWeight_=0.0,quietRelease_=0.0,quietSmooth_=0.0;
    OptoParameters parameters_ {};""")
out=Path(sys.argv[1]);out.parent.mkdir(parents=True,exist_ok=True);out.write_text(s,encoding="utf-8")
