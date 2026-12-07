import csv,json
from pathlib import Path
refs={(float(r['peakReductionNormalized']),float(r['inputDbfs'])):r for r in csv.DictReader(open('research/la2a-silver/evidence/stage182-final/silver-campaign.csv')) if r['kind']=='input-level'}
rows=list(csv.DictReader(open('stage188-native.csv')))
assert len(rows)==64
groups={}
for r in rows:
 k=(r['mode'],float(r['pr']),float(r['level']))
 groups.setdefault(k,{})[r['variant']]=r
out=[]
for k,v in sorted(groups.items()):
 assert len(v)==4
 row=dict(mode=k[0],pr=k[1],level=k[2],variants={n:{m:float(r[m]) for m in ('h1','h2','h3','h4','h5','h2phase')} for n,r in v.items()})
 if k[0]=='Compress':
    s=refs[k[1:]]
    row['silver']={m:float(s[c]) for m,c in zip(('h1','h2','h3','h4','h5'),('fundamentalGainDb','h2Dbc','h3Dbc','h4Dbc','h5Dbc'))}
 out.append(row)
result=dict(native_cases=len(rows),direct_reference_groups=8,scope='bias ablation only; phase is APEX-only; no correction promoted',groups=out)
Path('stage188-metrics.json').write_text(json.dumps(result,indent=2))
print(json.dumps(result,indent=2))
