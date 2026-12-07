"""Generate two diagnostic-only output-stage ablations from Stage 157."""
from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
source=out/'stage157-generated.h'
subprocess.run([sys.executable,str(Path(__file__).with_name('opto-stage157-generate.py')),str(source)],check=True)
s=source.read_text()
def change(s,a,b):
 if s.count(a)!=1:raise RuntimeError('Anchor changed: '+a)
 return s.replace(a,b)
for name,full in [('Stage161NoClip',False),('Stage161NoOutputColor',True)]:
 v=change(s,'class Stage157OptoCandidate final','class '+name+' final')
 v=change(v,'const double shapedL = outputColorStage (wetL) * makeup;','const double shapedL = wetL'+(';' if full else ' * makeup;'))
 v=change(v,'const double shapedR = stereo ? outputColorStage (wetR) * makeup : shapedL;','const double shapedR = stereo ? wetR'+(' : shapedL;' if full else ' * makeup : shapedL;'))
 if full:v=change(v,'const double makeup = 1.0 + 0.30','[[maybe_unused]] const double makeup = 1.0 + 0.30')
 (out/(name+'.h')).write_text(v)
