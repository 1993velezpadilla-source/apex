"""Rank measured native calibration candidates against private reference CSV.
No plugin execution, fitted coefficients, or commercial reference data included.
Usage: python rank_precision_candidates.py baseline.csv candidates.csv reference.csv report.json
"""
import argparse
import csv
import itertools
import json
import math
import statistics
from pathlib import Path

KEY = ("frequency_hz", "attack_ms", "release_ms", "channel", "window_start_s", "window_end_s")
PROFILE = ("attack_scale", "release_scale", "threshold_offset_db")
WINDOWS = ((.7,.9),(1,1.02),(1.7,1.9),(2.7,2.9),(5.7,5.9),(9.7,9.9),(10.05,10.1),(11.7,11.9))
FREQUENCIES = (100,1000,8000)
EXPECTED = {(float(h),float(a),120.,float(c),float(w[0]),float(w[1])) for h,a,c,w in itertools.product(FREQUENCIES,(1,10,50),(0,1),WINDOWS)}
PROFILES = set(itertools.product((.5,.75,1.),(.5,.75),(0.,.75)))
PHASES = ("quiet","attack","hold","release","recovery")

def phase(k):
    t=k[4]
    return "quiet" if t<1 else "attack" if t<1.1 else "hold" if t<10 else "release" if t<11 else "recovery"

def read(path, candidates=False):
    groups={}
    with open(path,newline="",encoding="utf-8-sig") as stream:
        for row in csv.DictReader(stream):
            key=tuple(float(row[k]) for k in KEY)
            profile=tuple(float(row[k]) for k in PROFILE) if candidates else ()
            gain=float(row["gain_db"])
            if not all(map(math.isfinite,(*key,*profile,gain))):
                raise ValueError("Nonfinite measurement")
            group=groups.setdefault(profile,{})
            if key in group:
                raise ValueError("Duplicate measurement key")
            group[key]=gain
    if set(groups)!=(PROFILES if candidates else {()}):
        raise ValueError("Missing or unexpected profile")
    if any(set(g)!=EXPECTED for g in groups.values()):
        raise ValueError("Incomplete or unexpected measurement keys")
    return groups if candidates else groups[()]

def metrics(native,ref,frequencies=FREQUENCIES):
    keys=sorted(k for k in EXPECTED if k[0] in frequencies)
    errors={k:native[k]-ref[k] for k in keys}
    by_phase={p:statistics.mean(abs(errors[k]) for k in keys if phase(k)==p) for p in PHASES}
    return {"rows":len(keys),"mae_db":statistics.mean(map(abs,errors.values())),
            "rmse_db":math.sqrt(statistics.mean(e*e for e in errors.values())),
            "max_abs_db":max(map(abs,errors.values())),
            "phase_mae_db":by_phase,
            "balanced_mae_db":statistics.mean(by_phase.values()),
            "frequency_mae_db":{str(h):statistics.mean(abs(e) for k,e in errors.items() if k[0]==h) for h in frequencies}}

def eligible(candidate,baseline):
    # Predeclared research screening only, not production acceptance.
    # Quiet/recovery cannot worsen by more than 0.10 dB; active phases
    # and each frequency cannot worsen by more than 0.25 dB on average.
    p,b=candidate["phase_mae_db"],baseline["phase_mae_db"]
    return (candidate["balanced_mae_db"]<=.85*baseline["balanced_mae_db"]
            and candidate["max_abs_db"]<=baseline["max_abs_db"]+.25
            and all(p[k]<=b[k]+(.10 if k in ("quiet","recovery") else .25) for k in PHASES)
            and all(v<=baseline["frequency_mae_db"][k]+.25 for k,v in candidate["frequency_mae_db"].items()))

def rank(base,candidates,ref,frequencies=FREQUENCIES):
    bm=metrics(base,ref,frequencies)
    out=[]
    for profile,g in sorted(candidates.items()):
        m=metrics(g,ref,frequencies)
        out.append({"profile":dict(zip(PROFILE,profile)),"metrics":m,"screen_pass":eligible(m,bm)})
    return bm,sorted(out,key=lambda x:(not x["screen_pass"],x["metrics"]["balanced_mae_db"],x["metrics"]["max_abs_db"],tuple(x["profile"].values())))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ("baseline","candidates","reference","output"): p.add_argument(arg)
    args=p.parse_args()
    b,c,r=read(args.baseline),read(args.candidates,True),read(args.reference)
    baseline,ranking=rank(b,c,r)
    folds=[]
    for hz in FREQUENCIES:
        train=tuple(h for h in FREQUENCIES if h!=hz)
        _,results=rank(b,c,r,train)
        winner=next((x for x in results if x["screen_pass"]),None)
        if winner is None:
            folds.append({"held_out_hz":hz,"selected":None,"screen_pass":False})
            continue
        profile=tuple(winner["profile"][k] for k in PROFILE)
        bm=metrics(b,r,(hz,))
        cm=metrics(c[profile],r,(hz,))
        folds.append({"held_out_hz":hz,"selected":winner["profile"],"baseline":bm,"candidate":cm,"screen_pass":eligible(cm,bm)})
    result={"scope":"research screening only; long-hold tones at 48 kHz/256",
            "baseline":baseline,"ranking":ranking,"leave_one_frequency_out":folds,
            "independent_validation_required":True}
    Path(args.output).write_text(json.dumps(result,indent=2,allow_nan=False),encoding="utf-8")
    print(json.dumps({"profiles":len(ranking),"eligible":sum(x["screen_pass"] for x in ranking),"best":ranking[0],"folds_passed":sum(x["screen_pass"] for x in folds)},indent=2))

if __name__=="__main__": main()
