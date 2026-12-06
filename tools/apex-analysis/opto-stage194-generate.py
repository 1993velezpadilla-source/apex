from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1]);base=out.with_name('stage189-generated.h')
subprocess.run([sys.executable,str(Path(__file__).with_name('opto-stage189-generate.py')),str(base)],check=True)
s=base.read_text().replace('Stage189OptoCandidate','Stage194OptoCandidate')
old='const double biasTarget=1.-prWeight*levelWeight;'
assert s.count(old)==1
s=s.replace(old,'''// Conservative validity envelope: do not extrapolate the 14.5 dB fit into higher gain.
            const double gainWeight=1.-smooth((currentGain_-dbToGain(14.5))/(dbToGain(16.)-dbToGain(14.5)));
            const double biasTarget=1.-prWeight*levelWeight*gainWeight;''')
out.write_text(s)
