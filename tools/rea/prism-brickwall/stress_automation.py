import json
from itertools import product
import numpy as np
from scipy import signal

def design(fs,fc,hp):
    shift=.987
    wn=fs/np.pi*np.arctan(np.tan(np.pi*fc/fs)*(1/shift if hp else shift))
    sos=signal.ellip(12,.01,100,wn,btype='highpass' if hp else 'lowpass',fs=fs,output='sos')
    sos[0,:3]/=abs(signal.sosfreqz(sos,worN=[fs/2 if hp else 0],fs=fs)[1][0])
    return sos

def impulse(fs,fc,hp):
    sos=design(fs,fc,hp)
    n=max(32768,int(160*fs/fc))
    x=np.zeros(n);x[0]=1
    y=signal.sosfilt(sos,x)
    yf=signal.sosfilt(sos.astype(np.float32),x.astype(np.float32))
    energy=np.sum(y*y); tail=np.cumsum((y*y)[::-1])[::-1]/energy
    hits=np.flatnonzero(tail>1e-6)
    pf=np.geomspace(max(.001,fc*.0001),fc*.9,4096) if not hp else np.linspace(fc*1.1,fs/2,4096)
    sf=np.geomspace(fc*1.2,fs/2,4096) if not hp else np.linspace(0,fc*.8,4096)
    def magnitude(s,f):
        with np.errstate(divide="ignore",invalid="ignore"):
            return 20*np.log10(np.maximum(abs(signal.sosfreqz(s,worN=f,fs=fs)[1]),1e-30))
    def safe_max(a):return float(np.max(a)) if np.isfinite(a).all() else None
    return dict(fs=fs,fc=fc,hp=hp,finite64=bool(np.isfinite(y).all()),finite32=bool(np.isfinite(yf).all()),tail_observed=bool(tail[-1]<=1e-6),tail_ms=float((hits[-1]+1)/fs*1000 if hits.size else 0),peak=float(np.max(abs(y))),float32_relative_error=float(np.linalg.norm(yf.astype(float)-y)/np.sqrt(energy)),pass64=float(max(abs(magnitude(sos,pf)))),stop64=float(max(magnitude(sos,sf))),pass32=safe_max(abs(magnitude(sos.astype(np.float32).astype(np.float64),pf))),stop32=safe_max(magnitude(sos.astype(np.float32).astype(np.float64),sf)))

def transition(fs,fc,hp):
    # Oracle: BOTH fixed filters process complete identical history. This is
    # not a deployable arbitrary automation strategy or proof of zero clicks.
    n=int(fs*1.5); t=np.arange(n)/fs
    x=.35*np.sin(2*np.pi*fc*t)+.25*np.sin(2*np.pi*2.2*fc*t+.9)+.1*np.sin(2*np.pi*37*t+.1)
    a=signal.sosfilt(design(fs,fc,hp),x); b=signal.sosfilt(design(fs,fc*2,hp),x)
    at=int(fs*.75); delta=b-a
    # exact contribution from changing blend weight to sample-to-sample jump
    abrupt=abs(delta[at]); result=[]
    for ms in (5,10,20):
        count=max(2,int(fs*ms/1000)); w=.5-.5*np.cos(np.pi*np.arange(count)/(count-1))
        control=np.max(abs(np.diff(w)*delta[at+1:at+count]))
        out=a[at:at+count]+w*delta[at:at+count]
        result.append(dict(ms=ms,control_jump=float(control),finite=bool(np.isfinite(out).all()),peak=float(max(abs(out)))))
    return dict(fs=fs,fc=fc,hp=hp,abrupt_jump=float(abrupt),fades=result)

if __name__=='__main__':
    results=dict(impulses=[impulse(*v) for v in product((44100,48000,96000,192000),(5,20,50,100,1000,8000),(False,True))],transitions=[transition(*v) for v in product((44100,48000,96000,192000),(20,100,1000),(False,True))])
    print(json.dumps(results,indent=2,allow_nan=False))
