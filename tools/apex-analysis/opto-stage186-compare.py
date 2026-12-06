import csv,json
from pathlib import Path
ref=list(csv.DictReader(open('research/la2a-silver/evidence/stage182-final/pr025-m6-repeatability.csv')))
a=[r for r in ref if r['repeat']=='1']
b=[r for r in ref if r['repeat']=='2']
assert len(a)==len(b)==5
assert all({k:v for k,v in x.items() if k!='repeat'}=={k:v for k,v in y.items() if k!='repeat'} for x,y in zip(a,b))
refs={float(r['windowStartSeconds']):[float(r[k]) for k in ('fundamentalGainDb','h2Dbc','h3Dbc')] for r in a}
out=[]
rows=list(csv.DictReader(open('stage186-native.csv')))
assert len(rows)==10
for r in rows:
 if float(r['level'])!=-6:continue
 t=float(r['start'])
 target=refs[t]
 row=dict(start=t,silver=target,old=[float(r['oldH'+str(i)]) for i in (1,2,3)],new=[float(r['newH'+str(i)]) for i in (1,2,3)])
 row['new_error_db']=[x-y for x,y in zip(row['new'],target)]
 out.append(row)
assert len(out)==5
result=dict(windows=out,scope='time-aligned output magnitude only; overlapping windows; no topology inference or fitted correction',silver_h2_delta=out[-1]['silver'][1]-out[0]['silver'][1],candidate_h2_delta=out[-1]['new'][1]-out[0]['new'][1])
Path('stage186-metrics.json').write_text(json.dumps(result,indent=2))
print(json.dumps(result,indent=2))
