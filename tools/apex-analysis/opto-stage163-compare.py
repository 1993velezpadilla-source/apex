"""Diagnostic gain-conditioned saturation; fixed policy across recordings, no production changes."""
import io,zipfile,hashlib,sys,tempfile,pathlib,subprocess,json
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
def shape(x,knee,soft):
 if knee==0:return x
 a=np.abs(x);return np.where(a<=knee,x,np.sign(x)*(knee+soft*np.tanh(np.maximum(a-knee,0)/soft)))
configs=[('01_voix_dry.flac','06_voix_silver.flac',-3,25,8),('01_voix_dry.flac','10_voix_r37_silver.flac',-6,30,10),('01_voix_dry.flac','15_voix_10_silver.flac',0,50,22),('26_mix_dry.flac','31_mix_silver.flac',-3,25,6)]
grid=[(0,0)]+[(lo,hi) for lo in [10.,12.,14.,16.] for hi in [18.,20.,22.] if hi>lo]
rows=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for dry,ref,inp,pr,gain in configs:
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
  target,ft=sf.read(io.BytesIO(z.read(ref)),always_2d=True);assert ft==fs and target.shape==x.shape
  sf.write(root/'dry.wav',x*10**(inp/20),fs,subtype='FLOAT')
  subprocess.run([exe,str(root/'dry.wav'),str(root/'out'),str(pr),str(gain)],check=True)
  y,fy=sf.read(root/'out'/'full.wav',always_2d=True);assert fy==fs and y.shape==target.shape and np.isfinite(y).all()
  cuts=[slice(i*len(x)//4,(i+1)*len(x)//4) for i in range(4)]
  tm=[stats(target[s],fs) for s in cuts]
  for lo,hi in grid:
   u=0. if hi==0 else float(np.clip((gain-lo)/(hi-lo),0,1))
   blend=u*u*(3-2*u)
   v=y+blend*(shape(y,.65,.15)-y);assert np.isfinite(v).all()
   # Fit scalar gain only on first quarter, and freeze for all remaining quarters.
   offset=tm[0][7]-stats(v[cuts[0]],fs)[7]
   vm=v*10**(offset/20)
   errors=[stats(vm[s],fs)-t for s,t in zip(cuts,tm)]
   scores=[float(np.sqrt(np.mean(e**2))) for e in errors]
   rows.append(dict(reference=ref,lo=lo,hi=hi,blend=blend,train=scores[0],validation=float(np.mean(scores[1:])),segments=scores,offset_db=float(offset),mono_peak_dbfs=db(np.max(vm.mean(axis=1)**2)),target_mono_peak_dbfs=db(np.max(target.mean(axis=1)**2)),stereo_peak_dbfs=db(np.max(vm*vm)),target_stereo_peak_dbfs=db(np.max(target*target)),crest_error=float(stats(vm,fs)[8]-stats(target,fs)[8]),air_errors=[float(e[6]) for e in errors]))
assert len(rows)==52
chosen=min((r for r in rows if r['reference']==configs[2][1]),key=lambda r:(r['train'],r['blend'],r['lo'],r['hi']))
summary=[]
for _,ref,*_ in configs:
 base=next(r for r in rows if r['reference']==ref and r['hi']==0)
 cand=next(r for r in rows if r['reference']==ref and r['lo']==chosen['lo'] and r['hi']==chosen['hi'])
 summary.append(dict(reference=ref,baseline=base,candidate=cand,validation_delta=cand['validation']-base['validation']))
gate=chosen['hi']>0 and summary[2]['validation_delta']<=-.15 and all(r['validation_delta']<=.05 for r in summary)
report=dict(chosen_lo=chosen['lo'],chosen_hi=chosen['hi'],candidate_gate=bool(gate),summary=summary,rows=rows)
pathlib.Path('stage163-metrics.json').write_text(json.dumps(report,indent=2))
print(json.dumps({k:v for k,v in report.items() if k!='rows'}))
print('PASS 52 diagnostic comparisons; candidate gate',gate)
