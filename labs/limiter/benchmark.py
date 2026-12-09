import argparse, json, time
from pathlib import Path
import numpy as np
import soundfile as sf
from pedalboard import load_plugin
from scipy.signal import resample_poly
import pyloudnorm as pyln

p=argparse.ArgumentParser()
p.add_argument("native")
p.add_argument("--reference")
p.add_argument("--out",default="limiter-evidence")
a=p.parse_args()
out=Path(a.out); out.mkdir(exist_ok=True)
report={}
def db(x): return float(20*np.log10(max(float(x),1e-12)))
for label,path in [("apex",a.native),("pro_l2",a.reference)]:
    if not path: continue
    plugin=load_plugin(path,initialization_timeout=30)
    info={"name":plugin.name,"parameters":{k:str(v) for k,v in plugin.parameters.items()},"cases":[]}
    report[label]=info
    for sr in (44100,48000):
        t=np.arange(sr*4)/sr
        tone=np.sin(2*np.pi*1000*t)
        signals={"sine":np.stack([tone,tone]),"transients":np.stack([tone*(.1+.9*(t%0.5<.025)),tone*.5]),"silence":np.zeros((2,len(t)))}
        for block in (128,512):
            for name,x in signals.items():
                x=(x*1.4).astype(np.float32)
                start=time.perf_counter()
                y=plugin(x,sr,buffer_size=block,reset=True)
                elapsed=time.perf_counter()-start
                assert y.shape==x.shape and np.isfinite(y).all()
                peak=db(np.max(np.abs(y)))
                tp=db(np.max(np.abs(resample_poly(y,4,1,axis=1))))
                lufs=float(pyln.Meter(sr).integrated_loudness(y.T)) if np.any(y) else None
                if lufs is not None and not np.isfinite(lufs): lufs=None
                info["cases"].append(dict(sr=sr,block=block,signal=name,peak_dbfs=peak,estimated_true_peak_dbtp=tp,lufs=lufs,offline_seconds=elapsed,input_peak_dbfs=db(np.max(np.abs(x)))))
                sf.write(out/f"{label}_{sr}_{block}_{name}.wav",y.T,sr,subtype="FLOAT")
    (out/"baseline.json").write_text(json.dumps(report,indent=2,allow_nan=False))
