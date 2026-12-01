import json
import numpy as np
from scipy import signal

CANDIDATES = [(14,100),(12,100),(10,80),(12,80),(8,60)]

def compare(n,rs):
    z,p,k=signal.ellipap(n,.1,rs)
    w=np.geomspace(.01,100,50000)
    _,h=signal.freqs_zpk(z,p,k,w)
    db=20*np.log10(np.maximum(abs(h),1e-30))
    stop_ok=np.maximum.accumulate(db[::-1])[::-1]<=-rs+.001
    stop_ratio=w[np.flatnonzero(stop_ok)[0]]
    max_err=0.; max_step=0.; max_delay=0.; cases=0
    for fs in (44100,48000,96000,192000):
      for fc in (100,1000,8000):
        for hp in (False,True):
          sos=signal.ellip(n,.1,rs,fc,fs=fs,btype='highpass' if hp else 'lowpass',output='sos')
          anchor=fs/2 if hp else 0
          _,g=signal.sosfreqz(sos,worN=[anchor],fs=fs)
          sos[0,:3]/=abs(g[0])
          length=max(16384,int(300*fs/fc))
          y=signal.sosfilt(sos,np.ones(length))
          # Settle relative to actual DC response, not ideal rejection.
          # Even-order elliptic highpasses can have finite DC leakage.
          target=float(np.real(signal.sosfreqz(sos,worN=[0.0],fs=fs)[1][0]))
          bad=np.flatnonzero(abs(y-target)>0.001)
          settle=(bad[-1]+1)/fs*1000 if bad.size else 0
          if not np.all(np.isfinite(y)) or settle>=length/fs*1000:
              raise RuntimeError((n,rs,fs,fc,hp,settle))
          max_step=max(max_step,settle)
          t=np.tan(np.pi*fc/fs); ratios=np.geomspace(.01,1,4096)
          f=fs/np.pi*np.arctan(t*(1/ratios if hp else ratios))
          f.sort(); _,hh=signal.sosfreqz(sos,worN=f,fs=fs)
          gdsec=-np.gradient(np.unwrap(np.angle(hh)),f)/(2*np.pi)
          max_delay=max(max_delay,float(gdsec.max()*1000))
          max_err=max(max_err,float(np.max(abs(20*np.log10(abs(hh))))))
          cases+=1
    return dict(order=n,stop_db=rs,stop_ratio=float(stop_ratio),pole_settle_cycles=float(np.log(1000)/(-max(p.real))/(2*np.pi)),worst_step_ms=max_step,worst_group_delay_ms=max_delay,worst_pass_abs_db=max_err,cases=cases)

if __name__=='__main__':
    print(json.dumps([compare(*c) for c in CANDIDATES],indent=2))
