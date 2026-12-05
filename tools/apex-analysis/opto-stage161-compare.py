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
def envelope(x,fs):
 n=fs//50;a=x.mean(axis=1);a=a[:len(a)//n*n].reshape(-1,n)
 return 10*np.log10(np.maximum(np.mean(a*a,axis=1),1e-12))
configs=[('01_voix_dry.flac','06_voix_silver.flac',-3,25,8),('01_voix_dry.flac','10_voix_r37_silver.flac',-6,30,10),('01_voix_dry.flac','15_voix_10_silver.flac',0,50,22),('26_mix_dry.flac','31_mix_silver.flac',-3,25,6)]
rows=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for dry,ref,inp,pr,gain in configs:
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
  target,ft=sf.read(io.BytesIO(z.read(ref)),always_2d=True);assert ft==fs and target.shape==x.shape
  sf.write(root/'dry.wav',x*10**(inp/20),fs,subtype='FLOAT')
  subprocess.run([exe,str(root/'dry.wav'),str(root/'out'),str(pr),str(gain)],check=True)
  t=stats(target,fs);te=envelope(target,fs);mask=te>-60
  cuts=[slice(i*len(x)//4,(i+1)*len(x)//4) for i in range(4)]
  for variant in ['full','no-clip','no-output']:
   y,fy=sf.read(root/'out'/(variant+'.wav'),always_2d=True);assert fy==fs and y.shape==target.shape and np.isfinite(y).all()
   e=stats(y,fs)-t;de=envelope(y,fs)[mask]-te[mask]
   # Fit one scalar on first quarter only, then freeze across remaining quarters.
   offset=stats(target[cuts[0]],fs)[7]-stats(y[cuts[0]],fs)[7]
   ym=y*10**(offset/20)
   err=[stats(ym[s],fs)-stats(target[s],fs) for s in cuts]
   scores=[float(np.sqrt(np.mean(v*v))) for v in err]
   row=dict(reference=ref,variant=variant,band_rmse=float(np.sqrt(np.mean(e[:7]**2))),rms_error=float(e[7]),crest_error=float(e[8]),envelope_rmse=float(np.sqrt(np.mean(de*de))),peak_dbfs=db(np.max(y*y)),fraction_over_0dbfs=float(np.mean(np.abs(y)>1)),gain_offset_db=float(offset),heldout_score=float(np.mean(scores[1:])),segments=scores,air_error=float(e[6]))
   rows.append(row);print(json.dumps(row))
assert len(rows)==12
pathlib.Path('stage161-metrics.json').write_text(json.dumps(rows,indent=2))
print('PASS 12 diagnostic comparisons; no production promotion')
