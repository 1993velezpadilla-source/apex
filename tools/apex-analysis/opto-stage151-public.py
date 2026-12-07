import zipfile,sys,io,json,hashlib
import numpy as np
import soundfile as sf
from scipy import signal
p=sys.argv[1]
assert hashlib.sha256(open(p,'rb').read()).hexdigest()=="a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
db=lambda x:float(10*np.log10(max(float(x),1e-30)))
with zipfile.ZipFile(p) as z:
 def read(n):
  x,fs=sf.read(io.BytesIO(z.read(n)),always_2d=True)
  assert np.isfinite(x).all()
  return x,fs
 rows=[]
 for dry,wet in [('01_voix_dry.flac',n) for n in ['06_voix_silver.flac','10_voix_r37_silver.flac','15_voix_10_silver.flac','05_voix_gray.flac','03_voix_legacy.flac']]+[('26_mix_dry.flac','31_mix_silver.flac')]:
  x,fs=read(dry);y,fy=read(wet);assert fs==fy
  a=x.mean(axis=1);b=y.mean(axis=1)
  corr=signal.correlate(b,a,method='fft');lags=signal.correlation_lags(len(b),len(a));valid=np.abs(lags)<=fs//2;lag=int(lags[valid][np.argmax(np.abs(corr[valid]))])
  a=a[max(0,-lag):];b=b[max(0,lag):];n=min(len(a),len(b));a=a[:n];b=b[:n]
  pa=np.mean(a*a);pb=np.mean(b*b);gain=db(pb/pa)
  f,A=signal.welch(a,fs,nperseg=4096);_,B=signal.welch(b,fs,nperseg=4096)
  bands=[]
  for lo,hi in [(80,250),(250,500),(500,2000),(2000,5000),(5000,8000),(8000,12000),(12000,16000)]:
   mask=(f>=lo)&(f<hi)
   if hi>fs/2:continue
   delta=db(B[mask].sum()/max(A[mask].sum(),1e-30))
   bands.append(dict(lo=lo,hi=hi,raw_db=delta,rms_matched_db=delta-gain))
  row=dict(dry=dry,wet=wet,fs=fs,seconds=n/fs,channels=[x.shape[1],y.shape[1]],lag=lag,correlation=float(np.corrcoef(a,b)[0,1]),rms_gain_db=gain,peak_dry_db=db(np.max(a*a)),peak_wet_db=db(np.max(b*b)),bands=bands)
  rows.append(row)
  print(json.dumps(row))
 open('public-vocal-metrics.json','w').write(json.dumps(rows,indent=2))
