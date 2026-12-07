"""Crossed gain/input/PR audit; post-gain matching is diagnostic, not plug-in accuracy."""
import io,zipfile,hashlib,sys,tempfile,pathlib,subprocess,json,itertools
import numpy as np
import soundfile as sf
from scipy import signal
db=lambda x:float(10*np.log10(max(float(x),1e-30)))
assert hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
exe=str(pathlib.Path(sys.argv[2]).resolve())
bands=[(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]
def stats(x,fs):
 a=x.mean(axis=1);p=np.mean(a*a);f,s=signal.welch(a,fs,nperseg=4096)
 return np.array([db(s[(f>=lo)&(f<hi)].sum())-db(p) for lo,hi in bands]+[db(p),db(np.max(a*a))-db(p)])
def saturate(x,gain,lo,hi):
 if hi==0 or gain<=lo:return x
 u=float(np.clip((gain-lo)/(hi-lo),0,1));b=u*u*(3-2*u)
 a=np.abs(x);v=np.where(a<=.65,x,np.sign(x)*(.65+.15*np.tanh(np.maximum(a-.65,0)/.15)))
 return x+b*(v-x)
groups=[('01_voix_dry.flac',['06_voix_silver.flac','10_voix_r37_silver.flac','15_voix_10_silver.flac']),('26_mix_dry.flac',['31_mix_silver.flac'])]
settings=list(itertools.product([-6,-3,0],[25,50],[8,14.5,18,22]))
policies=[(0,0),(10,18),(12,20),(14,22),(16,22)]
rows=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for dry,refs in groups:
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
  cuts=[slice(i*len(x)//4,(i+1)*len(x)//4) for i in range(4)]
  targets={}
  for ref in refs:
   t,ft=sf.read(io.BytesIO(z.read(ref)),always_2d=True);assert ft==fs and t.shape==x.shape
   targets[ref]=[stats(t[s],fs) for s in cuts]
  for inp,pr,gain in settings:
   sf.write(root/'dry.wav',x*10**(inp/20),fs,subtype='FLOAT')
   subprocess.run([exe,str(root/'dry.wav'),str(root/'out'),str(pr),str(gain)],check=True)
   y,fy=sf.read(root/'out'/'full.wav',always_2d=True);assert fy==fs and y.shape==x.shape and np.isfinite(y).all()
   for lo,hi in policies:
    v=saturate(y,gain,lo,hi);assert np.isfinite(v).all()
    vm=[stats(v[s],fs) for s in cuts]
    for ref,tm in targets.items():
     # Scalar level matching changes RMS only, not normalized spectral or crest metrics.
     offset=tm[0][7]-vm[0][7]
     err=[a-b for a,b in zip(vm,tm)]
     for e in err:e[7]+=offset
     scores=[float(np.sqrt(np.mean(e*e))) for e in err]
     rows.append(dict(reference=ref,input_db=inp,pr=pr,gain_db=gain,lo=lo,hi=hi,train=scores[0],validation=float(np.mean(scores[1:])),segments=scores,offset_db=float(offset),peak_dbfs=db(np.max(v*v))))
assert len(rows)==480
summary=[]
for ref in sorted({r['reference'] for r in rows}):
 group=[r for r in rows if r['reference']==ref]
 base={(r['input_db'],r['pr'],r['gain_db']):r for r in group if r['hi']==0}
 for lo,hi in policies:
  pool=[r for r in group if r['lo']==lo and r['hi']==hi]
  selected=min(pool,key=lambda r:r['train'])
  deltas=[r['validation']-base[(r['input_db'],r['pr'],r['gain_db'])]['validation'] for r in pool]
  factory=[r for r in pool if r['pr']==25 and r['gain_db']==14.5]
  summary.append(dict(reference=ref,lo=lo,hi=hi,selected=selected,worst_same_setting_delta=max(deltas),regressions_over_005=sum(d>.05 for d in deltas),factory=[dict(input_db=r['input_db'],delta=r['validation']-base[(r['input_db'],r['pr'],r['gain_db'])]['validation']) for r in factory]))
pathlib.Path('stage164-metrics.json').write_text(json.dumps(dict(rows=rows,summary=summary),indent=2))
for row in summary:print(json.dumps(row))
print('PASS',len(rows),'diagnostic comparisons; no promotion gate')
