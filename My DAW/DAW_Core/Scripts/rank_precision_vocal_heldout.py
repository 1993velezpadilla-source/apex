"""Frozen promotion gate: compare two Windows vocal-heldout evidence directories."""
import argparse, pathlib, json, hashlib
import numpy as np
import soundfile as sf
p=argparse.ArgumentParser(); p.add_argument("native",type=pathlib.Path); p.add_argument("reference",type=pathlib.Path); p.add_argument("report",type=pathlib.Path); a=p.parse_args()
m=json.loads((a.native/"manifest.json").read_text(encoding="utf-8-sig"))
assert m==json.loads((a.reference/"manifest.json").read_text(encoding="utf-8-sig"))
assert len(m)==8 and len({v["source"] for v in m})==8
def read(path):
    x,s=sf.read(path,dtype="float32",always_2d=True)
    assert s==48000 and x.shape[1]==2 and np.isfinite(x).all(),str(path)
    return x
def env(x,w):
    v=x[:len(x)//w*w].astype("float64").reshape(-1,w,2)
    return 20*np.log10(np.maximum(1e-12,np.sqrt(np.mean(v*v,axis=1))))
rows=[]
for v in m:
    n=v["name"]; dry=read(a.native/(n+"-dry.wav"))
    assert np.array_equal(dry,read(a.reference/(n+"-dry.wav")))
    assert hashlib.sha256(np.ascontiguousarray(dry,dtype="<f4").tobytes()).hexdigest()==v["pcm_sha256"]
    for i in range(3):
        stem=n+f"-p{i}"
        ys=[read(a.native/(stem+"-native.wav")),read(a.native/(stem+"-candidate1.wav")),read(a.reference/(stem+"-reference.wav"))]
        assert all(y.shape==dry.shape for y in ys)
        r=dict(source=n,setting=i)
        for ms,w in [(5,240),(20,960)]:
            mask=env(dry,w)>=-45
            assert mask.any()
            ref=env(ys[2],w)[mask]
            for label,y in zip(("legacy","candidate"),ys):
                err=env(y,w)[mask]-ref
                r[f"{label}_{ms}"]=float(np.mean(np.abs(err)))
                r[f"{label}_bias_{ms}"]=float(np.mean(err))
                r[f"{label}_p95_{ms}"]=float(np.percentile(np.abs(err),95))
        r["new_clip"]=bool(np.sum(np.abs(ys[1])>1)>np.sum(np.abs(ys[0])>1))
        r["silence_peak"]=float(np.max(np.abs(ys[1][:48000])))
        rows.append(r)
assert len(rows)==24
def mean(k,rs=rows): return float(np.mean([r[k] for r in rs]))
legacy=mean("legacy_20"); candidate=mean("candidate_20")
guards={"20ms_improvement_at_least_25pct":candidate<=legacy*.75,"5ms_improvement_at_least_20pct":mean("candidate_5")<=mean("legacy_5")*.8,"every_voice_no_regression":all(mean("candidate_20",[r for r in rows if r["source"]==v["name"]])<=mean("legacy_20",[r for r in rows if r["source"]==v["name"]])+.1 for v in m),"every_setting_no_regression":all(mean("candidate_20",[r for r in rows if r["setting"]==i])<=mean("legacy_20",[r for r in rows if r["setting"]==i])+.1 for i in range(3)),"no_new_clipping":not any(r["new_clip"] for r in rows),"initial_silence":all(r["silence_peak"]<=1e-6 for r in rows)}
report=dict(legacy_mae_20=legacy,candidate_mae_20=candidate,improvement_pct=100*(1-candidate/legacy),legacy_mae_5=mean("legacy_5"),candidate_mae_5=mean("candidate_5"),guards=guards,pass_gate=all(guards.values()),rows=rows)
a.report.write_text(json.dumps(report,indent=2),encoding="utf-8")
print(json.dumps(report,indent=2))
raise SystemExit(0 if report["pass_gate"] else 1)
