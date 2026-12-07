import zipfile,io,sys,hashlib,json
import numpy as np
from scipy.io import wavfile
from scipy.signal import freqz
path=sys.argv[1]
assert hashlib.sha256(open(path,'rb').read()).hexdigest()=='f73e90c4ea036b42e71cc0501a4b80b3b69eef918fc900dc9a61435b1de43588'
f=np.geomspace(20,20000,257); w=2*np.pi*f/48000
rows=[]
with zipfile.ZipFile(path) as z:
 for n in sorted(z.namelist()):
  if not(n.startswith('bell-') and n.endswith('.wav')):continue
  sr,y=wavfile.read(io.BytesIO(z.read(n)))
  assert sr==48000
  h=y[12000:,0].astype(float)*4
  H=np.fft.rfft(h,96000); grid=np.fft.rfftfreq(96000,1/48000)
  target=np.interp(f,grid,H.real)+1j*np.interp(f,grid,H.imag)
  v=h[:8192]
  X=np.column_stack([np.r_[np.zeros(j),v[:-j]] for j in (1,2)])
  a=np.r_[1,np.linalg.lstsq(X[3:],-v[3:],rcond=1e-12)[0]]
  b=np.convolve(v,a)[:3]
  _,p=freqz(b,a,worN=w)
  err=float(max(abs(20*np.log10(abs(p/target)))))
  phase=float(max(abs(np.angle(p/target))))
  radius=float(max(abs(np.roots(a))))
  rows.append(dict(file=n,b=b.tolist(),a=a.tolist(),max_db=err,max_phase_rad=phase,pole_radius=radius))
  assert radius<1 and err<.1
assert len(rows)==18
with open(sys.argv[2],'w') as out:json.dump(rows,out,indent=2)
print('PASS fitted capture points only',len(rows),max(r['max_db'] for r in rows))
