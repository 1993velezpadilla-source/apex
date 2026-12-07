"""Stage 143: align band-limited residual excitation using existing latency."""
from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1])
tmp=out.with_name("stage142-generated.h")
subprocess.run([sys.executable,str(Path(__file__).with_name("opto-stage142-generate.py")),str(tmp)],check=True)
s=tmp.read_text()
def replace(a,b):
    global s
    if s.count(a)!=1:raise RuntimeError("Anchor changed: "+a)
    s=s.replace(a,b)
replace("class Stage142OptoCandidate final","class Stage143OptoCandidate final")
replace('#include "opto-stage142-color.h"','#include "opto-stage142-color.h"\n#include "opto-stage143-excitation.h"')
replace("        transitionL_.prepare(sampleRate_);transitionR_.prepare(sampleRate_);","""        transitionL_.prepare(sampleRate_);transitionR_.prepare(sampleRate_);
        excitationL_.prepare(sampleRate_);excitationR_.prepare(sampleRate_);""")
replace("""        delayR_.fill (0.0);
        updateBallistics();""","""        delayR_.fill (0.0);
        excitationL_.prepare(sampleRate_);excitationR_.prepare(sampleRate_);
        transitionL_.prepare(sampleRate_);transitionR_.prepare(sampleRate_);
        updateBallistics();""")
replace("            const double tl=transitionL_.process(dryL),tr=transitionR_.process(dryR);","""            excitationL_.push(inL);excitationR_.push(inR);
            const bool canRun=latencySamples_>=apex::research::stage143::AlignedExcitation::half
                && transitionWeight_*currentColorBlend_>1e-12;
            const double tl=transitionL_.process(canRun?excitationL_.aligned(latencySamples_):0.);
            const double tr=transitionR_.process(canRun?excitationR_.aligned(latencySamples_):0.);""")
replace("            const double tg=transitionWeight_*currentColorBlend_*currentGain_*residualNormalisation_;","            const double tg=canRun?transitionWeight_*currentColorBlend_*currentGain_*residualNormalisation_:0.;")
replace("    double transitionWeight_=0.;","""    double transitionWeight_=0.;
    apex::research::stage143::AlignedExcitation excitationL_,excitationR_;""")
out.write_text(s)
