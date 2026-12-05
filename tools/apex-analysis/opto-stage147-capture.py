"""Generate deterministic reference inputs; analyze authorized float32 exports."""
import argparse, hashlib, json, pathlib, wave
import numpy as np
import soundfile as sf
FS=48000
def cases():
    for mode in ("Comp","Limit"):
        for hz in (100,1000,5000):
            for level in (-40,-30,-24,-18,-15,-12,-9,-6):
                yield mode,hz,level,False
        for level in (-30,-18,-12,-6):
            yield mode,1000,level,True
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser()
    p.add_argument("folder",type=pathlib.Path)
    p.add_argument("--analyze",action="store_true")
    a=p.parse_args(); root=a.folder; root.mkdir(parents=True,exist_ok=True)
    t=np.arange(4*FS,dtype=np.float64)/FS
    rows=[]
    for mode,hz,level,dual in cases():
        name=f"{mode}_{'dual' if dual else hz}_{level}"
        src=root/"input"/(name+".wav")
        dst=root/"silver"/(name+".wav")
        amp=10**(level/20)
        x=amp*(.5*(np.sin(2*np.pi*1000*t)+np.sin(2*np.pi*1100*t)) if dual else np.sin(2*np.pi*hz*t))
        row=dict(name=name,mode=mode,hz=hz,level=level,dual=dual,peak_reduction=25,gain_db=14.5,rate=FS)
        if not a.analyze:
            src.parent.mkdir(exist_ok=True); dst.parent.mkdir(exist_ok=True)
            sf.write(src,x.astype(np.float32),FS,subtype="FLOAT")
        row["input_sha256"]=sha(src)
        if a.analyze:
            info=sf.info(dst)
            if info.subtype!="FLOAT" or info.samplerate!=FS or info.channels!=1 or info.frames!=4*FS:
                raise ValueError(f"Expected 4s mono float32 at 48kHz: {dst}")
            y,sr=sf.read(dst,dtype="float64")
            if not np.isfinite(y).all(): raise ValueError(f"Nonfinite {dst}")
            z=y[-FS:]; tt=t[:FS]
            bins=(1000,100,900) if dual else (hz,2*hz,3*hz)
            mags=[abs(2*np.mean(z*np.exp(-2j*np.pi*f*tt))) for f in bins]
            if mags[0]<1e-12: raise ValueError(f"Missing fundamental {dst}")
            db=lambda v: float(20*np.log10(max(v,1e-15)))
            row.update(output_sha256=sha(dst),gain=db(mags[0]/(amp*.5 if dual else amp)),relative_products=[db(v/mags[0]) for v in mags[1:]],bins=bins,peak=float(np.max(np.abs(y))))
        rows.append(row)
    (root/("measured.json" if a.analyze else "manifest.json")).write_text(json.dumps(rows,indent=2))
    print(f"PASS {len(rows)} {'analyzed' if a.analyze else 'generated'} cases")
if __name__=="__main__": main()
