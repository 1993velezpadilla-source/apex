import json, pathlib, time
import numpy as np
import soundfile as sf
from pedalboard import load_plugin
out=pathlib.Path("delay-results"); out.mkdir(exist_ok=True)
path=next(pathlib.Path("build-delay").rglob("APEX Delay Lab.vst3"))
p=load_plugin(str(path.resolve()),initialization_timeout=30)
report={"name":p.name,"parameters":{k:str(v) for k,v in p.parameters.items()},"cases":[]}
(out/"parameters.json").write_text(json.dumps(report,indent=2))
for sr in (44100,48000):
 for block in (128,512):
  for kind in ("impulse","silence","tone"):
   x=np.zeros((2,sr*4),np.float32)
   if kind=="impulse": x[:,0]=0.25
   if kind=="tone": x[:,:sr]=0.25*np.sin(2*np.pi*440*np.arange(sr)/sr)
   t=time.perf_counter(); y=p(x,sr,buffer_size=block,reset=True); elapsed=time.perf_counter()-t
   assert np.isfinite(y).all()
   if kind=="silence": assert not np.any(y)
   report["cases"].append(dict(sr=sr,block=block,kind=kind,peak=float(np.max(np.abs(y))),rms=float(np.sqrt(np.mean(y*y))),seconds=elapsed,realtime=4/elapsed))
   sf.write(out/f"{sr}-{block}-{kind}.wav",y.T,sr,subtype="FLOAT")
(out/"baseline.json").write_text(json.dumps(report,indent=2))
