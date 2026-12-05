import numpy as np
from scipy import signal
import json
a=np.loadtxt('native.csv',delimiter=',')
h=signal.firwin(193,1/8,window=('kaiser',5.))
rows=[]
for hz in [100,3000,7000,11000,15000,19000]:
 for amp in [.5,.8,1.4]:
  b=a[(a[:,0]==hz)&(a[:,1]==amp)]
  x=b[:,3]; y=b[:,4]
  up=signal.resample_poly(x,8,1,window=h)
  mag=np.abs(up)
  residual=np.sign(up)*np.where(mag>.65,.65+.15*np.tanh(np.maximum(mag-.65,0)/.15)-mag,0)
  ref=x+signal.resample_poly(residual,1,8,window=h)
  err=y[128:-128]-ref[104:-152]
  peak=float(np.max(np.abs(err)))
  assert np.isfinite(y).all() and peak<1e-12,(hz,amp,peak)
  rows.append(dict(hz=hz,amp=amp,max_pcm_error=peak,samples=len(err)))
print(json.dumps(rows))
print('PASS',sum(r['samples'] for r in rows),'independent scipy PCM comparisons')
