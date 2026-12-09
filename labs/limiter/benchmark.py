import argparse, json, time
from pathlib import Path
from urllib.request import urlretrieve
from math import gcd
import tempfile
import numpy as np
import soundfile as sf
from pedalboard import load_plugin
from scipy.signal import resample_poly
import pyloudnorm as pyln

p=argparse.ArgumentParser()
p.add_argument("native")
p.add_argument("--reference")
p.add_argument("--out",default="limiter-evidence")
p.add_argument("--matched",action="store_true")
a=p.parse_args()
out=Path(a.out); out.mkdir(parents=True,exist_ok=True)
report={}
# Speech and music examples from the librosa example-data collection.
# Download once, use identical decoded PCM for both plugins.
fixtures={}
for name,url in {
    "speech":"https://librosa.org/data/audio/5703-47212-0000.ogg",
    "music":"https://librosa.org/data/audio/Kevin_MacLeod_-_Vibe_Ace.ogg",
}.items():
    with tempfile.TemporaryDirectory() as tmp:
        file=Path(tmp)/"fixture.ogg"
        urlretrieve(url,file)
        pcm,rate=sf.read(file,always_2d=True,dtype="float32")
        pcm=pcm[:rate*12]
        assert len(pcm)>=rate*4 and np.max(np.abs(pcm))>0
        fixtures[name]=(pcm,rate)
def db(x): return float(20*np.log10(max(float(x),1e-12)))
for label,path in [("apex",a.native),("pro_l2",a.reference)]:
    if not path: continue
    plugin=load_plugin(path,initialization_timeout=30)
    if a.matched:
        settings = ({"input_gain_db":0.0,"output_ceiling_dbfs":-1.0,"lookahead_ms":5.0,"attack_ms":275.0,"release_ms":400.0,"stereo_link":75.0,"release_stereo_link":100.0,"inter_sample_peak_guard":True} if label=="apex" else {"gain":0.0,"output_level":-1.0,"lookahead":5.0,"attack":275.0,"release":400.0,"channel_link_transients":75.0,"channel_link_release":100.0,"true_peak_limiting":True})
        for key,value in settings.items():
            setattr(plugin,key,value)
            actual=getattr(plugin,key)
            if isinstance(value,bool):
                assert bool(actual)==value, (key,actual,value)
                continue
            assert abs(float(actual)-float(value)) <= (2.0 if key in ("attack","attack_ms","release","release_ms") else .1), (key,actual,value)
    info={"name":plugin.name,"parameters":{k:str(v) for k,v in plugin.parameters.items()},"cases":[]}
    report[label]=info
    for sr in (44100,48000):
        t=np.arange(sr*4)/sr
        tone=np.sin(2*np.pi*1000*t)
        signals={"sine":np.stack([tone,tone]),"transients":np.stack([tone*(.1+.9*(t%0.5<.025)),tone*.5]),"silence":np.zeros((2,len(t)))}
        for name,(pcm,rate) in fixtures.items():
            g=gcd(sr,rate)
            z=resample_poly(pcm,sr//g,rate//g,axis=0).T
            if z.shape[0]==1: z=np.repeat(z,2,axis=0)
            z=z[:2]
            signals[name]=z/np.max(np.abs(z))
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
                thdn=None
                if name=="sine":
                    z=y[0,sr:3*sr].astype(float)
                    tt=np.arange(len(z))/sr
                    basis=np.column_stack([np.sin(2*np.pi*1000*tt),np.cos(2*np.pi*1000*tt),np.ones(len(z))])
                    fit=basis@np.linalg.lstsq(basis,z,rcond=None)[0]
                    thdn=db(np.sqrt(np.mean((z-fit)**2))/max(np.sqrt(np.mean(fit**2)),1e-12))
                info["cases"].append(dict(thdn_db=thdn,sr=sr,block=block,signal=name,peak_dbfs=peak,estimated_true_peak_dbtp=tp,lufs=lufs,offline_seconds=elapsed,input_peak_dbfs=db(np.max(np.abs(x)))))
                if name in fixtures and label=="apex": sf.write(out/f"dry_{sr}_{block}_{name}.wav",x.T,sr,subtype="FLOAT")
                sf.write(out/f"{label}_{sr}_{block}_{name}.wav",y.T,sr,subtype="FLOAT")
    (out/"baseline.json").write_text(json.dumps(report,indent=2,allow_nan=False))
