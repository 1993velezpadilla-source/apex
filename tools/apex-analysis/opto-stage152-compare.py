import io,zipfile,hashlib,sys,tempfile,pathlib,subprocess,json
import numpy as np
import soundfile as sf
from scipy import signal
db=lambda x:float(10*np.log10(max(float(x),1e-30)))
assert hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
exe=str(pathlib.Path(sys.argv[2]).resolve())
def metrics(x,fs):
 a=x.mean(axis=1);p=np.mean(a*a);f,s=signal.welch(a,fs,nperseg=4096)
 return dict(rms=db(p),peak=db(np.max(a*a)),bands=[db(s[(f>=lo)&(f<hi)].sum())-db(p) for lo,hi in [(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]])
rows=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for dry,refs in [('01_voix_dry.flac',['06_voix_silver.flac','10_voix_r37_silver.flac','15_voix_10_silver.flac']),('26_mix_dry.flac',['31_mix_silver.flac'])]:
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True);base=metrics(x,fs)
  targets={}
  for ref in refs:
   y,fy=sf.read(io.BytesIO(z.read(ref)),always_2d=True);assert fy==fs and y.shape==x.shape
   targets[ref]=metrics(y,fs)
  for input_db in [0,-12]:
   sf.write(root/'dry.wav',x*10**(input_db/20),fs,subtype='FLOAT')
   for pr in [0,25,50,75]:
    subprocess.run([exe,str(root/'dry.wav'),str(root/'out'),str(pr),'14.5'],check=True)
    for name in ['02-production-baseline.wav','04-stage143.wav']:
     y,fy=sf.read(root/'out'/name,always_2d=True);assert fy==fs and y.shape==x.shape and np.isfinite(y).all()
     m=metrics(y,fs)
     for ref,t in targets.items():
      error=np.array(m['bands'])-np.array(t['bands'])
      row=dict(dry=dry,reference=ref,core=name,input_db=input_db,pr=pr,gain_db=14.5,band_errors=error.tolist(),band_rmse=float(np.sqrt(np.mean(error**2))),crest_error=(m['peak']-m['rms'])-(t['peak']-t['rms']),raw_rms_delta=m['rms']-base['rms'],target_rms_delta=t['rms']-base['rms'])
      rows.append(row);print(json.dumps(row))
pathlib.Path('stage152-metrics.json').write_text(json.dumps(rows,indent=2))
