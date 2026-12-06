import csv,json,math
from pathlib import Path
refs={(float(r['peakReductionNormalized']),float(r['inputDbfs'])):r for r in csv.DictReader(open('research/la2a-silver/evidence/stage182-final/silver-campaign.csv')) if r['kind']=='input-level'}
memory={float(r['windowStartSeconds']):r for r in csv.DictReader(open('research/la2a-silver/evidence/stage182-final/pr025-m6-repeatability.csv')) if r['repeat']=='1'}
rows=list(csv.DictReader(open('stage189-native.csv')))
assert len(rows)==60
def record(r,s):
 target=[float(s[k]) for k in ('fundamentalGainDb','h2Dbc','h3Dbc')]
 old=[float(r['oldH'+str(i)]) for i in (1,2,3)]
 new=[float(r['newH'+str(i)]) for i in (1,2,3)]
 amp=lambda x:10**((float(r['level'])+x[0]+x[1])/20)
 return dict(pr=float(r['pr']),level=float(r['level']),start=float(r['start']),silver=target,old=old,new=new,oldH2AbsError=abs(amp(old)-amp(target)),newH2AbsError=abs(amp(new)-amp(target)))
dynamic=[record(r,memory[float(r['start'])]) for r in rows if float(r['pr'])==.25 and float(r['level'])==-6]
steady=[record(r,refs[(float(r['pr']),float(r['level']))]) for r in rows if float(r['start'])==3]
assert len(dynamic)==5 and len(steady)==12
# Known-condition diagnostic gate; no independent validation of model shape.
gate=all(r['newH2AbsError']<=r['oldH2AbsError']+.0005 and all(abs(r['new'][i]-r['silver'][i])<=abs(r['old'][i]-r['silver'][i])+.1 for i in (0,2)) for r in steady)
gate=gate and all(r['newH2AbsError']<r['oldH2AbsError'] for r in dynamic)
out=dict(candidate_gate=gate,scope='heuristic model informed by known rows, not held-out qualification',dynamic=dynamic,steady=steady)
Path('stage189-metrics.json').write_text(json.dumps(out,indent=2))
print(json.dumps(out,indent=2))
