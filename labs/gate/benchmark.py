import pathlib,json,time,sys
import numpy as np
import soundfile as sf
from pedalboard import load_plugin
out=pathlib.Path("gate-results");out.mkdir(exist_ok=True)
path=pathlib.Path(sys.argv[1]) if len(sys.argv)>1 else next(pathlib.Path("build-gate").glob("**/Release/VST3/*.vst3"))
try: p=load_plugin(str(path.resolve()),initialization_timeout=30)
except ImportError: p=load_plugin(str(next(path.glob("Contents/x86_64-win/*.vst3")).resolve()),initialization_timeout=30)
label="reference" if len(sys.argv)>1 else "APEX"
if label=="reference":
 for k,v in dict(threshold=-40,range=80,hold=50,release=100,high_pass_frequency=20,low_pass_frequency=20000).items(): setattr(p,k,v)
 p.parameters["attack"].raw_value=0.177828
 assert "1.000 ms" in str(p.parameters["attack"]),str(p.parameters["attack"])
else:
 p.hysteresis_db=0
params={k:str(v) for k,v in p.parameters.items()}
print(label,params,flush=True)
rows=[]
transients=[]
for sr in (44100,48000):
 for block in (128,512):
  for level in (-70,-55,-45,-35,-20,-6):
   x=np.zeros((2,sr*3),np.float32)
   x[:,sr:2*sr]=10**(level/20)*np.sin(2*np.pi*1000*np.arange(sr)/sr)
   t=time.perf_counter();y=p(x,sr,buffer_size=block,reset=True);elapsed=time.perf_counter()-t
   assert np.isfinite(y).all()
   rms=lambda a:float(np.sqrt(np.mean(a.astype(np.float64)**2)))
   gain=20*np.log10(max(rms(y[:,int(sr*1.7):2*sr]),1e-15)/max(rms(x[:,int(sr*1.7):2*sr]),1e-15))
   rows.append(dict(sr=sr,block=block,input_dbfs=level,gain_db=gain,seconds=elapsed))
   if label=="APEX":
    assert gain < -20 if level<=-55 else abs(gain)<0.5 if level>=-20 else True
   sf.write(out/f"{label}-{sr}-{block}-{level}.wav",y.T,sr,subtype="FLOAT")
for sr in (44100,48000):
 for block in (128,512):
  t=np.arange(sr*4)/sr
  envelope=np.where((t>=1)&(t<2),0.1,0.0001)
  x=np.tile((envelope*np.sin(2*np.pi*1000*t)).astype(np.float32),(2,1))
  y=p(x,sr,buffer_size=block,reset=True)
  assert np.isfinite(y).all()
  g=[]
  for start in (1.0,1.005,1.02,1.1,1.5,2.0,2.05,2.1,2.2,2.5,3.0):
   i=int(start*sr);j=i+int(.005*sr)
   g.append([start,float(20*np.log10(max(rms(y[:,i:j]),1e-15)/max(rms(x[:,i:j]),1e-15)))])
  transients.append(dict(sr=sr,block=block,gain_db=g))
  sf.write(out/f"{label}-transient-{sr}-{block}.wav",y.T,sr,subtype="FLOAT")
print("TRANSIENTS",label,transients,flush=True)
(out/f"{label}.json").write_text(json.dumps(dict(parameters=params,cases=rows,transients=transients),indent=2))
print(label,rows,flush=True)
