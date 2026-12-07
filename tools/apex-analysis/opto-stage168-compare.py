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
tones=[]
for fs in [44100,48000,96000]:
 for hz in [3000,7000,11000,15000,19000,33000]:
  if hz>=.45*fs:continue
  for amp in [.5,.8,1.4]:
   x=amp*np.sin(2*np.pi*hz*np.arange(fs)/fs)
   cut=slice(fs//4,3*fs//4)
   expected=filtered_residual(x,16)[cut]
   for ratio,span,beta in [(8,16,5.0),(8,20,5.0),(8,24,5.0),(8,24,7.5),(8,32,5.0),(8,32,10.0),(8,64,10.0)]:
    r=filtered_residual(x,ratio,span,beta)[cut]
    assert np.isfinite(r).all()
    bins=[]
    for order in [3,5,7,9]:
     f=folded(order*hz,fs)
     if order*hz<=fs/2 or f in [0,hz] or any(f==k*hz for k in range(1,10) if k*hz<fs/2):continue
     bins.append(dict(order=order,hz=f,error_dbc=db((tonebin(r-expected,fs,f)/amp)**2)))
    tones.append(dict(fs=fs,hz=hz,amplitude=amp,ratio=ratio,span=span,beta=beta,delay_samples=span,error_dbc=db(np.mean((r-expected)**2)/(amp*amp/2)),folded_bins=bins))
assert np.max(np.abs(residual(np.linspace(-.65,.65,10001))))==0
summary=[]
for ratio,span,beta in [(8,16,5.0),(8,20,5.0),(8,24,5.0),(8,24,7.5),(8,32,5.0),(8,32,10.0),(8,64,10.0)]:
 group=[r for r in tones if r['ratio']==ratio and r['span']==span and r['beta']==beta and r['amplitude']>.65]
 bins=[b['error_dbc'] for r in group for b in r['folded_bins']]
 summary.append(dict(ratio=ratio,span=span,beta=beta,delay_samples=span,cases=len(group),worst_residual_error_dbc=max(r['error_dbc'] for r in group),worst_folded_bin_dbc=max(bins),folded_bins=len(bins),median_error_dbc=float(np.median([r['error_dbc'] for r in group]))))
 print(json.dumps(summary[-1]))
assert hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
exe=str(pathlib.Path(sys.argv[2]).resolve())
bands=[(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]
def stats(x,fs):
 a=x.mean(axis=1);p=np.mean(a*a);f,s=signal.welch(a,fs,nperseg=4096)
 return np.array([db(s[(f>=lo)&(f<hi)].sum())-db(p) for lo,hi in bands]+[db(p),db(np.max(a*a))-db(p)])
music=[]
with zipfile.ZipFile(sys.argv[1]) as z,tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp)
 x,fs=sf.read(io.BytesIO(z.read('01_voix_dry.flac')),always_2d=True)
 target,ft=sf.read(io.BytesIO(z.read('15_voix_10_silver.flac')),always_2d=True);assert fs==ft and x.shape==target.shape
 sf.write(root/'dry.wav',x,fs,subtype='FLOAT')
 subprocess.run([exe,str(root/'dry.wav'),str(root/'out'),'50','22'],check=True)
 y,fy=sf.read(root/'out'/'full.wav',always_2d=True);assert fy==fs and y.shape==x.shape
 cuts=[slice(i*len(x)//4,(i+1)*len(x)//4) for i in range(4)]
 tm=[stats(target[s],fs) for s in cuts]
 for ratio,span,beta in [(0,0,10.0),(8,16,5.0),(8,20,5.0),(8,24,5.0),(8,24,7.5),(8,32,5.0),(8,32,10.0),(8,64,10.0)]:
  # Limit transient memory by processing each channel separately.
  v=y.copy() if ratio==0 else np.column_stack([y[:,c]+filtered_residual(y[:,c],ratio,span,beta) for c in range(y.shape[1])])
  assert np.isfinite(v).all()
  vm=[stats(v[s],fs) for s in cuts]
  offset=tm[0][7]-vm[0][7]
  err=[a-b for a,b in zip(vm,tm)]
  for e in err:e[7]+=offset
  scores=[float(np.sqrt(np.mean(e*e))) for e in err]
  row=dict(ratio=ratio,span=span,beta=beta,delay_samples=span,segments=scores,validation=float(np.mean(scores[1:])),gain_offset_db=float(offset),peak_dbfs=db(np.max(v*v))+float(offset))
  music.append(row);print(json.dumps(row))
pathlib.Path('stage168-metrics.json').write_text(json.dumps(dict(tones=tones,summary=summary,music=music),indent=2))
print('PASS',len(tones),'tone comparisons and',len(music),'musical comparisons; offline feasibility only')
