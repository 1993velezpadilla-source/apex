"""Experimental wet-only shelf; no production routing."""
from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1]);tmp=out.with_name("stage143-generated.h")
subprocess.run([sys.executable,str(Path(__file__).with_name("opto-stage143-generate.py")),str(tmp)],check=True)
s=tmp.read_text()
def replace(a,b):
 global s
 if s.count(a)!=1:raise RuntimeError("Anchor changed: "+a)
 s=s.replace(a,b)
replace("class Stage143OptoCandidate final","class Stage157OptoCandidate final")
replace('#include "opto-stage143-excitation.h"','#include "opto-stage143-excitation.h"\n#include "opto-stage157-air.h"')
replace("        currentMix_ = parameters_.mix;\n        currentGain_", "        airL_.prepare(sampleRate_);airR_.prepare(sampleRate_);\n        currentMix_ = parameters_.mix;\n        currentGain_")
replace("            const double effectiveMix = currentMix_ * activeMix_;","""            const double airL=airL_.process(wetL),airR=airR_.process(wetR);
            wetL+=(airL-wetL)*currentColorBlend_;
            wetR+=(airR-wetR)*currentColorBlend_;
            const double effectiveMix = currentMix_ * activeMix_;""")
replace("    double transitionWeight_=0.;","    apex::research::stage157::AirShelf airL_,airR_;\n    double transitionWeight_=0.;")
out.write_text(s)
