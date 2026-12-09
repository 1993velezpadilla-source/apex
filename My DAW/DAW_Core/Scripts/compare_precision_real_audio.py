"""Compare measured Windows WAVs, never execute a plugin.
Usage: python compare_precision_real_audio.py NATIVE_REAL_DIR REFERENCE_REAL_DIR REPORT_JSON
Requires numpy==2.3.5 soundfile==0.13.1.
A close RMS envelope is not proof of perceptual equivalence or superiority.
"""
import argparse
import hashlib
import json
from pathlib import Path
import numpy as np
import soundfile as sf

RATE=48000
NAMES=("vocal","djembe","bongo")
PROFILES=("baseline","timing","offset")
FLOOR=1e-12

def db(x):
    return 20*np.log10(np.maximum(x,FLOOR))

def rms(x):
    return float(np.sqrt(np.mean(np.square(x,dtype=np.float64))))

def read(path):
    x,rate=sf.read(path,dtype="float32",always_2d=True)
    if rate!=RATE or x.shape[1]!=2 or len(x)<=2*RATE or not np.isfinite(x).all():
        raise ValueError("Invalid WAV: "+str(path))
    return x

def digest(x):
    return hashlib.sha256(np.ascontiguousarray(x,dtype="<f4").tobytes()).hexdigest()

def manifest(root):
    rows=json.loads((root/"manifest.json").read_text(encoding="utf-8"))
    result={r["name"]:r for r in rows}
    if len(rows)!=len(NAMES) or set(result)!=set(NAMES):
        raise ValueError("Missing or duplicate fixtures")
    return result

def window_gain(dry,wet,ref,ms):
    n=round(RATE*ms/1000)
    count=len(dry)//n
    # Analyze both channels separately, using identical nonoverlapping windows.
    def levels(x):
        return np.sqrt(np.mean(np.square(x[:count*n].reshape(count,n,2),dtype=np.float64),axis=1))
    d,w,r=map(levels,(dry,wet,ref))
    active=d>=10**(-45/20)
    if not active.any(): raise ValueError("No active windows")
    e=(db(w)-db(r))[active]  # identical dry denominator cancels
    return {"window_ms":ms,"active_channel_windows":int(active.sum()),
            "mae_db":float(np.mean(np.abs(e))),
            "rmse_db":float(np.sqrt(np.mean(e*e))),
            "p95_abs_db":float(np.percentile(np.abs(e),95)),
            "max_abs_db":float(np.max(np.abs(e))),
            "mean_signed_db":float(np.mean(e))}

def metrics(dry,wet,ref):
    if dry.shape!=wet.shape or dry.shape!=ref.shape: raise ValueError("Frame/channel mismatch")
    delta=wet.astype(np.float64)-ref.astype(np.float64)
    return {"envelope_20ms":window_gain(dry,wet,ref,20),
            "envelope_5ms":window_gain(dry,wet,ref,5),
            "output_peak_dbfs":float(db(np.max(np.abs(wet)))),
            "output_rms_dbfs":float(db(rms(wet))),
            "reference_rms_dbfs":float(db(rms(ref))),
            "rms_delta_relative_to_reference_db":float(db(rms(delta)/max(FLOOR,rms(ref)))),
            "samples_over_full_scale":int(np.count_nonzero(np.abs(wet)>1)),
            "leading_silence_peak":float(np.max(np.abs(wet[:RATE//2]))),
            "trailing_silence_peak":float(np.max(np.abs(wet[-RATE//2:])))}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ("native","reference","report"): p.add_argument(name,type=Path)
    a=p.parse_args()
    nm,rm=manifest(a.native),manifest(a.reference)
    results={}
    for name in NAMES:
        dry=read(a.native/(name+"-dry.wav"))
        rdry=read(a.reference/(name+"-dry.wav"))
        if nm[name]!=rm[name]: raise ValueError("Fixture manifests differ: "+name)
        if not np.array_equal(dry,rdry): raise ValueError("Dry PCM mismatch: "+name)
        if digest(dry)!=nm[name]["pcm_sha256"]: raise ValueError("Fixture SHA256 mismatch: "+name)
        ref=read(a.reference/(name+"-reference.wav"))
        if ref.shape!=dry.shape or rms(ref)<1e-6: raise ValueError("Invalid reference output")
        scores={}
        for profile in PROFILES:
            wet=read(a.native/(name+"-"+profile+".wav"))
            if rms(wet)<1e-6: raise ValueError("Silent native output")
            scores[profile]=metrics(dry,wet,ref)
        results[name]={"frames":len(dry),"dry_pcm_sha256":digest(dry),"metrics":scores}
    # Equal weight per source, so longer files cannot dominate the ranking.
    totals={}
    for profile in PROFILES:
        totals[profile]={f"mean_source_mae_{ms}ms_db":float(np.mean([
            results[name]["metrics"][profile][f"envelope_{ms}ms"]["mae_db"] for name in NAMES]))
            for ms in (5,20)}
    for profile in ("timing","offset"):
        checks={}
        for name in NAMES:
            b=results[name]["metrics"]["baseline"]
            c=results[name]["metrics"][profile]
            checks[name]={"envelope_20ms_guard":c["envelope_20ms"]["mae_db"]<=b["envelope_20ms"]["mae_db"]+.25,
                          "envelope_5ms_guard":c["envelope_5ms"]["mae_db"]<=b["envelope_5ms"]["mae_db"]+.25,
                          "no_new_overload":c["samples_over_full_scale"]<=b["samples_over_full_scale"],
                          "silent_padding_guard":max(c["leading_silence_peak"],c["trailing_silence_peak"])<=1e-6}
        base=totals["baseline"]["mean_source_mae_20ms_db"]
        candidate=totals[profile]["mean_source_mae_20ms_db"]
        totals[profile].update({"mean_20ms_improvement_pct":100*(1-candidate/max(FLOOR,base)),
                                "source_checks":checks,
                                "research_screen_pass":candidate<=.85*base and all(all(c.values()) for c in checks.values())})
    report={"scope":"three real CC0 fixtures; objective envelope comparison only",
            "dry_pcm_exact_all_sources":True,"results":results,"summary":totals,
            "blind_listening_required":True,"production_approval":False}
    a.report.write_text(json.dumps(report,indent=2,allow_nan=False),encoding="utf-8")
    print(json.dumps(totals,indent=2,allow_nan=False))
if __name__=="__main__":
    main()
