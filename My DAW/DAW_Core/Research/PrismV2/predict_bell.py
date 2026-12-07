import json,sys
import numpy as np
from scipy.interpolate import RegularGridInterpolator
from scipy.signal import freqz
train,diagnostic,out=sys.argv[1:]
def load(p):return json.load(open(p,encoding='utf-8-sig'))
def params(r):return tuple(map(float,r['file'].removesuffix('.wav').split('-')[-3:]))
rows=[r for r in load(train) if params(r)[2]>.5]
fs=sorted({params(r)[0] for r in rows}); qs=sorted({params(r)[1] for r in rows})
grid=np.empty((len(fs),len(qs),4))
for r in rows:
 f,q,g=params(r);grid[fs.index(f),qs.index(q)]=np.log(r['analog_b'][1:]+r['analog_a'][1:])
interp=RegularGridInterpolator((fs,qs),grid,bounds_error=False,fill_value=None)
def digital(t):
 l,k=t
 return np.array([1+l+k,2-2*k,1-l+k])
def predict(f,q,g,sr):
 # Frequency scaling and gain scaling are experimental hypotheses, not reference facts.
 v=np.exp(interp([[f,q]])[0]); scale=sr/48000
 v*=np.array([scale,scale**2,scale,scale**2])
 power=abs(g-.5)/.25
 mid=(np.log(v[:2])+np.log(v[2:]))/2
 diff=(np.log(v[:2])-np.log(v[2:]))/2*power
 b,a=digital(np.exp(mid+diff)),digital(np.exp(mid-diff))
 if g<.5:b,a=a,b
 return b/a[0],a/a[0]
results=[]
for r in load(diagnostic):
 f,q,g=params(r);sr=r['sr'];b,a=predict(f,q,g,sr)
 w=2*np.pi*np.geomspace(20,20000,513)/sr
 _,h=freqz(b,a,worN=w);_,ref=freqz(r['b'],r['a'],worN=w)
 radius=max(abs(np.roots(a)))
 error=max(abs(20*np.log10(abs(h/ref))))
 phase=max(abs(np.angle(h/ref)))
 results.append(dict(file=r['file'],max_db=float(error),phase_rad=float(phase),radius=float(radius),extrapolated=bool(f<fs[0] or f>fs[-1] or q<qs[0] or q>qs[-1])))
json.dump(results,open(out,'w'),indent=2)
print('Diagnostic only:',len(results),'max dB',max(r['max_db'] for r in results))
assert len(results)==32
assert all(r['radius']<1 and r['max_db']<=.1 and r['phase_rad']<=.01 for r in results), 'Predictive baseline rejected'
