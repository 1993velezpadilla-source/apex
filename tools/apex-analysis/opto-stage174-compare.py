"""Stage166: offline antialias feasibility, not a realtime candidate."""
import io,zipfile,hashlib,sys,tempfile,pathlib,subprocess,json
import numpy as np
import soundfile as sf
from scipy import signal
db=lambda p:float(10*np.log10(max(float(p),1e-30)))
def residual(x):
 a=np.abs(x)
 return np.sign(x)*np.where(a>.65,.65+.15*np.tanh(np.maximum(a-.65,0)/.15)-a,0.)
def filtered_residual(x,ratio,span=64,beta=10.0):
 if ratio==1:return residual(x)
 taps=signal.firwin(span*ratio+1,1/ratio,window=('kaiser',beta))
 up=signal.resample_poly(x,ratio,1,axis=0,window=taps)
 return signal.resample_poly(residual(up),1,ratio,axis=0,window=taps)[:len(x)]
def tonebin(x,fs,hz):
 return abs(np.mean(x*np.exp(-2j*np.pi*hz*np.arange(len(x))/fs))*2)
def folded(hz,fs):
 r=hz%fs;return min(r,fs-r)
assert hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
exe=str(pathlib.Path(sys.argv[2]).resolve())
bands=[(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]
def stats(x,fs):
 a=x.mean(axis=1);p=np.mean(a*a);f,s=signal.welch(a,fs,nperseg=4096)
 return np.array([db(s[(f>=lo)&(f<hi)].sum())-db(p) for lo,hi in bands]+[db(p),db(np.max(a*a))-db(p)])
music=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 for name,dry,wet,trim,pr,gain in [('vocal06','01_voix_dry.flac','06_voix_silver.flac',-3,25,8),('vocal10','01_voix_dry.flac','10_voix_r37_silver.flac',-6,30,10),('vocal15','01_voix_dry.flac','15_voix_10_silver.flac',0,50,22),('mix31','26_mix_dry.flac','31_mix_silver.flac',-3,25,6)]:
  t=np.clip((gain-16)/6,0,1)
  weight=float(t*t*(3-2*t))
  x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
  target,ft=sf.read(io.BytesIO(z.read(wet)),always_2d=True);assert fs==ft and x.shape==target.shape
  sf.write(root/'dry.wav',x*10**(trim/20),fs,subtype='FLOAT')
  subprocess.run([exe,str(root/'dry.wav'),str(root/name),str(pr),str(gain)],check=True)
  y,fy=sf.read(root/name/'full.wav',always_2d=True);assert fy==fs and y.shape==x.shape
  cuts=[slice(i*len(x)//4,(i+1)*len(x)//4) for i in range(4)]
  tm=[stats(target[s],fs) for s in cuts]
  for ratio,span,beta in [(0,0,10.0),(8,24,5.0)]:
   # Limit transient memory by processing each channel separately.
   v=y.copy() if ratio==0 else np.column_stack([y[:,c]+filtered_residual(y[:,c],ratio,span,beta) for c in range(y.shape[1])])
   if ratio:
    padded=np.pad(y,((0,24),(0,0))).astype('<f8')
    padded.tofile(root/'input.raw')
    subprocess.run([str(pathlib.Path(sys.argv[3]).resolve()),str(root/'input.raw'),str(root/'output.raw')],check=True)
    native=np.fromfile(root/'output.raw',dtype='<f8').reshape(-1,2)[24:]
    error=float(np.max(np.abs(native[128:-128]-v[128:-128])))
    print('native musical max PCM error',error,'comparisons',native[128:-128].size)
    assert error<1e-12
    v=y+(native-y)*weight
   assert np.isfinite(v).all()
   vm=[stats(v[s],fs) for s in cuts]
   offset=tm[0][7]-vm[0][7]
   err=[a-b for a,b in zip(vm,tm)]
   for e in err:e[7]+=offset
   scores=[float(np.sqrt(np.mean(e*e))) for e in err]
   row=dict(name=name,weight=weight,ratio=ratio,span=span,beta=beta,delay_samples=span,segments=scores,validation=float(np.mean(scores[1:])),gain_offset_db=float(offset),peak_dbfs=db(np.max(v*v))+float(offset))
   music.append(row);print(json.dumps(row))
pathlib.Path('stage174-metrics.json').write_text(json.dumps(dict(music=music),indent=2))
for i in range(0,len(music),2):
 a,b=music[i:i+2]
 assert b['validation']<=a['validation']+.05
 if a['name']=='vocal15':assert b['validation']<a['validation']*.6
 else:assert a['validation']==b['validation']
print('PASS four reference selected-setting regression; gain policy not identified')
