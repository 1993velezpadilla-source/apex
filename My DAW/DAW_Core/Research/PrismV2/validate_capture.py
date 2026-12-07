"""Validate REA-generated evidence; no plugin emulation."""
import sys, json, zipfile, io, re
import numpy as np
from scipy.io import wavfile
def read(z,name):
    sr,x=wavfile.read(io.BytesIO(z.read(name)))
    assert x.ndim==2 and x.shape[1]==2
    if np.issubdtype(x.dtype,np.integer):
        x=x.astype(np.float64)/(2**(x.dtype.itemsize*8-1))
    assert np.isfinite(x).all()
    return sr,x
rows=[]
with zipfile.ZipFile(sys.argv[1]) as z:
    for name in sorted(z.namelist()):
        if not name.endswith('.wav') or name.startswith('input-'): continue
        sr,y=read(z,name)
        _,x=read(z,f'input-{sr}.wav')
        assert x.shape==y.shape
        assert np.max(np.abs(y))>0
        X=np.fft.rfft(x,axis=0)
        Y=np.fft.rfft(y,axis=0)
        assert np.min(np.abs(X))>1e-9
        H=Y/X
        f=np.fft.rfftfreq(len(x),1/sr)
        points=np.geomspace(20,20000,257)
        log=z.read(name[:-4]+'.txt').decode('utf-8-sig')
        m=re.search(r'PASS sample_rate=.*?latency=(\d+)',log)
        assert m, name
        rows.append(dict(file=name,sample_rate=sr,latency=int(m[1]),frequency=points.tolist(),magnitude_db=np.interp(points,f,20*np.log10(np.maximum(np.abs(H[:,0]),1e-15))).tolist(),phase_rad=np.interp(points,f,np.unwrap(np.angle(H[:,0]))).tolist(),channel_delta=float(np.max(np.abs(y[:,0]-y[:,1])))))
assert rows
with open(sys.argv[2],'w') as f: json.dump(rows,f,indent=2)
print('Validated',len(rows),'captures')
