import json, pathlib, time, os
import numpy as np
import soundfile as sf
from pedalboard import load_plugin
root=pathlib.Path("reverb-results"); root.mkdir(exist_ok=True)
def measure(path, label):
    p=load_plugin(str(path.resolve()), initialization_timeout=30)
    result={"plugin":label,"parameters":{k:str(v.raw_value) for k,v in p.parameters.items()},"measurements":[]}
    if label=="APEX":
        p.parameters["mix"].raw_value=1.0; p.parameters["crypt_amount"].raw_value=1.0
    else:
        for k in p.parameters:
            if k.lower()=="mix": p.parameters[k].raw_value=1.0
    for sr in (44100,48000):
        for block in (128,512):
            p(np.zeros((2,sr),dtype=np.float32),sr,buffer_size=block,reset=True)
            x=np.zeros((2,sr*12),dtype=np.float32); x[:,sr//2]=0.5
            start=time.perf_counter(); y=p(x,sr,buffer_size=block,reset=False); elapsed=time.perf_counter()-start
            assert np.isfinite(y).all()
            tail=y[:,sr//2+int(sr*.01):]; energy=np.sum(tail.astype(np.float64)**2,axis=0)
            peak=float(np.max(np.abs(tail))); assert peak>1e-8
            edc=np.cumsum(energy[::-1])[::-1]; db=10*np.log10(np.maximum(edc,1e-30)/max(edc[0],1e-30))
            idx=np.flatnonzero((db<=-5)&(db>=-35)); rt=None
            if len(idx)>10:
                slope=np.polyfit(idx/sr,db[idx],1)[0]; rt=float(-60/slope) if slope<0 else None
            spec=np.abs(np.fft.rfft(tail,axis=1))**2; freq=np.fft.rfftfreq(tail.shape[1],1/sr)
            bands={str(f):float(10*np.log10(max(np.sum(spec[:,(freq>=f/2**.5)&(freq<f*2**.5)]),1e-30))) for f in (125,250,500,1000,2000,4000,8000)}
            corr=float(np.corrcoef(tail)[0,1])
            silence=p(np.zeros((2,sr),dtype=np.float32),sr,buffer_size=block,reset=True)
            silence_peak=float(np.max(np.abs(silence))); assert silence_peak<1e-9, "Nonzero output on reset silence"
            result["measurements"].append({"silence_peak":silence_peak,"sample_rate":sr,"block":block,"peak":peak,"rt60_t30_estimate":rt,"offline_render_ms":elapsed*1000,"realtime_factor":12/elapsed,"stereo_correlation":corr if np.isfinite(corr) else None,"band_energy_db_fft":bands,"active_sample_fraction":float(np.mean(np.max(np.abs(tail),axis=0)>peak*0.001))})
            sf.write(root/f"{label}-{sr}-{block}.wav",y.T,sr,subtype="FLOAT")
    result["headroom"]=[]
    for sr in (44100,48000):
        t=np.arange(sr*4)/sr
        rng=np.random.default_rng(42)
        envelope=(0.5+0.5*np.sin(2*np.pi*3*t))**2
        voice=sum(np.sin(2*np.pi*130*k*t)/k for k in range(1,20))*envelope
        voice+=0.035*rng.standard_normal(t.size)*envelope
        voice=voice/np.max(np.abs(voice))
        for level in (-18,-6,-1):
            x=np.tile((voice*10**(level/20)).astype(np.float32),(2,1))
            x=np.pad(x,((0,0),(0,sr*6)))
            for mix in (0.25,0.5,1.0):
                p.parameters["mix"].raw_value=mix
                p(np.zeros((2,sr),dtype=np.float32),sr,buffer_size=128,reset=True)
                y=p(x,sr,buffer_size=128,reset=False)
                assert np.isfinite(y).all()
                peak=float(np.max(np.abs(y)))
                result["headroom"].append(dict(sample_rate=sr,input_dbfs=level,mix=mix,peak_dbfs=20*np.log10(max(peak,1e-30)),over_full_scale=int(np.sum(np.abs(y)>1)),rms_dbfs=20*np.log10(max(float(np.sqrt(np.mean(y.astype(np.float64)**2))),1e-30))))
                sf.write(root/f"{label}-synthetic-voice-{sr}-{level}-{mix}.wav",y.T,sr,subtype="FLOAT")
    (root/f"{label}.json").write_text(json.dumps(result,indent=2,allow_nan=False))
    print(json.dumps(result,indent=2))
apex=next(pathlib.Path("build-reverb").glob("**/Release/VST3/*.vst3"))
print("Bundle:",apex.resolve(),flush=True)
binaries=list(apex.glob("Contents/x86_64-win/*.vst3"))
print("Binaries:",[str(x.resolve()) for x in binaries],flush=True)
try:
    measure(apex,"APEX")
except ImportError:
    if len(binaries)!=1: raise
    measure(binaries[0],"APEX")
ref=os.environ.get("VALHALLA_VST3")
if ref: measure(pathlib.Path(ref),"Valhalla")
else: print("Reference not supplied; APEX baseline only")
