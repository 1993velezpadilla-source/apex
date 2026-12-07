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
 # Independent matched-pole/zero candidate; not a claim about reference internals.
 hz=10*3000**f
 Q=40**(2*q-1)/np.sqrt(2)
 x=2*np.pi*hz/sr
 A=10**((g-.5)*60/40)
 a=np.poly(np.exp(np.roots([1,x/(Q*A),x*x]))).real
 b=np.poly(np.exp(np.roots([1,x*A/Q,x*x]))).real
 b*=sum(a)/sum(b)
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
