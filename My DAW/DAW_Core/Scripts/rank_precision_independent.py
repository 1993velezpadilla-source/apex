"""Evaluate frozen Clean calibration on independent Windows renders.
Usage: python rank_precision_independent.py native.csv reference.csv result.json
All input rows are actual measured RMS gain; no reference DSP is reproduced.
"""
import argparse
import csv
import itertools
import json
import math
import statistics
from pathlib import Path

KEY=("rate","frequency_hz","ratio","peak","channel","window_start_s","window_end_s")
WINDOWS=((.7,.9),(1,1.01),(1.01,1.03),(1.03,1.08),(1.7,1.9),(2.7,2.9),(3.05,3.15),(3.7,3.9))
EXPECTED={(float(r),float(h),float(q),p,float(c),a,b) for r,h,q,p,c,(a,b) in itertools.product((44100,48000),(317,2701),(2,8),(.45,.85),(0,1),WINDOWS)}
PHASES=("quiet","attack","hold","release","recovery")

def phase(k):
    t=k[5]
    return "quiet" if t<1 else "attack" if t<1.1 else "hold" if t<3 else "release" if t<3.2 else "recovery"

def read(path,native):
    result={}
    with open(path,newline="",encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            profile=row["profile"] if native else "reference"
            k=tuple(float(row[name]) for name in KEY)
            g=float(row["gain_db"])
            if not all(map(math.isfinite,(*k,g))):
                raise ValueError("Nonfinite row")
            if not native:
                if abs(float(row["observed_threshold"])+18)>.06: raise ValueError("Threshold readback")
                if abs(float(row["observed_attack"])-7)>.06: raise ValueError("Attack readback")
                if abs(float(row["observed_release"])-200)>1: raise ValueError("Release readback")
                if row["observed_ratio"]!=f"{k[2]:.2f}:1": raise ValueError("Ratio readback")
            group=result.setdefault(profile,{})
            if k in group: raise ValueError("Duplicate key")
            group[k]=g
    if set(result)!=({"baseline","candidate"} if native else {"reference"}): raise ValueError("Unexpected profiles")
    if any(set(g)!=EXPECTED for g in result.values()): raise ValueError("Incomplete measurement matrix")
    return result

def measure(native,reference,keys):
    errors={k:native[k]-reference[k] for k in keys}
    phases={p:statistics.mean(abs(e) for k,e in errors.items() if phase(k)==p) for p in PHASES}
    return {"rows":len(keys),"mae_db":statistics.mean(map(abs,errors.values())),
            "rmse_db":math.sqrt(statistics.mean(e*e for e in errors.values())),
            "max_abs_db":max(map(abs,errors.values())),
            "phase_mae_db":phases,"balanced_mae_db":statistics.mean(phases.values())}

def screen(b,c):
    checks={"balanced_improves_15pct":c["balanced_mae_db"]<=.85*b["balanced_mae_db"],
            "max_error_guard":c["max_abs_db"]<=b["max_abs_db"]+.25}
    for p in PHASES:
        checks[p+"_guard"]=c["phase_mae_db"][p]<=b["phase_mae_db"][p]+(.10 if p in ("quiet","recovery") else .25)
    return checks

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ("native","reference","output"): p.add_argument(arg)
    p.add_argument("--timing-only", action="store_true", help="Score the threshold-preserving candidate CSV")
    args=p.parse_args()
    n,r=read(args.native,True),read(args.reference,False)["reference"]
    b,c=measure(n["baseline"],r,sorted(EXPECTED)),measure(n["candidate"],r,sorted(EXPECTED))
    checks=screen(b,c)
    strata=[]
    for idx,name,values in [(0,"rate",(44100,48000)),(1,"frequency_hz",(317,2701)),(2,"ratio",(2,8)),(3,"peak",(.45,.85))]:
        for value in values:
            keys=sorted(k for k in EXPECTED if k[idx]==value)
            sb,sc=measure(n["baseline"],r,keys),measure(n["candidate"],r,keys)
            ok=sc["balanced_mae_db"]<=sb["balanced_mae_db"]+.25
            strata.append({"dimension":name,"value":value,"baseline":sb,"candidate":sc,"guard_pass":ok})
    checks["strata_guard"]=all(s["guard_pass"] for s in strata)
    report={"scope":"independent synthetic Clean matrix only; not production authorization",
            "frozen_profile":{"attack_scale":.5,"release_scale":.5,"threshold_offset_db":0.0 if args.timing_only else .75},
            "baseline":b,"candidate":c,"checks":checks,"strata":strata,
            "independent_screen_pass":all(checks.values()),
            "further_validation_required":["static threshold semantics and ratio unity","automation and latency","real vocal and percussion listening","all other styles regression"]}
    Path(args.output).write_text(json.dumps(report,indent=2,allow_nan=False),encoding="utf-8")
    print(json.dumps({"checks":checks,"baseline":b,"candidate":c,"independent_screen_pass":report["independent_screen_pass"]},indent=2))

if __name__=="__main__": main()
