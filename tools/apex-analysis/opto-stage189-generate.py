from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1]);base=out.with_name('stage184-generated.h')
subprocess.run([sys.executable,str(Path(__file__).with_name('opto-stage184-generate.py')),str(base)],check=True)
s=base.read_text().replace('Stage184OptoCandidate','Stage189OptoCandidate')
def replace(a,b):
 global s
 assert s.count(a)==1,a
 s=s.replace(a,b)
replace('        outputEnv_ = 0.0;','''        outputEnv_ = 0.0;
        biasWeight_=1.; biasAttack_=timeCoefficient(.20); biasRelease_=timeCoefficient(.15);''')
replace('            const double appliedGain = dbToGain(-gainReductionDb_);','''            const auto smooth=[](double x) noexcept {x=std::clamp(x,0.,1.);return x*x*(3.-2.*x);};
            const double prWeight=1.-smooth(std::abs(pr-.25)/.25);
            const double levelWeight=smooth((quietEnvelope_-.25)/.20)*(1.-.60*smooth((quietEnvelope_-.55)/.45));
            const double biasTarget=1.-prWeight*levelWeight;
            const double biasCoeff=biasTarget<biasWeight_?biasAttack_:biasRelease_;
            biasWeight_=biasCoeff*biasWeight_+(1.-biasCoeff)*biasTarget;
            const double appliedGain = dbToGain(-gainReductionDb_);''')
replace('static double outputColorStage (double input) noexcept','double outputColorStage (double input) const noexcept')
replace('constexpr double bias = 0.08;','const double bias = .08*biasWeight_;')
replace('    OptoParameters parameters_ {};','    double biasWeight_=1.,biasAttack_=0.,biasRelease_=0.;\n    OptoParameters parameters_ {};')
out.write_text(s)
