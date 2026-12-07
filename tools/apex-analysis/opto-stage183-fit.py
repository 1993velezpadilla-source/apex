import csv,json
from pathlib import Path
import numpy as np
from scipy.optimize import least_squares
p=Path('research/la2a-silver/evidence/stage182-final/silver-campaign.csv')
groups={}
for r in csv.DictReader(p.open()):
    if r['kind']=='frequency' and float(r['peakReductionNormalized'])==0:
        k=(int(r['sampleRate']),r['mode'])
        groups.setdefault(k,[]).append((float(r['frequencyHz']),float(r['fundamentalGainDb'])))
assert len(groups)==6 and all(len(v)==23 for v in groups.values())
def response(f,fs,g,fc):
    A=10**(g/40); w=2*np.pi*min(fc,.4*fs)/fs
    c=np.cos(w); q=np.sin(w)*np.sqrt(2*A)
    b=np.array([A*((A+1)+(A-1)*c+q),-2*A*((A-1)+(A+1)*c),A*((A+1)+(A-1)*c-q)])
    a=np.array([(A+1)-(A-1)*c+q,2*((A-1)-(A+1)*c),(A+1)-(A-1)*c-q])
    def mag(x):
        z=np.exp(-2j*np.pi*np.asarray(x)/fs)
        return 20*np.log10(np.abs((b[0]+b[1]*z+b[2]*z*z)/(a[0]+a[1]*z+a[2]*z*z)))
    return mag(f)-mag(1000)
def errors(k,params):
    f,y=np.array(groups[k]).T
    y=y-y[f==1000][0]
    return response(f,k[0],*params)-y
# Fit only 48k Compress; other rates and modes are group-held-out.
train=(48000,'Compress')
assert train in groups
fit=least_squares(lambda x:errors(train,x),[.5,8000],bounds=([0,2000],[2,20000])).x
out={'fit':fit.tolist(),'scope':'isolated shelf versus measured total response; not full DSP validation','groups':[]}
for k in sorted(groups):
    row={'rate':k[0],'mode':k[1],'training':k==train}
    for name,params in [('baseline',[.5,8000]),('candidate',fit)]:
        e=errors(k,params)
        row[name]={'rmse':float(np.sqrt(np.mean(e**2))),'max':float(np.max(np.abs(e)))}
    out['groups'].append(row)
out['candidate_gate']=all(r['candidate']['rmse']<=r['baseline']['rmse']+.01 and r['candidate']['max']<=r['baseline']['max']+.05 for r in out['groups'] if not r['training'])
Path('stage183-metrics.json').write_text(json.dumps(out,indent=2))
print(json.dumps(out,indent=2))
