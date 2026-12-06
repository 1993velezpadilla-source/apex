import io,zipfile,hashlib,sys,tempfile,pathlib,subprocess,json
import numpy as np
import soundfile as sf
from scipy import signal
assert hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
exe=str(pathlib.Path(sys.argv[2]).resolve())
bands=[(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]
db=lambda p:float(10*np.log10(max(float(p),1e-30)))
def stats(x,fs):
 a=x.mean(axis=1);p=np.mean(a*a);f,s=signal.welch(a,fs,nperseg=4096)
 return np.array([db(s[(f>=lo)&(f<hi)].sum())-db(p) for lo,hi in bands]+[db(p),db(np.max(a*a))-db(p)])
rows=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for name,dry,wet,trim,pr,gain in [('vocal06','01_voix_dry.flac','06_voix_silver.flac',-3,25,8),('vocal10','01_voix_dry.flac','10_voix_r37_silver.flac',-6,30,10),('vocal15','01_voix_dry.flac','15_voix_10_silver.flac',0,50,22),('mix31','26_mix_dry.flac','31_mix_silver.flac',-3,25,6)]:
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
  target,ft=sf.read(io.BytesIO(z.read(wet)),always_2d=True);assert fs==ft and x.shape==target.shape
  sf.write(root/'dry.wav',x*10**(trim/20),fs,subtype='FLOAT')
  subprocess.run([exe,str(root/'dry.wav'),str(root/name),str(pr),str(gain)],check=True)
  cuts=[slice(i*len(x)//4,(i+1)*len(x)//4) for i in range(4)]
  tm=[stats(target[s],fs) for s in cuts]
  for model in ('stage157','stage180','stage184','stage189','stage192'):
   v,fv=sf.read(root/name/(model+'.wav'),always_2d=True)
   assert fv==fs and v.shape==x.shape and np.isfinite(v).all()
   vm=[stats(v[s],fs) for s in cuts]
   offset=tm[0][7]-vm[0][7]
   err=[a-b for a,b in zip(vm,tm)]
   for e in err:e[7]+=offset
   scores=[float(np.sqrt(np.mean(e*e))) for e in err]
   row=dict(name=name,model=model,segments=scores,validation=float(np.mean(scores[1:])),gain_offset_db=float(offset),peak_dbfs=db(np.max(v*v))+float(offset),raw_peak_dbfs=db(np.max(v*v)),silver_peak_dbfs=db(np.max(target*target)),band_errors_db=np.mean(err[1:],axis=0)[:7].tolist())
   rows.append(row);print(json.dumps(row))
assert len(rows)==20
groups={name:{r['model']:r for r in rows if r['name']==name} for name in {r['name'] for r in rows}}
gate=all(g['stage192']['validation']<=g['stage180']['validation']+.05 for g in groups.values())
result=dict(rows=rows,combined_music_gate=gate,scope='public excerpts with unknown Silver settings; inherited APEX settings; no independent human listening or same-setting proof')
pathlib.Path('stage192-metrics.json').write_text(json.dumps(result,indent=2))
print('combined_music_gate',gate)
