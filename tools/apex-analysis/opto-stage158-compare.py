import io,zipfile,hashlib,sys,tempfile,pathlib,subprocess,json
import numpy as np
import soundfile as sf
from scipy import signal
db=lambda x:float(10*np.log10(max(float(x),1e-30)))
assert hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
exe=str(pathlib.Path(sys.argv[2]).resolve())
bands=[(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]
def metrics(x,fs):
 a=x.mean(axis=1);p=np.mean(a*a);f,s=signal.welch(a,fs,nperseg=4096)
 return np.array([db(s[(f>=lo)&(f<hi)].sum())-db(p) for lo,hi in bands]+[db(p),db(np.max(a*a))-db(p)])
def shelf(x,fs,hz,gain):
 if gain==0:return x
 A=10**(gain/40);w=2*np.pi*hz/fs;c=np.cos(w);q=np.sin(w)*np.sqrt(2*A)
 b=[A*((A+1)+(A-1)*c+q),-2*A*((A-1)+(A+1)*c),A*((A+1)+(A-1)*c-q)]
 a=[(A+1)-(A-1)*c+q,2*((A-1)-(A+1)*c),(A+1)-(A-1)*c-q]
 assert np.max(np.abs(np.roots(a)))<1
 y=signal.lfilter(b,a,x,axis=0);assert np.isfinite(y).all()
 return y
configs=[('01_voix_dry.flac','06_voix_silver.flac',-3,25,8),('01_voix_dry.flac','10_voix_r37_silver.flac',-6,30,10),('01_voix_dry.flac','15_voix_10_silver.flac',0,50,22),('26_mix_dry.flac','31_mix_silver.flac',-3,25,6)]
grid=[(8000,0),(8000,.5)]
rows=[];parity=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for dry,ref,inp,pr,gain in configs:
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
  target,ft=sf.read(io.BytesIO(z.read(ref)),always_2d=True);assert ft==fs and target.shape==x.shape
  sf.write(root/'dry.wav',x*10**(inp/20),fs,subtype='FLOAT')
  subprocess.run([exe,str(root/'dry.wav'),str(root/'out'),str(pr),str(gain)],check=True)
  y,fy=sf.read(root/'out'/'04-stage143.wav',always_2d=True);assert fy==fs and y.shape==x.shape and np.isfinite(y).all()
  native,fn=sf.read(root/'out'/'07-stage157.wav',always_2d=True)
  assert fn==fs and native.shape==y.shape and np.isfinite(native).all()
  expected=shelf(y,fs,8000,.5);delta=native-expected
  max_error=float(np.max(np.abs(delta)))
  assert max_error<2e-6, max_error
  parity.append(dict(reference=ref,max_pcm_error=max_error,rms_pcm_error=float(np.sqrt(np.mean(delta**2)))))
  cuts=[slice(i*len(y)//4,(i+1)*len(y)//4) for i in range(4)]
  tm=[metrics(target[s],fs) for s in cuts]
  for hz,g in grid:
   v=native if g else y;errors=[metrics(v[s],fs)-t for s,t in zip(cuts,tm)]
   scores=[float(np.sqrt(np.mean(e**2))) for e in errors]
   rows.append(dict(reference=ref,hz=hz,gain=g,segments=scores,train=scores[0],validation=float(np.mean(scores[1:])),air_errors=[float(e[6]) for e in errors],peak_change_db=db(np.max(v*v))-db(np.max(y*y))))
assert len(rows)==8
chosen=min((r for r in rows if r['reference']==configs[0][1]),key=lambda r:r['train'])
summary=[]
for _,ref,*_ in configs:
 base=next(r for r in rows if r['reference']==ref and r['gain']==0)
 cand=next(r for r in rows if r['reference']==ref and r['gain']==chosen['gain'] and r['hz']==chosen['hz'])
 summary.append(dict(reference=ref,baseline=base,candidate=cand,validation_delta=cand['validation']-base['validation']))
gate=chosen['gain']>0 and summary[0]['validation_delta']<=-.04999 and all(r['validation_delta']<=.05 for r in summary)
report=dict(parity=parity,chosen_hz=chosen['hz'],chosen_gain=chosen['gain'],candidate_gate=bool(gate),summary=summary,rows=rows)
pathlib.Path('stage158-metrics.json').write_text(json.dumps(report,indent=2))
print(json.dumps({k:v for k,v in report.items() if k!='rows'}))
print('PASS',len(rows),'comparisons; candidate gate',gate)
assert gate, 'native musical regression gate failed'
