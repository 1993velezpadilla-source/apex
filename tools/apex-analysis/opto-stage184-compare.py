import csv,json
from pathlib import Path
import numpy as np
def key(r):return (int(r['sampleRate']),r['mode'],float(r['peakReductionNormalized']),int(r['frequencyHz']))
ref={key(r):float(r['fundamentalGainDb']) for r in csv.DictReader(open('research/la2a-silver/evidence/stage182-final/silver-campaign.csv')) if r['kind']=='frequency'}
groups={}
for r in csv.DictReader(open('stage184-native.csv')):
 k=(int(r['rate']),r['mode'],float(r['pr']),int(r['hz']))
 groups.setdefault(k[:3],[]).append((k[3],ref[k],float(r['old']),float(r['new'])))
assert len(groups)==12 and all(len(v)==23 for v in groups.values())
out=[]
for k,v in sorted(groups.items()):
 a=np.array(v); a[:,1:]-=a[a[:,0]==1000,1:][0]
 e=a[:,2:]-a[:,1:2]
 out.append(dict(rate=k[0],mode=k[1],pr=k[2],rmse=np.sqrt(np.mean(e**2,axis=0)).tolist(),max=np.max(np.abs(e),axis=0).tolist()))
gate=all(r['rmse'][1]<=r['rmse'][0]+.01 and r['max'][1]<=r['max'][0]+.05 for r in out)
result=dict(groups=out,candidate_gate=gate,comparisons=276)
Path('stage184-metrics.json').write_text(json.dumps(result,indent=2))
print(json.dumps(result,indent=2))
