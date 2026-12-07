import csv,json,math
from pathlib import Path
def key(r):return (r['kind'],r['mode'],float(r['peakReductionNormalized']),float(r['inputDbfs']))
refs={key(r):r for r in csv.DictReader(open('research/la2a-silver/evidence/stage182-final/silver-campaign.csv')) if r['kind'] in ('input-level','peak-reduction')}
rows=[]
for r in csv.DictReader(open('stage187-native.csv')):
 k=(r['kind'],r['mode'],float(r['pr']),float(r['level']))
 s=refs[k]
 target=[float(s[x]) for x in ('fundamentalGainDb','h2Dbc','h3Dbc')]
 actual=[float(r[x]) for x in ('h1','h2','h3')]
 # Express H2 magnitude discrepancy in absolute output dBFS-derived linear amplitude,
 # not only relative dBc near deep cancellation/nulls.
 amp=lambda h1,h2:10**((k[3]+h1+h2)/20)
 rows.append(dict(kind=k[0],mode=k[1],pr=k[2],level=k[3],silver=target,apex=actual,
                  error=[a-b for a,b in zip(actual,target)],
                  h2_magnitude_error=abs(amp(*actual[:2])-amp(*target[:2])),
                  evenH2=float(r['evenH2']),oddH2=float(r['oddH2']),
                  evenRms=float(r['evenRms']),oddRms=float(r['oddRms'])))
assert len(rows)==44 and len(refs)==44
assert all(math.isfinite(r['h2_magnitude_error']) for r in rows)
top=sorted(rows,key=lambda r:r['h2_magnitude_error'],reverse=True)[:8]
out=dict(comparisons=len(rows),scope='native polarity decomposition; Silver only magnitude evidence; no phase or topology inference',largest_absolute_h2_errors=top,rows=rows)
Path('stage187-metrics.json').write_text(json.dumps(out,indent=2))
print(json.dumps({k:v for k,v in out.items() if k!='rows'},indent=2))
