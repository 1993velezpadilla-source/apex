"""Evaluate frozen adaptive Clean timing against legacy and certified Refined.
Run on Windows-rendered CSV evidence; no plugin execution.
Usage: python rank_precision_adaptive.py native.csv reference.csv report.json
"""
import argparse
import csv
import itertools
import json
import math
import statistics
from pathlib import Path

ATTACKS=(.1,3.,7.,20.,100.)
FREQUENCIES=(523.,1801.)
WINDOWS=((.7,.9),(1.,1.01),(1.01,1.03),(1.03,1.08),(1.7,1.9),(2.7,2.9),(3.05,3.15),(3.7,3.9))
KEY=("rate","frequency_hz","attack_ms","channel","window_start_s","window_end_s")
EXPECTED={(48000.,hz,a,float(ch),lo,hi) for hz,a,ch,(lo,hi) in itertools.product(FREQUENCIES,ATTACKS,(0,1),WINDOWS)}
PHASES=("quiet","attack","hold","release","recovery")

def phase(k):
    t=k[4]
    return "quiet" if t<1 else "attack" if t<1.1 else "hold" if t<3 else "release" if t<3.2 else "recovery"

def load(path, native):
    result={}
    with open(path,newline="",encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            profile=row["profile"] if native else "reference"
            k=tuple(float(row[name]) for name in KEY)
            g=float(row["gain_db"])
            if not all(map(math.isfinite,(*k,g))): raise ValueError("Nonfinite row")
            if not native:
                for name,target,tol in (("threshold",-18,.06),("attack",k[2],max(.06,k[2]*.005)),("release",200,1.)):
                    observed=float(row["observed_"+name])
                    if not math.isfinite(observed) or abs(observed-target)>tol: raise ValueError("Readback "+name)
                if row["observed_ratio"]!="4.00:1": raise ValueError("Ratio readback")
            group=result.setdefault(profile,{})
            if k in group: raise ValueError("Duplicate row")
            group[k]=g
    if set(result)!=({"legacy","refined","adaptive"} if native else {"reference"}):
        raise ValueError("Unexpected profiles")
    if any(set(v)!=EXPECTED for v in result.values()): raise ValueError("Incomplete matrix")
    return result

def measure(values, reference, keys):
    error={k:values[k]-reference[k] for k in keys}
    phases={p:statistics.mean(abs(e) for k,e in error.items() if phase(k)==p) for p in PHASES}
    return {"rows":len(keys),"mae_db":statistics.mean(map(abs,error.values())),
            "rmse_db":math.sqrt(statistics.mean(e*e for e in error.values())),
            "max_abs_db":max(map(abs,error.values())),
            "phase_mae_db":phases,"balanced_mae_db":statistics.mean(phases.values())}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for a in ("native","reference","report"): parser.add_argument(a,type=Path)
    a=parser.parse_args()
    n=load(a.native,True); r=load(a.reference,False)["reference"]
    keys=sorted(EXPECTED)
    totals={p:measure(v,r,keys) for p,v in n.items()}
    fixed,adaptive=totals["refined"],totals["adaptive"]
    checks={"balanced_improves_refined_5pct":adaptive["balanced_mae_db"]<=fixed["balanced_mae_db"]*.95,
            "max_error_guard":adaptive["max_abs_db"]<=fixed["max_abs_db"]+.25}
    for p in PHASES:
        checks[p+"_guard"]=adaptive["phase_mae_db"][p]<=fixed["phase_mae_db"][p]+(.10 if p in ("quiet","recovery") else .25)
    strata=[]
    for idx,name,values in ((1,"frequency_hz",FREQUENCIES),(2,"attack_ms",ATTACKS)):
        for value in values:
            subset=[k for k in keys if k[idx]==value]
            scores={p:measure(v,r,subset) for p,v in n.items()}
            guard=scores["adaptive"]["balanced_mae_db"]<=scores["refined"]["balanced_mae_db"]+.25
            strata.append({"dimension":name,"value":value,"scores":scores,"guard_pass":guard})
    checks["all_strata_guard"]=all(s["guard_pass"] for s in strata)
    result={"scope":"independent nominal attack sweep at 48 kHz; ratio 4; release 200; threshold -18",
            "candidate":"frozen log-log adaptive attack curve; release x0.5; threshold unchanged",
            "baseline_for_promotion":"certified Refined, not legacy","totals":totals,"strata":strata,"checks":checks,
            "screen_pass":all(checks.values()),"production_approval":False,
            "remaining":["independent musical renders","automation","parameter boundary and state recall","other styles"]}
    a.report.write_text(json.dumps(result,indent=2,allow_nan=False),encoding="utf-8")
    print(json.dumps({"totals":totals,"checks":checks,"screen_pass":result["screen_pass"]},indent=2))
if __name__=="__main__": main()
